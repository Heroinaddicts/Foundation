#pragma once

#include "Header.h"
#include "UdpIo.h"

#include <unordered_map>

namespace Foundation {
    class Net final : public INet, private FoundationUtils::SafeThread {
    public:
        ~Net() override;
        bool Initialize(FoundationApi* foundation) override;
        bool Launch(FoundationApi* foundation) override;
        void Release(FoundationApi* foundation) override;
        void EarlyUpdate(FoundationApi* foundation) override;
        void Update(FoundationApi*) override {}
        void LaterUpdate(FoundationApi*) override {}

        bool LaunchTcpSession(ITcpSession* session, const std::string& host, UInt16 port, int size) override;
        bool LaunchTcpServer(ITcpServer* server, const std::string& ip, UInt16 port, int size) override;
        bool LaunchUdper(IUdper* udper, const std::string& ip = "0.0.0.0", UInt16 port = 0) override;
        bool LaunchReliableUdper(IReliableUdper* udper, const std::string& host, UInt16 port) override;
        using INetApi::LaunchReliableUdpServer;
        bool LaunchReliableUdpServer(IReliableUdpServer* server, const std::string& ip, UInt16 port) override;

    private:
        friend class Foundation;
        friend class StandaloneNet;
        friend class Tcper;
        friend class Accepter;
        friend struct Udp::State;
        friend struct Udp::Pipe;
        friend struct Udp::Listener;
        Net() = default;
        using Id = Tcp::Id;
        using Request = Tcp::Request;
        using Event = Tcp::Event;
        using Transport = Tcp::Transport;

        std::atomic<Udp::State*> _Udp{nullptr};
        Udp::State* GetUdp();
        bool LaunchDynamicReliableUdpServer(IReliableUdpServer* server, const std::string& ip, UInt16 port) override;
        bool ListenReliableUdp(IReliableUdpServer* server, const std::string& ip, UInt16 port,
                               eReliableUdpSessionPolicy policy);
        void DispatchUdp(UInt64 deadline);
        void ReleaseUdp();
        int PumpUdp(bool stopping);
        bool UdpStopped() const;
        Udp::EndpointIo* FindUdpIo(Id key);
        void UdpReceived(Id key, const sockaddr_in& address, const void* data, int size, in_addr local);
        void UdpIoFailed(Id key);
        void UdpIoClosed(Id key);
        bool OpenUdpIo(Id key, Udp::EndpointIo& io);
        void CloseUdpIo(Id key, Udp::EndpointIo& io);
        bool SendUdpIo(Id key, Udp::EndpointIo& io, const sockaddr_in& address, const void* data, int size, in_addr local);
#if defined(_WIN32)
        void CompleteUdpIo(Id key, OVERLAPPED* op, DWORD error, DWORD bytes);
#else
        void ProcessUdpIo(Id key, unsigned flags);
#endif

        // Update thread: all user pointers, bindings and callback dispatch.
        bool OnOwner() const;
        bool StartNetwork();
        void StopNetwork();
        void UpdateNetwork();
        void EndDispatch();
        void Destroy();
        void Control(Request request);
        void PumpEvents();
        void FinishRelease();
        void Dispatch(const Event& event);
        void Ready(const Event& event);
        void Terminal(Id key);
        bool ReadQueued(const Tcper& pipe) const;
        void QueueRead(Tcper& pipe);
        void ContinueRead();
        void Consume(Tcper& pipe);
        bool QueueSend(Id key, Tcp::SendBlock* block);
        std::unordered_map<Id, Tcper*> _Pipes;
        std::unordered_map<Id, Accepter*> _Servers;
        FoundationApi* _Foundation = nullptr;
        bool _Running = false;
        std::thread::id _OwnerThread{};
        bool _Dispatching = false;
        bool _DeleteAfterDispatch = false;
        // Owner-only FIFO of connection IDs. Each pipe supplies one link.
        Id _Continue = 0, _ContinueTail = 0;
        bool _EventFirst = false;
        UInt64 _Deadline = 0;

        // One producer in each direction. No locking or waiting for the
        // opposite thread to consume data, including during shutdown.
        FoundationUtils::SafeQueue::SpscQueue<Request, Tcp::QueueSize, 0> _Requests;
        FoundationUtils::SafeQueue::SpscQueue<Event, Tcp::QueueSize, 0> _Events;
#if defined(_WIN32)
        HANDLE _Port = nullptr;
        LPFN_CONNECTEX _Connect = nullptr;
        LPFN_ACCEPTEX _Accept = nullptr;
#else
        Tcp::Poller _Poller;
#endif
        std::atomic<bool> _WakePending{false};
        std::atomic<Id> _Next{1};
        std::atomic<unsigned> _Admitted{0};
        std::atomic<unsigned> _ReadCredits{Tcp::ReceiveSlots};
        std::atomic<unsigned> _SendBlocks{0};
        std::atomic<int> _SendBytes{0};
        // Return data blocks to their original producer. Caches are bounded
        // and optional: saturation only costs an allocation on the next I/O.
        FoundationUtils::SafeQueue::SpscQueue<Tcp::SendBlock*, 256, 0> _SpareSends;
        FoundationUtils::SafeQueue::SpscQueue<Tcp::ReceiveBlock*, 256, 0> _SpareReads;

        bool StartIo();
        void StopIo();
        void Wake();
        Id Admit();
        void FreeRead(Tcp::ReceiveBlock* block);
        void FreeSend(Tcp::SendBlock* block);

        // Network thread: only this thread dereferences live transports.
        void Run(int, void*) override;
        void Handle(Request request);
        void Publish(Event event);
#if defined(_WIN32)
        bool Associate(SOCKET socket, Id key);
        void Complete(Transport& transport, Tcp::Operation op, DWORD error, DWORD bytes);
        bool PostAccept(Transport& listener);
        void Accepted(Transport& listener, DWORD error);
#else
        bool Watch(Transport& transport, unsigned interests);
        void Accept(Transport& listener);
        void Read(Transport& transport);
        void Write(Transport& transport);
        void Process(const Tcp::Notification& event);
#endif
        void Open(Transport* transport);
        void Connected(Transport& transport);
        bool PostRecv(Transport& transport);
        bool PostSend(Transport& transport);
        void CloseTransport(Transport& transport);
        void Reap(Transport& transport);
        void ResumeReads();

        std::unordered_map<Id, Transport*> _Transports;
        unsigned _DeferredReads = 0;
    };
}
