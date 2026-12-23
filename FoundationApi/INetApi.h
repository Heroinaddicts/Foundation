#ifndef __iNetApi_h__
#define __iNetApi_h__

#include "MultiSys.hpp"
#include "TcpSessionDispatch.h"

#include <atomic>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <unordered_map>
#include <mutex>

namespace Foundation {
    class Accepter;
    class Net;
    class SshTcpTunnel;
    class Tcper;

    class ISocket {
    public:
        virtual ~ISocket() {}
    };

    class IAccepter {
    public:
        virtual ~IAccepter() {}
        virtual void Release() = 0;
    };

    class IPipe {
    public:
        virtual ~IPipe() {}

        // Native INetApi TCP and UDP: owner thread only, idempotent. Pause
        // gates OnReceive only. Resume never calls user code. Buffered input
        // becomes eligible for normal Update dispatch, without new traffic.
        // A terminal event while paused discards undelivered input.
        virtual void Pause() = 0;
        virtual void Resume() = 0;
        virtual void Close() = 0;
    };

    enum class eTcpSessionEvent : int {
        Connected = 0,
        Disconnected = 1,
        Connectfaild = 2,

        __COUNT__
    };

    class ITcpPipe : public IPipe {
    public:
        virtual ~ITcpPipe() {}

        virtual void Send(const void* data, const int size, bool immediately) = 0;
        virtual std::string RemoteIp() const = 0;
        virtual int RemotePort() const = 0;
        virtual bool IsActiveConnect() const = 0;
        virtual void DetachSession(ITcpSession* session) = 0;
    };

    class ITcpSocket : public ISocket {
    private:
        ITcpPipe* _PipeValue;

    public:
        virtual ~ITcpSocket() {}
        ITcpSocket() : _PipeValue(nullptr), _Pipe(_PipeValue) {}

        ITcpPipe* const& _Pipe;

    private:
        friend class Accepter;
        friend class Net;
        friend class SshTcpTunnel;
        friend class Tcper;

        __forceinline void SetPipe(ITcpPipe* const pipe) {
            _PipeValue = pipe;
        }

    };

    class ITcpSession : public ITcpSocket {
    private:
        using TcpSessionDispatchState = Detail::TcpSessionDispatchState;

    public:
        // Owners must stop/join producers before destroying a derived Session on
        // another thread. Registry invalidation protects deferred dispatch only;
        // it does not synchronize arbitrary member access or derived destructors.
        virtual ~ITcpSession() {
            TcpSessionDispatchState* const state = _DispatchState;
            {
                std::lock_guard<std::mutex> guard(_DispatchLifetime.Registry->Mutex);
                _DispatchLifetime.Registry->Sessions.erase(_DispatchLifetime.Id);
            }
            {
                std::lock_guard<std::recursive_mutex> guard(state->Mutex);
                state->Session = nullptr;
            }
            ReleaseDispatchState(state);
            ITcpPipe* const pipe = _Pipe;
            if (pipe) {
                pipe->DetachSession(this);
            }
            for (int i = 0; i < (int)eTcpSessionEvent::__COUNT__; i++) {
                if (_TcpSessionEventPool[i]) {
                    txdel _TcpSessionEventPool[i];
                    _TcpSessionEventPool[i] = nullptr;
                }
            }
        }

        ITcpSession() {
            _DispatchState = new TcpSessionDispatchState();
            _DispatchState->Session = this;
            _DispatchState->Registry = &_DispatchRegistry;
            try {
                std::lock_guard<std::mutex> guard(_DispatchRegistry.Mutex);
                if (_DispatchRegistry.NextId == std::numeric_limits<std::uint64_t>::max()) {
                    throw std::overflow_error("TCP session dispatch IDs exhausted");
                }
                _DispatchLifetime = {&_DispatchRegistry, ++_DispatchRegistry.NextId};
                _DispatchRegistry.Sessions.emplace(_DispatchLifetime.Id, _DispatchState);
            }
            catch (...) {
                delete _DispatchState;
                throw;
            }
            for (int i = 0; i < (int)eTcpSessionEvent::__COUNT__; i++) {
                _TcpSessionEventPool[i] = nullptr;
            }
        }
        ITcpSession(const ITcpSession&) = delete;
        ITcpSession& operator=(const ITcpSession&) = delete;
        ITcpSession(ITcpSession&&) = delete;
        ITcpSession& operator=(ITcpSession&&) = delete;
        // 原生 TCP 按字节顺序交付，content 只在本次回调中有效。返回已消费
        // 字节数，回调内 Pause 仍扣除这部分。返回 0 保留半包，等待新字节，
        // 反复 Resume 不会重试。越界或抛异常会关闭连接，异常由 Update 传出。
        virtual int OnReceive(const void* const content, const int size) = 0;

