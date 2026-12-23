#include "UdpInternal.h"

namespace Foundation::Udp {
    namespace {
        bool Address(const std::string& ip, UInt16 port, sockaddr_in& out) {
            out = {};
            out.sin_family = AF_INET;
            out.sin_port = htons(port);
            return ip.find('\0') == std::string::npos && inet_pton(AF_INET, ip.c_str(), &out.sin_addr) == 1;
        }

        bool Resolve(const std::string& host, UInt16 port, sockaddr_in& remote) {
            if (!port || host.empty() || host.find('\0') != std::string::npos) return false;
            if (!Address(host, port, remote)) {
                addrinfo hints{};
                hints.ai_family = AF_INET;
                hints.ai_socktype = SOCK_DGRAM;
                addrinfo* result = nullptr;
                if (getaddrinfo(host.c_str(), nullptr, &hints, &result) != 0 || !result) return false;
                remote.sin_addr = reinterpret_cast<const sockaddr_in*>(result->ai_addr)->sin_addr;
                freeaddrinfo(result);
            }
            return remote.sin_addr.s_addr != INADDR_ANY;
        }

        std::string Ip(const sockaddr_in& address) {
            char text[INET_ADDRSTRLEN]{};
            inet_ntop(AF_INET, &address.sin_addr, text, sizeof(text));
            return text;
        }

        Tcp::SocketHandle BindSocket(sockaddr_in& address) {
            auto fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            if (fd == Tcp::InvalidSocket) return fd;
#if defined(_WIN32)
            int len = sizeof(address);
            BOOL exclusive = TRUE;
            if (setsockopt(fd, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                           reinterpret_cast<const char*>(&exclusive), sizeof(exclusive))) {
                Tcp::CloseSocket(fd);
                return fd;
            }
#else
            socklen_t len = sizeof(address);
#endif
            auto* addr = reinterpret_cast<sockaddr*>(&address);
            if (bind(fd, addr, sizeof(address)) || getsockname(fd, addr, &len)) Tcp::CloseSocket(fd);
            return fd;
        }
    }

    Message* Message::Allocate(std::atomic<unsigned>& budget, int size, const sockaddr_in& address,
                               unsigned limit) {
        const unsigned charge = unsigned(sizeof(Message)) + size;
        if (budget.fetch_add(charge) <= limit - charge) {
            if (auto* mem = ::operator new(charge, std::nothrow)) return new (mem) Message{address, size};
        }
        budget.fetch_sub(charge);
        return nullptr;
    }

    void Message::Free(std::atomic<unsigned>& budget, Message* message) {
        budget.fetch_sub(unsigned(sizeof(Message)) + message->Size);
        message->~Message();
        ::operator delete(message);
    }

    Pipe::Pipe(Endpoint& ep, const sockaddr_in& addr, Id listener, eReliableUdpSessionPolicy policy)
        : Port(ep), Remote(addr), ListenerId(listener),
          UsesFixedSlot(listener != 0 && policy == eReliableUdpSessionPolicy::Fixed) {
        // The worker is the only producer. Keep the original charge through
        // listener replacement, pending acceptance and all failure paths.
        if (UsesFixedSlot) ++Port.Owner.FixedSessions;
    }

    Pipe::~Pipe() {
        Bind(nullptr, nullptr);
        Message* block = nullptr;
        while (Out.Pull(block)) Message::Free(Port.Owner.Sending, block);
        while (In.Pull(block)) Message::Free(Port.Owner.Receiving, block);
        if (UsesFixedSlot) --Port.Owner.FixedSessions;
    }

    void Pipe::Bind(IUdper* raw, IReliableUdper* session) {
        if (Raw && Raw->_Pipe == this) Raw->SetPipe(nullptr);
        if (Session && Session->_Pipe == this) Session->SetPipe(nullptr);
        Raw = raw;
        Session = session;
        if (Raw) Raw->SetPipe(this);
        if (Session) Session->SetPipe(this);
    }

    void Pipe::DetachUdper(IUdper* user) {
        if (Raw == user) { Bind(nullptr, nullptr); Close(); }
    }

    void Pipe::DetachUdper(IReliableUdper* user) {
        if (Session == user) { Bind(nullptr, nullptr); Close(); }
    }

    void Pipe::Close() {
        if (Port.Owner.Owner.OnOwner() && !Closing.exchange(true)) Port.Owner.Owner.Wake();
    }

    void Pipe::Pause() {
        if (Port.Owner.Owner.OnOwner()) Paused = true;
    }

