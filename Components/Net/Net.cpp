#include "Net.h"
#include "Accepter.h"
#include "Tcper.h"

#include <exception>
#include <limits>

namespace Foundation {
    using namespace Tcp;
    namespace {
        bool Resolve(const std::string& host, sockaddr_in& address) {
            if (inet_pton(AF_INET, host.c_str(), &address.sin_addr) == 1) return true;
            addrinfo hints{};
            hints.ai_family = AF_INET;
            hints.ai_socktype = SOCK_STREAM;
            addrinfo* result = nullptr;
            if (getaddrinfo(host.c_str(), nullptr, &hints, &result) != 0) return false;
            if (!result) return false;
            address.sin_addr = reinterpret_cast<sockaddr_in*>(result->ai_addr)->sin_addr;
            freeaddrinfo(result);
            return true;
        }
    }

    Net::~Net() {
        if (_Running) StopNetwork();
    }

    void Net::Destroy() {
        // Either owner may go away inside a callback. The outermost dispatch
        // keeps this instance alive through callback cleanup and worker join.
        if (_Running) StopNetwork();
        if (_Dispatching) _DeleteAfterDispatch = true;
        else delete this;
    }

    bool Net::OnOwner() const {
        return _OwnerThread == std::this_thread::get_id();
    }

    bool Net::Initialize(FoundationApi* foundation) {
        if (!foundation || !StartNetwork()) return false;
        _Foundation = foundation;
        return true;
    }

    bool Net::StartNetwork() {
        if (_Running || _Dispatching) return false;
        if (!StartIo()) return false;
        _OwnerThread = std::this_thread::get_id();
        if (!Start(1)) {
            StopIo();
            _OwnerThread = {};
            return false;
        }
        _Running = true;
        return true;
    }

    bool Net::Launch(FoundationApi* foundation) {
        return OnOwner() && foundation && foundation == _Foundation;
    }

    void Net::Release(FoundationApi* foundation) {
        if (!foundation || foundation != _Foundation) return;
        _Foundation = nullptr;
        StopNetwork();
    }

    void Net::StopNetwork() {
        _Running = false;
        RequestStop();
        Wake();
        // A callback may release the component with its own message on
        // the stack. Stop dispatch immediately, reclaim after it unwinds.
        if (!_Dispatching) FinishRelease();
    }

    void Net::FinishRelease() {
        Wait(); // Worker stops independently of EarlyUpdate.
        ReleaseUdp();
        for (const auto& entry : _Pipes) delete entry.second;
        _Pipes.clear();
        for (const auto& entry : _Servers) {
            entry.second->Unbind();
            delete entry.second;
        }
        _Servers.clear();
        Event event{};
        while (_Events.Pull(event)) delete event.Block;
        SendBlock* send = nullptr;
        while (_SpareSends.Pull(send)) delete send;
        ReceiveBlock* recv = nullptr;
        while (_SpareReads.Pull(recv)) delete recv;
        _ReadCredits = ReceiveSlots;
        _Admitted = 0;
        _Continue = _ContinueTail = 0;
        _EventFirst = false;
        _WakePending = false;
        StopIo();
        _OwnerThread = {};
    }

    Net::Id Net::Admit() {
        if (_Admitted.fetch_add(1) >= MaxSockets) {
            _Admitted.fetch_sub(1);
            return 0;
        }
        Id next = _Next.load();
        while (next < (std::numeric_limits<Id>::max)()) {
            if (_Next.compare_exchange_weak(next, next + 1)) return next;
        }
        _Admitted.fetch_sub(1);
        return 0;
    }

    void Net::Control(Request request) {
        // Every admitted socket reserves these three records until Retire is
        // consumed. Data requests cannot consume this portion of the ring.
        if (!_Requests.TryPush(request)) std::terminate();
        Wake();
    }

    void Net::Publish(Event event) {
        // Two lifecycle records per socket, plus one credit per posted receive.
        if (!_Events.TryPush(event)) std::terminate();
    }

