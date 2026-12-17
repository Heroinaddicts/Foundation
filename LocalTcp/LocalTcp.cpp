#include <Foundation/LocalTcp.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <deque>
#include <utility>

namespace Foundation {
namespace {
#ifdef _WIN32
using Socket = SOCKET;
using AddressSize = int;
constexpr Socket Invalid = INVALID_SOCKET;
int SocketError() { return WSAGetLastError(); }
void CloseSocket(Socket s) { if (s != Invalid) closesocket(s); }
bool Retry(int error) { return error == WSAEWOULDBLOCK || error == WSAEINTR; }
bool Connecting(int error) { return error == WSAEWOULDBLOCK || error == WSAEINPROGRESS; }
bool NonBlocking(Socket s) {
    u_long enabled = 1;
    return ioctlsocket(s, FIONBIO, &enabled) == 0;
}
#else
using Socket = int;
using AddressSize = socklen_t;
constexpr Socket Invalid = -1;
int SocketError() { return errno; }
void CloseSocket(Socket s) { if (s != Invalid) close(s); }
bool Retry(int error) { return error == EAGAIN || error == EWOULDBLOCK || error == EINTR; }
bool Connecting(int error) { return error == EINPROGRESS || error == EINTR; }
bool NonBlocking(Socket s) {
    const int flags = fcntl(s, F_GETFL);
    return flags != -1 && fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0 &&
           fcntl(s, F_SETFD, FD_CLOEXEC) == 0;
}
#endif

bool Option(Socket s, int level, int name) {
    const int value = 1;
    return setsockopt(s, level, name, reinterpret_cast<const char*>(&value), sizeof(value)) == 0;
}

bool ConfigureStream(Socket s) {
#ifdef SO_NOSIGPIPE
    if (!Option(s, SOL_SOCKET, SO_NOSIGPIPE)) return false;
#endif
    return NonBlocking(s) && Option(s, IPPROTO_TCP, TCP_NODELAY);
}

// Parse the entire view, including any embedded NUL. No DNS or abbreviated
// numeric forms. Only the caller knows the actual subnet prefix.
bool Address(std::string_view text, std::uint16_t port, sockaddr_in& address) {
    std::uint32_t ip = 0;
    for (unsigned i = 0; i < 4; ++i) {
        const auto dot = text.find('.');
        if ((dot == text.npos) != (i == 3)) return false;
        const auto part = text.substr(0, dot);
        if (part.empty() || part.size() > 3 || (part.size() > 1 && part.front() == '0')) return false;
        unsigned octet = 0;
        const auto end = part.data() + part.size();
        const auto result = std::from_chars(part.data(), end, octet);
        if (result.ec != std::errc{} || result.ptr != end || octet > 255) return false;
        ip = (ip << 8) | octet;
        if (i < 3) text.remove_prefix(dot + 1);
    }
    if ((ip >> 24) == 0 || (ip >> 24) >= 224 || (ip & 255) == 255) return false;
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(ip);
    address.sin_port = htons(port);
    return true;
}

std::string Failure(const char* operation, int error) {
    return std::string(operation) + " failed (socket error " + std::to_string(error) + ")";
}

// Return false only while the connect is still pending. A writable socket
// alone does not prove success; check SO_ERROR after readiness.
bool ConnectFinished(Socket s, int& error) {
#ifdef _WIN32
    fd_set writable, failed;
    FD_ZERO(&writable);
    FD_ZERO(&failed);
    FD_SET(s, &writable);
    FD_SET(s, &failed);
    timeval timeout{};
    const int ready = select(0, nullptr, &writable, &failed, &timeout);
#else
    pollfd descriptor{s, POLLOUT, 0};
    const int ready = poll(&descriptor, 1, 0);
#endif
    if (ready < 0) {
        error = SocketError();
        return !Retry(error);
    }
    if (!ready) return false;
    AddressSize length = sizeof(error);
    if (getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &length) != 0)
        error = SocketError();
    return true;
}

using Bytes = std::vector<std::uint8_t>;
constexpr std::size_t HeaderBytes = sizeof(std::uint32_t);
// Limit work even if another process sends continuously while Pump runs.
constexpr unsigned CallsPerDirection = 64;
constexpr std::size_t BytesPerDirection = 256 * 1024;
#ifdef MSG_NOSIGNAL
constexpr int SendFlags = MSG_NOSIGNAL;
#else
constexpr int SendFlags = 0;
#endif
} // namespace