        void OnTcpSessionEvent(const eTcpSessionEvent ev) {
            DispatchTcpSessionEvent(_DispatchLifetime, ev);
        }

        TcpSessionDispatchHandle CaptureDispatchHandle() const {
            return _DispatchLifetime;
        }

        static bool DispatchTcpSessionEvent(
            TcpSessionDispatchHandle dispatchHandle,
            const eTcpSessionEvent ev
        ) {
            if (!dispatchHandle) {
                return false;
            }

            TcpSessionDispatchState* const state = AcquireDispatchState(dispatchHandle);
            if (!state) {
                return false;
            }
            bool dispatched = false;
            try {
                std::lock_guard<std::recursive_mutex> guard(state->Mutex);
                if (state->Session) {
                    state->Session->DispatchTcpSessionEventLocked(ev, state);
                    dispatched = true;
                }
            }
            catch (...) {
                ReleaseDispatchState(state);
                throw;
            }
            ReleaseDispatchState(state);
            return dispatched;
        }

        static bool DispatchReceive(
            TcpSessionDispatchHandle dispatchHandle,
            const void* const content,
            const int size,
            OUT int& consumed
        ) {
            consumed = 0;
            TcpSessionDispatchState* const state = AcquireDispatchState(dispatchHandle);
            if (!state) {
                return false;
            }
            bool dispatched = false;
            try {
                std::lock_guard<std::recursive_mutex> guard(state->Mutex);
                if (state->Session) {
                    consumed = state->Session->OnReceive(content, size);
                    dispatched = true;
                }
            }
            catch (...) {
                ReleaseDispatchState(state);
                throw;
            }
            ReleaseDispatchState(state);
            return dispatched;
        }

    private:
        void DispatchTcpSessionEventLocked(
            const eTcpSessionEvent ev,
            TcpSessionDispatchState* const state
        ) {
            const int eventIndex = static_cast<int>(ev);
            if (eventIndex < 0 || eventIndex >= (int)eTcpSessionEvent::__COUNT__) {
                return;
            }

            // 回调允许拥有者释放 Session。复制回调列表后，始终通过独立令牌
            // 判断对象是否仍然存在，绝不在析构后再次读取 Session 成员。
            std::vector<fTcpSessionEventCallback> callbacks;
            if (nullptr != _TcpSessionEventPool[eventIndex]) {
                callbacks = *_TcpSessionEventPool[eventIndex];
            }
            for (const fTcpSessionEventCallback& callback : callbacks) {
                callback(this);
                if (state->Session != this) {
                    return;
                }
            }

            // 虚事件处理函数放在最后调用；实现允许在其中释放自身，返回后
            // OnTcpSessionEvent 不再读取任何 Session 成员。
            switch (ev) {
            case eTcpSessionEvent::Connectfaild: {
                OnConnectFailed();
                break;
            }
            case eTcpSessionEvent::Connected: {
                OnConnected();
                break;
            }
            case eTcpSessionEvent::Disconnected: {
                OnDisconnected();
                break;
            }
            }
        }

    public:

        __forceinline void Close() const { if (this && _Pipe) { _Pipe->Close(); } }
        __forceinline void Send(const void* context, const int size, bool immediately = true) const { if (this && _Pipe) { _Pipe->Send(context, size, immediately); } }
        // Native TCP, owner thread only. Pausing leaves bounded reads, sends
        // and lifecycle events enabled. Resume schedules eligible buffered
        // bytes for Update under its normal time budget, never inline.
        __forceinline void Pause() { if (this && _Pipe) { _Pipe->Pause(); } }
        __forceinline void Resume() { if (this && _Pipe) { _Pipe->Resume(); } }