    bool Net::LaunchTcpSession(ITcpSession* session, const std::string& host, UInt16 port, int size) {
        if (!OnOwner() || !_Running || !session || session->_Pipe) return false;
        sockaddr_in remote{};
        remote.sin_family = AF_INET;
        remote.sin_port = htons(port);
        sockaddr_in local{};
        local.sin_family = AF_INET;
        const Id key = size > 0 && size <= MaxBuffered && port && !host.empty() && Resolve(host, remote)
            ? Admit() : 0;
        SocketHandle socket = key ? NewSocket(false) : InvalidSocket;
        Tcper* pipe = nullptr;
        Transport* transport = nullptr;
        if (socket != InvalidSocket && !bind(socket, reinterpret_cast<sockaddr*>(&local), sizeof(local))) {
            try {
                pipe = new Tcper(*this, key, size, true);
                transport = new Transport(key, socket, size, Operation::Connect);
                transport->Address = remote;
                _Pipes.emplace(key, pipe);
            } catch (...) {
                delete pipe;
                delete transport;
                pipe = nullptr;
            }
        }
        if (!pipe) {
            CloseSocket(socket);
            if (key) _Admitted.fetch_sub(1);
            session->OnTcpSessionEvent(eTcpSessionEvent::Connectfaild);
            return false;
        }
        pipe->Bind(session);
        Control({RequestKind::Open, key, transport});
        return true;
    }

    bool Net::LaunchTcpServer(ITcpServer* server, const std::string& ip, UInt16 port, int size) {
        if (!OnOwner() || !_Running || !server || server->_Accepter) return false;
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(port);
        const Id key = size > 0 && size <= MaxBuffered && inet_pton(AF_INET, ip.c_str(), &address.sin_addr) == 1
            ? Admit() : 0;
        SocketHandle socket = key ? NewSocket(true) : InvalidSocket;
        Accepter* accepter = nullptr;
        Transport* transport = nullptr;
        if (socket != InvalidSocket && !bind(socket, reinterpret_cast<sockaddr*>(&address), sizeof(address))
            && !listen(socket, SOMAXCONN)) {
            try {
                accepter = new Accepter(*this, key, server);
                transport = new Transport(key, socket, size, Operation::Accept);
                _Servers.emplace(key, accepter);
            } catch (...) {
                delete accepter;
                delete transport;
                accepter = nullptr;
            }
        }
        if (!accepter) {
            CloseSocket(socket);
            if (key) _Admitted.fetch_sub(1);
            server->OnError(nullptr);
            return false;
        }
        accepter->Bind();
        Control({RequestKind::Open, key, transport});
        return true;
    }

    void Net::Ready(const Event& event) {
        char ip[INET_ADDRSTRLEN]{};
        inet_ntop(AF_INET, &event.Address.sin_addr, ip, sizeof(ip));
        const UInt16 port = ntohs(event.Address.sin_port);
        Tcper* pipe = nullptr;
        if (event.Listener) {
            const auto listener = _Servers.find(event.Listener);
            ITcpServer* server = listener == _Servers.end() ? nullptr : listener->second->_Server;
            if (!server) {
                Control({RequestKind::Close, event.Key});
                return;
            }
            try {
                pipe = new Tcper(*this, event.Key, event.Size, false);
                pipe->_RemoteIP = ip;
                _Pipes.emplace(event.Key, pipe);
            } catch (...) {
                delete pipe;
                Control({RequestKind::Close, event.Key});
                server->OnError(nullptr);
                return;
            }
            ITcpSession* session = nullptr;
            try {
                session = server->OnMallocTcpSession(ip, port);
            } catch (...) {
                pipe->Close();
                throw;
            }
            if (!_Running) return;
            if (!session || session->_Pipe) {
                pipe->Close();
                return;
            }
            pipe->Bind(session);
        } else {
            const auto entry = _Pipes.find(event.Key);
            if (entry == _Pipes.end() || entry->second->_Closing) return;
            pipe = entry->second;
            pipe->_RemoteIP = ip;
        }
        pipe->_RemotePort = port;
        pipe->_Connected = true;
        ITcpSession::DispatchTcpSessionEvent(pipe->_Dispatch, eTcpSessionEvent::Connected);
    }

