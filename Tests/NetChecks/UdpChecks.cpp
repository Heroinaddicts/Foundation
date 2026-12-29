#include "UdpInternal.h"

#include <chrono>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#if !defined(_WIN32)
#include <poll.h>
#endif

namespace {
using namespace std::chrono_literals;
using Foundation::Net;
using Foundation::Tcp::InvalidSocket;
using Foundation::Tcp::SocketHandle;
constexpr char Loopback[] = "127.0.0.1";
const auto Owner = std::this_thread::get_id();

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
} runtime;

void Check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}
}

// Same standalone component owner as NetChecks. No test hooks in the worker.
namespace Foundation {
class Foundation {
public:
    static Net* Start() {
        auto* net = new Net;
        Check(net->Initialize(&runtime) && net->Launch(&runtime), "start network worker");
        return net;
    }
    static void Destroy(Net* net) {
        net->Release(&runtime);
        net->Destroy();
    }
};
}

namespace {
struct Peers {
    Net& Client;
    Net& Server;

    template<class Predicate>
    void Wait(Predicate done, const char* why, bool pumpServer = true) const {
        const auto deadline = std::chrono::steady_clock::now() + 5s;
        while (!done()) {
            Check(std::chrono::steady_clock::now() < deadline, why);
            Client.EarlyUpdate(&runtime);
            if (pumpServer) Server.EarlyUpdate(&runtime);
            std::this_thread::sleep_for(1ms);
        }
    }
};

sockaddr_in Address(UInt16 port) {
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(port);
    return address;
}

// Prove the OS released the socket, even if the logical target is detached.
void CheckPortFree(Peers peers, UInt16 port) {
    Check(port != 0, "port missing");
    auto address = Address(port);
    SocketHandle probe = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    Check(probe != InvalidSocket, "create UDP port probe");
    peers.Wait([&] { return !bind(probe, reinterpret_cast<sockaddr*>(&address), sizeof(address)); },
               "UDP socket not reclaimed");
    Foundation::Tcp::CloseSocket(probe);
}

struct Datagram final : Foundation::IUdper {
    int Closed = 0;
    UInt16 Sender = 0;
    std::vector<std::string> Messages;
    bool CloseOnReceive = false;
    std::function<void()> Received;

