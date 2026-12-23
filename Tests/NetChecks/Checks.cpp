#include "Net.h"
#if defined(__APPLE__)
#include "MacConnectFault.h"
#endif

#include <algorithm>
#include <chrono>
#include <climits>
#include <cerrno>
#if !defined(_WIN32)
#include <poll.h>
#endif
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <stdexcept>
#include <thread>

namespace {
class TestFoundation final : public Foundation::FoundationApi {
public:
    bool Initialize(int, char**) override { return true; }
    bool Launch() override { return true; }
    void Release() override {}
    const char* GetLaunchArg(const std::string&) const override { return nullptr; }
    Foundation::INetApi* NetApi() const override { return nullptr; }
    Foundation::ISshApi* SshApi() const override { return nullptr; }
    Foundation::ISystemApi* SystemApi() const override { return nullptr; }
    Foundation::ITimerApi* TimerApi() const override { return nullptr; }
    Foundation::IHttpApi* HttpApi() const override { return nullptr; }
    Foundation::IMemoryApi* MemoryApi() const override { return nullptr; }
    Foundation::IMysqlApi* MysqlApi() const override { return nullptr; }
    Foundation::IRedisApi* RedisApi() const override { return nullptr; }
    Foundation::ITaskApi* TaskApi() const override { return nullptr; }
    Foundation::IWebSocketsApi* WebSocketsApi() const override { return nullptr; }
    void Update() override {}
    void RegisterLogEvent(fLogEvent) override {}
    void SetLogTagFunction(fGetLogTagByLevel) override {}
    bool SetLogInfo(const std::string&, const std::string&) override { return true; }
    void LogAsync(int, const char*, bool, const char*, int) override {}
    void LogSync(int, const char*, bool, const char*, int) override {}
};

using namespace std::chrono_literals;
const auto owner = std::this_thread::get_id();
using Socket = Foundation::Tcp::SocketHandle;
#if defined(_WIN32)
using AddressSize = int;
int Error() { return WSAGetLastError(); }
bool Reset() { return Error() == WSAECONNRESET; }
void ClosePeer(Socket peer) { closesocket(peer); }
constexpr int EndWrite = SD_SEND;
#else
using AddressSize = socklen_t;
int Error() { return errno; }
bool Reset() { return Error() == ECONNRESET; }
void ClosePeer(Socket peer) { close(peer); }
constexpr int EndWrite = SHUT_WR;
#endif
TestFoundation runtime;

void Check(bool ok, const char* why) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s (socket error %d)\n", why, Error());
        std::exit(1);
    }
}

template<class Predicate>
void Wait(Predicate done, const char* why) {
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (!done()) {
        Check(std::chrono::steady_clock::now() < deadline, why);
        std::this_thread::sleep_for(1ms);
    }
}

using Foundation::Net;
using Foundation::Tcp::Event;
using Foundation::Tcp::EventKind;
}

// Standalone replacement for the component owner. No test hooks in the DLL.
// Pulling events without dispatching gives a deterministic barrier between
// the worker closing a connection and the update thread observing its EOF.
namespace Foundation {
class Foundation {
public:
    static Net* Start() {
        auto* net = new Net;
        Check(net->Initialize(&runtime) && net->Launch(&runtime), "start network worker");
        return net;
    }

    static Event Take(Net& net, EventKind kind) {
        Event event{};
        Wait([&] { return net._Events.Pull(event); }, "worker stalled without Update");
        Check(event.Kind == kind, "unexpected event order");
        if (kind == EventKind::Received) Check(!event.Peer, "data notification carried a transport");
        return event;
    }

    static void Deliver(Net& net, const Event& event) {
        net._Deadline = UINT64_MAX;
        net.Dispatch(event);
    }

    static int Pending(Net& net) { return net._Events.Count(); }

    static void LimitReads(Net& net) {
        Check(!net._Admitted.load() && net._ReadCredits.load() == Tcp::ReceiveSlots,
              "test needs idle network");
        net._ReadCredits.store(1);
    }

    static void RestoreReads(Net& net) {
        Check(net._ReadCredits.load() == 1, "unbalanced receive credits");
        net._ReadCredits.store(Tcp::ReceiveSlots);
    }

    static void Empty(Net& net) {
        Wait([&] {
            net.EarlyUpdate(&runtime);
            return !net._Admitted.load() && !net._SendBlocks.load() && !net._SendBytes.load()
                && net._ReadCredits.load() == Tcp::ReceiveSlots;
        }, "transport credits not recovered");
        Check(net._Pipes.empty() && net._Servers.empty() && net._Events.Empty(),
              "logical objects or events leaked");
    }
};
}

