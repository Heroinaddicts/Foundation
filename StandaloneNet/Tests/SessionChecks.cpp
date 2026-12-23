#include <Foundation/StandaloneNet.h>

#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <map>
#include <new>
#include <string>
#include <thread>
#include <vector>

namespace {
    using namespace Foundation;
    using Policy = eReliableUdpSessionPolicy;
    using namespace std::chrono_literals;
    constexpr char Local[] = "127.0.0.1";
    const auto Owner = std::this_thread::get_id();

    void Check(bool result, const char* reason) {
        if (result) return;
        std::fprintf(stderr, "FAIL: %s\n", reason);
        std::exit(1);
    }

    void VerifyDefaultOnlyApi() {
        // An implementation of the original virtual contract cannot silently
        // substitute its fixed listener when asked for dynamic admission.
        struct DefaultOnly final : INetApi {
            int Calls = 0;
            bool LaunchTcpSession(ITcpSession*, const std::string&, UInt16, int) override { return false; }
            bool LaunchTcpServer(ITcpServer*, const std::string&, UInt16, int) override { return false; }
            bool LaunchUdper(IUdper*, const std::string&, UInt16) override { return false; }
            bool LaunchReliableUdper(IReliableUdper*, const std::string&, UInt16) override { return false; }
            bool LaunchReliableUdpServer(IReliableUdpServer*, const std::string&, UInt16) override {
                ++Calls;
                return true;
            }
        } original;
        INetApi& api = original;
        Check(api.LaunchReliableUdpServer(nullptr, Local, 0, Policy::Fixed)
              && !api.LaunchReliableUdpServer(nullptr, Local, 0, Policy::Dynamic)
              && original.Calls == 1, "unsupported policy fell back to fixed");
    }

    struct Peer final : IReliableUdper {
        int Connected = 0, Disconnected = 0, Failed = 0;
        std::vector<std::string> Messages;

        void OnConnected() override {
            Check(std::this_thread::get_id() == Owner && IsConnected() && !Connected, "connection callback");
            ++Connected;
        }
        void OnConnectFailed() override {
            Check(std::this_thread::get_id() == Owner && !_Pipe && !Connected && !Failed, "failure callback");
            ++Failed;
        }
        void OnDisconnected() override {
            Check(std::this_thread::get_id() == Owner && !_Pipe && Connected && !Disconnected, "disconnect callback");
            ++Disconnected;
        }
        void OnReceive(const void* data, int size) override {
            Check(std::this_thread::get_id() == Owner && IsConnected() && Connected && !Disconnected, "receive callback");
            Messages.emplace_back(static_cast<const char*>(data), size);
        }
    };

    struct Listener final : IReliableUdpServer {
        std::deque<Peer> Accepted;
        std::map<UInt16, Peer*> ByPort;
        int Errors = 0, Rejected = 0;
        bool Reject = false, ReleaseOnAccept = false, FailAllocation = false;
        Peer* OnMallocReliableUdper(const std::string& ip, UInt16 port) override {
            Check(std::this_thread::get_id() == Owner && _Accepter && ip == Local && port, "factory");
            if (FailAllocation) throw std::bad_alloc();
            if (Reject) { ++Rejected; return nullptr; }
            auto& old = ByPort[port];
            Check(!old || !old->_Pipe, "duplicate live peer");
            old = &Accepted.emplace_back();
            if (ReleaseOnAccept) Release();
            return old;
        }
        void OnError(IReliableUdper* p) override {
            Check(!p && !_Accepter && !LocalPort(), "bind failure did not detach");
            ++Errors;
        }
        void OnRelease() override { Check(false, "unexpected listener release"); }
        size_t Live() const {
            size_t count = 0;
            for (const auto& p : Accepted) if (p.IsConnected()) ++count;
            return count;
        }
    };

    struct Pair {
        Peer* Active;
        Peer* Passive;
    };

    struct Network {
        // Each active endpoint consumes its own socket. Split them across
        // instances without changing the normal 128-endpoint limit.
        std::deque<Peer> Outgoing;
        std::array<StandaloneNet, 10> Clients;
        StandaloneNet Server;
        Network() {
            Check(Server.Start(), "start server");
            for (auto& client : Clients) Check(client.Start(), "start client");
        }

        template<class Ready>
        void Wait(Ready ready, const char* reason, bool updateServer = true) {
            const auto deadline = std::chrono::steady_clock::now() + 12s;
            while (!ready()) {
                Check(std::chrono::steady_clock::now() < deadline, reason);
                if (updateServer) Server.Update();
                for (auto& client : Clients) client.Update();
                std::this_thread::yield();
            }
        }

