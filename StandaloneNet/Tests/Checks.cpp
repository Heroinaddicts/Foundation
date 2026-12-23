#include <Foundation/StandaloneNet.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>
#if defined(_WIN32)
#include <winsock2.h>
#else
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#if defined(__linux__)
#include <sys/resource.h>
#endif

namespace {
    using namespace Foundation;
    using namespace std::chrono_literals;
    const auto Owner = std::this_thread::get_id();

    [[noreturn]] void Fail(const char* test, int line) {
        std::fprintf(stderr, "StandaloneNetChecks line %d: %s\n", line, test);
        std::exit(1);
    }
#define CHECK(test) do { if (!(test)) Fail(#test, __LINE__); } while (false)

    struct Peer final : IReliableUdper {
        int Connected = 0, Disconnected = 0;
        const char* Destination = nullptr;
        std::vector<std::string> Messages;
        StandaloneNet* Stop = nullptr;
        void OnConnected() override {
            CHECK(std::this_thread::get_id() == Owner && IsConnected());
            ++Connected;
        }
        void OnConnectFailed() override {
            std::fprintf(stderr, "Handshake failed for %s (connected=%d, disconnected=%d)\n",
                         Destination ? Destination : "unknown peer", Connected, Disconnected);
            Fail("connection failed", __LINE__);
        }
        void OnDisconnected() override {
            CHECK(std::this_thread::get_id() == Owner);
            ++Disconnected;
        }
        void OnReceive(const void* data, int size) override {
            CHECK(std::this_thread::get_id() == Owner && IsConnected());
            Messages.emplace_back(static_cast<const char*>(data), size);
            if (Stop) {
                Stop->Update();
                Stop->Close();
                CHECK(!Stop->Api() && !Send("x", 1));
            }
        }
    };

    struct Listener final : IReliableUdpServer {
        Peer Accepted[2];
        int Count = 0, Errors = 0;
        IReliableUdper* OnMallocReliableUdper(const std::string&, UInt16) override {
            CHECK(std::this_thread::get_id() == Owner && Count < 2);
            return &Accepted[Count++];
        }
        void OnError(IReliableUdper* session) override {
            CHECK(std::this_thread::get_id() == Owner && !session);
            ++Errors;
        }
        void OnRelease() override { Fail("unexpected listener release", __LINE__); }
    };

    template<class Predicate>
    void Pump(StandaloneNet& server, StandaloneNet& clients, Predicate done) {
        const auto end = std::chrono::steady_clock::now() + 8s;
        while (!done()) {
            CHECK(std::chrono::steady_clock::now() < end);
            server.Update();
            clients.Update();
            std::this_thread::sleep_for(1ms);
        }
    }

    void CheckLifecycle() {
        static_assert(!std::is_copy_constructible_v<StandaloneNet>);
        Listener listener, competing;
        Peer peer;
        StandaloneNet owner;
        CHECK(!owner.Api());
        owner.Update();
        owner.Close();
#if defined(__linux__)
        // Deny creation of epoll descriptors in this test process only.
        rlimit old{};
        CHECK(!getrlimit(RLIMIT_NOFILE, &old));
        rlimit limited{0, old.rlim_max};
        CHECK(!setrlimit(RLIMIT_NOFILE, &limited));
        const bool started = owner.Start();
        CHECK(!setrlimit(RLIMIT_NOFILE, &old));
        CHECK(!started && !owner.Api());
#endif
        CHECK(owner.Start());
        auto* api = owner.Api();
        CHECK(api && owner.Start() && owner.Api() == api);
        CHECK(!api->LaunchReliableUdper(&peer, "127.0.0.1", 0) && !peer._Pipe);
        CHECK(!api->LaunchReliableUdpServer(&listener, "invalid", 0));
        CHECK(!listener._Accepter && listener.Errors == 1);
        UInt16 port = 0;
        {
            StandaloneNet other;
            CHECK(other.Start() && other.Api() != api);
            CHECK(other.Api()->LaunchReliableUdpServer(&listener, "127.0.0.1", 0));
            port = listener.LocalPort();
            CHECK(port && !api->LaunchReliableUdpServer(&competing, "127.0.0.1", port));
            CHECK(!competing._Accepter && competing.Errors == 1);
        }
        CHECK(!listener._Accepter && api->LaunchReliableUdpServer(&listener, "127.0.0.1", port));
        owner.Close();
        owner.Close();
        CHECK(!listener._Accepter && !owner.Api());
        CHECK(owner.Start() && owner.Api()->LaunchReliableUdpServer(&listener, "127.0.0.1", port));
    }