namespace {
using Host = Foundation::Foundation;

struct Trace {
    int Connected = 0;
    int Failed = 0;
    int Closed = 0;
    int Receives = 0;
    std::string Bytes;
};

struct Session final : Foundation::ITcpSession {
    Trace& T;
    bool DeleteOnReceive = false;
    bool DeleteOnConnected = false;
    bool DeleteOnClosed = false;
    bool CloseOnReceive = false;
    bool CloseOnConnected = false;
    Net* NestedUpdate = nullptr;
    bool SlowFirstReceive = false;
    std::function<void()> Received;
    const char* ExpectedAddress = nullptr;
    int Chunk = INT_MAX;
    Net* Reconnect = nullptr;
    UInt16 Port = 0;

    explicit Session(Trace& trace) : T(trace) {}
    void OnConnected() override {
        Check(owner == std::this_thread::get_id() && _Pipe, "connected thread/pipe");
        ++T.Connected;
        if (CloseOnConnected) {
            Close();
            Close();
            Send("late", 4);
            Check(!T.Closed && !T.Failed, "terminal reentered Connected");
        }
        if (DeleteOnConnected) delete this;
    }
    void OnConnectFailed() override {
        Check(owner == std::this_thread::get_id() && !_Pipe, "failed thread/pipe");
        ++T.Failed;
    }
    void OnDisconnected() override {
        Check(owner == std::this_thread::get_id() && !_Pipe, "closed thread/pipe");
        ++T.Closed;
        Close();
        Send("late", 4);
        if (Reconnect) {
            auto* net = Reconnect;
            Reconnect = nullptr;
            Check(net->LaunchTcpSession(this, "127.0.0.1", Port, 128), "reconnect");
        } else if (DeleteOnClosed) delete this;
    }
    int OnReceive(const void* data, int size) override {
        if (ExpectedAddress) Check(data == ExpectedAddress + T.Bytes.size(), "TCP callback copied receive data");
        Check(owner == std::this_thread::get_id() && _Pipe, "receive thread/pipe");
        Check(T.Connected == T.Closed + 1 && !T.Failed, "data outside connection lifetime");
        ++T.Receives;
        if (SlowFirstReceive && T.Receives == 1) std::this_thread::sleep_for(5ms);
        if (NestedUpdate) {
            NestedUpdate->EarlyUpdate(&runtime);
            Check(!T.Closed, "nested Update dispatched terminal during receive");
        }
        const int used = (std::min)(size, Chunk);
        T.Bytes.append(static_cast<const char*>(data), used);
        if (Received) Received();
        if (CloseOnReceive) {
            Close();
            Close();
            Send("late", 4);
            Check(!T.Closed, "terminal reentered Receive");
        }
        if (DeleteOnReceive) delete this;
        return used;
    }
};

struct Server final : Foundation::ITcpServer {
    Session* Target = nullptr;
    int Calls = 0;
    int Errors = 0;
    Foundation::ITcpSession* OnMallocTcpSession(const std::string& ip, UInt16 port) override {
        Check(owner == std::this_thread::get_id() && ip == "127.0.0.1" && port, "accept thread/peer");
        ++Calls;
        return Target;
    }
    void OnError(Foundation::ITcpSession*) override { ++Errors; }
    void OnRelease() override { Check(false, "unexpected listener failure"); }
};

Socket Bind(UInt16& port) {
    Socket s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    AddressSize size = sizeof(a);
    Check(!bind(s, reinterpret_cast<sockaddr*>(&a), size)
        && !getsockname(s, reinterpret_cast<sockaddr*>(&a), &size), "bind loopback");
    port = ntohs(a.sin_port);
    return s;
}

UInt16 Listen(Net& net, Server& server) {
    UInt16 port;
    ClosePeer(Bind(port));
    Check(net.LaunchTcpServer(&server, "127.0.0.1", port, 128), "listen");
    return port;
}

Socket Dial(UInt16 port) {
    Socket s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = htons(port);
    Check(!connect(s, reinterpret_cast<sockaddr*>(&a), sizeof(a)), "loopback connect");
    return s;
}

Socket Connect(Net& net, Session* session, bool deliver = true) {
    UInt16 port;
    Socket listener = Bind(port);
    Check(!listen(listener, 4), "listen raw");
    Check(net.LaunchTcpSession(session, "127.0.0.1", port, 64), "launch client");
    Socket peer = accept(listener, nullptr, nullptr);
    Check(peer != Foundation::Tcp::InvalidSocket, "raw accept");
    ClosePeer(listener);
    if (deliver) Host::Deliver(net, Host::Take(net, EventKind::Ready));
    return peer;
}

void VerifyQueue() {
    FoundationUtils::SafeQueue::SpscQueue<unsigned, 4, 0> queue;
    for (unsigned i = 0; i < 3; ++i) Check(queue.TryPush(i, 1), "reserve");
    Check(!queue.TryPush(9, 1) && queue.TryPush(3) && !queue.TryPush(4), "control capacity");
    bool overflow = false;
    try { queue.Push(4); } catch (const std::overflow_error&) { overflow = true; }
    Check(overflow && queue.Count() == 4, "fixed Push overwrote data");
    std::thread producer([&] {
        for (unsigned i = 4; i < 200000; ++i)
            while (!queue.TryPush(i)) std::this_thread::yield();
    });
    for (unsigned i = 0; i < 200000; ++i) {
        unsigned out = 0;
        while (!queue.Pull(out)) std::this_thread::yield();
        Check(i == out, "ring FIFO under wraparound");
    }
    producer.join();

    FoundationUtils::SafeQueue::SpscQueue<unsigned, 3, 2> growing;
    unsigned value = 0;
    growing.Push(1);
    growing.Push(2);
    Check(growing.Pull(value) && value == 1, "queue setup");
    Check(growing.TryPush(3, 1) && !growing.TryPush(4, 1) && growing.TryPush(4)
          && !growing.TryPush(5), "wrapped reservation or unexpected growth");
    growing.Push(5);
    Check(!growing.TryPush(6, 1) && growing.TryPush(6), "reservation after growth");
    for (unsigned i = 2; i <= 6; ++i)
        Check(growing.Pull(value) && value == i, "growth lost FIFO order");

    // Both sides contend and wrap. Each consumer records into its own array
    // so duplicate values can be detected after all participants join.
    constexpr unsigned count = 20000;
    FoundationUtils::SafeQueue::SpscQueue<unsigned, 31, 0> shared;
    std::vector<unsigned> results(2 * count);
    auto put = [&](unsigned start) {
        for (unsigned i = start; i < start + count; ++i)
            while (!shared.TryPush(i, start ? 1 : 0)) std::this_thread::yield();
    };
    auto take = [&](unsigned start) {
        for (unsigned i = start; i < start + count; ++i)
            while (!shared.Pull(results[i])) std::this_thread::yield();
    };
    std::thread a(put, 0), b(put, count), c(take, 0);
    take(count);
    a.join();
    b.join();
    c.join();
    std::sort(results.begin(), results.end());
    for (unsigned i = 0; i < results.size(); ++i) Check(results[i] == i, "lost or duplicate slot");
    Check(shared.Empty(), "shared queue not drained");
}

void VerifyBuffer() {
    FoundationUtils::XBuffer buffer(7, 17);
    constexpr unsigned count = 50000;
    std::thread producer([&] {
        for (unsigned i = 0; i < count; ++i)
            buffer.Write(&i, sizeof(i), __FILE__, __LINE__);
    });
    unsigned next = 0;
    while (next != count) {
        buffer.Read([&](const void* bytes, int len) {
            const int used = (std::min)(len, 128);
            for (int off = 0; off < used; off += 4) {
                unsigned value;
                std::memcpy(&value, static_cast<const char*>(bytes) + off, sizeof(value));
                Check(value == next++, "buffer relocation");
            }
            return used;
        });
    }
    producer.join();
    buffer.Write("x", 1, __FILE__, __LINE__);
    try {
        buffer.Read([](const void*, int) -> int { throw std::runtime_error("callback"); });
    } catch (const std::runtime_error&) {}
    std::thread writer([&] {
        for (int i = 0; i < 5000; ++i) buffer.Write("ab", 2, __FILE__, __LINE__);
    });
    for (int i = 0; i < 5000; ++i) buffer.Clear();
    writer.join();
    buffer.Clear();
    Check(!buffer.GetDataSize(), "buffer clear");
}

void VerifyCloseOrder(Net& net) {
    Trace trace;
    Session client(trace);
    const Socket peer = Connect(net, &client);
    std::string payload(2 * 1024 * 1024, 'x');
    for (size_t i = 0; i < payload.size(); i += 13) payload[i] = static_cast<char>(i);
    client.Send("A", 1, false);
#if defined(_WIN32)
    WSAPOLLFD probe{peer, POLLRDNORM, 0};
    Check(WSAPoll(&probe, 1, 30) == 0, "batch was sent before flush");
#else
    pollfd probe{peer, POLLIN, 0};
    Check(poll(&probe, 1, 30) == 0, "batch was sent before flush");
#endif
    client.Send(payload.data(), static_cast<int>(payload.size()));
    client.Send("Z", 1);
    std::string received;
    char temp[16384];
    // Observe normal FIFO delivery before closing. Close has no flush contract.
    while (received.size() < payload.size() + 2) {
        int count = recv(peer, temp, sizeof(temp), 0);
        Check(count > 0, "normal send before close");
        received.append(temp, count);
    }
    Check(received == "A" + payload + "Z" && !trace.Closed, "FIFO without Update");
    client.Send("discard batch", 13, false);
    for (int i = 0; i < 100; ++i) client.Close();
    client.Send("ignored", 7);
    int count = recv(peer, temp, sizeof(temp), 0);
    Check(count == 0 || (count == -1 && Reset()),
          "Close flushed an unsent batch or allowed a subsequent send");
    ClosePeer(peer);
    Host::Empty(net);
    Check(trace.Connected == 1 && trace.Closed == 1 && !trace.Failed, "unique local EOF");
}

void VerifyRemoteOrder(Net& net) {
    for (int mode = 0; mode < 3; ++mode) {
        Trace trace;
        Session client(trace);
        client.Chunk = 1;
        client.CloseOnReceive = mode == 2;
        const Socket peer = Connect(net, &client);
        Check(send(peer, "abc", 3, 0) == 3 && !shutdown(peer, EndWrite), "send then EOF");
        const auto first = Host::Take(net, EventKind::Received);
        std::vector<Event> bytes{first};
        int count = first.Size;
        while (count < 3) {
            bytes.push_back(Host::Take(net, EventKind::Received));
            count += bytes.back().Size;
        }
        const auto eof = Host::Take(net, EventKind::Closed);
        Check(!trace.Receives && !trace.Closed, "worker invoked user callback");
        if (mode == 1) {
            client.Close(); // EOF already queued, before the owner can dispatch it.
            client.Close();
            Check(!trace.Closed, "queued EOF and Close reentered");
        }
        for (auto event : bytes) Host::Deliver(net, event);
        Host::Deliver(net, eof);
        ClosePeer(peer);
        Host::Empty(net);
        Check(trace.Bytes == (mode == 0 ? "abc" : mode == 1 ? "" : "a"), "receive/close barrier");
        Check(trace.Closed == 1 && trace.Connected == 1 && !trace.Failed, "unique remote EOF");
    }
}

void VerifyCancelAndDelete(Net& net) {
    for (int i = 0; i < 64; ++i) {
        Trace trace;
        Session client(trace);
        const Socket peer = Connect(net, &client, false);
        client.Close();
        Check(!trace.Closed && !trace.Failed, "cancel dispatched synchronously");
        ClosePeer(peer);
        Host::Empty(net);
        Check(trace.Failed == 1 && !trace.Connected && !trace.Closed, "cancel before connected dispatch");
    }
    for (int mode = 0; mode < 4; ++mode) {
        Trace trace;
        auto* client = new Session(trace);
        client->DeleteOnConnected = mode == 0;
        client->DeleteOnReceive = mode == 1;
        client->DeleteOnClosed = mode == 2;
        const Socket peer = Connect(net, client);
        if (mode == 1) Check(send(peer, "abc", 3, 0) == 3, "send to self deleting client");
        if (mode == 3) { client->Close(); delete client; }
        ClosePeer(peer);
        Host::Empty(net);
        Check(trace.Closed == (mode == 2) && trace.Receives == (mode == 1), "destruction during callback");
    }
}

void VerifyConnectFailure(Net& net) {
    UInt16 port;
    Socket unlistened = Bind(port);
    Trace trace;
    Session client(trace);
#if defined(__APPLE__)
    Foundation::refusedPort = port;
#endif
    Check(net.LaunchTcpSession(&client, "127.0.0.1", port, 128), "submit refused connection");
    Host::Deliver(net, Host::Take(net, EventKind::Closed));
    Check(trace.Failed == 1 && !trace.Connected && !trace.Closed && !client._Pipe,
          "connect failure one terminal");
    Host::Empty(net);
#if defined(__APPLE__)
    Check(!Foundation::refusedPort.load(), "worker missed injected refusal");
    // macOS can silently drop a SYN to a bound but non-listening port.
    // The client deadline is separate from the terminal and credit checks.
    Trace actual;
    Session pending(actual);
    Check(net.LaunchTcpSession(&pending, "127.0.0.1", port, 128), "submit loopback connection");
    const auto deadline = std::chrono::steady_clock::now() + 250ms;
    while (!actual.Failed && std::chrono::steady_clock::now() < deadline) {
        net.EarlyUpdate(&runtime);
        Check(!actual.Connected && !actual.Closed, "unexpected connection to non-listener");
        std::this_thread::sleep_for(1ms);
    }
    if (!actual.Failed) {
        Check(pending._Pipe, "pending connection detached before terminal");
        pending.Close();
        Check(!actual.Failed, "cancel invoked callback inline");
        Host::Deliver(net, Host::Take(net, EventKind::Closed));
        std::puts("Loopback SYN timed out, explicit cancellation delivered");
    } else {
        std::puts("Loopback connection rejected before deadline");
    }
    Host::Empty(net);
    Check(actual.Failed == 1 && !actual.Connected && !actual.Closed && !pending._Pipe,
          "loopback rejection or timeout must produce one failure");
#endif
    ClosePeer(unlistened);
}

void VerifyEarlyEof(Net& net) {
    // The owner observes nothing until the worker has finished the entire
    // connection. This forces both Accept and EOF to predate Session binding.
    enum Mode { NoData, Data, LocalClose, DestroySession, DestroyServer, Reject };
    for (const auto mode : {NoData, Data, LocalClose, DestroySession, DestroyServer, Reject}) {
        Trace trace;
        auto* server = new Server;
        auto* session = new Session(trace);
        session->CloseOnConnected = mode == LocalClose;
        session->DeleteOnConnected = mode == DestroySession;
        if (mode != Reject) server->Target = session;
        const Socket peer = Dial(Listen(net, *server));
        const auto ready = Host::Take(net, EventKind::Ready);
        Check(ready.Peer && ready.Peer->Listener && !server->Calls, "passive worker dispatched accept");
        if (mode != NoData) Check(send(peer, "head", 4, 0) == 4, "early bytes");
        Check(!shutdown(peer, EndWrite), "early peer shutdown");
        std::vector<Event> received;
        int total = 0;
        while (mode != NoData && total < 4) {
            received.push_back(Host::Take(net, EventKind::Received));
            Check(received.back().Key == ready.Key, "wrong connection for early bytes");
            total += received.back().Size;
        }
        const auto closed = Host::Take(net, EventKind::Closed);
        Check(closed.Key == ready.Key && !server->Calls, "EOF before Session binding");
        Check(closed.Peer == ready.Peer && ready.Peer->Recv.GetDataSize() == total,
              "TCP input was not committed before main-thread dispatch");
        if (mode == Data) session->ExpectedAddress = ready.Peer->Recv.GetData();
        if (mode == DestroyServer) {
            delete server;
            server = nullptr;
        }
        Host::Deliver(net, ready);
        for (const auto& event : received) Host::Deliver(net, event);
        Host::Deliver(net, closed);
        if (server) Check(server->Calls == 1 && !server->Errors, "allocation count");
        delete server;
        ClosePeer(peer);
        Host::Empty(net);
        const bool bound = mode != DestroyServer && mode != Reject;
        Check(trace.Connected == int(bound) && !trace.Failed, "passive connect");
        Check(trace.Closed == int(bound && mode != DestroySession), "passive terminal count");
        Check(trace.Bytes == (mode == Data ? "head" : ""), "passive bytes around EOF");
        if (mode != DestroySession) delete session;
    }
}

void VerifyContinuation(Net& net) {
    Trace trace;
    Session client(trace);
    client.Chunk = 1;
    client.SlowFirstReceive = true;
    client.NestedUpdate = &net;
    const Socket peer = Connect(net, &client);
    std::string data(128, 'q');
    Check(send(peer, data.data(), static_cast<int>(data.size()), 0) == int(data.size())
        && !shutdown(peer, EndWrite), "continuation input");
    Wait([&] { net.EarlyUpdate(&runtime); return trace.Receives > 0; }, "first receive");
    Check(trace.Bytes.size() == 1 && !trace.Closed, "EOF passed a deferred receive");
    Host::Empty(net);
    Check(trace.Bytes == data && trace.Closed == 1, "continuation ordering");
    ClosePeer(peer);
}

// Drain the length notifications. The worker has already committed the bytes.
void BufferPaused(Net& net, Socket peer, const std::string& data) {
    int remaining = static_cast<int>(data.size());
    Check(send(peer, data.data(), remaining, 0) == remaining, "paused stream send");
    while (remaining > 0) {
        const auto event = Host::Take(net, EventKind::Received);
        remaining -= event.Size;
        Host::Deliver(net, event);
    }
    Check(!remaining, "unexpected paused stream data");
}

void VerifyWorkerInput(Net& net) {
    Trace trace, other;
    Session session(trace), side(other);
    const auto peer = Connect(net, &session, false);
    const auto ready = Host::Take(net, EventKind::Ready);
    Host::Deliver(net, ready);
    const auto second = Connect(net, &side);
    Check(send(peer, "a", 1, 0) == 1, "first byte");
    const auto first = Host::Take(net, EventKind::Received);
    Check(send(peer, "b", 1, 0) == 1, "second byte");
    const auto next = Host::Take(net, EventKind::Received);
    Check(ready.Peer->Recv.GetDataSize() == 2 && !trace.Receives, "owner had to copy TCP bytes");
    const std::string tail(Foundation::Tcp::ReadSize * 3, 'x');
    session.Received = [&] {
        if (trace.Receives != 1) return;
        Check(trace.Bytes == "a", "future TCP notification consumed prematurely");
        Check(send(peer, tail.data(), int(tail.size()), 0) == int(tail.size()), "send while callback pins data");
        Wait([&] { return ready.Peer->Recv.GetDataSize() > 2; }, "no tail append during callback");
        Check(send(second, "!", 1, 0) == 1, "side input");
        Check(!shutdown(second, EndWrite), "side EOF");
        // The stream needs a move to take the whole tail. Another connection
        // must still progress while this callback pins the old prefix.
        Wait([&] { return Host::Pending(net) >= 3; }, "callback stalled the shared network worker");
    };
    Host::Deliver(net, first);
    Host::Deliver(net, next);
    Check(!shutdown(peer, EndWrite), "tail EOF");
    Host::Empty(net);
    Check(trace.Bytes == "ab" + tail && trace.Closed == 1 && other.Bytes == "!" && other.Closed == 1,
          "worker lost data or EOF across a deferred relocation");
    ClosePeer(peer);
    ClosePeer(second);
}

void VerifyStreamResume(Net& net) {
    Trace a, b;
    Session first(a), second(b);
    const auto x = Connect(net, &first, false);
    first.Pause();
    first.Pause();
    Host::Deliver(net, Host::Take(net, EventKind::Ready));
    const auto y = Connect(net, &second);
    second.Pause();
    const std::string payload = "0123456789abcdefghijklmnopqrstuvwxyz";
    BufferPaused(net, x, payload);
    BufferPaused(net, y, "side");
    net.EarlyUpdate(&runtime);
    Check(a.Connected && b.Connected && !a.Receives && !b.Receives, "TCP pause suppressed lifecycle or delivered data");
    first.Send("!", 1);
    char byte = 0;
    Check(recv(x, &byte, 1, 0) == 1 && byte == '!', "paused TCP send blocked");
    first.Chunk = 1;
    first.NestedUpdate = &net;
    first.Received = [&] {
        first.Pause();
        if (a.Receives > 1) {
            const int before = a.Receives;
            first.Resume();
            first.Resume();
            Check(a.Receives == before, "recursive TCP resume");
            if (a.Receives == 2) std::this_thread::sleep_for(5ms);
        }
    };
    first.Resume();
    first.Resume();
    second.Resume();
    second.Pause();
    second.Resume();
    Check(Host::Pending(net) == 2, "resume did not publish one event per buffered stream");
    Check(!a.Receives && !b.Receives, "synchronous TCP resume");
    Wait([&] { net.EarlyUpdate(&runtime); return a.Receives && b.Receives; }, "resumed TCP peer starved");
    Check(a.Bytes == "0" && b.Bytes == "side" && b.Receives == 1, "TCP pause inside callback or duplicate resume");
    first.Resume();
    Check(a.Bytes == "0", "TCP resume consumed pending bytes");
    Check(!shutdown(x, EndWrite), "EOF on resumed stream");
    Wait([&] { net.EarlyUpdate(&runtime); return a.Receives >= 2; }, "TCP resume missing");
    Check(a.Bytes == "01" && !a.Closed, "TCP resume bypassed time budget or lost EOF ordering");
    Wait([&] { net.EarlyUpdate(&runtime); return a.Closed; }, "TCP resumed EOF lost");
    Check(a.Bytes == payload && a.Closed == 1, "TCP EOF passed buffered bytes");

    second.Pause();
    second.Chunk = 0;
    second.Received = [&] { second.Pause(); second.Resume(); };
    BufferPaused(net, y, "half");
    second.Resume();
    Wait([&] { net.EarlyUpdate(&runtime); return b.Receives == 2; }, "TCP half packet never inspected");
    for (int i = 0; i < 8; ++i) {
        second.Pause();
        second.Resume();
        Check(!Host::Pending(net), "half packet generated a spurious Received");
        net.EarlyUpdate(&runtime);
    }
    Check(b.Receives == 2 && b.Bytes == "side", "zero consumption spun without new input");
    second.Chunk = INT_MAX;
    Check(send(y, "tail", 4, 0) == 4, "complete half packet");
    Wait([&] { net.EarlyUpdate(&runtime); return b.Bytes == "sidehalftail"; }, "retained half packet lost");
    second.Pause();
    BufferPaused(net, y, "discard");
    Check(!shutdown(y, EndWrite), "paused EOF");
    Host::Empty(net);
    Check(b.Closed == 1 && b.Bytes == "sidehalftail" && !second._Pipe, "paused TCP EOF stalled or leaked data");
    ClosePeer(x);
    ClosePeer(y);
}

void VerifyQueuedTerminal(Net& net) {
    for (int mode = 0; mode < 5; ++mode) {
        Trace trace, sideTrace;
        auto* session = new Session(trace);
        Session side(sideTrace);
        const Socket peer = Connect(net, session);
        const Socket other = Connect(net, &side);
        session->Pause();
        side.Pause();
        BufferPaused(net, peer, "abc");
        BufferPaused(net, other, "ok");
        session->Chunk = 1;
        // EOF is already published when the owner appends both notifications.
        Check(!shutdown(peer, EndWrite), "deferred stream EOF");
        Wait([&] { return Host::Pending(net) == 1; }, "EOF not queued before resume");
        session->Resume();
        side.Resume();
        Check(Host::Pending(net) == 3, "resume did not append notifications after EOF");
        if (mode == 0) session->Pause();
        if (mode == 1) session->Close();
        if (mode == 2) { delete session; session = nullptr; }
        if (mode == 3) session->DeleteOnReceive = true;
        if (mode == 4) session->Received = [] { throw std::runtime_error("stream receive"); };
        bool caught = false;
        Wait([&] {
            try { net.EarlyUpdate(&runtime); }
            catch (const std::runtime_error& e) {
                Check(!caught && std::string(e.what()) == "stream receive", "unexpected TCP exception");
                caught = true;
            }
            return sideTrace.Receives && (mode != 4 || trace.Closed);
        }, "queued EOF blocked another connection");
        if (mode == 3) session = nullptr;
        Check(caught == (mode == 4), "TCP exception did not propagate from Update");
        ClosePeer(other);
        ClosePeer(peer);
        Host::Empty(net);
        Check(trace.Receives == int(mode >= 3) && trace.Closed == int(session != nullptr)
              && sideTrace.Bytes == "ok" && sideTrace.Closed == 1, "stale or duplicate TCP delivery");
        delete session;
    }
}

void VerifyListen(Net& net) {
    Server server;
    Trace trace;
    Session session(trace);
    server.Target = &session;
    const UInt16 port = Listen(net, server);
    Socket peer = Dial(port);
    Check(send(peer, "head", 4, 0) == 4, "initial data");
    ClosePeer(peer);
    Wait([&] { net.EarlyUpdate(&runtime); return trace.Closed; }, "accept and early EOF");
    Check(trace.Connected == 1 && trace.Bytes == "head" && trace.Closed == 1, "first bytes before EOF");
    peer = Dial(port);
    const auto pending = Host::Take(net, EventKind::Ready);
    server.Release();
    Host::Deliver(net, pending);
    ClosePeer(peer);
    Host::Empty(net);
    Check(server.Calls == 1 && !server.Errors && !server._Accepter, "released server saw queued accept");

    for (int i = 0; i < 32; ++i) {
        Server pendingServer;
        Listen(net, pendingServer);
    }
    Host::Empty(net);
}

void VerifyRebind(Net& net) {
    Trace trace;
    Session session(trace);
    Socket peer = Connect(net, &session);
    UInt16 port;
    Socket listener = Bind(port);
    Check(!listen(listener, 1), "listen for reconnect");
    session.Reconnect = &net;
    session.Port = port;
    session.Pause();
    BufferPaused(net, peer, "old");
    ClosePeer(peer);
    Wait([&] { return Host::Pending(net) == 1; }, "old EOF not queued");
    session.Resume();
    session.Pause();
    Wait([&] { net.EarlyUpdate(&runtime); return trace.Connected == 2; }, "reconnect in callback");
    peer = accept(listener, nullptr, nullptr);
    ClosePeer(listener);
    Check(send(peer, "new", 3, 0) == 3, "new connection send");
    ClosePeer(peer);
    Host::Empty(net);
    Check(trace.Closed == 2 && trace.Bytes == "new", "reconnect generation");
}

void VerifyReadPressure(Net& net) {
    for (bool cancel : {false, true}) {
        Host::LimitReads(net);
        Trace trace;
        Session client(trace);
        const Socket peer = Connect(net, &client);
        Check(send(peer, "a", 1, 0) == 1, "start read pressure");
        const auto first = Host::Take(net, EventKind::Received);
        // The only receive credit is still owned by first. The worker must
        // still handle Send and Close without waiting for another Update.
        client.Send("!", 1);
        char byte = 0;
        Check(recv(peer, &byte, 1, 0) == 1 && byte == '!', "send while read suspended");
        Check(send(peer, "bc", 2, 0) == 2 && !shutdown(peer, EndWrite), "pending tail");
        if (cancel) {
            client.Close();
            const auto closed = Host::Take(net, EventKind::Closed);
            Host::Deliver(net, first);
            Host::Deliver(net, closed);
        } else {
            Host::Deliver(net, first);
            Wait([&] { net.EarlyUpdate(&runtime); return trace.Closed; }, "read did not resume");
        }
        Check(trace.Connected == 1 && trace.Closed == 1 && trace.Bytes == (cancel ? "" : "abc"),
              "read credits broke EOF or local close ordering");
        Host::RestoreReads(net);
        ClosePeer(peer);
        Host::Empty(net);
    }
}

void VerifyPressure(Net& net) {
    Trace trace;
    Session client(trace);
    Socket peer = Connect(net, &client);
    const int windowBytes = 1024;
    Check(!setsockopt(peer, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&windowBytes),
                      sizeof(windowBytes)), "shrink receive window");
    // No peer read, peer shutdown, or owner pump. Close must cancel a pending
    // write and return transport memory without waiting for a drain deadline.
    std::string block(8 * 1024 * 1024, 's');
    client.Send(block.data(), static_cast<int>(block.size()));
    const auto begin = std::chrono::steady_clock::now();
    client.Close();
    const auto terminal = Host::Take(net, EventKind::Closed);
    const auto took = std::chrono::steady_clock::now() - begin;
    std::printf("Slow peer, close to worker terminal: %lld us\n",
        static_cast<long long>(std::chrono::duration_cast<std::chrono::microseconds>(took).count()));
    Check(took < 1500ms, "waited for peer on close");
    Check(!trace.Closed, "callback during paused owner");
    Host::Deliver(net, terminal);
    ClosePeer(peer);
    Host::Empty(net);
    Check(trace.Closed == 1, "slow reader terminal");