    void Pipe::Resume() {
        auto& state = Port.Owner;
        auto& net = state.Owner;
        if (!net.OnOwner() || !net._Running || Closing) return;
        const unsigned snapshot = InCount.load();
        Paused = false;
        if (!snapshot || (!Raw && !(Session && Connected))) return;
        if (NextResume || state.ResumeTail == this) {
            // A different callback may have paused this snapshot midway.
            // Revisit only its remainder, even if new data has arrived.
            if (ResumeCount) state.RevisitResumes = true;
            return;
        }
        ResumeCount = snapshot;
        if (state.ResumeTail) state.ResumeTail->NextResume = this;
        else state.ResumeHead = this;
        state.ResumeTail = this;
        if (state.Delivering) return;
        // An external Resume needs the same lifetime protection as Update.
        // Neither the binding nor this pipe need exist after dispatch.
        if (net._Dispatching) state.Deliver();
        else net.UpdateNetwork(&state);
    }

    UInt16 Pipe::LocalPort() const { return ntohs(Port.Address.sin_port); }
    bool Pipe::IsActiveConnect() const { return Port.Type == Mode::Client; }
    std::string Pipe::RemoteIp() const { return Ip(Remote); }

    bool Pipe::Send(const std::string& ip, UInt16 port, const void* data, int size) {
        sockaddr_in to{};
        return Raw && port && size >= 0 && size <= EndpointIo::MaxDatagram && Address(ip, port, to)
            && Enqueue(to, data, size);
    }

    bool Pipe::Send(const void* data, int size) {
        return Session && Connected && size > 0 && size <= MaxMessage && Enqueue(Remote, data, size);
    }

    bool Pipe::Enqueue(const sockaddr_in& to, const void* data, int size) {
        State& state = Port.Owner;
        if (!state.Owner.OnOwner() || !state.Owner._Running || Closing || Finished || (size && !data)) return false;
        Message* block = Message::Allocate(state.Sending, size, to);
        if (!block) return false;
        if (size) std::memcpy(block->Data(), data, size);
        if (!Out.TryPush(block)) {
            Message::Free(state.Sending, block);
            return false;
        }
        state.Owner.Wake();
        return true;
    }

    void Listener::Bind(IReliableUdpServer* target, Id key, eReliableUdpSessionPolicy policy) {
        Server = target;
        target->_Value = this;
        target->_Port = ntohs(Port.Address.sin_port);
        // Release clears the previous id before a replacement can bind.
        Port.Policy = policy;
        Port.ListenerId = key;
    }

    void Listener::Release() {
        if (!Server || !Port.Owner.Owner.OnOwner()) return;
        Server->_Value = nullptr;
        Server->_Port = 0;
        Server = nullptr;
        Port.ListenerId = 0;
        if (Port.Owner.Owner._Running) Port.Owner.Owner.Wake();
    }

    void Endpoint::Append(Pipe* pipe) {
        pipe->Next = nullptr;
        if (Tail) Tail->Next = pipe;
        else Pipes = pipe;
        Tail = pipe;
    }

    Pipe* Endpoint::Pop() {
        auto* pipe = Pipes;
        Pipes = pipe->Next;
        if (!Pipes) Tail = nullptr;
        return pipe;
    }

    Endpoint::~Endpoint() {
        Accepter.Release();
        while (Pipes) delete Pop();
        Pipe* pipe = nullptr;
        while (Pending.Pull(pipe)) delete pipe;
        Tcp::CloseSocket(Io.Socket);
    }

    void State::Append(Endpoint* ep) {
        ep->Next = nullptr;
        if (Tail) Tail->Next = ep;
        else Head = ep;
        Tail = ep;
    }

    State::~State() {
        while (Head) {
            auto* ep = Head;
            Head = ep->Next;
            delete ep;
        }
    }

    Id State::NewId() {
        auto id = Owner._Next.load();
        while (id < (std::numeric_limits<Id>::max)()) {
            if (Owner._Next.compare_exchange_weak(id, id + 1)) return id;
        }
        return 0;
    }