    // TCP has no public listener port query. Ask the OS for a free TCP
    // port instead of assuming the UDP ephemeral range is also usable.
    UInt16 FreeTcpPort() {
        const auto fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
#if defined(_WIN32)
        CHECK(fd != INVALID_SOCKET);
        int length = sizeof(sockaddr_in);
#else
        CHECK(fd != -1);
        socklen_t length = sizeof(sockaddr_in);
#endif
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        auto* name = reinterpret_cast<sockaddr*>(&address);
        CHECK(!bind(fd, name, length) && !getsockname(fd, name, &length));
#if defined(_WIN32)
        CHECK(!closesocket(fd));
#else
        CHECK(!close(fd));
#endif
        return ntohs(address.sin_port);
    }

    void CheckOtherTransports() {
        struct Datagram final : IUdper {
            std::string Value;
            void OnReceive(const std::string& ip, UInt16, const void* data, int size) override {
                CHECK(std::this_thread::get_id() == Owner && ip == "127.0.0.1");
                Value.assign(static_cast<const char*>(data), size);
            }
        } sender, receiver;
        struct Stream final : ITcpSession {
            bool Connected = false;
            std::string Value;
            void OnConnected() override {
                CHECK(std::this_thread::get_id() == Owner);
                Connected = true;
            }
            int OnReceive(const void* data, int size) override {
                CHECK(std::this_thread::get_id() == Owner);
                Value.append(static_cast<const char*>(data), size);
                return size;
            }
        } client;
        struct Acceptor final : ITcpServer {
            Stream Session;
            ITcpSession* OnMallocTcpSession(const std::string&, UInt16) override {
                CHECK(std::this_thread::get_id() == Owner);
                return &Session;
            }
            void OnError(ITcpSession*) override { CHECK(std::this_thread::get_id() == Owner); }
            void OnRelease() override { Fail("unexpected TCP release", __LINE__); }
        } listener;
        StandaloneNet a, b;
        CHECK(a.Start() && b.Start());
        CHECK(a.Api()->LaunchUdper(&sender, "127.0.0.1", 0));
        CHECK(b.Api()->LaunchUdper(&receiver, "127.0.0.1", 0));
        CHECK(sender.Send("127.0.0.1", receiver.LocalPort(), "udp", 3));
        UInt16 port = 0;
        for (int i = 0; i < 4; ++i) {
            port = FreeTcpPort();
            if (b.Api()->LaunchTcpServer(&listener, "127.0.0.1", port, 4096)) break;
        }
        CHECK(listener._Accepter && port);
        CHECK(a.Api()->LaunchTcpSession(&client, "127.0.0.1", port, 4096));
        Pump(a, b, [&] { return receiver.Value == "udp" && client.Connected && listener.Session.Connected; });
        client.Send("tcp", 3);
        Pump(a, b, [&] { return listener.Session.Value == "tcp"; });
        b.Close();
        a.Close();
        CHECK(!client._Pipe && !listener.Session._Pipe && !listener._Accepter && !sender._Pipe && !receiver._Pipe);
    }