struct LocalTcp::State {
    struct Connection {
        Socket Handle = Invalid;
        std::uint32_t Id = 0;
        bool Pending = false;
        std::deque<Bytes> Out;
        std::size_t OutBytes = 0;
        std::size_t Offset = 0;
        std::array<std::uint8_t, HeaderBytes> Header{};
        std::size_t HeaderRead = 0;
        Bytes Payload;
        std::size_t PayloadRead = 0;

        void Reset() {
            CloseSocket(Handle);
            Handle = Invalid;
            Id = 0;
            Pending = false;
            Out.clear();
            OutBytes = Offset = HeaderRead = PayloadRead = 0;
            Bytes{}.swap(Payload);
        }
    };

    Socket Listener = Invalid;
    bool LoopbackOnly = true;
    std::uint16_t Port = 0;
    std::uint32_t Limit = 0;
    std::uint32_t NextId = 0;
    std::size_t Active = 0;
    std::array<Connection, MaxPeers> Peers;
    std::size_t FirstPeer = 0;
    std::array<LocalTcpEvent, MaxPendingEvents> Events;
    std::size_t First = 0;
    std::size_t Count = 0;
    std::size_t ReceivedBytes = 0;
    std::string Error;
#ifdef _WIN32
    bool Started = false;
#endif

    bool Fail(std::string message) {
        Error = std::move(message);
        return false;
    }
    bool FailSocket(Socket s, const char* operation, int error) {
        CloseSocket(s);
        return Fail(Failure(operation, error));
    }

    bool Begin() {
        Error.clear();
        if (Listener != Invalid || Active) return Fail("endpoint already active");
#ifdef _WIN32
        if (!Started) {
            WSADATA data{};
            const int result = WSAStartup(MAKEWORD(2, 2), &data);
            if (result) return Fail(Failure("WSAStartup", result));
            Started = true;
        }
#endif
        return true;
    }

    // Every active ID owns one reserved terminal event slot. Only one
    // outbound connection can be pending, and Connect reserves its open slot too.
    bool Room(std::size_t needed) const {
        return Count + Active + needed <= MaxPendingEvents;
    }

    void Push(LocalTcpEventType type, std::uint32_t id, Bytes data = {}, std::string error = {}) {
        ReceivedBytes += data.size();
        Events[(First + Count) % MaxPendingEvents] = {type, id, std::move(data), std::move(error)};
        ++Count;
    }

    Connection* Find(std::uint32_t id) {
        if (id) for (auto& c : Peers) if (c.Id == id) return &c;
        return nullptr;
    }

    void Attach(Socket socket, bool pending) {
        // Only called after checking the connection cap and event budget.
        auto& c = *std::find_if(Peers.begin(), Peers.end(), [](const Connection& p) { return !p.Id; });
        do { ++NextId; } while (!NextId || Find(NextId));
        c.Handle = socket;
        c.Id = NextId;
        c.Pending = pending;
        ++Active;
        if (!pending) Push(LocalTcpEventType::Connected, c.Id);
    }

    void Drop(Connection& c, std::string reason = {}) {
        const auto id = c.Id;
        c.Reset();
        --Active;
        if (Listener == Invalid) Port = 0;
        Push(LocalTcpEventType::Disconnected, id, {}, std::move(reason));
    }

    void Accept() {
        for (unsigned n = 0; n < MaxPeers && Room(2); ++n) {
            sockaddr_in address{};
            AddressSize length = sizeof(address);
            const Socket s = accept(Listener, reinterpret_cast<sockaddr*>(&address), &length);
            if (s == Invalid) {
                const int error = SocketError();
                if (!Retry(error)) Fail(Failure("accept", error));
                return;
            }
            if (Active >= Limit || (LoopbackOnly && address.sin_addr.s_addr != htonl(INADDR_LOOPBACK))) {
                CloseSocket(s);
                continue;
            }
            if (!ConfigureStream(s)) {
                FailSocket(s, "accepted stream setup", SocketError());
                continue;
            }
            Attach(s, false);
        }
    }