    peer = Connect(net, &client);
    block.resize(Foundation::Tcp::MaxBuffered + 1);
    client.Send(block.data(), static_cast<int>(block.size()));
    client.Send("must not be sent", 16);
    char byte = 0;
    const int count = recv(peer, &byte, 1, 0);
    Check(count == 0 || (count == -1 && Reset()),
          "overflow must stop later sends");
    ClosePeer(peer);
    Host::Empty(net);
    Check(trace.Closed == 2, "overflow terminal");
}

void VerifyPending(Net& net) {
    UInt16 port;
    Socket listener = Bind(port);
    Check(!listen(listener, 128), "pending listener");
    for (int i = 0; i < 32; ++i) {
        Trace trace;
        Session client(trace);
        Check(net.LaunchTcpSession(&client, "127.0.0.1", port, 128), "launch before cancel");
        client.Close();
        client.Close();
        Host::Empty(net);
        Check(trace.Failed == 1 && !trace.Connected && !trace.Closed, "cancel in progress");
    }
    ClosePeer(listener);
}

void VerifyShutdown(Net& net) {
    Server server;
    const auto port = Listen(net, server);
    Trace trace;
    Session client(trace);
    Socket peer = Connect(net, &client);
    std::string block(8 * 1024 * 1024, 'a');
    client.Send(block.data(), static_cast<int>(block.size()));
    client.Close();
    Trace pendingTrace;
    Session pending(pendingTrace);
    Check(net.LaunchTcpSession(&pending, "127.0.0.1", port, 512), "shutdown pending connect");
    net.Release(&runtime);
    Check(!server._Accepter && !client._Pipe && !pending._Pipe && !trace.Closed, "shutdown detach");
    ClosePeer(peer);
}
}