    void CheckMessages(const char* listen, const char* second) {
        Listener listener;
        Peer a, b;
        StandaloneNet server, clients;
        CHECK(server.Start() && clients.Start());
        CHECK(server.Api()->LaunchReliableUdpServer(&listener, listen, 0));
        const auto port = listener.LocalPort();
        a.Destination = "127.0.0.1";
        b.Destination = second;
        std::fprintf(stderr, "Handshake listener=%s:%u peers=%s,%s\n", listen, unsigned(port),
                     a.Destination, b.Destination);
        CHECK(clients.Api()->LaunchReliableUdper(&a, "127.0.0.1", port));
        CHECK(clients.Api()->LaunchReliableUdper(&b, second, port));
        std::this_thread::sleep_for(25ms);
        CHECK(!listener.Count && !a.Connected && !b.Connected);
        Pump(server, clients, [&] { return a.Connected && b.Connected && listener.Count == 2; });
        CHECK(a.Connected == 1 && b.Connected == 1 && a.RemoteIp() == "127.0.0.1" && b.RemoteIp() == second);
        auto& first = listener.Accepted[0].RemotePort() == a.LocalPort() ? listener.Accepted[0] : listener.Accepted[1];
        auto& other = &first == &listener.Accepted[0] ? listener.Accepted[1] : listener.Accepted[0];
        CHECK(first.RemotePort() == a.LocalPort() && other.RemotePort() == b.LocalPort());
        CHECK(first.Connected == 1 && other.Connected == 1);
        listener.Release();
        CHECK(!listener._Accepter && first.IsConnected() && other.IsConnected());
        std::string expected(65536, '\0');
        for (size_t i = 0; i < expected.size(); ++i) expected[i] = static_cast<char>(i);
        std::string scratch = expected;
        CHECK(!b.Send(nullptr, 0) && !b.Send(scratch.data(), 65537));
        CHECK(b.Send(scratch.data(), 65536) && b.Send("end", 3) && a.Send("a", 1));
        scratch.assign(65536, 'x');
        Pump(server, clients, [&] { return first.Messages.size() == 1 && other.Messages.size() == 2; });
        CHECK(first.Messages.front() == "a" && other.Messages.front() == expected && other.Messages.back() == "end");
        CHECK(other.Send(expected.data(), 65536) && first.Send("ok", 2));
        Pump(server, clients, [&] { return a.Messages.size() == 1 && b.Messages.size() == 1; });
        CHECK(b.Messages.front() == expected && a.Messages.front() == "ok");
        other.Stop = &server;
        CHECK(b.Send("close", 5) && b.Send("skip", 4));
        Pump(server, clients, [&] { return !server.Api(); });
        CHECK(!first._Pipe && !other._Pipe && other.Messages.size() == 3 && other.Messages.back() == "close");
        CHECK(!first.Disconnected && !other.Disconnected && clients.Api());
        // Instance shutdown must not turn a healthy local close into a
        // ten-second inactivity timeout on a still-running remote instance.
        Pump(server, clients, [&] { return a.Disconnected && b.Disconnected; });
        CHECK(a.Disconnected == 1 && b.Disconnected == 1 && !a._Pipe && !b._Pipe);
        clients.Close();
        CHECK(!a._Pipe && !b._Pipe && !clients.Api());
        CHECK(server.Start() && server.Api()->LaunchReliableUdpServer(&listener, listen, port));
    }
    void CheckExternalResume() {
        struct Receiver final : IUdper {
            StandaloneNet* Host = nullptr;
            int Calls = 0;
            bool Destroy = false, Throw = false;
            void OnReceive(const std::string&, UInt16, const void* data, int size) override {
                CHECK(++Calls == 1 && std::this_thread::get_id() == Owner);
                Host->Update();
                if (Destroy) {
                    delete Host;
                    Host = nullptr;
                } else {
                    Host->Close();
                    CHECK(!Host->Api() && Host->Start());
                }
                // The old host is gone or replaced, but our message survives.
                CHECK(_Pipe && !Send("127.0.0.1", LocalPort(), "x", 1));
                CHECK(size == 4 && std::string(static_cast<const char*>(data), size) == "stop");
                if (Throw) throw std::runtime_error("stop during update");
            }
            void OnClosed() override { Fail("terminal after owner teardown", __LINE__); }
        };
        struct Source final : IUdper {
            void OnReceive(const std::string&, UInt16, const void*, int) override {}
        } source;
        StandaloneNet sender;
        CHECK(sender.Start() && sender.Api()->LaunchUdper(&source, "127.0.0.1", 0));
        for (bool destroy : {false, true}) for (bool throwing : {false, true}) {
            Receiver receiver;
            receiver.Host = new StandaloneNet;
            receiver.Destroy = destroy;
            receiver.Throw = throwing;
            CHECK(receiver.Host->Start() && receiver.Host->Api()->LaunchUdper(&receiver, "127.0.0.1", 0));
            const auto port = receiver.LocalPort();
            receiver.Pause();
            CHECK(source.Send("127.0.0.1", port, "stop", 4));
            const auto end = std::chrono::steady_clock::now() + 5s;
            bool caught = false;
            receiver.Resume();
            receiver.Resume();
            CHECK(!receiver.Calls && receiver.Host && receiver.Host->Api());
            while (!receiver.Calls) {
                CHECK(std::chrono::steady_clock::now() < end);
                try { receiver.Host->Update(); } catch (const std::runtime_error&) { caught = true; }
                std::this_thread::yield();
            }
            CHECK(caught == throwing && receiver.Calls == 1 && !receiver._Pipe);
            auto& next = destroy ? sender : *receiver.Host;
            CHECK(next.Api() && next.Api()->LaunchUdper(&receiver, "127.0.0.1", port));
            delete receiver.Host;
            receiver.Host = nullptr;
        }
    }