    void OnReceive(const std::string& ip, UInt16 port, const void* bytes, int size) override {
        Check(Owner == std::this_thread::get_id() && _Pipe && !Closed, "UDP receive thread/lifetime");
        Check(ip == Loopback && port && size >= 0 && (!size || bytes), "UDP source or payload");
        Sender = port;
        Messages.emplace_back(size ? static_cast<const char*>(bytes) : "", size);
        if (Received) Received();
        if (CloseOnReceive) {
            Close();
            Close();
            Check(!Closed && !Send(ip, port, "late", 4), "UDP close reentered or accepted send");
        }
    }
    void OnClosed() override {
        Check(Owner == std::this_thread::get_id() && !_Pipe && !Closed, "UDP terminal thread/pipe/count");
        ++Closed;
    }
};

// Confirm that the worker publishes complete messages before we resume.
template<class Socket>
auto& PipeOf(Socket& socket) {
    Check(socket._Pipe != nullptr, "missing test pipe");
    return *static_cast<Foundation::Udp::Pipe*>(socket._Pipe);
}

template<class Socket>
void Buffered(Socket& socket, unsigned count) {
    auto& pipe = PipeOf(socket);
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (pipe.InCount.load() < count) {
        Check(!pipe.Finished && std::chrono::steady_clock::now() < deadline,
              "worker did not buffer completed messages while paused");
        std::this_thread::yield();
    }
}

void VerifyDatagramResume(Peers peers) {
    Datagram a, b;
    Check(peers.Server.LaunchUdper(&a, Loopback, 0) && peers.Server.LaunchUdper(&b, Loopback, 0),
          "launch paused datagram pair");
    b.Pause();
    b.Pause();
    std::vector<std::string> expected;
    for (int n = 0; n < 24; ++n) {
        expected.push_back(n ? std::to_string(n) : "");
        const auto& data = expected.back();
        Check(a.Send(Loopback, b.LocalPort(), data.data(), int(data.size())), "paused datagram input");
        Buffered(b, n + 1);
    }
    Check(b.Send(Loopback, a.LocalPort(), "out", 3), "paused datagram output");
    peers.Wait([&] { return !a.Messages.empty(); }, "paused sender stalled");
    Check(a.Messages.front() == "out" && b.Messages.empty(), "pause affected wrong direction");
    b.Received = [&] {
        if (b.Messages.size() == 1) {
            Check(a.Send(Loopback, b.LocalPort(), "later", 5), "new datagram during resume");
            Buffered(b, unsigned(expected.size()));
            peers.Server.EarlyUpdate(&runtime);
            Check(b.Messages.size() == 1, "nested update entered resume");
            std::this_thread::sleep_for(3ms);
        }
    };
    b.Resume();
    b.Resume();
    Check(b.Messages.empty() && PipeOf(b).InCount == 24, "synchronous datagram resume");
    Check(!PipeOf(b).Recv.GetDataSize(), "raw datagrams entered the reliable byte stream");
    peers.Server.EarlyUpdate(&runtime);
    Check(b.Messages.size() == 1, "datagram resume bypassed time budget");
    size_t previous = 1;
    peers.Wait([&] {
        const auto count = b.Messages.size();
        Check(count - previous <= 16, "datagram resume bypassed batch");
        previous = count;
        return count == expected.size() + 1;
    }, "late datagram missing");
    expected.emplace_back("later");
    Check(b.Messages == expected, "datagrams out of order");
    a.Pause();
    b.Pause();
    Check(b.Send(Loopback, a.LocalPort(), "a1", 2), "send a1");
    Buffered(a, 1);
    Check(b.Send(Loopback, a.LocalPort(), "a2", 2) && a.Send(Loopback, b.LocalPort(), "b1", 2),
          "send a2/b1");
    Buffered(a, 2);
    Buffered(b, 1);
    bool inside = false;
    std::vector<std::string> sequence;
    a.Received = [&] {
        Check(!inside, "recursive A");
        inside = true;
        sequence.push_back(a.Messages.back());
        if (sequence.size() == 1) {
            a.Pause();
            b.Resume();
        }
        inside = false;
    };
    b.Received = [&] {
        Check(!inside, "recursive B");
        inside = true;
        sequence.push_back(b.Messages.back());
        Check(b.Send(Loopback, a.LocalPort(), "a3", 2), "late a3");
        Buffered(a, 2);
        a.Resume();
        inside = false;
    };
    a.Resume();
    Check(sequence.empty(), "cross-resume entered a callback");
    peers.Wait([&] { return sequence.size() >= 4; }, "cross-resume stalled");
    Check(sequence == std::vector<std::string>{"a1", "b1", "a2", "a3"},
          "cross-resume reordered data");
    a.Close();
    b.Close();
    peers.Wait([&] { return a.Closed && b.Closed; }, "close paused datagram pair");
}

void VerifyNativePeer(Peers peers, Datagram& target) {
    SocketHandle raw = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    auto address = Address(target.LocalPort());
    Check(raw != InvalidSocket && connect(raw, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0,
          "connect native UDP peer");
    const auto before = target.Messages.size();
    Check(send(raw, "raw", 3, 0) == 3, "native UDP send");
    peers.Wait([&] { return target.Messages.size() > before; }, "receive from native UDP peer");
    Check(target.Messages.back() == "raw" && target.Send(Loopback, target.Sender, "r\0x", 3),
          "native UDP payload or reply");
#if defined(_WIN32)
    WSAPOLLFD read{raw, POLLRDNORM, 0};
    Check(WSAPoll(&read, 1, 3000) == 1, "native Windows UDP reply");
#else
    pollfd read{raw, POLLIN, 0};
    Check(poll(&read, 1, 3000) == 1, "native POSIX UDP reply");
#endif
    char bytes[16]{};
    Check(recv(raw, bytes, sizeof(bytes), 0) == 3 && std::string(bytes, 3) == std::string("r\0x", 3),
          "UDP changed the wire payload");
    Foundation::Tcp::CloseSocket(raw);
}

void VerifyDatagrams(Peers peers) {
    Datagram a, b;
    Check(peers.Client.LaunchUdper(&a, Loopback, 0) && peers.Server.LaunchUdper(&b, Loopback, 0),
          "launch UDP sockets");
    const UInt16 from = a.LocalPort(), to = b.LocalPort();
    Check(from && to && from != to && !peers.Client.LaunchUdper(&a, Loopback, 0), "UDP bind lifetime");
    std::string oversized(65508, 'x');
    Check(!a.Send(Loopback, to, nullptr, 1) && !a.Send(Loopback, to, "x", -1)
          && !a.Send(Loopback, to, oversized.data(), static_cast<int>(oversized.size())), "invalid UDP sizes");
    char data[] = "a\0b";
    Check(a.Send(Loopback, to, data, 3), "send binary datagram");
    data[0] = 'z'; // The transport must already own a copy.
    peers.Wait([&] { return !b.Messages.empty(); }, "receive binary datagram");
    Check(b.Sender == from && b.Messages.front() == std::string("a\0b", 3), "binary UDP bytes/source");
    Check(a.Send(Loopback, to, "", 0), "send zero-length datagram");
    peers.Wait([&] { return b.Messages.size() >= 2; }, "receive zero-length datagram");
    Check(b.Messages.size() == 2 && b.Messages.back().empty() && b.Sender == from, "UDP message boundaries");
    VerifyNativePeer(peers, b);
    a.CloseOnReceive = true;
    Check(b.Send(Loopback, from, "reply", 5) && b.Send(Loopback, from, "later", 5), "UDP reply");
    peers.Wait([&] { return a.Closed; }, "UDP close in receive");
    b.Close();
    peers.Wait([&] { return b.Closed; }, "UDP close");
    CheckPortFree(peers, from);
    CheckPortFree(peers, to);
    Check(a.Sender == to && a.Messages == std::vector<std::string>{"reply"}, "UDP delivered after close");
}

struct Trace {
    int Connected = 0;
    int Closed = 0;
    int Failed = 0;
    int Destroyed = 0;
    std::vector<std::string> Messages;
};

struct Session final : Foundation::IReliableUdper {
    enum Action { Normal, CloseConnected, CloseReceive, DeleteConnected, DeleteReceive, DeleteClosed };
    Trace& T;
    Action Mode;
    const void* ExpectedAddress = nullptr;
    std::function<void()> Received;
    explicit Session(Trace& trace, Action action = Normal) : T(trace), Mode(action) {}
    ~Session() override { ++T.Destroyed; }

    void Shut() {
        Close();
        Close();
        Check(!Send("late", 4) && T.Closed + 1 == T.Connected, "close reentered or allowed send");
    }
    void OnConnected() override {
        Check(Owner == std::this_thread::get_id() && _Pipe && IsConnected(), "connected thread/pipe");
        Check(T.Closed == T.Connected && RemoteIp() == Loopback && RemotePort() > 0 && LocalPort(),
              "duplicate connected or wrong endpoint");
        ++T.Connected;
        if (Mode == CloseConnected) Shut();
        if (Mode == DeleteConnected) delete this;
    }
    void OnReceive(const void* data, int size) override {
        Check(Owner == std::this_thread::get_id() && _Pipe && T.Connected == T.Closed + 1,
              "receive thread/lifetime");
        Check(data && size > 0, "invalid reliable message");
        if (ExpectedAddress) Check(data == ExpectedAddress, "reliable callback copied the KCP payload");
        T.Messages.emplace_back(static_cast<const char*>(data), size);
        if (Received) Received();
        if (Mode == CloseReceive) Shut();
        if (Mode == DeleteReceive) delete this;
    }
    void OnDisconnected() override {
        Check(Owner == std::this_thread::get_id() && !_Pipe && !IsConnected()
              && T.Connected == T.Closed + 1, "disconnected thread/pipe/count");
        ++T.Closed;
        Close();
        Check(!Send("late", 4), "send on disconnected session");
        if (Mode == DeleteClosed) delete this;
    }
    void OnConnectFailed() override {
        Check(Owner == std::this_thread::get_id() && !_Pipe && !IsConnected(), "failed thread/pipe");
        ++T.Failed;
    }
};

struct Listener final : Foundation::IReliableUdpServer {
    Session* Next = nullptr;
    int Calls = 0;
    UInt16 LastPort = 0;
    bool ExpectBusy = false;
    int BusyErrors = 0;

    Foundation::IReliableUdper* OnMallocReliableUdper(const std::string& ip, UInt16 port) override {
        Check(Owner == std::this_thread::get_id() && _Accepter && ip == Loopback && port, "accept target");
        Check(Next && !Next->_Pipe, "unexpected reliable accept");
        auto* result = Next;
        Next = nullptr;
        LastPort = port;
        ++Calls;
        return result;
    }
    void OnError(Foundation::IReliableUdper* target) override {
        Check(Owner == std::this_thread::get_id() && ExpectBusy && !target && !_Accepter && !LocalPort(),
              "unexpected listener error");
        ++BusyErrors;
    }
    void OnRelease() override { Check(false, "unexpected listener release callback"); }
};

UInt16 Listen(Peers peers, Listener& listener, UInt16 port = 0) {
    Check(peers.Server.LaunchReliableUdpServer(&listener, Loopback, port), "launch reliable listener");
    Check(listener._Accepter && listener.LocalPort() && (!port || port == listener.LocalPort()),
          "listener bound to unexpected port");
    return listener.LocalPort();
}

void Connect(Peers peers, Listener& listener, Session& client, Session& accepted) {
    listener.Next = &accepted;
    const UInt16 port = listener.LocalPort();
    Check(peers.Client.LaunchReliableUdper(&client, Loopback, port), "launch reliable client");
    peers.Wait([&] { return client.IsConnected() && accepted.IsConnected(); }, "reliable connection");
    Check(client.IsActiveConnect() && !accepted.IsActiveConnect() && client.RemotePort() == port
          && accepted.LocalPort() == port && client.LocalPort() == listener.LastPort
          && accepted.RemotePort() == listener.LastPort, "reliable endpoint identity");
}

void Disconnect(Peers peers, Session& a, Session& b) {
    a.Shut();
    peers.Wait([&] { return !a._Pipe && !b._Pipe; }, "disconnect did not reach both endpoints");
    Check(a.T.Connected == a.T.Closed && b.T.Connected == b.T.Closed && !a.T.Failed && !b.T.Failed,
          "reliable terminal counts");
}

void VerifyReliableResume(Peers peers) {
    Listener listener;
    Listen(peers, listener);
    Trace ta, tb, tx, ty;
    Session a(ta), b(tb), x(tx), y(ty);
    Connect(peers, listener, a, x);
    Connect(peers, listener, b, y);
    // Choose the actual non-head pipe, independent of the last polling round.
    const bool xFirst = PipeOf(x).Port.Pipes == &PipeOf(x);
    Session& first = xFirst ? x : y;
    Session& target = xFirst ? y : x;
    Session& sender = xFirst ? b : a;
    Session& other = xFirst ? a : b;
    first.Pause();
    target.Pause();
    Check(other.Send("side", 4), "parallel send");
    std::vector<std::string> expected;
    for (int i = 0; i < 48; ++i) {
        expected.push_back(i == 19 ? std::string(65536, 'f') : std::to_string(i));
        Check(sender.Send(expected.back().data(), int(expected.back().size())), "reliable buffered send");
    }
    Buffered(first, 1);
    Buffered(target, unsigned(expected.size()));
    int buffered = 0;
    for (const auto& message : expected) buffered += int(message.size());
    Check(PipeOf(first).Recv.GetDataSize() == 4 && PipeOf(target).Recv.GetDataSize() == buffered,
          "KCP did not commit complete payloads before owner dispatch");
    Check(target.Send("back", 4), "paused reliable output");
    peers.Wait([&] { return !sender.T.Messages.empty(); }, "paused reliable send stalled", false);
    Check(sender.T.Messages.front() == "back" && first.T.Messages.empty() && target.T.Messages.empty(),
          "paused reliable direction");
    Check(PipeOf(target).Port.Pipes == &PipeOf(first), "non-head test setup");
    int depth = 0;
    target.Received = [&] {
        Check(++depth == 1, "recursive reliable callback");
        const auto n = target.T.Messages.size();
        if (n == 2) target.Pause();
        if (n == 3) { --depth; throw std::runtime_error("intentional receive exception"); }
        if (n > 3) {
            target.Pause();
            target.Resume();
            target.Resume();
        }
        --depth;
    };
    target.Resume();
    target.Resume();
    Check(target.T.Messages.empty() && PipeOf(target).InCount == 48 && PipeOf(target).Port.Pipes == &PipeOf(first),
          "reliable resume entered dispatch or rotated queues");
    peers.Wait([&] { return target.T.Messages.size() >= 2; }, "reliable resume stalled");
    Check(target.T.Messages.size() == 2 && PipeOf(target).InCount == 46, "second pause ignored");
    target.Resume();
    Check(target.T.Messages.size() == 2, "receive exception escaped from resume");
    bool threw = false;
    try { peers.Wait([&] { return target.T.Messages.size() > 2; }, "exception path stalled"); }
    catch (const std::runtime_error&) { threw = true; }
    Check(threw && target.T.Messages.size() == 3 && PipeOf(target).InCount == 45,
          "exception lost or over-consumed queued data");
    Check(PipeOf(target).Recv.GetDataSize() == buffered - 3, "exception left the failed message in XBuffer");
    target.Resume();
    Check(target.T.Messages.size() == 3, "redundant resume dispatched data");
    size_t previous = 3;
    peers.Wait([&] {
        const auto count = target.T.Messages.size();
        Check(count - previous <= 16, "reliable resume bypassed batch");
        previous = count;
        return count >= expected.size();
    }, "reliable queue stalled without new input");
    Check(target.T.Messages == expected && !PipeOf(target).InCount && !PipeOf(target).Recv.GetDataSize() && !depth,
          "reliable resume reordered or duplicated data");
    Check(first.T.Messages.empty() && first.IsConnected() && PipeOf(first).InCount == 1,
          "resume affected the paused peer");
    target.Pause();
    Check(sender.Send("close", 5) && sender.Send("skip", 4), "close buffered send");
    Buffered(target, 2);
    sender.Shut();
    const auto end = std::chrono::steady_clock::now() + 5s;
    while (!PipeOf(target).Finished) {
        Check(std::chrono::steady_clock::now() < end, "worker did not see remote close");
        std::this_thread::yield();
    }
    target.Received = {};
    target.Mode = Session::CloseReceive;
    target.ExpectedAddress = PipeOf(target).Recv.GetData(); // Finished, no more writer.
    target.Resume();
    Check(target.T.Messages == expected && !target.T.Closed, "resume entered receive or terminal callback");
    peers.Wait([&] { return target.T.Closed && sender.T.Closed; }, "close terminal missing");
    Check(target.T.Messages.size() == expected.size() + 1 && target.T.Messages.back() == "close" && first.IsConnected(),
          "close did not interrupt delivery");
    first.Resume();
    Check(first.T.Messages.empty(), "head session resumed synchronously");
    peers.Wait([&] { return !first.T.Messages.empty(); }, "resume of peer stalled");
    Check(first.T.Messages == std::vector<std::string>{"side"}, "head session damaged by resume");
    first.Pause();
    Check(other.Send("pending", 7), "paused disconnect send");
    Buffered(first, 1);
    Disconnect(peers, other, first);
    Check(first.T.Messages.size() == 1, "paused disconnect delivered data");
    Trace disposable;
    auto* doomed = new Session(disposable, Session::DeleteReceive);
    Connect(peers, listener, sender, *doomed);
    doomed->Pause();
    Check(sender.Send("one", 3) && sender.Send("two", 3), "resume target deletion sends");
    Buffered(*doomed, 2);
    doomed->Resume();
    Check(!disposable.Destroyed && disposable.Messages.empty(), "resume destroyed the target synchronously");
    peers.Wait([&] { return disposable.Destroyed; }, "resumed receive did not destroy target");
    Check(disposable.Destroyed == 1 && disposable.Messages == std::vector<std::string>{"one"},
          "target deletion did not stop resume");
    peers.Wait([&] { return !sender._Pipe; }, "remote close after target deletion");
    listener.Release();
}

void VerifyPausedGrowth(Net& net) {
    using namespace Foundation::Udp;
    // Exclusive test pipe, never published to the worker. Exercise the real
    // reserve/commit and dispatch paths without timing a 16 MiB socket burst.
    State state(net);
    Endpoint endpoint(state, 0, Mode::Client, {});
    Trace trace;
    Session sink(trace);
    Pipe pipe(endpoint, {}, 0);
    pipe.Bind(nullptr, &sink);
    pipe.Connected = true;
    trace.Connected = 1;
    sink.Pause();
    Check(!pipe.Recv.GetData(), "idle reliable pipe allocated a payload buffer");
    constexpr unsigned count = 256;
    const unsigned charge = Message::Charge(MaxMessage);
    unsigned moves = 0;
    std::uint64_t copied = 0;
    for (unsigned i = 0; i < count; ++i) {
        // Resize allocates before freeing. With no reader, a new base
        // means exactly the old unread prefix had to be copied.
        const auto base = reinterpret_cast<std::uintptr_t>(pipe.Recv.GetData());
        char* tail = pipe.ReserveMessage(MaxMessage);
        Check(tail != nullptr, "reliable burst reservation failed");
        if (i && base != reinterpret_cast<std::uintptr_t>(pipe.Recv.GetData())) {
            ++moves;
            copied += pipe.Recv.GetDataSize();
        }
        std::memset(tail, i, MaxMessage);
        Check(pipe.FinishMessage(MaxMessage, MaxMessage), "reliable burst commit failed");
        Check(pipe.InCount == i + 1 && state.Receiving == (i + 1) * charge,
              "reserved capacity counted as received data");
    }
    std::printf("Reliable burst: %u relocations, %llu copied bytes\n", moves,
                static_cast<unsigned long long>(copied));
    Check(moves <= 8 && copied <= count * MaxMessage, "reliable burst growth copied too much");
    state.DeliverMessages(pipe, UINT64_MAX);
    Check(trace.Messages.empty() && pipe.InCount == count, "paused burst escaped");
    sink.Resume();
    for (unsigned i = 0; i < count; i += DispatchBatch) {
        state.DeliverMessages(pipe, UINT64_MAX);
        Check(trace.Messages.size() == i + DispatchBatch
              && state.Receiving == (count - i - DispatchBatch) * charge, "burst batch or credit mismatch");
        for (unsigned j = i; j < i + DispatchBatch; ++j)
            Check(trace.Messages[j] == std::string(MaxMessage, static_cast<char>(j)), "burst order or data");
    }
    Check(!pipe.InCount && !pipe.Recv.GetDataSize(), "burst did not drain");
    pipe.Recv.Trim(MaxMessage);
    Check(!pipe.Recv.GetData(), "burst allocation retained after trim");
    Check(pipe.ReserveMessage(8) && !pipe.FinishMessage(8, 7) && !state.Receiving
          && !pipe.InCount && !pipe.Recv.GetDataSize(), "short receive leaked credit or bytes");
}

void VerifyPausedCredit(Peers peers) {
    using namespace Foundation::Udp;
    Listener listener;
    Listen(peers, listener);
    Trace tx, rx, tx2, rx2;
    Session sender(tx), live(rx), sender2(tx2), paused(rx2);
    Connect(peers, listener, sender, live);
    Connect(peers, listener, sender2, paused);
    auto& port = PipeOf(live).Port;
    auto& budget = port.Owner.Receiving;
    Check(!budget.load(), "receive budget already in use");
    const std::string large(MaxMessage, 'r');
    {
        // Isolated rings share the actual instance budget but are never
        // published to the worker. Fill them deterministically instead of
        // assuming 32 MiB of raw datagrams can cross a socket without loss.
        Endpoint raw(port.Owner, 0, Mode::Datagram, {});
        Pipe first(raw, {}, 0), second(raw, {}, 0);
        first.Pause();
        second.Pause();
        const auto from = Address(sender.LocalPort());
        for (auto* p : {&first, &second}) {
            while (p->Offer(from, large.data(), EndpointIo::MaxDatagram)) {}
        }
        constexpr unsigned charge = sizeof(Message) + EndpointIo::MaxDatagram;
        constexpr unsigned reserve = 16 * (sizeof(Message) + MaxMessage);
        Check(first.InCount == 256 && second.InCount == (MaxBytes - reserve) / charge - 256,
              "paused queue capacity or shared credit incorrect");
        const unsigned initial = budget.load();
        Check(initial <= MaxBytes - reserve && initial + charge > MaxBytes - reserve,
              "paused queue reserve accounting");
        // An empty queue can take one message, regardless of Pause. Even
        // an unpaused queue with no consumer cannot hoard the reserve.
        {
            Pipe active(raw, {}, 0);
            Check(active.Offer(from, large.data(), EndpointIo::MaxDatagram)
                  && !active.Offer(from, large.data(), EndpointIo::MaxDatagram)
                  && budget.load() == initial + charge && budget.load() <= MaxBytes,
                  "backlog consumed shared reserve or exceeded the instance limit");
        }
        Check(initial == budget.load(), "active credit not released");
        paused.Pause();
        Check(sender2.Send("first", 5) && sender2.Send(large.data(), MaxMessage), "reliable pressure send");
        Buffered(paused, 1);
        for (unsigned n = 1; n <= 3; ++n) {
            Check(sender.Send(large.data(), MaxMessage), "live send under pressure");
            peers.Wait([&] { return rx.Messages.size() == n; }, "active receive starved by paused queues");
            Check(rx.Messages.back() == large && PipeOf(paused).InCount == 1
                  && PipeOf(paused).Recv.GetDataSize() == 5 && rx2.Messages.empty(),
                  "active bytes or paused backpressure incorrect");
        }
    }
    Buffered(paused, 2);
    paused.Resume();
    Check(rx2.Messages.empty(), "credit recovery dispatched from resume");
    peers.Wait([&] { return rx2.Messages.size() >= 2; }, "credit recovery stalled");
    Check(rx2.Messages == std::vector<std::string>{"first", large} && !budget.load(),
          "backpressured reliable message or receive credit lost");
    Disconnect(peers, sender, live);
    Disconnect(peers, sender2, paused);
    listener.Release();
}

void VerifyReplacement(Peers peers) {
    Listener first, replacement;
    const auto port = Listen(peers, first);
    Trace ta, tb, tc, tx, ty, tz;
    Session a(ta), b(tb), c(tc), x(tx), y(ty), z(tz);
    Connect(peers, first, a, x);
    Connect(peers, first, b, y);
    std::string oversized(65537, 'x');
    Check(!a.Send(nullptr, 1) && !a.Send("", 0)
          && !a.Send(oversized.data(), static_cast<int>(oversized.size())), "invalid reliable payload accepted");
    y.Pause();
    std::string large(64 * 1024, 'x');
    for (size_t i = 0; i < large.size(); ++i) large[i] = static_cast<char>(i);
    auto source = large;
    Check(b.Send(source.data(), static_cast<int>(source.size())) && b.Send("tail", 4)
          && a.Send("a", 1), "parallel reliable sends");
    source.assign(source.size(), 'z');
    peers.Wait([&] { return !tx.Messages.empty(); }, "A blocked by paused B");
    Disconnect(peers, a, x);
    Check(tx.Messages == std::vector<std::string>{"a"} && ty.Messages.empty(), "paused or crossed delivery");
    y.Resume();
    peers.Wait([&] { return ty.Messages.size() >= 2; }, "resume B after A closed");
    Check(ty.Messages == std::vector<std::string>{large, "tail"}, "fragmentation, order or boundary");

    first.Release();
    first.Release();
    Check(!first._Accepter, "released listener still bound");
    Check(y.Send("old", 3), "old connection after release");
    peers.Wait([&] { return !tb.Messages.empty(); }, "release dropped old session");
    Listen(peers, replacement, port);
    Connect(peers, replacement, c, z);
    Check(b.Send("b", 1) && c.Send("c", 1) && z.Send("new", 3), "sends after hot replacement");
    peers.Wait([&] { return ty.Messages.size() >= 3 && !tz.Messages.empty() && !tc.Messages.empty(); },
               "old/new connection routing");
    Check(first.Calls == 2 && replacement.Calls == 1 && ty.Messages.back() == "b"
          && tb.Messages == std::vector<std::string>{"old"} && tc.Messages == std::vector<std::string>{"new"}
          && tz.Messages == std::vector<std::string>{"c"}, "replacement stole or crossed a connection");
    replacement.Release();
    Disconnect(peers, y, b);
    Disconnect(peers, c, z);
    CheckPortFree(peers, port);
}

void VerifyIdleReplacement(Peers peers) {
    Listener listeners[2];
    const auto port = Listen(peers, listeners[0]);
    Trace active, passive;
    Session client(active), accepted(passive);
    Connect(peers, listeners[0], client, accepted);
    Disconnect(peers, client, accepted);

    // No live session holds the port. Do not pump, wait or retry between
    // Release and Launch. Reuse both objects, including the failed contender.
    for (int i = 0; i < 17; ++i) {
        auto& current = listeners[i % 2];
        auto& next = listeners[(i + 1) % 2];
        const auto errors = next.BusyErrors;
        next.ExpectBusy = true;
        Check(!peers.Server.LaunchReliableUdpServer(&next, Loopback, port),
              "accepted duplicate listener on occupied port");
        next.ExpectBusy = false;
        Check(next.BusyErrors == errors + 1 && !next._Accepter && !next.LocalPort()
              && current._Accepter && current.LocalPort() == port, "duplicate bind changed listener");
        current.Release();
        Listen(peers, next, port);
        Check(!current._Accepter && !current.LocalPort(), "previous listener retained a binding");
    }
    Connect(peers, listeners[1], client, accepted);
    Check(client.Send("again", 5), "send on immediately rebound port");
    peers.Wait([&] { return !passive.Messages.empty(); }, "deliver after repeated listener changes");
    Disconnect(peers, accepted, client);
    Check(listeners[0].Calls == 1 && listeners[1].Calls == 1 && active.Connected == 2
          && passive.Messages == std::vector<std::string>{"again"}, "idle replacement routed to wrong owner");
    listeners[1].Release();
    CheckPortFree(peers, port);
}

void VerifyBackpressure(Peers peers) {
    Listener listener;
    const auto port = Listen(peers, listener);
    Trace outgoing, incoming;
    Session client(outgoing), accepted(incoming);
    Connect(peers, listener, client, accepted);
    accepted.Pause();
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    std::vector<std::string> queued;
    // Saturate without a pump. The worker may drain some sends, so check
    // exactly which messages succeeded instead of assuming a ring size.
    while (queued.size() < 4096) {
        const auto message = std::to_string(queued.size());
        if (!client.Send(message.data(), static_cast<int>(message.size()))) break;
        queued.push_back(message);
    }
    Check(!queued.empty() && queued.size() < 4096 && client.IsConnected(), "unbounded or fatal queue pressure");
    accepted.Resume();
    Check(incoming.Messages.empty(), "resume delivered backpressured messages synchronously");
    const auto drained = [&] {
        Check(std::chrono::steady_clock::now() < deadline, "reliable queue did not recover within two seconds");
        return incoming.Messages.size() >= queued.size();
    };
    peers.Wait(drained, "drain reliable queue");
    Check(client.Send("marker", 6), "reliable queue remained full after drain");
    queued.emplace_back("marker");
    peers.Wait(drained, "message after queue recovery");
    Disconnect(peers, client, accepted);
    Check(queued == incoming.Messages, "rejected send leaked or accepted messages lost order");
    listener.Release();
    CheckPortFree(peers, port);
}

void VerifyPending(Peers peers) {
    Listener first, replacement;
    const auto port = Listen(peers, first);
    Trace pendingTrace, freshTrace, acceptedTrace;
    Session pending(pendingTrace), fresh(freshTrace), accepted(acceptedTrace);
    Check(peers.Client.LaunchReliableUdper(&pending, Loopback, port), "launch before release");
    // The passive worker queues Ready before the active side connects. Only
    // pump the client until the listener has been removed and replaced.
    peers.Wait([&] { return pendingTrace.Connected; }, "client handshake without server pump", false);
    Check(!first.Calls, "passive callback outside update");
    first.Release();
    Listen(peers, replacement, port);
    peers.Wait([&] { return pendingTrace.Closed; }, "orphaned passive Ready not closed");
    Check(!first.Calls && !replacement.Calls && !pendingTrace.Failed, "retired Ready was reassigned");
    Connect(peers, replacement, fresh, accepted);
    Check(replacement.Calls == 1, "replacement did not accept fresh session");
    Disconnect(peers, fresh, accepted);
    replacement.Release();
    CheckPortFree(peers, port);
}

void VerifyCallbacks(Peers peers) {
    Listener listener;
    const auto port = Listen(peers, listener);
    for (auto action : {Session::CloseConnected, Session::CloseReceive, Session::DeleteConnected,
                        Session::DeleteReceive, Session::DeleteClosed}) {
        Trace clientTrace, target;
        Session client(clientTrace);
        listener.Next = new Session(target, action);
        auto* accepted = listener.Next;
        Check(peers.Client.LaunchReliableUdper(&client, Loopback, port), "launch callback case");
        peers.Wait([&] { return clientTrace.Connected; }, "connect before callback", false);
        if (action == Session::CloseReceive || action == Session::DeleteReceive) {
            peers.Wait([&] { return target.Connected; }, "connect before receive");
            Check(client.Send("one", 3) && client.Send("two", 3), "callback test send");
        } else if (action == Session::DeleteClosed) {
            peers.Wait([&] { return target.Connected; }, "connect before close");
            client.Shut();
        }
        peers.Wait([&] { return clientTrace.Closed && (target.Closed || target.Destroyed); },
                   "close or destroy in callback");
        const bool deleted = action == Session::DeleteConnected || action == Session::DeleteReceive
            || action == Session::DeleteClosed;
        Check(target.Destroyed == int(deleted) && target.Connected == 1 && !target.Failed
              && target.Closed == int(!deleted || action == Session::DeleteClosed), "callback terminal count");
        if (action == Session::CloseReceive || action == Session::DeleteReceive)
            Check(target.Messages == std::vector<std::string>{"one"}, "second receive after close/delete");
        if (!deleted) delete accepted;
    }
    listener.Release();
    CheckPortFree(peers, port);
}

// Route real datagrams through one stable endpoint. The server sees the same
// address after reconnect. The relay never parses a reliable transport header.
struct Relay final : Foundation::IUdper {
    UInt16 Server = 0;
    UInt16 Client = 0;
    bool Record = false;
    bool Drop = false;
    bool Closed = false;
    bool RepeatHello = true;
    bool CheckChallenge = true;
    std::string Challenge;
    std::vector<std::string> Saved;

    void OnReceive(const std::string& ip, UInt16 port, const void* data, int size) override {
        Check(Owner == std::this_thread::get_id() && ip == Loopback && size > 0, "relay endpoint");
        if (port == Server) {
            if (CheckChallenge) {
                if (Challenge.empty()) {
                    Challenge.assign(static_cast<const char*>(data), size);
                    return;
                }
                Check(Challenge == std::string(static_cast<const char*>(data), size),
                      "duplicate handshake generated incompatible challenges");
                CheckChallenge = false;
            }
            Check(Send(ip, Client, data, size), "relay to active endpoint");
        } else if (port == Client) {
            if (RepeatHello) {
                RepeatHello = false;
                Check(Send(ip, Server, data, size), "repeat initial handshake");
            }
            if (Record) Saved.emplace_back(static_cast<const char*>(data), size);
            if (Drop) return;
            Check(Send(ip, Server, data, size), "relay to passive endpoint");
            if (Record) Check(Send(ip, Server, data, size), "duplicate datagram");
        }
    }
    void OnClosed() override {
        Check(Owner == std::this_thread::get_id() && !_Pipe && !Closed, "relay terminal");
        Closed = true;
    }
};

void VerifyReplay(Peers peers) {
    Listener listener;
    Relay relay;
    relay.Server = Listen(peers, listener);
    Check(peers.Server.LaunchUdper(&relay, Loopback, 0), "start relay");
    const UInt16 port = relay.LocalPort();
    Trace activeTrace, oldTrace, freshTrace;
    Session client(activeTrace), old(oldTrace), fresh(freshTrace);
    auto dial = [&](Session& passive) {
        listener.Next = &passive;
        Check(peers.Client.LaunchReliableUdper(&client, Loopback, port), "dial via relay");
        relay.Client = client.LocalPort();
        peers.Wait([&] { return client.IsConnected() && passive.IsConnected(); }, "connect via relay");
        Check(passive.RemotePort() == port, "relay source changed");
    };
    dial(old);
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    relay.Record = relay.Drop = true;
    Check(client.Send("first", 5), "send during packet loss");
    peers.Wait([&] {
        Check(std::chrono::steady_clock::now() < deadline, "no client datagrams to drop");
        return !relay.Saved.empty();
    }, "send to relay");
    Check(oldTrace.Messages.empty(), "lost message bypassed relay");
    relay.Drop = false;
    Check(client.Send("second", 6), "send after loss");
    peers.Wait([&] {
        Check(std::chrono::steady_clock::now() < deadline, "reliable retransmission exceeded two seconds");
        return oldTrace.Messages.size() >= 2;
    }, "reliable retransmission");
    relay.Record = false;
    Disconnect(peers, client, old);
    Check(oldTrace.Messages == std::vector<std::string>{"first", "second"}, "loss, order or duplication");

    dial(fresh);
    for (const auto& packet : relay.Saved)
        Check(relay.Send(Loopback, relay.Server, packet.data(), static_cast<int>(packet.size())),
              "replay old datagram");
    Check(client.Send("fresh", 5), "send after reconnect");
    peers.Wait([&] { return !freshTrace.Messages.empty(); }, "reconnected delivery");
    Disconnect(peers, client, fresh);
    Check(listener.Calls == 2 && activeTrace.Connected == 2 && activeTrace.Closed == 2
          && freshTrace.Messages == std::vector<std::string>{"fresh"}, "retired packet reached new session");
    listener.Release();
    relay.Close();
    peers.Wait([&] { return relay.Closed; }, "close relay");
    CheckPortFree(peers, relay.Server);
}

void VerifyCallbackShutdown(Peers peers) {
    struct Sink final : Foundation::IUdper {
        Net* Network = nullptr;
        int Count = 0;
        bool Destroy = false;
        void OnReceive(const std::string&, UInt16, const void*, int) override {
            ++Count;
            if (Destroy) Foundation::Foundation::Destroy(Network);
            else Network->Release(&runtime);
        }
        void OnClosed() override { Check(false, "callback shutdown issued terminal"); }
    } sink;
    Datagram source;
    sink.Network = Foundation::Foundation::Start();
    Check(sink.Network->LaunchUdper(&sink, Loopback, 0) && peers.Client.LaunchUdper(&source, Loopback, 0),
          "callback shutdown setup");
    for (int i = 0; i < 2; ++i) Check(source.Send(Loopback, sink.LocalPort(), "x", 1), "shutdown send");
    Peers{peers.Client, *sink.Network}.Wait([&] { return sink.Count != 0; }, "callback shutdown receive");
    Check(sink.Count == 1 && !sink._Pipe, "callback shutdown continued dispatch or left binding");
    delete sink.Network;
    for (bool destroy : {false, true}) {
        sink.Count = 0;
        sink.Destroy = destroy;
        sink.Network = Foundation::Foundation::Start();
        Check(sink.Network->LaunchUdper(&sink, Loopback, 0), "resume shutdown setup");
        const auto port = sink.LocalPort();
        sink.Pause();
        for (int i = 1; i <= 2; ++i) {
            Check(source.Send(Loopback, port, "x", 1), "resume shutdown send");
            Buffered(sink, i);
        }
        sink.Resume();
        Check(sink._Pipe && !sink.Count, "resume shutdown ran outside Update");
        sink.Network->EarlyUpdate(&runtime);
        Check(!sink._Pipe && sink.Count == 1, "resume shutdown left bindings or callbacks");
        if (!destroy) delete sink.Network;
        CheckPortFree(peers, port);
    }
}

void VerifyShutdown(Peers peers) {
    Datagram sink;
    Check(peers.Server.LaunchUdper(&sink, Loopback, 0), "launch silent endpoint");
    Listener listener;
    Listen(peers, listener);
    Trace cancelled, active, passive, rebound;
    Session pending(cancelled), a(active), b(passive), c(rebound);
    Connect(peers, listener, a, b);
    Check(peers.Client.LaunchReliableUdper(&pending, Loopback, sink.LocalPort()), "pending handshake");
    pending.Close();
    pending.Close();
    peers.Wait([&] { return cancelled.Failed; }, "cancel before connected");
    Check(!pending._Pipe && !cancelled.Connected && !cancelled.Closed && cancelled.Failed == 1,
          "cancel before connected terminal");
    Connect(peers, listener, pending, c);
    Check(a.Send("live", 4) && pending.Send("retry", 5), "send after handshake cancellation");
    peers.Wait([&] { return !passive.Messages.empty() && !rebound.Messages.empty(); }, "cancel isolation");
    Disconnect(peers, a, b);
    Check(passive.Messages == std::vector<std::string>{"live"} && rebound.Messages.front() == "retry"
          && cancelled.Connected == 1 && listener.Calls == 2, "cancel damaged live or retried session");
    Check(pending.Send("pending", 7), "queue before shutdown");
    peers.Client.Release(&runtime);
    peers.Server.Release(&runtime);
    Check(!sink._Pipe && !sink.Closed && !listener._Accepter && !pending._Pipe && !c._Pipe
          && !cancelled.Closed && !rebound.Closed && rebound.Messages.size() == 1 && cancelled.Failed == 1,
          "shutdown did not detach silently");
}
}

int main() {
    auto* client = Foundation::Foundation::Start();
    auto* server = Foundation::Foundation::Start();
    Peers peers{*client, *server};
    VerifyPausedGrowth(*server);
    VerifyDatagrams(peers);
    VerifyDatagramResume(peers);
    VerifyReliableResume(peers);
    VerifyPausedCredit(peers);
    std::puts("PASS UDP binary and empty datagrams, endpoint identity and close");
    VerifyReplacement(peers);
    VerifyIdleReplacement(peers);
    VerifyBackpressure(peers);
    VerifyPending(peers);
    std::puts("PASS reliable UDP fragmentation, pause, backpressure, independent sessions and listener replacement");
    VerifyCallbacks(peers);
    std::puts("PASS reliable UDP callback close and destruction");
    VerifyReplay(peers);
    VerifyCallbackShutdown(peers);
    VerifyShutdown(peers);
    std::puts("PASS UDP loss, duplicates, replay across reconnect, cancellation and shutdown");
    delete client;
    delete server;
}