    void Write(Connection& c) {
        std::size_t budget = BytesPerDirection;
        for (unsigned n = 0; n < CallsPerDirection && budget && !c.Out.empty(); ++n) {
            const auto& frame = c.Out.front();
            const auto amount = std::min(budget, frame.size() - c.Offset);
            const auto sent = ::send(c.Handle, reinterpret_cast<const char*>(frame.data() + c.Offset),
                                     static_cast<int>(amount), SendFlags);
            if (sent < 0) {
                const int error = SocketError();
                if (!Retry(error)) Drop(c, Failure("send", error));
                return;
            }
            if (!sent) { Drop(c, "send made no progress"); return; }
            c.Offset += sent;
            budget -= sent;
            if (c.Offset == frame.size()) {
                c.OutBytes -= frame.size() - HeaderBytes;
                c.Out.pop_front();
                c.Offset = 0;
            }
        }
    }

    void Read(Connection& c) {
        std::size_t budget = BytesPerDirection;
        for (unsigned n = 0; n < CallsPerDirection && budget && Room(1); ++n) {
            const bool header = c.HeaderRead < HeaderBytes;
            std::uint8_t* target;
            std::size_t remaining;
            if (header) {
                target = c.Header.data() + c.HeaderRead;
                remaining = HeaderBytes - c.HeaderRead;
            } else {
                std::uint32_t encoded;
                std::memcpy(&encoded, c.Header.data(), HeaderBytes);
                const std::size_t size = ntohl(encoded);
                if (size > MaxFrameBytes) { Drop(c, "frame too large"); return; }
                if (size > MaxPendingBytes - ReceivedBytes) return;
                if (!size) {
                    Push(LocalTcpEventType::Frame, c.Id);
                    c.HeaderRead = 0;
                    continue;
                }
                if (c.Payload.empty()) c.Payload.resize(size);
                target = c.Payload.data() + c.PayloadRead;
                remaining = size - c.PayloadRead;
            }
            const auto count = recv(c.Handle, reinterpret_cast<char*>(target),
                                    static_cast<int>(std::min(remaining, budget)), 0);
            if (count < 0) {
                const int error = SocketError();
                if (!Retry(error)) Drop(c, Failure("recv", error));
                return;
            }
            if (!count) {
                Drop(c, c.HeaderRead ? "truncated frame" : "");
                return;
            }
            budget -= count;
            if (header) {
                c.HeaderRead += count;
            } else {
                c.PayloadRead += count;
                if (c.PayloadRead == c.Payload.size()) {
                    Push(LocalTcpEventType::Frame, c.Id, std::move(c.Payload));
                    c.HeaderRead = c.PayloadRead = 0;
                }
            }
        }
    }
};

LocalTcp::LocalTcp() : _State(new State) {}

LocalTcp::~LocalTcp() {
    Close();
#ifdef _WIN32
    if (_State->Started) WSACleanup();
#endif
    delete _State;
}

bool LocalTcp::Listen(std::uint16_t port, std::uint32_t maxPeers) {
    return StartListener("127.0.0.1", port, maxPeers, true);
}

bool LocalTcp::ListenDirect(std::string_view numericIpv4, std::uint16_t port, std::uint32_t maxPeers) {
    return StartListener(numericIpv4, port, maxPeers, false);
}

bool LocalTcp::StartListener(std::string_view numericIpv4, std::uint16_t port,
                             std::uint32_t maxPeers, bool loopbackOnly) {
    auto& state = *_State;
    sockaddr_in address{};
    const bool wildcard = numericIpv4 == "0.0.0.0";
    if (wildcard) {
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_ANY);
        address.sin_port = htons(port);
    } else if (!Address(numericIpv4, port, address)) {
        return state.Fail("invalid listen IPv4 unicast address");
    }
    if (!maxPeers || maxPeers > MaxPeers) return state.Fail("maxPeers must be in [1,32]");
    if (!state.Begin()) return false;
    const Socket s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == Invalid) return state.Fail(Failure("socket", SocketError()));
#ifdef _WIN32
    if (!Option(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE))
        return state.FailSocket(s, "exclusive bind setup", SocketError());
#elif defined(__linux__)
    // Both generations must opt in before bind to restart during TIME_WAIT.
    // Keep active listeners exclusive. Never use SO_REUSEPORT.
    if (!loopbackOnly && !Option(s, SOL_SOCKET, SO_REUSEADDR))
        return state.FailSocket(s, "direct reuse setup", SocketError());