    void Net::Terminal(Id key) {
        // Retire is ordered after all old sends/close. No stale command can
        // consume a slot reserved for the next connection.
        Control({RequestKind::Retire, key});
        const auto found = _Pipes.find(key);
        if (found != _Pipes.end()) {
            auto* pipe = found->second;
            const auto handle = pipe->_Dispatch;
            const auto ev = pipe->_Connected ? eTcpSessionEvent::Disconnected : eTcpSessionEvent::Connectfaild;
            _Pipes.erase(found);
            delete pipe; // Null _Pipe before dispatch. The callback may reconnect or destroy itself.
            if (handle) ITcpSession::DispatchTcpSessionEvent(handle, ev);
            return;
        }
        const auto listener = _Servers.find(key);
        if (listener != _Servers.end()) {
            Accepter* accepter = listener->second;
            ITcpServer* server = accepter->Unbind();
            _Servers.erase(listener);
            delete accepter;
            if (server) server->OnRelease();
        }
    }

    bool Net::ReadQueued(const Tcper& pipe) const {
        return pipe._NextRead || _ContinueTail == pipe._Key;
    }

    void Net::QueueRead(Tcper& pipe) {
        if (ReadQueued(pipe)) return;
        if (_ContinueTail) _Pipes.at(_ContinueTail)->_NextRead = pipe._Key;
        else _Continue = pipe._Key;
        _ContinueTail = pipe._Key;
    }

    void Net::ContinueRead() {
        // Closed events defer retirement of linked pipes until this turn.
        auto& pipe = *_Pipes.at(_Continue);
        _Continue = pipe._NextRead;
        if (!_Continue) _ContinueTail = 0;
        pipe._NextRead = 0;
        Consume(pipe);
        if (_Running && pipe._Eof && !ReadQueued(pipe)) Terminal(pipe._Key);
    }

    void Net::Consume(Tcper& pipe) {
        while (_Running && !pipe._Paused && !pipe._Closing && pipe._Readable) {
            const int available = pipe._Recv.GetDataSize();
            int consumed = 0;
            // A reentrant Pause/Resume cannot schedule the bytes still being
            // inspected. Only positive progress or fresh input makes them ready.
            pipe._Readable = false;
            try {
                if (!ITcpSession::DispatchReceive(pipe._Dispatch, pipe._Recv.GetData(), available, consumed)
                    || consumed < 0 || consumed > available) {
                    pipe.Close();
                    return;
                }
            } catch (...) {
                // The consumed byte count is unknown. Never replay this prefix.
                pipe.Close();
                if (pipe._Eof) QueueRead(pipe);
                throw;
            }
            if (!consumed) return;
            pipe._Recv.ReadOut(consumed);
            pipe._Readable = consumed < available;
            if (pipe._Readable && !pipe._Paused && !pipe._Closing && _Running
                && FoundationUtils::SafeSystem::Time::GetMicroSecond() >= _Deadline) {
                QueueRead(pipe);
                return;
            }
        }
    }

