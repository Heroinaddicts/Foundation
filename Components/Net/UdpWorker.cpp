#include "UdpInternal.h"
#include <algorithm>
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdio.h>

// skywind3000/kcp b1a7a2101dcbb96017681a500d6b82bbe5a88766 (MIT, Kcp/LICENSE).
// Keep even the protocol entry points local to this translation unit.
// Foundation builds on Windows automatically export external symbols.
namespace {
#define FOUNDATION_KCP_INTERNAL
#include "Kcp/ikcp.c"
#undef FOUNDATION_KCP_INTERNAL
}

namespace Foundation::Udp {
    namespace {
        // The connection is identified by the Endpoint, IPv4 peer and both
        // nonces. The challenge verifies a return path, not user identity.
        constexpr int Header = 21;
        constexpr int Datagram = 1200;
        constexpr UInt64 Retry = 200, ConnectTimeout = 5000, PeerTimeout = 10000, Heartbeat = 1000;
        enum class Kind : unsigned char { Hello = 1, Challenge, Confirm, Welcome, Body, Alive, Bye };
        using Frame = std::array<unsigned char, Datagram>;
        bool Same(const sockaddr_in& a, const sockaddr_in& b) {
            return a.sin_port == b.sin_port && a.sin_addr.s_addr == b.sin_addr.s_addr;
        }

        UInt64 Decode(const unsigned char* in) {
            UInt64 n = 0;
            for (int i = 0; i < 8; ++i) n = (n << 8) | in[i];
            return n;
        }

        void Encode(unsigned char* out, UInt64 value) {
            for (int i = 7; i >= 0; --i) { out[i] = static_cast<unsigned char>(value); value >>= 8; }
        }

        bool Packet(Endpoint& port, const sockaddr_in& to, in_addr local, Kind kind, UInt64 client, UInt64 token,
                    const char* data = nullptr, int size = 0) {
            Frame bytes;
            bytes[0] = 'F'; bytes[1] = 'R'; bytes[2] = 'U'; bytes[3] = 1;
            bytes[4] = static_cast<unsigned char>(kind);
            Encode(bytes.data() + 5, client);
            Encode(bytes.data() + 13, token);
            if (size) std::memcpy(bytes.data() + Header, data, size);
            return port.Owner.Write(port, to, bytes.data(), Header + size, local);
        }

        // Check segment boundaries before the protocol mutates any state.
        bool ValidSegments(const unsigned char* data, int size) {
            if (size < 24) return false;
            while (size) {
                if (size < 24 || data[4] < 81 || data[4] > 84 || data[5] >= 58) return false;
                const auto length = UInt32(data[20]) | (UInt32(data[21]) << 8) |
                                    (UInt32(data[22]) << 16) | (UInt32(data[23]) << 24);
                if (length > UInt32(size - 24) || (data[4] != 81 && length)) return false;
                size -= 24 + int(length);
                data += 24 + length;
            }
            return true;
        }

        UInt64 Millis() {
            return std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count();
        }
    }

    UInt64 State::Nonce() {
        try {
            return (UInt64(Random()) << 32) | Random();
        } catch (...) { return 0; }
    }

    unsigned Pipe::ReceiveLimit() const {
        // Only an empty queue can take a message from the last batch of
        // shared credit. Backlogged receivers must drain before using it.
        constexpr unsigned reserve = DispatchBatch * (MaxMessage + sizeof(Message));
        return InCount ? MaxBytes - reserve : MaxBytes;
    }

    bool Pipe::Offer(const sockaddr_in& from, const void* data, int size) {
        if (Port.Type != Mode::Datagram || Closing || InCount >= ReceiveSlots) return false;
        auto* block = Message::Allocate(Port.Owner.Receiving, size, from, ReceiveLimit());
        if (!block) return false;
        if (size) std::memcpy(block->Data(), data, size);
        if (!In.TryPush({.Datagram = block})) {
            Message::Free(Port.Owner.Receiving, block);
            return false;
        }
        ++InCount;
        return true;
    }

    char* Pipe::ReserveMessage(int size) {
        auto& budget = Port.Owner.Receiving;
        if (!Message::Reserve(budget, size, ReceiveLimit())) return nullptr;
        // Charge only the message. Avoid recopying a paused backlog for
        // every append, without preallocating payloads for idle pipes.
        char* tail = Recv.ReserveWriteGrowing(size, ReceiveSlots * MaxMessage);
        if (!tail) budget.fetch_sub(Message::Charge(size));
        return tail;
    }