#endif
    if (!NonBlocking(s)) return state.FailSocket(s, "nonblocking listener", SocketError());
    if (bind(s, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0)
        return state.FailSocket(s, "bind", SocketError());
    if (listen(s, static_cast<int>(maxPeers)) != 0)
        return state.FailSocket(s, "listen", SocketError());
    AddressSize length = sizeof(address);
    if (getsockname(s, reinterpret_cast<sockaddr*>(&address), &length) != 0)
        return state.FailSocket(s, "getsockname", SocketError());
    state.Port = ntohs(address.sin_port);
    state.Limit = maxPeers;
    state.LoopbackOnly = loopbackOnly;
    state.Listener = s;
    return true;
}

bool LocalTcp::Connect(std::uint16_t port) {
    return ConnectDirect("127.0.0.1", port);
}

bool LocalTcp::ConnectDirect(std::string_view numericIpv4, std::uint16_t port) {
    auto& state = *_State;
    sockaddr_in address{};
    if (!Address(numericIpv4, port, address)) return state.Fail("invalid destination IPv4 unicast address");
    if (!port) return state.Fail("destination port must be nonzero");
    if (!state.Begin()) return false;
    if (!state.Room(2)) return state.Fail("poll pending events first");
    const Socket s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == Invalid) return state.Fail(Failure("socket", SocketError()));
    if (!ConfigureStream(s)) return state.FailSocket(s, "stream setup", SocketError());
    const bool pending = connect(s, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0;
    if (pending) {
        const int error = SocketError();
        if (!Connecting(error)) return state.FailSocket(s, "connect", error);
    }
    state.Port = port;
    state.Attach(s, pending);
    return true;
}

std::uint16_t LocalTcp::Port() const { return _State->Port; }

void LocalTcp::Pump() {
    auto& state = *_State;
    if (state.Listener != Invalid) state.Accept();
    // If busy peers exhaust the event budget, resume after the last peer
    // that produced an event. Writes must still progress on every socket.
    const auto first = state.FirstPeer;
    for (std::size_t offset = 0; offset < MaxPeers; ++offset) {
        const auto index = (first + offset) % MaxPeers;
        auto& c = state.Peers[index];
        if (!c.Id) continue;
        if (c.Pending) {
            int error = 0;
            if (!ConnectFinished(c.Handle, error)) continue;
            if (error) { state.Drop(c, Failure("connect", error)); continue; }
            c.Pending = false;
            state.Push(LocalTcpEventType::Connected, c.Id);
        }
        state.Write(c);
        if (c.Id) {
            const auto count = state.Count;
            state.Read(c);
            if (state.Count != count) state.FirstPeer = (index + 1) % MaxPeers;
        }
    }
}

bool LocalTcp::Poll(LocalTcpEvent& event) {
    auto& state = *_State;
    if (!state.Count) return false;
    auto& first = state.Events[state.First];
    state.ReceivedBytes -= first.Data.size();
    event = std::move(first);
    state.First = (state.First + 1) % MaxPendingEvents;
    --state.Count;
    return true;
}

bool LocalTcp::Send(std::uint32_t peer, std::span<const std::uint8_t> data) {
    auto& state = *_State;
    auto* c = state.Find(peer);
    if (!c || c->Pending) return state.Fail("peer is not connected");
    if (data.size() > MaxFrameBytes) return state.Fail("frame too large");
    const auto size = HeaderBytes + data.size();
    if (data.size() > MaxQueuedBytes - c->OutBytes || c->Out.size() >= MaxQueuedFrames)
        return state.Fail("send queue full");
    Bytes frame(size);
    const auto encoded = htonl(static_cast<std::uint32_t>(data.size()));
    std::memcpy(frame.data(), &encoded, HeaderBytes);
    if (!data.empty()) std::memcpy(frame.data() + HeaderBytes, data.data(), data.size());
    c->Out.push_back(std::move(frame));
    c->OutBytes += data.size();
    state.Error.clear();
    return true;
}

void LocalTcp::Disconnect(std::uint32_t peer) {
    if (auto* c = _State->Find(peer)) _State->Drop(*c);
}

void LocalTcp::Close() {
    auto& state = *_State;
    CloseSocket(state.Listener);
    state.Listener = Invalid;
    state.LoopbackOnly = true;
    for (auto& c : state.Peers) if (c.Id) c.Reset();
    for (std::size_t i = 0; i < state.Count; ++i)
        state.Events[(state.First + i) % MaxPendingEvents] = {};
    state.Port = 0;
    state.Limit = 0;
    state.Active = state.FirstPeer = state.First = state.Count = state.ReceivedBytes = 0;
    state.Error.clear();
}

const std::string& LocalTcp::LastError() const { return _State->Error; }

} // namespace Foundation
