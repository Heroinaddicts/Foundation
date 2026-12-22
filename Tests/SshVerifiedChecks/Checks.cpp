#include "FoundationExport.h"

#include <charconv>
#include <chrono>
#include <cstdlib>
#include <deque>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <thread>

namespace {
    using namespace Foundation;
    using Error = eSshConnectError;
    using Event = ISshSession::eSshSessionEvent;
    enum class Probe { None, Bounded, Ordinary };
    using namespace std::chrono_literals;
    namespace fs = std::filesystem;

    void Require(bool condition, const std::string& what) {
        if (!condition) throw std::runtime_error(what);
    }

    template<class Predicate>
    void Wait(FoundationApi& api, Predicate done, const char* step) {
        const auto until = std::chrono::steady_clock::now() + 10s;
        while (!done() && std::chrono::steady_clock::now() < until) {
            api.Update();
            std::this_thread::sleep_for(1ms);
        }
        Require(done(), step);
    }

    // All callback targets live through ReleaseFoundation, even on failure.
    struct Reply {
        ISshSession* Session = nullptr;
        Error Code = Error::None;
        std::string Message, Output;
        int Completions = 0, Disconnects = 0, Receives = 0;
        bool Valid = true, CloseOnReceive = false;
        std::thread::id Owner = std::this_thread::get_id();

        ISshApi::fSshConnect Callback(Probe probe = Probe::None) {
            return [this, probe](bool ok, ISshSession* session, Error error, const std::string& message) {
                ++Completions;
                Session = session;
                Code = error;
                Message = message;
                Valid &= Owner == std::this_thread::get_id() && ok == (session != nullptr)
                    && ok == (error == Error::None);
                if (!ok || !session) return;

                session->RegisterEvent(Event::Disconnected, [this](ISshSession* source, const void*, std::uint32_t) {
                    Valid &= Owner == std::this_thread::get_id() && Session == source;
                    ++Disconnects;
                    Session = nullptr;
                });
                session->RegisterEvent(Event::Receive, [this](ISshSession* source, const void* data, std::uint32_t size) {
                    Valid &= Owner == std::this_thread::get_id() && Session == source && data && size;
                    ++Receives;
                    if (data) Output.append(static_cast<const char*>(data), size);
                    if (CloseOnReceive) source->Close();
                });
                if (probe != Probe::None) {
                    // Reenter Send before the channel driver resumes. No
                    // bytes can drain between these three requests.
                    constexpr auto limit = ISshVerifiedApi::MaxPendingSendBytes;
                    const std::string bytes(limit + 1, '#');
                    if (probe == Probe::Ordinary) {
                        Valid &= session->Send(bytes.data(), limit + 1);
                        session->Close();
                        return;
                    }
                    Valid &= !session->Send(bytes.data(), limit + 1);
                    Valid &= session->Send(bytes.data(), limit);
                    Valid &= !session->Send(bytes.data(), 1);
                }
            };
        }
    };

    std::uint16_t Port(std::string_view value) {
        std::uint16_t port = 0;
        auto result = std::from_chars(value.data(), value.data() + value.size(), port);
        Require(result.ec == std::errc() && result.ptr == value.data() + value.size() && port >= 1024,
            "Expected an ephemeral loopback port");
        return port;
    }