    bool Pipe::FinishMessage(int size, int received) {
        if (received != size) {
            Recv.CommitWrite(0);
            Port.Owner.Receiving.fetch_sub(Message::Charge(size));
            return false;
        }
        Recv.CommitWrite(size);
        // InCount bounds this single producer before KCP releases the message.
        if (!In.TryPush({.Size = size})) std::terminate();
        ++InCount;
        return true;
    }

    struct Peer {
        Pipe& Channel;
        Peer* Next;
        ikcpcb* Protocol = nullptr;
        const UInt64 Client;
        const in_addr Local;
        UInt64 Token;
        UInt64 Heard;
        UInt64 Due = 0;
        bool Ended = false;

        Peer(Pipe& pipe, UInt64 client, UInt64 token, in_addr local = {})
            : Channel(pipe), Next(pipe.Port.Peers), Client(client), Local(local), Token(token), Heard(pipe.Port.Owner.Now) {}
        ~Peer() { if (Protocol) ikcp_release(Protocol); }

        void Send(Kind kind) {
            Packet(Channel.Port, Channel.Remote, Local, kind, Client, Token);
        }

        static int Output(const char* data, int size, ikcpcb*, void* user) {
            auto& peer = *static_cast<Peer*>(user);
            if (size <= 0 || size > Datagram - Header) return -1;
            return Packet(peer.Channel.Port, peer.Channel.Remote, peer.Local, Kind::Body,
                          peer.Client, peer.Token, data, size) ? 0 : -1;
        }

        bool Start() {
            Protocol = ikcp_create(static_cast<IUINT32>(Client ^ Token), this);
            if (!Protocol || ikcp_setmtu(Protocol, Datagram - Header) < 0) return false;
            ikcp_setoutput(Protocol, Output);
            ikcp_wndsize(Protocol, Window, Window);
            ikcp_nodelay(Protocol, 1, 10, 2, 1);
            Heard = Channel.Port.Owner.Now;
            Due = Heard + Heartbeat;
            ikcp_update(Protocol, IUINT32(Heard));
            Channel.Ready = true;
            return true;
        }

        bool Expired(UInt64 now) const {
            return now - Heard >= (Protocol ? PeerTimeout : ConnectTimeout);
        }

        void Input(Kind kind, UInt64 token, const unsigned char* payload, int size) {
            if (Ended || Channel.Closing) return;
            auto now = Channel.Port.Owner.Now;
            if (Expired(now)) return;
            if (!Protocol) {
                if (kind == Kind::Challenge && token && (!Token || token == Token)) {
                    Token = token;
                    Send(Kind::Confirm);
                    Due = now + Retry;
                } else if (kind == Kind::Welcome && token && token == Token) {
                    if (!Start()) Ended = true;
                }
                return;
            }
            if (token != Token) return;
            if (kind == Kind::Bye) { Ended = true; return; }
            if (kind == Kind::Confirm && Channel.ListenerId) { Send(Kind::Welcome); return; }
            if (kind == Kind::Body) {
                if (!ValidSegments(payload, size) || Protocol->ackcount > 256) return;
                Protocol->current = IUINT32(now);
                if (ikcp_input(Protocol, reinterpret_cast<const char*>(payload), size) != 0) return;
            } else if (kind != Kind::Alive) return;
            Heard = now;
        }