    void CheckClientShutdown() {
        Listener listener;
        Peer client;
        StandaloneNet server, owner;
        CHECK(server.Start() && owner.Start());
        CHECK(server.Api()->LaunchReliableUdpServer(&listener, "0.0.0.0", 0));
        client.Destination = "127.0.0.1";
        std::fprintf(stderr, "Shutdown handshake listener=0.0.0.0:%u peer=%s\n",
                     unsigned(listener.LocalPort()), client.Destination);
        CHECK(owner.Api()->LaunchReliableUdper(&client, "127.0.0.1", listener.LocalPort()));
        auto& accepted = listener.Accepted[0];
        Pump(server, owner, [&] { return accepted.Connected && client.Connected; });
        client.Close();
        CHECK(!client.Send("late", 4));
        owner.Close();
        CHECK(!client._Pipe && !client.Disconnected);
        Pump(server, owner, [&] { return accepted.Disconnected; });
        server.Update();
        CHECK(!accepted._Pipe && accepted.Disconnected == 1 && listener._Accepter);
    }
}

int main() {
    CheckLifecycle();
    CheckOtherTransports();
    CheckExternalResume();
    std::puts("PASS lifecycle, TCP, UDP and external Resume ownership");
    CheckClientShutdown();
    std::puts("PASS client shutdown");
    CheckMessages("127.0.0.1", "127.0.0.1");
    std::puts("PASS loopback reliable messages");
#if defined(_WIN32) || defined(__linux__)
    CheckMessages("0.0.0.0", "127.0.0.2");
#if defined(_WIN32)
    // A new loopback alias on every run avoids a warm Windows route hiding
    // a failed source selection. Keep the exact source address assertions.
    const unsigned id = static_cast<unsigned>(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto alias = "127." + std::to_string(1 + (id >> 16) % 254) + "."
        + std::to_string((id >> 8) % 256) + "." + std::to_string(1 + id % 254);
    CheckMessages("0.0.0.0", alias.c_str());
#endif
#endif
    std::puts("StandaloneNetChecks passed");
}
