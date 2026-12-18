#include "Net.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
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

    void OnReceive(const std::string& ip, UInt16 port, const void* bytes, int size) override {
        Check(Owner == std::this_thread::get_id() && _Pipe && !Closed, "UDP receive thread/lifetime");
        Check(ip == Loopback && port && size >= 0 && (!size || bytes), "UDP source or payload");
        Sender = port;
        Messages.emplace_back(size ? static_cast<const char*>(bytes) : "", size);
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
        T.Messages.emplace_back(static_cast<const char*>(data), size);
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
        void OnReceive(const std::string&, UInt16, const void*, int) override {
            ++Count;
            Network->Release(&runtime);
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
    VerifyDatagrams(peers);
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
