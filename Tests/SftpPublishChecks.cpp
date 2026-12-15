// Run only against a disposable loopback SFTP fixture (see Tests/README.md).
#include "FoundationExport.h"
#include "SafeSystem.hpp"

#include <charconv>
#include <chrono>
#include <fstream>
#include <iostream>
#include <thread>

namespace {
    using namespace Foundation;
    using Error = eSftpTransferError;
    namespace fs = std::filesystem;

    std::string PathToUtf8(const fs::path& path) {
        const auto bytes = path.generic_u8string();
        return {bytes.begin(), bytes.end()};
    }

    struct Run {
        ISftpSession* Session = nullptr;
        int Connections = 0;
        int Completions = 0;
        int Disconnects = 0;
        bool Unexpected = false;
        Error Last = Error::None;
        std::uint64_t Progress = 0;
        std::uint64_t Transferred = 0;
        std::thread::id Thread = std::this_thread::get_id();
    };

    template<class Predicate>
    bool Pump(FoundationApi& api, Predicate done) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
        while (!done() && std::chrono::steady_clock::now() < deadline) {
            api.Update();
            std::this_thread::yield();
        }
        return done();
    }

    bool HasStaging(const fs::path& root) {
        for (const auto& entry : fs::directory_iterator(root)) {
            if (entry.path().filename().u8string().starts_with(u8".gamesprout-publish-")) {
                return true;
            }
        }
        return false;
    }

    int Check(FoundationApi& api, Run& run, const SshConnectOptions& options, const fs::path& root) {
        auto* verified = dynamic_cast<ISftpVerifiedApi*>(api.SshApi());
        const auto final = root / "published";
        const auto input = root / u8"本地样本";
        const auto occupied = root / "occupied";
        if (!verified || HasStaging(root) || fs::exists(final) || fs::exists(occupied)
            || fs::exists(root / "cancelled") || !fs::create_directory(input)) {
            return 3;
        }
        verified->ConnectSftpVerified(options, {},
            [&run](bool ok, ISftpSession* session, eSshConnectError, const std::string& message) {
                if (!ok) {
                    std::cerr << message << '\n';
                }
                ++run.Connections;
                run.Session = session;
            });
        if (!Pump(api, [&] { return run.Connections; }) || !run.Session) {
            return 4;
        }
        auto* publisher = dynamic_cast<ISftpPublishSession*>(run.Session);
        if (!publisher) {
            return 5;
        }

        using namespace FoundationUtils::SafeSystem::File;
        std::string data(1048579, 0);
        for (int i = 0; i < 256; ++i) {
            data[i] = static_cast<char>(i);
        }
        std::ofstream(input / "payload", std::ios::binary).write(data.data(), data.size());
        std::ofstream(input / "empty", std::ios::binary).close();
        std::vector<SftpPublishFile> files{
            {PathToUtf8(input / "payload"), "data/包/one", data.size(),
             "5a614ee866b1a26ae4e23837ad12d63517e38aff73b1773353b7b6f923549778"},
            {PathToUtf8(input / "empty"), "empty", 0,
             "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"},
        };
        auto copy = files[0];
        copy._RelativePath = "data/包/two";
        files.push_back(copy);
        run.Session->RegisterEvent(ISftpSession::eSftpSessionEvent::Disconnected,
            [&run](ISftpSession*) { ++run.Disconnects; run.Session = nullptr; });
        const auto complete = [&run](ISftpSession* session, bool ok, Error error,
            std::uint64_t count, const std::string& message) {
            if (run.Thread != std::this_thread::get_id() || session != run.Session
                || ok != (error == Error::None) || (!ok && message.empty())) {
                run.Unexpected = true;
            }
            ++run.Completions;
            run.Last = error;
            run.Transferred = count;
        };

        if (publisher->Publish("relative", files, complete)
            || publisher->Publish("/../published", files, complete)
            || publisher->Publish("/published", files, {})
            || publisher->Publish("/published", {copy, copy}, complete)) {
            return 6;
        }
        for (const auto* bad : {"/abs", "../bad", "x/../bad", "x//bad", "x\\bad", "C:/bad", "a/"}) {
            copy._RelativePath = bad;
            if (publisher->Publish("/published", {copy}, complete)) {
                return 6;
            }
        }

        // Reject a same-size hash mismatch after a complete first file.
        auto changed = files;
        changed.back()._Sha256[0] = '0';
        if (!publisher->Publish("/published", changed, complete)
            || publisher->Publish("/busy", files, complete)
            || run.Session->ListDirectories("/", [](auto...) {})
            || run.Session->Upload({"/forbidden", {}}, complete)
            || !Pump(api, [&] { return run.Completions == 1; })
            || !run.Session || run.Last != Error::ReadFailed || fs::exists(final) || HasStaging(root)) {
            return 7;
        }
        const auto progress = [&run, final, bytes = data.size() * 2](
            ISftpSession* session, std::uint64_t count, std::uint64_t total) {
            if (run.Thread != std::this_thread::get_id() || run.Session != session
                || bytes != total || count < run.Progress || count > total || fs::exists(final)) {
                run.Unexpected = true;
            }
            run.Progress = count;
        };
        if (!publisher->Publish("/published", files, complete, progress)
            || !Pump(api, [&] { return run.Completions == 2; })
            || !run.Session || run.Last != Error::None || run.Unexpected
            || run.Progress != data.size() * 2 || run.Transferred != run.Progress
            || LoadFileAsString(PathToUtf8(final / u8"data/包/one")) != data
            || LoadFileAsString(PathToUtf8(final / u8"data/包/two")) != data
            || fs::file_size(final / "empty") != 0 || HasStaging(root)) {
            return 8;
        }

        if (!publisher->Publish("/published", {files[1]}, complete)
            || !Pump(api, [&] { return run.Completions == 3; })
            || !run.Session || run.Last == Error::None || run.Transferred != 0
            || !fs::exists(final / u8"data/包/two") || HasStaging(root)) {
            return 9;
        }

        // A different publisher claims the previously absent destination.
        // Even an empty directory must survive the final rename attempt.
        if (!publisher->Publish("/occupied", {files[0]}, complete,
                [&run, occupied](ISftpSession*, std::uint64_t count, std::uint64_t total) {
                    if (count == total && !fs::create_directory(occupied)) {
                        run.Unexpected = true;
                    }
                })
            || !Pump(api, [&] { return run.Completions == 4; })
            || !run.Session || run.Last != Error::CreateFailed || run.Transferred != data.size()
            || !fs::is_directory(occupied) || !fs::is_empty(occupied) || HasStaging(root)) {
            return 12;
        }
        if (!publisher->Publish("/cancelled", files, complete,
                [](ISftpSession* session, auto, auto) { session->Close(); })
            || !Pump(api, [&] { return run.Disconnects; })
            || run.Last != Error::Cancelled || run.Completions != 5 || run.Disconnects != 1
            || run.Connections != 1 || run.Unexpected || fs::exists(root / "cancelled")
            || HasStaging(root) || LoadFileAsString(PathToUtf8(final / u8"data/包/one")) != data) {
            return 10;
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
    Run run;
    auto* api = CreateFoundation();
    int result = 2;
    try {
        if (api && api->Initialize(0, nullptr) && api->Launch()) {
            result = Check(*api, run, options, FoundationUtils::SafeSystem::File::PathFromUtf8(argv[5]));
        }
    }
    catch (const std::exception& exception) {
        std::cerr << exception.what() << '\n';
        result = 11;
    }
    ReleaseFoundation(api);
    std::cout << "SFTP publish check " << result << '\n';
    return result;
}