    bool State::Launch(Mode type, const sockaddr_in& local, const sockaddr_in& remote,
                       IUdper* raw, IReliableUdper* active, IReliableUdpServer* server,
                       eReliableUdpSessionPolicy policy) {
        const Id key = NewId();
        if (!key) return false;
        if (server && local.sin_port) {
            for (auto* ep = Head; ep; ep = ep->Next) {
                if (ep->Type != Mode::Server || ep->Address.sin_addr.s_addr != local.sin_addr.s_addr
                    || ep->Address.sin_port != local.sin_port || ep->Retired) continue;
                if (ep->Accepter.Server || ep->Stop) return false;
                ep->Accepter.Bind(server, key, policy);
                Owner.Wake();
                return true;
            }
        }
        if (Count >= MaxEndpoints) return false;
        sockaddr_in address = local;
        auto fd = BindSocket(address);
        if (fd == Tcp::InvalidSocket) return false;
        auto* ep = new (std::nothrow) Endpoint(*this, key, type, address);
        if (!ep) { Tcp::CloseSocket(fd); return false; }
        ep->Io.Socket = fd;
        if (server) ep->Accepter.Bind(server, key, policy);
        else {
            auto* pipe = new (std::nothrow) Pipe(*ep, remote, 0);
            if (!pipe) { delete ep; return false; }
            pipe->Bind(raw, active);
            ep->Append(pipe);
            ep->Initial = pipe;
        }
        if (!Open.TryPush(ep)) { delete ep; return false; }
        Append(ep);
        ++Count;
        Owner.Wake();
        return true;
    }

    // Recheck the listener incarnation at the point of allocation. The server
    // may release or replace itself inside its factory. Never touch it afterwards.
    void State::Accept(Endpoint& ep, Pipe& pipe) {
        auto* server = ep.Accepter.Server;
        if (!server || pipe.ListenerId != ep.ListenerId) { pipe.Close(); return; }
        IReliableUdper* target;
        try { target = server->OnMallocReliableUdper(pipe.RemoteIp(), ntohs(pipe.Remote.sin_port)); }
        catch (...) { pipe.Close(); throw; }
        if (!Owner._Running) return;
        if (pipe.ListenerId != ep.ListenerId || !target || target->_Pipe) { pipe.Close(); return; }
        pipe.Bind(nullptr, target);
    }

    void State::DispatchPipe(Endpoint& ep, Pipe& pipe, UInt64 deadline) {
        // The pipe survives even if a callback destroys its own target. Its
        // destructor detaches synchronously. No callback target is cached.
        const bool finished = pipe.Finished;
        if (pipe.ListenerId && !pipe.Session && !pipe.Closing) Accept(ep, pipe);
        if (!Owner._Running) return;
        if (!pipe.Closing && pipe.Session && !pipe.Connected && pipe.Ready) {
            pipe.Connected = true;
            pipe.Session->OnConnected();
            if (!Owner._Running) return;
        }
        // Acquire Ready before consuming the first receive. A completed
        // handshake can race this pump. Leave its first message for next time.
        if (!pipe.Paused && !pipe.Closing && pipe.InCount && (pipe.Raw || (pipe.Session && pipe.Connected)))
            Deliver(&pipe, deadline);
        if (!Owner._Running) return;
        if (!finished || (!pipe.Closing && !pipe.Paused && pipe.InCount)) return;
        auto* raw = pipe.Raw;
        auto* session = pipe.Session;
        const bool connected = pipe.Connected;
        ep.Pop();
        delete &pipe;
        if (raw) raw->OnClosed();
        else if (session) {
            if (connected) session->OnDisconnected();
            else session->OnConnectFailed();
        }
    }

    void State::DeliverMessages(Pipe& pipe, unsigned count, UInt64 deadline) {
        for (unsigned n = 0; n < count && !pipe.Closing && !pipe.Paused && pipe.InCount; ++n) {
            Message* block = nullptr;
            if (!pipe.In.Pull(block)) break;
            --pipe.InCount;
            if (!deadline) --pipe.ResumeCount;
            try {
                if (pipe.Raw) pipe.Raw->OnReceive(Ip(block->Address), ntohs(block->Address.sin_port),
                                                  block->Data(), block->Size);
                else if (pipe.Session && pipe.Connected) pipe.Session->OnReceive(block->Data(), block->Size);
            } catch (...) {
                Message::Free(Receiving, block);
                throw;
            }
            Message::Free(Receiving, block);
            if (!Owner._Running) return;
            if (!n) Owner.Wake();
            if (deadline && (pipe.ResumeCount || FoundationUtils::SafeSystem::Time::GetMicroSecond() >= deadline))
                break;
        }
    }