        Peer& Dial(const Listener& listener) {
            auto& net = Clients[Outgoing.size() % Clients.size()];
            auto& p = Outgoing.emplace_back();
            Check(net.Api()->LaunchReliableUdper(&p, Local, listener.LocalPort()), "launch active endpoint");
            return p;
        }

        Pair Connect(Listener& listener, size_t count = 1) {
            const size_t initial = listener.Live();
            const size_t start = Outgoing.size();
            // Exercise the session policy independently of transient handshake
            // and pending-accept capacity. All earlier batches remain alive.
            for (size_t launched = 0; launched < count;) {
                const size_t first = launched;
                while (launched < count && launched - first < 24) {
                    Dial(listener);
                    ++launched;
                }
                Wait([&] {
                    for (size_t i = first; i < launched; ++i) {
                        const auto& p = Outgoing[start + i];
                        if (p.Failed || p.Disconnected) {
                            std::fprintf(stderr, "listener=%u live=%zu requested=%zu index=%zu\n",
                                         unsigned(listener.LocalPort()), listener.Live(), count, i);
                            Check(false, "connection rejected before requested population");
                        }
                        if (!p.IsConnected()) return false;
                    }
                    return listener.Live() == initial + launched;
                }, "passive population timeout");
            }
            auto& p = Outgoing.back();
            auto* match = listener.ByPort.at(p.LocalPort());
            Check(match->IsConnected() && match->RemotePort() == p.LocalPort(), "peer mapping");
            return {&p, match};
        }

        void Disconnect(Pair pair) {
            pair.Active->Close();
            Wait([&] { return pair.Active->Disconnected && pair.Passive->Disconnected; }, "disconnect pair");
        }
    };

    void VerifyPendingLimit() {
        Listener pending, replacement;
        Network net;
        auto& api = *net.Server.Api();
        Check(api.LaunchReliableUdpServer(&pending, Local, 0, Policy::Dynamic), "pending listener");
        const auto port = pending.LocalPort();
        // Only drive active endpoints. The worker can complete the handshake
        // and enqueue a pipe but the factory cannot release any pending slots.
        for (int n = 0; n < 128; ++n) {
            auto& peer = net.Dial(pending);
            net.Wait([&] { return peer.Connected; }, "pending queue filled too soon", false);
        }
        auto& overflow = net.Dial(pending);
        net.Wait([&] { return overflow.Failed || overflow.Connected; }, "pending limit timeout", false);
        Check(overflow.Failed && pending.Accepted.empty(), "pending limit or factory thread changed");
        pending.Release();
        Check(api.LaunchReliableUdpServer(&replacement, Local, port, Policy::Fixed),
              "replace pending listener");
        net.Wait([&] {
            for (auto& peer : net.Outgoing) if (peer._Pipe) return false;
            return true;
        }, "retiring pending pipes");
        Check(pending.Accepted.empty() && replacement.Accepted.empty(), "pending session crossed generations");

        replacement.ReleaseOnAccept = true;
        auto& released = net.Dial(replacement);
        net.Wait([&] { return released.Disconnected || released.Failed; }, "release in factory");
        Check(!replacement._Accepter && replacement.Accepted.size() == 1
              && !replacement.Accepted.front()._Pipe && !replacement.Accepted.front().Connected,
              "released factory bound a new target");
        Check(api.LaunchReliableUdpServer(&pending, Local, 0, Policy::Dynamic), "dynamic relaunch");
        net.Disconnect(net.Connect(pending));
        std::puts("PASS bounded pending queue, release before and during acceptance, relaunch");
    }

    void VerifyFlow(Network& net, Pair p) {
        p.Passive->Pause();
        std::vector<std::string> expected;
        while (expected.size() < 4096) {
            auto message = std::to_string(expected.size());
            if (!p.Active->Send(message.data(), static_cast<int>(message.size()))) break;
            expected.push_back(message);
        }
        Check(!expected.empty() && expected.size() < 4096 && p.Active->IsConnected(), "unbounded send");
        Check(p.Passive->Send("reply", 5), "paused send");
        net.Wait([&] { return !p.Active->Messages.empty(); }, "paused reply timeout");
        Check(p.Active->Messages.front() == "reply" && p.Passive->Messages.empty(), "paused directions");
        p.Passive->Resume();
        Check(p.Passive->Messages.empty(), "passive resume ran outside Update");
        net.Wait([&] { return p.Passive->Messages.size() >= expected.size(); }, "ordered drain timeout");
        Check(p.Passive->Messages == expected, "missing or reordered reliable messages");
    }