    void Check(FoundationApi& api, std::deque<Reply>& replies, int argc, char** argv) {
        auto* ssh = api.SshApi();
        auto* verified = dynamic_cast<ISshVerifiedApi*>(ssh);
        Require(verified && dynamic_cast<ISftpVerifiedApi*>(ssh), "Optional APIs not found");
        SshConnectOptions options;
        auto& host = options._Target;
        host._Host = "127.0.0.1";
        host._KnownHostsPath = "fixture_hosts";
        host._UserName = "fixture";
        host._Password = "unused";
        auto reject = [&](SshConnectOptions invalid) {
            auto& reply = replies.emplace_back();
            verified->ConnectSshVerified(invalid, {}, reply.Callback());
            Require(reply.Completions == 1 && reply.Valid && reply.Code == Error::InvalidOptions,
                "Invalid route should be rejected inline");
        };
        host._HostKeyPolicy = eSshHostKeyPolicy::AcceptNew;
        reject(options);
        host._HostKeyPolicy = eSshHostKeyPolicy::Strict;
        options._JumpHosts.push_back(host);
        auto& jump = options._JumpHosts.front();
        jump._HostKeyPolicy = eSshHostKeyPolicy::Insecure;
        reject(options);
        jump = host;
        jump._Host += ",other";
        reject(options);
        jump = host;
        host._KnownHostsPath.push_back('\0');
        reject(options);
        host._KnownHostsPath.pop_back();
        if (argc == 1) return;

        const char* secret = std::getenv("SSH_TEST_SECRET");
        Require(argc == 5 && secret && *secret && !fs::exists(host._KnownHostsPath),
            "Run through the private loopback fixture");
        host._Port = Port(argv[1]);
        jump._Port = Port(argv[2]);
        host._Password = jump._Password = secret;
        const std::string targetKey = std::string("1 ") + argv[3];
        const std::string jumpKey = std::string("0 ") + argv[4];
        const auto connect = [&](const SshConnectOptions& route, const std::string& key, Error expected,
                                 Probe probe = Probe::None) -> Reply& {
            auto& reply = replies.emplace_back();
            verified->ConnectSshVerified(route, key, reply.Callback(probe));
            Wait(api, [&] { return reply.Completions; }, "No SSH completion");
            Require(reply.Valid && reply.Code == expected, "Unexpected SSH result " + reply.Message);
            return reply;
        };

        SshConnectOptions direct = options;
        direct._JumpHosts.clear();
        auto replaced = direct;
        replaced._Target._KnownHostsPath = "fixture_changed";
        connect(replaced, std::string("0 ") + argv[3], Error::HostKeyRejected);
        auto& unknown = replies.emplace_back();
        ssh->Connect(direct, unknown.Callback());
        Wait(api, [&] { return unknown.Completions; }, "Missing ordinary SSH failure");
        Require(unknown.Code == Error::HostKeyRejected, "Ordinary strict SSH must reject unknown keys");
        Require(connect(options, {}, Error::HostKeyUnknown).Message == jumpKey, "Wrong jump challenge");
        connect(options, jumpKey + "x", Error::HostKeyRejected);
        Require(!fs::exists(host._KnownHostsPath), "Unconfirmed key was recorded");
        Require(connect(options, jumpKey, Error::HostKeyUnknown).Message == targetKey, "Wrong target challenge");
        auto& active = connect(options, targetKey, Error::None, Probe::Bounded);
        Wait(api, [&] { return active.Output == "ACK"; }, "Bounded queue did not drain");
        Require(active.Session && active.Session->ResizeTerminal(126, 39), "PTY resize declined");
        Wait(api, [&] { return active.Output == "ACK126x39\n"; }, "PTY dimensions not observed");
        std::cout << "Ordered jump and target verification, 8 MiB queue, PTY resize passed\n";

        auto bad = options;
        bad._Target._Password = "invalid";
        Require(connect(bad, {}, Error::AuthenticationFailed).Message.starts_with("1 "),
            "Failed authentication must name the target hop");
        connect(options, targetKey + "x", Error::HostKeyRejected);
        auto& unbounded = replies.emplace_back();
        ssh->Connect(direct, unbounded.Callback(Probe::Ordinary));
        Wait(api, [&] { return unbounded.Disconnects; }, "Ordinary close did not disconnect");
        Require(unbounded.Valid && unbounded.Disconnects == 1, "Ordinary write contract changed");
        auto& legacy = replies.emplace_back();
        ssh->Connect(direct, legacy.Callback());
        Wait(api, [&] { return legacy.Completions; }, "Ordinary SSH timed out");
        Require(active.Session && legacy.Session && legacy.Session != active.Session, "Sessions not independent");
        const std::string binary("a\0b", 3);
        Require(active.Session->Send(binary.data(), 3) && legacy.Session->Send("old", 3), "Send rejected");
        Wait(api, [&] { return active.Output == "ACK126x39\n" + binary && legacy.Output == "old"; },
            "Ordered binary echo mismatch");
        legacy.CloseOnReceive = true;
        const int receives = legacy.Receives;
        Require(legacy.Session && legacy.Session->Send("!", 1), "Legacy burst request failed");
        Wait(api, [&] { return legacy.Disconnects; }, "Close in receive did not disconnect");
        Require(active.Session && active.Session->Send("!", 1), "Burst request failed");
        Wait(api, [&] { return active.Disconnects; }, "No EOF after burst");
        Require(legacy.Receives == receives + 1 && legacy.Disconnects == 1, "Receive after reentrant Close");
        Require(active.Disconnects == 1 && active.Output == "ACK126x39\n" + binary + std::string(512 * 1024 + 1, 'Z'),
            "Buffered output truncated at EOF");
        std::cout << "Ordinary 8 MiB + 1 accepted, reentrant close, full tail before EOF passed\n";

        // Shutdown before the next update must cancel this pending callback once.
        auto& pending = replies.emplace_back();
        verified->ConnectSshVerified(direct, {}, pending.Callback());
        Require(!pending.Completions, "Expected a pending connect");
    }
}

int main(int argc, char** argv) {
    std::deque<Reply> replies;
    auto* api = CreateFoundation();
    try {
        Require(api && api->Initialize(0, nullptr) && api->Launch(), "Foundation launch failed");
        Check(*api, replies, argc, argv);
        ReleaseFoundation(api);
        api = nullptr;
        for (const auto& reply : replies) {
            Require(reply.Valid && reply.Completions == 1 && !reply.Session, "Callback lifetime violation");
        }
        if (argc > 1) Require(replies.back().Code == Error::Cancelled, "Missing shutdown cancellation");
        return 0;
    }
    catch (const std::exception& failure) {
        std::cerr << failure.what() << '\n';
        ReleaseFoundation(api);
        return 1;
    }
}