        __forceinline std::string RemoteIp() const {
            if (this && _Pipe) {
                return _Pipe->RemoteIp();
            }

            return "";
        }

        __forceinline int RemotePort() const {
            if (this && _Pipe) {
                return _Pipe->RemotePort();
            }

            return -1;
        }

        __forceinline bool IsActiveConnect() const {
            if (this && _Pipe) {
                return _Pipe->IsActiveConnect();
            }

            return false;
        }

        template<typename T>
        void RegistTcpSessionEventCallback(const eTcpSessionEvent ev, std::function<void(T* const)> fun) {
            PrivateRegisterTcpSessionEventCallback(ev, [=](ITcpSession* const session) {
                fun((T* const)session);
                }
            );
        }

    protected:
        virtual void OnConnected() {}
        virtual void OnConnectFailed() {}
        virtual void OnDisconnected() {}

    private:
        typedef std::function<void(ITcpSession* const)> fTcpSessionEventCallback;

        virtual void PrivateRegisterTcpSessionEventCallback(const eTcpSessionEvent ev, const fTcpSessionEventCallback& fun) {
            const int eventIndex = static_cast<int>(ev);
            if (eventIndex < 0 || eventIndex >= (int)eTcpSessionEvent::__COUNT__) {
                return;
            }
            if (nullptr == _TcpSessionEventPool[eventIndex]) {
                _TcpSessionEventPool[eventIndex] = txnew std::vector<fTcpSessionEventCallback>();
            }
            _TcpSessionEventPool[eventIndex]->push_back(fun);
        }

        std::vector<fTcpSessionEventCallback>* _TcpSessionEventPool[(int)eTcpSessionEvent::__COUNT__];
        TcpSessionDispatchHandle _DispatchLifetime{};
        TcpSessionDispatchState* _DispatchState = nullptr;

        static TcpSessionDispatchState* AcquireDispatchState(TcpSessionDispatchHandle id) {
            if (!id) {
                return nullptr;
            }
            std::lock_guard<std::mutex> guard(id.Registry->Mutex);
            const auto iterator = id.Registry->Sessions.find(id.Id);
            if (iterator == id.Registry->Sessions.end()) {
                return nullptr;
            }
            ++iterator->second->References;
            return iterator->second;
        }

        static void ReleaseDispatchState(TcpSessionDispatchState* state) {
            bool destroy;
            {
                std::lock_guard<std::mutex> guard(state->Registry->Mutex);
                destroy = --state->References == 0;
            }
            if (destroy) {
                delete state;
            }
        }

        // References count the Session owner plus currently executing dispatches,
        // never queued events. All increments/decrements occur under this mutex.
        // The registry mutex is never held while invoking a callback.
        inline static Detail::TcpSessionDispatchRegistry _DispatchRegistry;
    };

    class ITcpServer {
    private:
        IAccepter* _AccepterValue;

    public:
        ITcpServer() : _AccepterValue(nullptr), _Accepter(_AccepterValue) {}
        virtual ~ITcpServer() {
            // The listener proxy belongs to the update thread. Drop its
            // non-owning target even when an accept is already queued.
            if (_Accepter) {
                _Accepter->Release();
            }
        }

        virtual ITcpSession* OnMallocTcpSession(const std::string& remoteIp, const UInt16 remotePort) = 0;
        virtual void OnError(ITcpSession* session) = 0;
        virtual void OnRelease() = 0;

        virtual void Release() { if (_Accepter) { _Accepter->Release(); } }

        IAccepter* const& _Accepter;

    private:
        friend class Accepter;

        __forceinline void SetAccepter(IAccepter* const accepter) {
            _AccepterValue = accepter;
        }

    };

    // UDP endpoints and bindings live on the Foundation update thread. A Pipe
    // is a borrowed proxy. Neither it nor a callback buffer may be retained.
    namespace Udp { struct State; struct Pipe; struct Listener; }
    class IUdper;
    class IReliableUdper;
    class IReliableUdpServer;
    class IUdpPipe : public IPipe {
    public:
        virtual bool Send(const std::string& ip, UInt16 port, const void* data, int size) = 0;
        virtual UInt16 LocalPort() const = 0;
        virtual void DetachUdper(IUdper* udper) = 0;
    };

