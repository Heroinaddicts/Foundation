#include "../Net.h"

#include <cerrno>
#include <chrono>
#include <fcntl.h>

namespace Foundation {
    using namespace Tcp;
    namespace {
        bool Prepare(int fd) {
            const int flags = fcntl(fd, F_GETFL);
            if (flags == -1 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) == -1
                || fcntl(fd, F_SETFD, FD_CLOEXEC) == -1) return false;
#if defined(SO_NOSIGPIPE)
            const int enabled = 1;
            if (setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof(enabled))) return false;
#endif
            return true;
        }
    }

    int Tcp::NewSocket(bool listener) {
        int fd = socket(AF_INET, SOCK_STREAM, 0);
        const int enabled = 1;
        if (fd != -1 && (!Prepare(fd) || (listener &&
            setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &enabled, sizeof(enabled))))) {
            CloseSocket(fd);
        }
        return fd;
    }

    void Tcp::CloseSocket(int& fd) {
        if (fd != -1) {
            close(fd);
            fd = -1;
        }
    }

    bool Net::StartIo() {
        return _Poller.Open();
    }

    void Net::StopIo() {
        _Poller.Close();
    }

    void Net::Wake() {
        if (!_WakePending.exchange(true) && !_Poller.Wake()) _WakePending = false;
    }

    bool Net::Watch(Transport& t, unsigned interests) {
        if (interests == t.Watching) return true;
        if (!_Poller.Watch(t.Socket, t.Key, t.Watching, interests)) return false;
        t.Watching = interests;
        return true;
    }

    void Net::Open(Transport* transport) {
        auto& t = *transport;
        try {
            _Transports.emplace(t.Key, transport);
        } catch (...) {
            CloseSocket(t.Socket);
            Publish({EventKind::Closed, t.Key});
            delete transport;
            return;
        }
        if (IsStopRequested()) {
            CloseTransport(t);
        } else if (t.Mode == Operation::Accept) {
            if (!Watch(t, Readable)) CloseTransport(t);
        } else if (t.Mode == Operation::Connect) {
            if (connect(t.Socket, reinterpret_cast<const sockaddr*>(&t.Address), sizeof(t.Address)) == 0) {
                Connected(t);
            } else if ((errno != EINPROGRESS && errno != EINTR) || !Watch(t, Writable)) {
                CloseTransport(t);
            }
        } else {
            Connected(t);
        }
        Reap(t);
    }

    void Net::Connected(Transport& t) {
        t.Mode = Operation::Receive;
        const int enabled = 1;
        if (setsockopt(t.Socket, IPPROTO_TCP, TCP_NODELAY, &enabled, sizeof(enabled))
            || !Watch(t, Readable)) {
            CloseTransport(t);
            return;
        }
        Publish({EventKind::Ready, t.Key, t.Listener, t.Address, nullptr, t.InitialSize});
    }

    void Net::Accept(Transport& listener) {
        for (int i = 0; i < 64 && !IsStopRequested(); ++i) {
            sockaddr_in address{};
            socklen_t length = sizeof(address);
            int fd = accept(listener.Socket, reinterpret_cast<sockaddr*>(&address), &length);
            if (fd == -1) {
                if (errno == EINTR || errno == ECONNABORTED) continue;
                if (errno != EAGAIN && errno != EWOULDBLOCK) CloseTransport(listener);
                return;
            }
            const auto key = Prepare(fd) ? Admit() : 0;
            auto* peer = key ? new (std::nothrow) Transport(key, fd, listener.InitialSize, Operation::Receive)
                             : nullptr;
            if (!peer) {
                if (key) _Admitted.fetch_sub(1);
                CloseSocket(fd);
                continue;
            }
            peer->Address = address;
            peer->Listener = listener.Key;
            Open(peer);
        }
    }

    bool Net::PostRecv(Transport& t) {
        return Watch(t, t.Watching | Readable);
    }

    bool Net::PostSend(Transport& t) {
        return t.PeerEnded || Watch(t, t.Watching | Writable);
    }

    void Net::Read(Transport& t) {
        // Level-triggered readiness will re-notify after this bounded slice.
        // Even a write-side EOF must drain already readable bytes first.
        for (int i = 0; i < 16; ++i) {
            if (!_ReadCredits.load()) {
                if (!t.ReadDeferred) {
                    t.ReadDeferred = true;
                    ++_DeferredReads;
                }
                if (!Watch(t, t.PeerEnded ? 0u : (t.Watching & Writable))) CloseTransport(t);
                return;
            }
            ReceiveBlock* block = nullptr;
            if (!_SpareReads.Pull(block)) block = new (std::nothrow) ReceiveBlock;
            if (!block) {
                CloseTransport(t);
                return;
            }
            _ReadCredits.fetch_sub(1);
            ssize_t n;
            do {
                n = recv(t.Socket, block->Data, sizeof(block->Data), 0);
            } while (n == -1 && errno == EINTR);
            if (n > 0) {
                Publish({EventKind::Received, t.Key, 0, {}, block, static_cast<int>(n)});
                // Level-triggered filters re-notify if more bytes arrive.
                // Avoid allocating another block just to observe EAGAIN.
                if (n < ReadSize && !t.PeerEnded) return;
                continue;
            }
            const bool again = n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK);
            FreeRead(block);
            if (!again || t.PeerEnded) CloseTransport(t);
            return;
        }
    }

    void Net::Write(Transport& t) {
#if defined(MSG_NOSIGNAL)
        constexpr int flags = MSG_NOSIGNAL;
#else
        constexpr int flags = 0; // SO_NOSIGPIPE set by Prepare.
#endif
        for (int i = 0; i < 16 && t.Head; ++i) {
            auto& bytes = t.Head->Bytes;
            const auto n = send(t.Socket, bytes.GetData(), bytes.GetDataSize(), flags);
            if (n < 0 && errno == EINTR) continue;
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return;
            if (n <= 0) {
                t.PeerEnded = true;
                Read(t);
                return;
            }
            t.SendBytes -= static_cast<int>(n);
            bytes.ReadOut(static_cast<int>(n));
            if (!bytes.GetDataSize()) {
                auto* sent = t.Head;
                t.Head = sent->Next;
                if (!t.Head) t.Tail = nullptr;
                FreeSend(sent);
            }
        }
        if (!t.Head && !Watch(t, t.Watching & ~Writable)) CloseTransport(t);
    }

    void Net::CloseTransport(Transport& t) {
        if (t.Closing) return;
        t.Closing = true;
        if (t.ReadDeferred) --_DeferredReads;
        // close removes all filters. Previously returned readiness records
        // only contain the old key, so fd reuse is harmless.
        CloseSocket(t.Socket);
    }

    void Net::Reap(Transport& t) {
        if (!t.Closing) return;
        while (t.Head) {
            SendBlock* next = t.Head->Next;
            FreeSend(t.Head);
            t.Head = next;
        }
        _Transports.erase(t.Key);
        Publish({EventKind::Closed, t.Key});
        delete &t;
    }

    void Net::Process(const Notification& event) {
        const auto found = _Transports.find(event.Key);
        if (found == _Transports.end()) {
            ProcessUdpIo(event.Key, event.Flags);
            return;
        }
        auto& t = *found->second;
        if (t.Mode == Operation::Accept) {
            if (event.Flags & Hangup) CloseTransport(t);
            else Accept(t);
        } else {
            if (t.Mode == Operation::Connect) {
                int error = 0;
                socklen_t length = sizeof(error);
                if (getsockopt(t.Socket, SOL_SOCKET, SO_ERROR, &error, &length) || error) {
                    CloseTransport(t);
                } else {
                    Connected(t);
                }
            }
            if (!t.Closing && (event.Flags & (Readable | Hangup))) {
                if (event.Flags & Hangup) t.PeerEnded = true;
                Read(t);
            }
            if (!t.Closing && !t.PeerEnded && (event.Flags & Writable) && t.Head) Write(t);
        }
        Reap(t);
    }

    void Net::Run(int, void*) {
        Notification events[Poller::Batch];
        Request request{};
        while (!IsStopRequested()) {
            // Clear before draining: a concurrent producer either preceded
            // this exchange or signals a fresh wake. Never block on backlog.
            _WakePending.exchange(false);
            unsigned batch = 0;
            while (batch < 256 && _Requests.Pull(request)) {
                Handle(request);
                ++batch;
            }
            if (IsStopRequested()) break;
            if (_DeferredReads && _ReadCredits.load()) ResumeReads();
            const int timeoutMs = PumpUdp(false);
            if (IsStopRequested()) break;
            const int count = _Poller.Wait(events, batch < 256 ? timeoutMs : 0);
            if (count < 0) {
                // A failed backend must not leave sessions waiting forever.
                while (!_Transports.empty()) {
                    auto& t = *_Transports.begin()->second;
                    CloseTransport(t);
                    Reap(t);
                }
                PumpUdp(true);
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            for (int i = 0; i < count && !IsStopRequested(); ++i) Process(events[i]);
        }
        while (_Requests.Pull(request)) Handle(request);
        while (!_Transports.empty()) {
            auto& t = *_Transports.begin()->second;
            CloseTransport(t);
            Reap(t);
        }
        // POSIX has no outstanding kernel references after close.
        do {
            PumpUdp(true);
        } while (!UdpStopped());
    }
}