        bool Pump(UInt64& deadline) {
            auto& ep = Channel.Port;
            const auto now = ep.Owner.Now;
            if (Ended || ep.Stop || Channel.Closing || Expired(now)) return false;
            if (!Protocol) {
                if (now >= Due) { Send(Token ? Kind::Confirm : Kind::Hello); Due = now + Retry; }
                deadline = (std::min)({deadline, Due, Heard + ConnectTimeout});
                return true;
            }
            if (Protocol->state == IUINT32(-1)) return false;
            if (now >= Due) { Send(Kind::Alive); Due = now + Heartbeat; }
            // Keep unacknowledged protocol segments bounded even if the
            // receiver stops updating. Excess work remains in the bounded SPSC.
            Message* block = nullptr;
            unsigned sent = 0;
            while (sent < 32 && ikcp_waitsnd(Protocol) < int(Window) && Channel.Out.Pull(block)) {
                const bool ok = ikcp_send(Protocol, block->Data(), block->Size) == block->Size;
                Message::Free(ep.Owner.Sending, block);
                if (!ok) return false;
                ++sent;
            }
            ikcp_update(Protocol, IUINT32(now));
            if (sent || Protocol->ackcount >= 64) ikcp_flush(Protocol);
            const UInt32 wait = ikcp_check(Protocol, IUINT32(now)) - IUINT32(now);
            deadline = (std::min)(deadline, now + (sent == 32 ? 0 : (std::clamp)(wait, UInt32(1), UInt32(10))));
            // Avoid retaining a paused burst's peak allocation on every idle pipe.
            Channel.Recv.Trim(MaxMessage);
            // Do not remove a reliable message until its destination has credit.
            for (unsigned i = 0; i < 32 && Channel.InCount < ReceiveSlots; ++i) {
                const int size = ikcp_peeksize(Protocol);
                if (size < 0) break;
                if (!size || size > MaxMessage) return false;
                char* tail = Channel.ReserveMessage(size);
                if (!tail) break; // No credit or a pinned prefix. Leave the message in KCP.
                if (!Channel.FinishMessage(size, ikcp_recv(Protocol, tail, size))) return false;
            }
            return true;
        }
    };

    void State::Receive(Endpoint& ep, const sockaddr_in& from, const void* data, int size, in_addr local) {
        if (ep.Stop || ep.Failed || ep.Io.Closing) return;
        if (ep.Type == Mode::Datagram) {
            if (ep.Initial) ep.Initial->Offer(from, data, size);
            return;
        }
        auto* bytes = static_cast<const unsigned char*>(data);
        if (size < Header || size > Datagram || std::memcmp(bytes, "FRU\1", 4)) return;
        const auto kind = static_cast<Kind>(bytes[4]);
        if (size != Header && kind != Kind::Body) return;
        const auto client = Decode(bytes + 5), token = Decode(bytes + 13);
        if (!client) return;
        Now = Millis();
        for (Peer* peer = ep.Peers; peer; peer = peer->Next) {
            if (peer->Client == client && peer->Local.s_addr == local.s_addr && Same(peer->Channel.Remote, from)) {
                peer->Input(kind, token, bytes + Header, size - Header);
                return;
            }
        }
        const Id listener = ep.ListenerId;
        if (!listener || ep.Type != Mode::Server) return;
        if (kind == Kind::Hello && !token) {
            // Retries must produce the same challenge even if the first
            // response is reordered behind the confirm or welcome.
            Challenge* freeSlot = nullptr;
            for (auto& slot : ep.Handshakes) {
                if (slot.ListenerId != listener || slot.Expires <= Now) {
                    if (!freeSlot) freeSlot = &slot;
                } else if (slot.Client == client && slot.Local.s_addr == local.s_addr && Same(slot.Address, from)) {
                    Packet(ep, from, local, Kind::Challenge, client, slot.Token);
                    return;
                }
            }
            if (!freeSlot) return;
            const auto value = Nonce();
            if (!value) return;
            *freeSlot = {from, client, value, Now + ConnectTimeout, listener, local};
            Packet(ep, from, local, Kind::Challenge, client, value);
            return;
        }
        if (kind != Kind::Confirm || !token) return;
        // Read the policy between two matching generation ids. A rebind
        // must not admit an old handshake using the new listener's quota.
        const auto policy = ep.Policy.load();
        if (listener != ep.ListenerId ||
            (policy == eReliableUdpSessionPolicy::Fixed && FixedSessions >= MaxFixedSessions)) return;
        for (auto& slot : ep.Handshakes) {
            if (slot.Client != client || slot.Token != token || slot.Expires <= Now ||
                slot.ListenerId != listener || slot.Local.s_addr != local.s_addr || !Same(slot.Address, from)) continue;
            slot = {};
            auto* pipe = new (std::nothrow) Pipe(ep, from, listener, policy);
            if (!pipe) return;
            auto* peer = new (std::nothrow) Peer(*pipe, client, token, local);
            if (!peer || !peer->Start() || !ep.Pending.TryPush(pipe)) {
                delete peer;
                delete pipe;
                return;
            }
            ep.Peers = peer;
            peer->Send(Kind::Welcome);
            return;
        }
    }