    class IReliableUdpPipe : public IPipe {
    public:
        virtual bool Send(const void* data, int size) = 0;
        virtual UInt16 LocalPort() const = 0;
        virtual std::string RemoteIp() const = 0;
        virtual int RemotePort() const = 0;
        virtual bool IsActiveConnect() const = 0;
        virtual bool IsConnected() const = 0;
        virtual void DetachUdper(IReliableUdper* udper) = 0;
    };

    class IUdpSocket : public ISocket {
        IUdpPipe* _PipeValue = nullptr;
        friend struct Udp::Pipe;
        void SetPipe(IUdpPipe* pipe) { _PipeValue = pipe; }
    public:
        IUdpSocket() : _Pipe(_PipeValue) {}
        IUdpSocket(const IUdpSocket&) = delete;
        IUdpSocket& operator=(const IUdpSocket&) = delete;
        IUdpPipe* const& _Pipe;
    };

    class IUdper : public IUdpSocket {
        friend struct Udp::State;
    public:
        ~IUdper() override { if (_Pipe) _Pipe->DetachUdper(this); }

        // One IPv4 datagram (0..65507 bytes). Send copies the full payload
        // before returning true. A full queue rejects the whole message.
        virtual void OnReceive(const std::string& ip, UInt16 port, const void* data, int size) = 0;
        bool Send(const std::string& ip, UInt16 port, const void* data, int size) const {
            return _Pipe && _Pipe->Send(ip, port, data, size);
        }
        void Close() const { if (_Pipe) _Pipe->Close(); }
        // Owner thread only. Pause gates OnReceive, not sends, bounded
        // buffering or OnClosed. Resume invokes no callbacks. Update polls
        // queued datagrams in order, up to 16 per turn within its time budget.
        void Pause() { if (_Pipe) _Pipe->Pause(); }
        void Resume() { if (_Pipe) _Pipe->Resume(); }
        UInt16 LocalPort() const { return _Pipe ? _Pipe->LocalPort() : 0; }
    protected:
        virtual void OnClosed() {}
    };

    class IReliableUdpSocket : public ISocket {
        IReliableUdpPipe* _PipeValue = nullptr;
        friend struct Udp::Pipe;
        void SetPipe(IReliableUdpPipe* pipe) { _PipeValue = pipe; }
    public:
        IReliableUdpSocket() : _Pipe(_PipeValue) {}
        IReliableUdpSocket(const IReliableUdpSocket&) = delete;
        IReliableUdpSocket& operator=(const IReliableUdpSocket&) = delete;
        IReliableUdpPipe* const& _Pipe;
    };

    class IReliableUdper : public IReliableUdpSocket {
        friend struct Udp::State;
    public:
        ~IReliableUdper() override { if (_Pipe) _Pipe->DetachUdper(this); }

        // One ordered message (1..65536 bytes). Send copies the full payload
        // before returning true. A full queue rejects the whole message.
        virtual void OnReceive(const void* data, int size) = 0;
        bool Send(const void* data, int size) const {
            return _Pipe && _Pipe->Send(data, size);
        }
        void Close() const { if (_Pipe) _Pipe->Close(); }
        // Owner thread only. Pause gates OnReceive only. Sends, ordered
        // buffering, acknowledgments, retransmissions, heartbeats and
        // lifecycle events continue. Resume invokes no callbacks. Update
        // delivers queued messages in order, up to 16 per turn within its
        // time budget. The current message is consumed even on throw.
        void Pause() { if (_Pipe) _Pipe->Pause(); }
        void Resume() { if (_Pipe) _Pipe->Resume(); }
        UInt16 LocalPort() const { return _Pipe ? _Pipe->LocalPort() : 0; }
        std::string RemoteIp() const { return _Pipe ? _Pipe->RemoteIp() : ""; }
        int RemotePort() const { return _Pipe ? _Pipe->RemotePort() : -1; }
        bool IsActiveConnect() const { return _Pipe && _Pipe->IsActiveConnect(); }
        bool IsConnected() const { return _Pipe && _Pipe->IsConnected(); }
    protected:
        virtual void OnConnected() {}
        virtual void OnConnectFailed() {}
        virtual void OnDisconnected() {}
    };