    void VerifyPolicies() {
        Listener dynamic, second, fixed, otherFixed, replacement, invalid;
        Network net;
        auto& api = *net.Server.Api();
        Check(!api.LaunchReliableUdpServer(&invalid, Local, 0, static_cast<Policy>(77))
              && !invalid._Accepter && !invalid.Errors, "unknown policy accepted");
        Check(api.LaunchReliableUdpServer(&dynamic, Local, 0, Policy::Dynamic), "dynamic listener");
        Check(!api.LaunchReliableUdpServer(&invalid, Local, dynamic.LocalPort(), Policy::Dynamic)
              && invalid.Errors == 1, "conflicting dynamic listener");
        const auto last = net.Connect(dynamic, 513);
        Check(dynamic.Live() == 513, "single dynamic listener stopped at 512");
        VerifyFlow(net, last);
        std::puts("PASS single listener 513, ordered bidirectional traffic and backpressure");

        Check(api.LaunchReliableUdpServer(&second, Local, 0, Policy::Dynamic), "second dynamic listener");
        net.Connect(second, 12);
        Check(api.LaunchReliableUdpServer(&fixed, Local, 0), "default listener");
        Check(api.LaunchReliableUdpServer(&otherFixed, Local, 0, Policy::Fixed), "explicit fixed listener");
        const auto old = net.Connect(fixed, 256);
        net.Connect(otherFixed, 256);
        Check(dynamic.Live() == 513 && second.Live() == 12 && fixed.Live() + otherFixed.Live() == 512,
              "dynamic sessions consumed fixed credit");
        std::puts("PASS one Net, 525 dynamic and 512 fixed passive sessions alive simultaneously");

        const auto port = dynamic.LocalPort();
        dynamic.Release();
        Check(api.LaunchReliableUdpServer(&replacement, Local, port), "replace dynamic with fixed");
        net.Disconnect(last);
        auto& overflow = net.Dial(replacement);
        const auto live = net.Connect(second);
        net.Wait([&] { return overflow.Failed; }, "fixed quota did not reject session 513");
        Check(!overflow._Pipe && !replacement.Live() && second.Live() == 13, "quota crossed generations");
        net.Disconnect(old);
        auto rejoined = net.Connect(replacement);
        Check(replacement.Live() == 1 && fixed.Live() + otherFixed.Live() == 511, "fixed credit leak");
        net.Disconnect(rejoined);
        replacement.Reject = true;
        auto& rejected = net.Dial(replacement);
        net.Wait([&] { return rejected.Disconnected || rejected.Failed; }, "factory rejection timeout");
        Check(replacement.Rejected == 1 && !replacement.Live(), "factory rejection leaked a session");
        replacement.Reject = false;
        // Only one fixed slot is free. Throw after the worker has published
        // the pipe and verify that the next admission gets that slot back.
        replacement.FailAllocation = true;
        auto& allocation = net.Dial(replacement);
        bool caught = false;
        try {
            net.Wait([&] { return allocation.Disconnected || allocation.Failed; }, "factory allocation timeout");
        } catch (const std::bad_alloc&) {
            caught = true;
        }
        replacement.FailAllocation = false;
        Check(caught, "factory allocation error not propagated");
        net.Wait([&] { return allocation.Disconnected || allocation.Failed; }, "failed allocation not closed");
        net.Connect(replacement);
        net.Disconnect(live);
        VerifyFlow(net, net.Connect(second));
        Check(dynamic.Live() == 512 && second.Live() == 13 && replacement.Live() == 1,
              "rejoin changed unrelated sessions");
        std::puts("PASS fixed overflow, listener replacement, failed accept, credit recovery and dynamic rejoin");

        net.Server.Close();
        for (auto* listener : {&dynamic, &second, &fixed, &otherFixed, &replacement}) {
            Check(!listener->_Accepter && !listener->Live(), "server shutdown retained bindings");
            for (const auto& p : listener->Accepted) Check(!p._Pipe, "server retained pipe");
        }
        for (auto& client : net.Clients) client.Close();
        for (const auto& p : net.Outgoing) Check(!p._Pipe, "active shutdown retained pipe");
    }
}

int main() {
    VerifyDefaultOnlyApi();
    VerifyPolicies();
    VerifyPendingLimit();
    std::puts("ReliableUdpSessionChecks passed");
}