    Endpoint* State::Find(Id key) const {
        for (auto* ep = Worker; ep; ep = ep->WorkerNext)
            if (ep->Key == key) return ep;
        return nullptr;
    }

    bool State::Write(Endpoint& ep, const sockaddr_in& to, const void* bytes, int size, in_addr local) {
        return Owner.SendUdpIo(ep.Key, ep.Io, to, bytes, size, local);
    }

    int State::Tick(bool stopping) {
        Now = Millis();
        UInt64 deadline = Now + 1000;
        Endpoint* opened = nullptr;
        while (Open.Pull(opened)) {
            auto& ep = *opened;
            ep.WorkerNext = Worker;
            Worker = &ep;
#if defined(_WIN32) || defined(__linux__)
            // Only a wildcard listener must select a source per connection.
            ep.Io.PacketInfo = ep.Type == Mode::Server && ep.Address.sin_addr.s_addr == INADDR_ANY;
#endif
            ep.Failed = stopping || !Owner.OpenUdpIo(ep.Key, ep.Io);
            if (ep.Type == Mode::Client && !ep.Failed) {
                const auto id = Nonce();
                if (id) ep.Peers = new (std::nothrow) Peer(*ep.Initial, id, 0);
                if (!ep.Peers) ep.Failed = true;
            }
        }

        auto** link = &Worker;
        while (*link) {
            Endpoint& ep = **link;
            if (stopping || ep.Failed) ep.Stop = true;
            if (ep.Type == Mode::Datagram && !ep.Stop) {
                Pipe& pipe = *ep.Initial;
                Message* block = nullptr;
                unsigned batch = 0;
                while (!pipe.Closing && batch < 32 && pipe.Out.Pull(block)) {
                    Write(ep, block->Address, block->Data(), block->Size);
                    Message::Free(Sending, block);
                    ++batch;
                }
                if (batch == 32) deadline = Now;
                if (pipe.Closing) ep.Stop = true;
            }

            auto** cursor = &ep.Peers;
            while (*cursor) {
                Peer* peer = *cursor;
                if (peer->Pump(deadline)) { cursor = &peer->Next; continue; }
                Pipe& pipe = peer->Channel;
                *cursor = peer->Next;
                // Close the association before the shared socket, even if
                // instance shutdown overtook a pending pipe Close. Once only,
                // without draining user data or waiting for an acknowledgment.
                if (!peer->Ended && peer->Protocol) peer->Send(Kind::Bye);
                delete peer;
                if (ep.Type == Mode::Client) ep.Stop = true;
                else pipe.Finished = true;
            }
            if (ep.Stop && !ep.Io.Closing) {
                // Stop may have arrived after the last successful Pump.
                // Publish Finished for every peer before retiring its socket.
                if (ep.Peers) continue;
                Owner.CloseUdpIo(ep.Key, ep.Io);
            }
            if (!ep.IoClosed) { link = &ep.WorkerNext; continue; }
            if (ep.Initial) ep.Initial->Finished = true;
            *link = ep.WorkerNext;
            ep.Retired = true;
        }
        const auto end = Millis();
        return deadline <= end ? 0 : int(deadline - end);
    }
}

namespace Foundation {
    int Net::PumpUdp(bool stopping) {
        auto* state = _Udp.load();
        return state ? state->Tick(stopping) : 1000;
    }
    bool Net::UdpStopped() const {
        auto* state = _Udp.load();
        return !state || !state->Worker;
    }
    Udp::EndpointIo* Net::FindUdpIo(Id key) {
        auto* state = _Udp.load();
        auto* ep = state ? state->Find(key) : nullptr;
        return ep ? &ep->Io : nullptr;
    }
    void Net::UdpReceived(Id key, const sockaddr_in& address, const void* data, int size, in_addr local) {
        auto* state = _Udp.load();
        if (auto* ep = state ? state->Find(key) : nullptr) state->Receive(*ep, address, data, size, local);
    }
    void Net::UdpIoFailed(Id key) {
        if (auto* ep = _Udp.load()->Find(key)) ep->Failed = true;
    }
    void Net::UdpIoClosed(Id key) {
        if (auto* ep = _Udp.load()->Find(key)) ep->IoClosed = true;
    }
}