    class IReliableUdpServer {
        IAccepter* _Value = nullptr;
        UInt16 _Port = 0;
        friend struct Udp::Listener;
    public:
        IReliableUdpServer() : _Accepter(_Value) {}
        IReliableUdpServer(const IReliableUdpServer&) = delete;
        IReliableUdpServer& operator=(const IReliableUdpServer&) = delete;
        virtual ~IReliableUdpServer() { if (_Accepter) _Accepter->Release(); }
        IAccepter* const& _Accepter;
        UInt16 LocalPort() const { return _Port; }
        // Return a live, unbound target owned by the caller, or nullptr to
        // reject. Previously accepted targets outlive this listener.
        virtual IReliableUdper* OnMallocReliableUdper(const std::string& remoteIp, UInt16 remotePort) = 0;
        virtual void OnError(IReliableUdper* udper) = 0;
        // Unexpected listener termination only. Explicit Release is silent.
        virtual void OnRelease() = 0;
        // Detaches the listener only. Bound sessions keep their own pipe.
        virtual void Release() { if (_Accepter) _Accepter->Release(); }
    };

    enum class eReliableUdpSessionPolicy : std::uint8_t {
        Fixed,   // Share the instance's 512 passive session slots.
        Dynamic  // Allocate on confirmation without consuming fixed slots.
    };

    class INetApi {
    public:
        virtual ~INetApi() {}

        // TCP: launch, use, and destroy targets on the thread that
        // initialized Foundation and drives Update. Launch validates and binds
        // synchronously (including host lookup). Asynchronous callbacks run
        // during Update only. Close immediately suppresses further Sends and
        // receives. A live session receives a single OnConnectFailed if closed
        // before OnConnected, otherwise a single OnDisconnected. Destruction
        // or Foundation shutdown detaches the target without more callbacks.
        // Send(false) batches until a flushing send. Close discards pending
        // bytes without waiting for delivery or for the peer to close.
        virtual bool LaunchTcpSession(ITcpSession* session, const std::string& host, const UInt16 port, const int size) = 0;
        virtual bool LaunchTcpServer(ITcpServer* server, const std::string& listenIp, const UInt16 listenPort, const int size) = 0;

        // UDP: the same update-thread ownership rules apply. IPv4 bind
        // addresses are numeric, port zero selects a free local port.
        // Launch failure is synchronous. After successful active launch,
        // wait for OnConnected before Send. Close can discard queued data.
        // Release the listener and launch another on the same address and
        // port to accept new connections while established ones continue.
        virtual bool LaunchUdper(IUdper* udper, const std::string& localIp = "0.0.0.0", UInt16 localPort = 0) = 0;
        virtual bool LaunchReliableUdper(IReliableUdper* udper, const std::string& host, UInt16 port) = 0;
        virtual bool LaunchReliableUdpServer(IReliableUdpServer* server, const std::string& listenIp, UInt16 listenPort) = 0;

        // The three-argument entry point is Fixed. Policy applies only to new
        // sessions of this listener generation. Both modes retain transport
        // budgets and can reject a handshake under resource pressure.
        // Unsupported/invalid policies return false without binding or callbacks.
        bool LaunchReliableUdpServer(IReliableUdpServer* server, const std::string& listenIp,
                                     UInt16 listenPort, eReliableUdpSessionPolicy policy);
    };

    // Optional extension. Keep the existing INetApi virtual interface intact.
    class IDynamicReliableUdpServerApi : public INetApi {
        friend class INetApi;
        virtual bool LaunchDynamicReliableUdpServer(IReliableUdpServer* server,
                                                     const std::string& listenIp, UInt16 listenPort) = 0;
    };

    inline bool INetApi::LaunchReliableUdpServer(IReliableUdpServer* server, const std::string& listenIp,
                                               UInt16 listenPort, eReliableUdpSessionPolicy policy) {
        if (policy == eReliableUdpSessionPolicy::Fixed)
            return LaunchReliableUdpServer(server, listenIp, listenPort);
        if (policy != eReliableUdpSessionPolicy::Dynamic) return false;
        auto* extension = dynamic_cast<IDynamicReliableUdpServerApi*>(this);
        return extension && extension->LaunchDynamicReliableUdpServer(server, listenIp, listenPort);
    }
}

#endif //__iNetApi_h__