    void Net::Dispatch(const Event& event) {
        switch (event.Kind) {
        case EventKind::Ready: Ready(event); break;
        case EventKind::Closed: {
            const auto found = _Pipes.find(event.Key);
            if (found != _Pipes.end() && ReadQueued(*found->second)) {
                // Only this connection waits for its buffered prefix. A paused
                // connection drops its backlog at EOF and cannot stall the FIFO.
                auto& pipe = *found->second;
                pipe._Eof = true;
                if (pipe._Paused) pipe._Closing = true;
            } else Terminal(event.Key);
            break;
        }
        case EventKind::Received: {
            const auto found = _Pipes.find(event.Key);
            Tcper* pipe = found == _Pipes.end() ? nullptr : found->second;
            const bool deliver = pipe && !pipe->_Closing && pipe->_Connected;
            const bool stored = deliver && pipe->_Recv.GetDataSize() <= MaxBuffered - event.Size
                && pipe->_Recv.TryWrite(event.Block->Data, event.Size, __FILE__, __LINE__);
            FreeRead(event.Block);
            if (stored) {
                pipe->_Readable = true;
                if (!pipe->_Paused && !ReadQueued(*pipe)) Consume(*pipe);
            } else if (deliver) pipe->Close();
            break;
        }
        }
    }

    void Net::EarlyUpdate(FoundationApi* foundation) {
        if (Launch(foundation)) UpdateNetwork();
    }

    void Net::UpdateNetwork() {
        // A nested Update from a callback must not dispatch a terminal and
        // destroy the pipe still being consumed by the outer Update.
        if (!_Running || !OnOwner() || _Dispatching) return;
        _Dispatching = true;
        try {
            PumpEvents();
        } catch (...) {
            EndDispatch();
            throw;
        }
        EndDispatch();
    }

    void Net::EndDispatch() {
        _Dispatching = false;
        if (!_Running) FinishRelease();
        if (_DeleteAfterDispatch) delete this;
    }

    void Net::PumpEvents() {
        const auto start = FoundationUtils::SafeSystem::Time::GetMicroSecond();
        _Deadline = start + 2000;
        if (_Udp.load(std::memory_order_acquire)) DispatchUdp(start + 1000);
        // Alternate local continuations and worker events even when a callback
        // uses the whole time budget. Visit each queued ID at most once here.
        Id last = _ContinueTail;
        Event event{};
        while (_Running && FoundationUtils::SafeSystem::Time::GetMicroSecond() < _Deadline) {
            if ((!last || _EventFirst) && _Events.Pull(event)) {
                _EventFirst = false;
                Dispatch(event);
            } else if (last) {
                if (_Continue == last) last = 0;
                _EventFirst = true;
                ContinueRead();
            } else break;
        }
    }

    void Net::Handle(Request request) {
        if (request.Kind == RequestKind::Open) {
            Open(request.Open);
            return;
        }
        if (request.Kind == RequestKind::Retire) {
            _Admitted.fetch_sub(1);
            return;
        }
        const auto found = _Transports.find(request.Key);
        if (found == _Transports.end() || found->second->Closing) {
            if (request.Block) FreeSend(request.Block);
            return;
        }
        auto& t = *found->second;
        if (request.Kind == RequestKind::Close) {
            CloseTransport(t);
        } else {
            auto* block = request.Block;
            if (IsStopRequested() || t.SendBytes > MaxBuffered - block->Charge) {
                FreeSend(block);
                CloseTransport(t);
            } else {
                t.SendBytes += block->Charge;
                if (t.Tail) t.Tail->Next = block;
                else t.Head = block;
                t.Tail = block;
                if (t.Head == block && !PostSend(t)) CloseTransport(t);
            }
        }
        Reap(t);
    }

    void Net::ResumeReads() {
        for (auto it = _Transports.begin(); it != _Transports.end();) {
            if (!_DeferredReads || !_ReadCredits.load()) break;
            Transport& t = *it++->second;
            if (t.Closing || !t.ReadDeferred) continue;
            t.ReadDeferred = false;
            --_DeferredReads;
            if (!PostRecv(t)) CloseTransport(t);
            Reap(t);
        }
    }

    ITcpServer* Accepter::Unbind() {
        auto* server = _Server;
        if (server && server->_Accepter == this) server->SetAccepter(nullptr);
        _Server = nullptr;
        return server;
    }

    void Accepter::Release() {
        if (_Owner.OnOwner() && Unbind()) _Owner.Control({RequestKind::Close, _Key});
    }
}
