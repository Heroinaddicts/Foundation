// Run only against an isolated loopback SFTP fixture (see Tests/README.md).
#include "FoundationExport.h"
#include "SafeSystem.hpp"

#include <charconv>
#include <chrono>
#include <iostream>
#include <thread>

namespace {
    using namespace Foundation;
    using Error = eSftpTransferError;
    namespace fs = std::filesystem;

    // All callback targets outlive ReleaseFoundation, including on timeout.
    struct State {
        ISftpSession* Session = nullptr;
        bool Connected = false;
        int Completions = 0;
        int Disconnects = 0;
        bool Unexpected = false;
        Error LastError = Error::None;
        SftpDirectoryResult LastResult;
    };

    template<class Predicate>
    bool Pump(FoundationApi& api, Predicate done) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
        while (!done() && std::chrono::steady_clock::now() < deadline) {
            api.Update();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return done();
    }

    bool ProbePresent(const fs::path& root) {
        for (const auto& entry : fs::directory_iterator(root)) {
            if (entry.path().filename().u8string().starts_with(u8".gamesprout-write-")) {
                return true;
            }
        }
        return false;
    }

    int Check(FoundationApi& api, State& state, const SshConnectOptions& options, const fs::path& root) {
        auto* verified = dynamic_cast<ISftpVerifiedApi*>(api.SshApi());
        if (!verified || !fs::is_regular_file(root / "regular") || ProbePresent(root)) {
            return 3;
        }
        verified->ConnectSftpVerified(options, {},
            [&state](bool ok, ISftpSession* session, eSshConnectError, const std::string& message) {
                if (!ok) {
                    std::cerr << message << '\n';
                }
                state.Connected = true;
                state.Session = session;
            });
        if (!Pump(api, [&] { return state.Connected; }) || !state.Session) {
            return 4;
        }

        auto& session = *state.Session;
        session.RegisterEvent(ISftpSession::eSftpSessionEvent::Disconnected,
            [&state](ISftpSession*) {
                state.Session = nullptr;
                ++state.Disconnects;
            });
        const ISftpSession::fSftpDirectoryComplete complete =
            [&state](ISftpSession* source, bool ok, Error error,
                const SftpDirectoryResult& result, const std::string& message) {
                if (source != state.Session || ok != (error == Error::None) || (!ok && message.empty())) {
                    state.Unexpected = true;
                }
                ++state.Completions;
                state.LastResult = result;
                state.LastError = error;
            };
        if (session.ListDirectories("", complete)
            || session.MakeDirectory(std::string("a\0b", 3), complete)
            || session.CheckDirectory("\xc0\x80", complete)
            || session.CheckDirectory("/", {})) {
            return 5;
        }

        // Chain another operation within a callback. Reject same-slot work
        // without issuing a second request or retaining a second callback.
        if (!session.CheckDirectory("/missing", [&state, complete](ISftpSession* source, bool ok,
            Error error, const SftpDirectoryResult& result, const std::string& message) {
                complete(source, ok, error, result, message);
                if (error != Error::NotFound || result._Exists
                    || !source->CheckDirectory("/regular", complete)) {
                    state.Unexpected = true;
                }
            })
            || session.ListDirectories("/", complete)
            || session.Upload({"/forbidden", {}}, [&state](auto...) { state.Unexpected = true; })
            || !Pump(api, [&] { return state.Completions >= 2; })
            || state.Unexpected || !state.Session || state.LastError != Error::NotDirectory) {
            return 6;
        }

        if (!session.CheckDirectory("/", complete)
            || !Pump(api, [&] { return state.Completions >= 3; })
            || !state.Session || state.LastError != Error::None
            || !state.LastResult._Exists || !state.LastResult._Writable || ProbePresent(root)) {
            return 7;
        }

        if (!session.CheckDirectory("/", complete)
            || !Pump(api, [&] { return ProbePresent(root); }) || !state.Session) {
            return 8;
        }
        session.Close();
        if (!Pump(api, [&] { return state.Disconnects > 0; })
            || state.Disconnects != 1 || state.Completions != 4 || state.Unexpected
            || state.LastError != Error::Cancelled || ProbePresent(root)) {
            return 9;
        }
        return 0;
    }
}

int main(int argc, char** argv) {
    if (argc != 6) {
        return 1;
    }
    Foundation::SshConnectOptions options;
    auto& target = options._Target;
    target._Host = "127.0.0.1";
    const std::string port(argv[1]);
    const auto parsed = std::from_chars(port.data(), port.data() + port.size(), target._Port);
    if (parsed.ec != std::errc() || parsed.ptr != port.data() + port.size() || target._Port < 1024) {
        return 1;
    }
    target._UserName = argv[2];
    target._AuthType = Foundation::eSshAuthType::PublicKey;
    target._PrivateKeyPath = argv[3];
    target._KnownHostsPath = argv[4];
    State state;
    auto* api = CreateFoundation();
    int result = 2;
    try {
        if (api && api->Initialize(0, nullptr) && api->Launch()) {
            result = Check(*api, state, options, FoundationUtils::SafeSystem::File::PathFromUtf8(argv[5]));
        }
    }
    catch (const std::exception& exception) {
        std::cerr << exception.what() << '\n';
        result = 10;
    }
    ReleaseFoundation(api);
    std::cout << "SFTP directory check " << result << '\n';
    return result;
}