    void State::Deliver(Pipe* poll, UInt64 deadline) {
        // Only regular polling has a deadline. Reentrant Resume calls enqueue
        // one snapshot per pipe and cannot recurse into OnReceive.
        Delivering = true;
        try {
            if (poll) DeliverMessages(*poll, DispatchBatch, deadline);
            do {
                RevisitResumes = false;
                for (auto* p = ResumeHead; p && Owner._Running; p = p->NextResume)
                    DeliverMessages(*p, p->ResumeCount, 0);
            } while (RevisitResumes && Owner._Running);
        } catch (...) {
            EndDelivery();
            throw;
        }
        EndDelivery();
    }

    void State::EndDelivery() {
        while (ResumeHead) {
            auto* p = ResumeHead;
            ResumeHead = p->NextResume;
            p->NextResume = nullptr;
            p->ResumeCount = 0;
        }
        ResumeTail = nullptr;
        Delivering = false;
    }

    void State::Dispatch(UInt64 deadline) {
        // Rotate ports and pipes even if a callback consumes the whole budget.
        // Only this thread retires an unclaimed server endpoint.
        unsigned ports = Count;
        while (ports-- && Head) {
            auto* ep = Head;
            Pipe* accepted = nullptr;
            for (int i = 0; i < 16 && ep->Pending.Pull(accepted); ++i) ep->Append(accepted);
            auto* last = ep->Tail;
            while (ep->Pipes) {
                auto* current = ep->Pipes;
                const bool end = current == last;
                DispatchPipe(*ep, *current, deadline);
                if (!Owner._Running) return;
                if (ep->Pipes == current) ep->Append(ep->Pop());
                if (end || FoundationUtils::SafeSystem::Time::GetMicroSecond() >= deadline) break;
            }
            if (!ep->Pipes && !ep->Accepter.Server && !ep->Stop.exchange(true)) Owner.Wake();
            const bool retired = ep->Retired;
            if (retired && ep->Accepter.Server) {
                auto* server = ep->Accepter.Server;
                ep->Accepter.Release();
                server->OnRelease();
                if (!Owner._Running) return;
            }
            Head = ep->Next;
            if (!Head) Tail = nullptr;
            if (retired && !ep->Pipes) {
                --Count;
                delete ep;
            } else Append(ep);
            if (FoundationUtils::SafeSystem::Time::GetMicroSecond() >= deadline) break;
        }
    }
}

namespace Foundation {
    Udp::State* Net::GetUdp() {
        if (!OnOwner() || !_Running) return nullptr;
        auto* state = _Udp.load();
        if (!state) {
            try { state = new Udp::State(*this); }
            catch (...) { return nullptr; }
            _Udp.store(state);
        }
        return state;
    }

    void Net::DispatchUdp(UInt64 deadline) { _Udp.load()->Dispatch(deadline); }
    void Net::ReleaseUdp() { delete _Udp.exchange(nullptr); }

    bool Net::LaunchUdper(IUdper* user, const std::string& ip, UInt16 port) {
        sockaddr_in local{};
        auto* state = GetUdp();
        return state && user && !user->_Pipe && Udp::Address(ip, port, local)
            && state->Launch(Udp::Mode::Datagram, local, {}, user, nullptr, nullptr);
    }

    bool Net::LaunchReliableUdper(IReliableUdper* user, const std::string& host, UInt16 port) {
        sockaddr_in local{}, remote{};
        local.sin_family = AF_INET;
        auto* state = GetUdp();
        return state && user && !user->_Pipe && Udp::Resolve(host, port, remote)
            && state->Launch(Udp::Mode::Client, local, remote, nullptr, user, nullptr);
    }

    bool Net::LaunchReliableUdpServer(IReliableUdpServer* server, const std::string& ip, UInt16 port) {
        return ListenReliableUdp(server, ip, port, eReliableUdpSessionPolicy::Fixed);
    }

    bool Net::LaunchDynamicReliableUdpServer(IReliableUdpServer* server, const std::string& ip, UInt16 port) {
        return ListenReliableUdp(server, ip, port, eReliableUdpSessionPolicy::Dynamic);
    }

    bool Net::ListenReliableUdp(IReliableUdpServer* server, const std::string& ip, UInt16 port,
                                eReliableUdpSessionPolicy policy) {
        sockaddr_in local{};
        auto* state = GetUdp();
        if (!state || !server || server->_Accepter) return false;
        if (Udp::Address(ip, port, local) && state->Launch(Udp::Mode::Server, local, {}, nullptr, nullptr, server, policy))
            return true;
        server->OnError(nullptr);
        return false;
    }
}