int main() {
    VerifyQueue();
    VerifyBuffer();
    std::puts("PASS queue wraparound, reserve, growth, concurrent producers and consumers, XBuffer");
    auto* net = Host::Start();
    auto* other = Host::Start();
    VerifyCloseOrder(*net);
    VerifyRemoteOrder(*net);
    std::puts("PASS send/receive/close interleavings and paused Update");
    VerifyCancelAndDelete(*net);
    VerifyConnectFailure(*net);
    std::puts("PASS connect failure terminal and credit recovery");
    VerifyListen(*net);
    VerifyEarlyEof(*net);
    VerifyContinuation(*net);
    VerifyWorkerInput(*net);
    VerifyStreamResume(*net);
    VerifyQueuedTerminal(*net);
    std::puts("PASS paused TCP streams, bounded resume, half packets and EOF");
    std::puts("PASS queued accept + EOF before binding, callback reentry and deferred reads");
    VerifyRebind(*net);
    VerifyPending(*net);
    VerifyReadPressure(*net);
    VerifyPressure(*net);
    std::puts("PASS pending cancel, backpressure, immediate close with slow peer");
    std::puts("PASS cancel, callbacks destroying sessions, accept, rebind");
    VerifyShutdown(*net);
    delete net;
    VerifyCloseOrder(*other);
    VerifyShutdown(*other);
    delete other;
    std::puts("PASS multiple owners and in-flight shutdown");
}
