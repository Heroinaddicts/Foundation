// Offline state machine checks. No sockets, terminal or child process.
#include "SftpSession.h"
#include "SshRoute.h"
#include "SshTcpTunnel.h"
#include <iostream>
#include <map>
#include <deque>
#include <fstream>
#include <thread>
#include <chrono>
#include <stdexcept>
#include <filesystem>
#include <cstring>

using namespace Foundation;
using Err = eSftpTransferError;
static int checks;
static void check(bool ok, const char* reason) {
    ++checks;
    if (!ok)
        throw std::runtime_error(reason);
}

namespace fixture {
    struct Node {
        long type = LIBSSH2_SFTP_S_IFDIR;
        std::string data;
        long mode = 0700;
    };
    std::map<std::string, Node> nodes;
    const std::string parent = "/C:/Users/xxx/有 空格",
                      dest = parent + "/gs-play-12345678-1234-1234-1234-123456789abc";
    const std::string host = dest + "/" + ISftpDebugSession::LauncherPath;
    const std::string workDir = "/a/有 空格";
    const std::string root = workDir + "/gs-play-12345678-1234-1234-1234-123456789abc";
    const std::string cache = workDir + "/.gamesprout-cache", slots = cache + "/sha256";
    const std::string hash = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
    const std::string xyzHash = "3608bca1e44ea6c4d268eb6db02260269892c0b42b86bbf1e77a6fa16c3c9282";
    std::string hashInput, hashOutput;
    bool hashing, hashFinished, hashAgain, hashZeroRead, hashZeroWrite;
    int hashExit, batches, largestBatch, borrowed, returned;
    std::size_t uploaded, downloaded;
    std::string file, command, input, link, concurrentClaim;
    std::deque<std::string> output;
    std::size_t offset = 0;
    bool waitRename = false, renamePending = false, holdRemove = false, closed = false, refuse = false,
         stall = false;
    bool readAgain = false, writeAgain = false, loseRename = false, loseCreate = false, failFree = false;
    bool stripExec = false;
    bool pauseScan, pauseDigest, scanning, verifying, pauseNextLoan;
    int execs = 0, removed = 0, exitCode = 17;
    unsigned lastError = 0, writeFailure = 0;
    std::function<void()> onActivity, timeout;

    void reset() {
        nodes.clear();
        nodes["/C:/Users"] = {};
        nodes["/C:/Users/xxx"] = {};
        nodes[parent] = {};
        file.clear();
        command.clear();
        input.clear();
        link.clear();
        concurrentClaim.clear();
        failFree = loseCreate = loseRename = false;
        output.clear();
        hashInput.clear();
        hashOutput.clear();
        hashing = hashFinished = hashAgain = hashZeroRead = hashZeroWrite = false;
        hashExit = batches = largestBatch = borrowed = returned = 0;
        uploaded = downloaded = 0;
        waitRename = renamePending = holdRemove = closed = refuse = stall = readAgain = writeAgain = false;
        offset = 0;
        execs = removed = 0;
        exitCode = 17;
        stripExec = false;
        pauseScan = pauseDigest = scanning = verifying = pauseNextLoan = false;
        lastError = writeFailure = 0;
        onActivity = {};
        timeout = {};
    }
    int stat(const char* p, unsigned n, int type, LIBSSH2_SFTP_ATTRIBUTES* attr) {
        check(type == LIBSSH2_SFTP_LSTAT, "followed a link");
        std::string name(p, n);
        if (pauseScan && name.starts_with(slots + "/")) {
            scanning = true;
            return LIBSSH2_ERROR_EAGAIN;
        }
        auto i = nodes.find(name);
        if (i == nodes.end()) {
            lastError = LIBSSH2_FX_NO_SUCH_FILE;
            return LIBSSH2_ERROR_SFTP_PROTOCOL;
        }
        attr->flags = LIBSSH2_SFTP_ATTR_PERMISSIONS | LIBSSH2_SFTP_ATTR_SIZE;
        attr->permissions = (name == link ? LIBSSH2_SFTP_S_IFLNK : i->second.type) | i->second.mode;
        attr->filesize = i->second.data.size();
        return 0;
    }
    int mkdir(const char* p, unsigned n, long mode) {
        if (loseCreate)
            return LIBSSH2_ERROR_SOCKET_DISCONNECT;
        return nodes.emplace(std::string(p, n), Node{LIBSSH2_SFTP_S_IFDIR, {}, mode}).second
            ? 0 : LIBSSH2_ERROR_SFTP_PROTOCOL;
    }
    LIBSSH2_SFTP_HANDLE* open(const char* p, unsigned n, unsigned flags, long mode) {
        file.assign(p, n);
        offset = 0;
        if (flags == LIBSSH2_FXF_READ) {
            check(nodes.contains(file), "read missing");
        } else {
            check((flags & LIBSSH2_FXF_EXCL) != 0, "not exclusive");
            check(!nodes.contains(file), "unexpected overwrite");
            nodes[file] = {LIBSSH2_SFTP_S_IFREG, {}, stripExec ? (mode & ~0111) : mode};
        }
        return mock<LIBSSH2_SFTP_HANDLE>();
    }
    ssize_t write(const char* bytes, std::size_t size) {
        if (writeFailure) {
            lastError = writeFailure;
            return LIBSSH2_ERROR_SFTP_PROTOCOL;
        }
        auto n = (std::min)(size, std::size_t(2));
        nodes.at(file).data.append(bytes, n);
        uploaded += n;
        return n;
    }
    ssize_t read(char* bytes, std::size_t size) {
        if (!readAgain) {
            readAgain = true;
            return LIBSSH2_ERROR_EAGAIN;
        }
        readAgain = false;
        const auto& src = nodes.at(file).data;
        auto n = (std::min)({size, src.size() - offset, std::size_t(2)});
        std::memcpy(bytes, src.data() + offset, n);
        offset += n;
        downloaded += n;
        return n;
    }
    int rename(const char* p, unsigned pn, const char* q, unsigned qn, long flags) {
        check(!(flags & LIBSSH2_SFTP_RENAME_OVERWRITE), "overwrite rename");
        if (loseRename)
            return LIBSSH2_ERROR_SOCKET_DISCONNECT;
        if (waitRename) {
            renamePending = true;
            return LIBSSH2_ERROR_EAGAIN;
        }
        std::string from(p, pn), to(q, qn);
        if (from == concurrentClaim) {
            check(nodes.erase(from) == 1, "concurrent claim missed its slot");
            concurrentClaim.clear();
        }
        if (nodes.contains(to) || !nodes.contains(from)) {
            lastError = nodes.contains(to) ? LIBSSH2_FX_FAILURE : LIBSSH2_FX_NO_SUCH_FILE;
            return LIBSSH2_ERROR_SFTP_PROTOCOL;
        }
        if (nodes.at(from).type == LIBSSH2_SFTP_S_IFREG) {
            check(from != link && to != link, "renamed link");
            borrowed += from.starts_with(slots + "/");
            if (pauseNextLoan && from.starts_with(slots + "/")) {
                pauseNextLoan = false;
                waitRename = true;
                renamePending = false;
            }
            returned += to.starts_with(slots + "/");
            auto node = nodes.extract(from);
            node.key() = to;
            nodes.insert(std::move(node));
            if (file == from) file = to;
            return 0;
        }
        for (auto it = nodes.begin(); it != nodes.end();) {
            if (it->first == from || it->first.starts_with(from + "/")) {
                nodes[to + it->first.substr(from.size())] = it->second;
                it = nodes.erase(it);
            } else
                ++it;
        }
        return 0;
    }
    int remove(const char* p, unsigned n, bool dir) {
        if (holdRemove)
            return LIBSSH2_ERROR_EAGAIN;
        std::string name(p, n);
        if (dir)
            for (auto& [k, v] : nodes)
                if (k.starts_with(name + "/"))
                    return LIBSSH2_ERROR_SFTP_PROTOCOL;
        check(name != link && !name.ends_with("/foreign") && name != parent, "unsafe cleanup");
        ++removed;
        return nodes.erase(name) ? 0 : LIBSSH2_ERROR_SFTP_PROTOCOL;
    }
    int start(const char* req, const char* data, unsigned n) {
        check(std::string(req) == "exec", "not exec");
        const std::string requested(data, n);
        hashing = requested == "/usr/bin/env LC_ALL=C /usr/bin/sha256sum --check --strict -";
        if (hashing) {
            hashInput.clear();
            hashOutput.clear();
            hashFinished = hashAgain = false;
            hashExit = 0;
            ++batches;
            return 0;
        }
        command = requested;
        check(command == "/usr/bin/uname -sm" || command == "'" + root + "/GameSproutDebugHost'" ||
              command == "\"C:\\Users\\xxx\\有 空格\\gs-play-12345678-1234-1234-1234-123456789abc\\GameSproutDebugHost.exe\"",
              "unexpected SSH command");
        ++execs;
        return refuse ? -1 : 0;
    }
    ssize_t channelWrite(const char* s, std::size_t n) {
        if (hashing) {
            check(!hashFinished, "write after hash EOF");
            if (hashZeroWrite) { hashZeroWrite = false; return 0; }
            hashAgain = !hashAgain;
            if (hashAgain) return LIBSSH2_ERROR_EAGAIN;
            const auto count = (std::min)(n, std::size_t(97));
            hashInput.append(s, count);
            check(hashInput.size() <= 65536, "hash request too long");
            return count;
        }
        if (stall)
            return LIBSSH2_ERROR_EAGAIN;
        if (!writeAgain) {
            writeAgain = true;
            return LIBSSH2_ERROR_EAGAIN;
        }
        writeAgain = false;
        const auto used = (std::min)(n, std::size_t(2));
        input.append(s, used);
        return used;
    }
    int sendEof() {
        if (!hashing || hashFinished) return 0;
        hashFinished = true;
        check(!hashInput.empty(), "empty hash request");
        int count = 0;
        for (std::size_t pos = 0; pos < hashInput.size();) {
            const auto end = hashInput.find('\n', pos);
            check(end != std::string::npos && end > pos + 67 && hashInput.compare(pos + 64, 3, "  /") == 0,
                  "invalid sha256sum input");
            const auto digest = hashInput.substr(pos, 64);
            check(digest.find_first_not_of("0123456789abcdef") == std::string::npos, "invalid SHA-256");
            const auto path = hashInput.substr(pos + 66, end - pos - 66);
            const auto node = nodes.find(path);
            check(path != link && path.starts_with(workDir + "/") && path.find("/../") == std::string::npos, "unsafe hash path");
            const bool ok = node != nodes.end() && node->second.type == LIBSSH2_SFTP_S_IFREG &&
                ((node->second.data == "abc" && digest == hash) || (node->second.data == "xyz" && digest == xyzHash));
            if (!ok) hashExit = 1;
            hashOutput += path + (ok ? ": OK\n" : ": FAILED\n");
            check(++count <= 64, "too many hash entries");
            pos = end + 1;
        }
        largestBatch = (std::max)(largestBatch, count);
        return 0;
    }
    bool hashEof() { return hashFinished && hashOutput.empty(); }
    ssize_t channelRead(char* p, std::size_t capacity) {
        if (hashing) {
            if (pauseDigest) {
                verifying = true;
                return LIBSSH2_ERROR_EAGAIN;
            }
            if (!hashFinished) return LIBSSH2_ERROR_EAGAIN;
            if (hashZeroRead) { hashZeroRead = false; return 0; }
            const auto count = (std::min)({capacity, hashOutput.size(), std::size_t(71)});
            std::memcpy(p, hashOutput.data(), count);
            hashOutput.erase(0, count);
            return count;
        }
        if (output.empty())
            return closed ? 0 : LIBSSH2_ERROR_EAGAIN;
        auto chunk = output.front();
        output.pop_front();
        check(chunk.size() <= capacity, "read size");
        std::memcpy(p, chunk.data(), chunk.size());
        return chunk.size();
    }
    void tick() {
        auto fn = onActivity;
        if (fn)
            fn();
        std::this_thread::yield();
    }
    template <class Done> void pump(Done done) {
        auto end = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (!done() && std::chrono::steady_clock::now() < end)
            tick();
        check(done(), "pump timeout");
    }
} // namespace fixture
namespace Foundation {
    SshRoute::SshRoute(SshConnectOptions, fConnect c, fActivity a, fTimeout t, fDisconnected d,
                       std::optional<std::string>)
        : _ConnectCallback(c), _ActivityCallback(a), _TimeoutCallback(t), _DisconnectedCallback(d) {}
    SshRoute::~SshRoute() = default;
    bool SshRoute::Start(INetApi*, ITimerApi*) {
        _State = eRouteState::Connected;
        fixture::onActivity = _ActivityCallback;
        _ConnectCallback(true, eSshConnectError::None, "");
        return true;
    }
    LIBSSH2_SESSION* SshRoute::TargetSession() const {
        return _State == eRouteState::Connected ? fixture::mock<LIBSSH2_SESSION>() : nullptr;
    }
    void SshRoute::CompleteConnectionSetup() { fixture::timeout = {}; }
    void SshRoute::StartCleanupTimeout(fTimeout t) { fixture::timeout = t; }
    void SshRoute::HandleWouldBlock() {}
    void SshRoute::NotifyProgress() {}
    void SshRoute::RequestActivity() {}
    void SshRoute::Close() {
        if (_State == eRouteState::Closed)
            return;
        _State = eRouteState::Closed;
        _DisconnectedCallback();
    }
    bool SshRoute::CanDestroy() const { return _State == eRouteState::Closed; }
    int SshRoute::OnReceive(const void*, int n) { return n; }
    void SshRoute::OnConnected() {}
    void SshRoute::OnConnectFailed() {}
    void SshRoute::OnDisconnected() {}
    void SshRoute::OnTimer(int, UInt64, Int64) {}
} // namespace Foundation

namespace fixture {
    std::string local, changed;
    struct Test {
        SftpSession session;
        std::uint64_t transferred = 0;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> progress;
        int calls = 0, disconnected = 0, exits = 0, exitStatus = 0;
        Err result = Err::None, exitError = Err::None;
        std::string detail;
        std::vector<std::string> lines;
        ISftpSession::fSftpUploadComplete complete = [this](auto*, bool ok, Err err, auto total,
                                                            const std::string& message) {
            ++calls;
            transferred = total;
            result = err;
            detail = message;
            if (ok != (err == Err::None))
                std::abort();
        };
        ISftpDebugSession::fLauncherLine line = [this](auto*, const std::string& s) { lines.push_back(s); };
        ISftpDebugSession::fLauncherExit exited = [this](auto*, Err err, int code, const std::string& msg) {
            ++exits;
            exitError = err;
            exitStatus = code;
            detail = msg;
        };
        std::vector<SftpPublishFile> files{{local, ISftpDebugSession::LauncherPath, 3, hash},
                                           {local, "data/有 空格/test", 3, hash}};
        Test(bool verified = true)
            : session({}, [](auto...) {}, verified ? std::optional<std::string>("") : std::nullopt) {
            reset();
            check(session.Start(mock<INetApi>(), mock<ITimerApi>()), "start");
            session.RegisterEvent(ISftpSession::eSftpSessionEvent::Disconnected,
                                  [this](auto*) { ++disconnected; });
        }
        ~Test() {
            session.Close();
            for (int n = 0; n < 100 && !disconnected; ++n)
                tick();
        }
        void begin() { check(session.PublishTemporary(dest + "/", files, complete, {}), "begin"); }
        void publish() {
            begin();
            pump([&] { return calls; });
            check(calls == 1 && result == Err::None && nodes.contains(host), "published");
        }
        void clean(bool ok = true) {
            auto previous = calls;
            check(session.CleanupTemporary(complete), "begin cleanup");
            pump([&] { return calls > previous; });
            check(calls == previous + 1 && result == (ok ? Err::None : Err::CleanupFailed), "cleanup status");
            if (ok)
                check(nodes.size() == 3, "manifest residue");
            else
                check(detail.find("destination=" + dest) != std::string::npos &&
                          detail.find("entry=") != std::string::npos,
                      "cleanup detail");
        }
    };
    void linuxCases() {
        using Platform = eSftpDebugPlatform;
        const auto launcher = root + "/GameSproutDebugHost";
        const auto server = root + "/Package/GameSproutServer";
        const std::vector<SftpPublishFile> package{
            {local, "GameSproutDebugHost", 3, hash}, {local, "Package/GameSproutServer", 3, hash},
            {local, "data/GameSproutServer", 3, hash}, {local, "Package/file.so", 3, hash}};
        int queries = 0;
        Platform platform = Platform::Unknown;
        Err result = Err::None;
        ISftpDebugPlatformSession::fPlatform reply = [&](auto*, Err err, Platform value, const auto&) {
            ++queries;
            result = err;
            platform = value;
        };
        auto probe = [&](Test& t, const std::string& response = "Linux x86_64\n", int code = 0) {
            const auto before = queries;
            auto* extension = dynamic_cast<ISftpDebugPlatformSession*>(static_cast<ISftpSession*>(&t.session));
            check(extension && extension->QueryDebugPlatform(reply), "platform query");
            pump([] { return command == "/usr/bin/uname -sm"; });
            check(!t.session.QueryDebugPlatform(reply) && !t.session.SendLauncherLine("x") &&
                      !t.session.CancelLauncher(), "query accepted concurrent operation");
            exitCode = code;
            output = {response.substr(0, 3), response.substr(3)};
            closed = true;
            pump([&] { return queries > before; });
            check(queries == before + 1 && input.empty(), "query completion or input");
            closed = false;
            exitCode = 17;
            command.clear();
        };
        auto publish = [&](Test& t) { return t.session.PublishTemporary(root + "/", package, t.complete, {}); };
        auto prepare = [&](Test& t) {
            probe(t);
            check(result == Err::None && platform == Platform::LinuxAmd64, "Linux amd64");
            nodes.clear();
            nodes["/a"] = {};
            nodes["/a/有 空格"] = {};
        };
        const auto executable = slots + "/" + hash + ".0700.";
        const auto asset = slots + "/" + hash + ".0600.";
        auto release = [&](Test& t, const std::vector<SftpPublishFile>& manifest) {
            const int before = t.calls;
            t.progress.clear();
            check(t.session.PublishTemporary(root, manifest, t.complete,
                      [&t](auto*, auto bytes, auto total) { t.progress.emplace_back(bytes, total); }),
                  "Linux publish request");
            pump([&] { return t.calls > before; });
            check(t.calls == before + 1 && t.result == Err::None && nodes.contains(server), "Linux published");
            check(!t.progress.empty() && t.progress.back() == std::make_pair(t.transferred, t.transferred),
                  "last upload progress must equal completion even for zero bytes");
        };
        auto cleanup = [&](Test& t) {
            const int before = t.calls;
            check(t.session.CleanupTemporary(t.complete), "Linux cleanup");
            pump([&] { return t.calls > before; });
            check(t.calls == before + 1 && t.result == Err::None && !nodes.contains(root) && downloaded == 0,
                  "Linux cleanup or unwanted download");
        };
        {
            Test t(false);
            check(!t.session.QueryDebugPlatform(reply) && !publish(t) && execs == 0, "unverified platform");
        }
        {
            Test t;
            check(!publish(t), "Linux publish before query");
            probe(t, "Linux aarch64\n");
            check(result == Err::None && platform == Platform::LinuxArm64 && !publish(t), "CPU mismatch");
            probe(t);
            check(result == Err::None && platform == Platform::LinuxAmd64, "fresh query");
            for (const auto& bad : {std::string("Linux ppc64\n"), std::string("Linux x86_64\njunk\n"),
                                    std::string(33, 'X')}) {
                probe(t, bad);
                check(result != Err::None && platform == Platform::Unknown && !publish(t), "stale query");
            }
            probe(t, "Linux x86_64\n", 1);
            check(result != Err::None && platform == Platform::Unknown && !publish(t), "nonzero query");
        }
        {
            Test t;
            const auto before = queries;
            check(t.session.QueryDebugPlatform(reply), "pending platform");
            t.session.Close();
            pump([&] { return t.disconnected; });
            check(queries == before + 1 && result == Err::Cancelled && platform == Platform::Unknown,
                  "cancelled query");
        }
        {
            Test t;
            const auto before = queries;
            check(t.session.QueryDebugPlatform(reply), "pending query timeout");
            auto expire = timeout;
            expire();
            check(queries == before + 1 && result == Err::ReadFailed && platform == Platform::Unknown &&
                      t.disconnected == 1, "query deadline");
        }
        {
            Test t;
            check(!publish(t), "query carried across sessions");
            prepare(t);
            auto invalid = package;
            invalid[1]._RelativePath = "GameSproutServer";
            check(!t.session.PublishTemporary(root, invalid, t.complete, {}), "server outside Package");
            check(publish(t), "Linux release");
            pump([&] { return t.calls; });
            check(t.result == Err::None && t.transferred == 12 && nodes.at(root).mode == 0700 &&
                      nodes.at(root + "/Package").mode == 0700 &&
                      nodes.at(launcher).mode == 0700 && nodes.at(server).mode == 0700 &&
                      nodes.at(root + "/data/GameSproutServer").mode == 0600 &&
                      nodes.at(root + "/Package/file.so").mode == 0600, "Linux modes");
            check(!t.session.QueryDebugPlatform(reply), "probe while release active");
            hashZeroRead = hashZeroWrite = true;
            check(t.session.StartLauncher(t.line, t.exited), "Linux launch");
            pump([&] { return execs == 2 || t.exits; });
            check(!t.exits && !hashZeroRead && !hashZeroWrite, "digest zero-byte retry");
            check(command == "'" + launcher + "'", "Linux exact exec");
            check(t.session.SendLauncherLine("stop"), "Linux stdin");
            pump([] { return input == "stop\n"; });
            output = {"ready\n"};
            closed = true;
            pump([&] { return t.exits; });
            check(t.exitError == Err::None && t.exitStatus == 17 && t.lines == std::vector<std::string>{"ready"},
                  "Linux exit");
            cleanup(t);
            check(uploaded == 12 && returned == 4 && borrowed == 0 && nodes.size() == 8 &&
                  nodes.at(cache).mode == 0700 && nodes.at(slots).mode == 0700, "cold cache inventory");
            for (const auto* suffix : {"0", "1"})
                check(nodes.at(executable + suffix).mode == 0700 && nodes.at(asset + suffix).mode == 0600,
                      "duplicate digest modes or ordinals");
            release(t, package);
            check(uploaded == 12 && t.transferred == 0 && borrowed == 4 && !nodes.contains(executable + "0") &&
                  nodes.at(launcher).data == "abc" && nodes.at(server).mode == 0700, "warm cache reuse");
            cleanup(t);
            auto delta = package;
            delta.back() = {changed, "Package/file.so", 3, xyzHash};
            release(t, delta);
            check(uploaded == 15 && t.transferred == 3 && borrowed == 7 && nodes.at(root + "/Package/file.so").data == "xyz",
                  "single changed payload");
            cleanup(t);
            check(nodes.at(slots + "/" + xyzHash + ".0600.0").data == "xyz", "delta cache");
        }
        {
            Test t;
            prepare(t);
            release(t, package);
            cleanup(t);
            nodes.erase(executable + "0"); // first transfer is a known miss
            concurrentClaim = executable + "1"; // a second miss after 3/3
            release(t, package);
            bool seenEarlierTotal = false;
            for (const auto& [bytes, total] : t.progress)
                if (bytes == 3 && total == 3) seenEarlierTotal = true;
            check(t.transferred == 6 && seenEarlierTotal &&
                      t.progress.back().first == 6 && t.progress.back().second == 6,
                  "concurrent claim must update the denominator after an earlier 100 percent");
            cleanup(t);
        }
        {
            Test t;
            prepare(t);
            release(t, package);
            cleanup(t);
            auto beginHot = [&] {
                t.progress.clear();
                pauseScan = true;
                scanning = false;
                check(t.session.PublishTemporary(root, package, t.complete,
                          [&t](auto*, auto bytes, auto total) { t.progress.emplace_back(bytes, total); }),
                      "watchdog publish request");
                pump([] { return scanning; });
            };
            auto hold = [&] {
                const auto before = t.progress.size();
                std::this_thread::sleep_for(std::chrono::milliseconds(280));
                for (int i = 0; i < 10; ++i) tick();
                check(t.progress.size() == before, "stalled request faked progress");
            };
            beginHot();
            hold();
            pauseScan = false;
            pauseDigest = true;
            pump([] { return verifying; });
            check(!t.progress.empty() && !t.progress.back().first && t.progress.back().second == 12,
                  "real cache scan failed to report zero bytes");
            hold();
            pauseDigest = false;
            waitRename = true;
            pump([] { return renamePending; });
            check(!t.progress.back().first && !t.progress.back().second, "digest hit must report 0/0");
            const auto beforeLoan = t.progress.size();
            hold();
            waitRename = renamePending = false;
            pauseNextLoan = true;
            pump([] { return renamePending; });
            check(t.progress.size() == beforeLoan + 1 && !t.progress.back().first && !t.progress.back().second,
                  "successful loan must repeat 0/0, throttled");
            hold();
            waitRename = false;
            pump([&] { return t.calls == 3; });
            check(t.result == Err::None && !t.transferred && uploaded == 12 && !downloaded &&
                      !t.progress.back().first && !t.progress.back().second, "hot progress bytes");
            cleanup(t);
            // An early 0/12 cannot suppress final 0/0 just because offset is unchanged.
            beginHot();
            hold();
            pauseScan = false;
            pump([&] { return t.calls == 5; });
            check(t.result == Err::None && t.progress.size() >= 2 && t.progress.front().second == 12 &&
                      !t.progress.back().first && !t.progress.back().second, "stale final denominator");
            cleanup(t);
        }
        for (const unsigned code : {14u, 15u, 4u}) {
            Test t;
            prepare(t);
            writeFailure = code;
            check(publish(t), "failed Linux write request");
            pump([&] { return t.calls; });
            check(t.result == Err::WriteFailed && !nodes.contains(root) && t.transferred == 0 &&
                      t.detail.find("SFTP error=" + std::to_string(code)) != std::string::npos &&
                      (t.detail.find("No space") != std::string::npos) == (code == 14) &&
                      (t.detail.find("Quota") != std::string::npos) == (code == 15), "SFTP storage status");
        }
        {
            Test t;
            prepare(t);
            release(t, package);
            cleanup(t);
            nodes.at(asset + "0").data = "xyz";
            release(t, package);
            check(t.transferred == 3 && uploaded == 15 && borrowed == 3 &&
                      nodes.at(asset + "0").data == "xyz", "corruption should only miss one slot");
            cleanup(t);
        }
        {
            Test t;
            prepare(t);
            nodes[cache] = {};
            link = cache;
            check(publish(t), "symlink cache request");
            pump([&] { return t.calls; });
            check(t.result == Err::PermissionDenied && uploaded == 0 && nodes.size() == 3 &&
                      !nodes.contains(slots) && !nodes.contains(root), "cache parent link followed");
        }
        {
            Test t;
            prepare(t);
            nodes[cache] = nodes[slots] = {};
            nodes[executable + "0"] = {LIBSSH2_SFTP_S_IFREG, "xyz", 0700};
            release(t, package);
            check(uploaded == 12 && nodes.at(launcher).data == "abc" && batches > 0,
                  "same-size corrupt cache was trusted");
            nodes[asset + "0"] = {LIBSSH2_SFTP_S_IFREG, "xyz", 0600};
            cleanup(t);
            check(nodes.at(executable + "0").data == "xyz" && nodes.at(asset + "0").data == "xyz",
                  "occupied slots overwritten");
        }
        {
            Test t;
            prepare(t);
            release(t, package);
            nodes.at(server).data = "xyz";
            check(t.session.StartLauncher(t.line, t.exited), "modified server launch request");
            pump([&] { return t.exits; });
            check(execs == 1 && t.exitError == Err::ReadFailed, "executed with modified server");
            check(t.session.CleanupTemporary(t.complete), "modified release cleanup");
            pump([&] { return t.calls == 2; });
            check(t.result == Err::CleanupFailed && nodes.at(server).data == "xyz" && returned == 0,
                  "modified release removed or returned");
        }
        {
            Test t;
            prepare(t);
            release(t, package);
            cleanup(t);
            waitRename = true;
            check(publish(t), "publish for cache cancellation");
            pump([] { return renamePending; });
            t.session.Close();
            waitRename = false;
            pump([&] { return t.disconnected; });
            check(t.calls == 3 && t.result == Err::Cancelled && nodes.size() == 8 &&
                  borrowed > 0 && returned == 4 + borrowed && !nodes.contains(root),
                  "cancelled borrow not returned");
        }
        {
            Test t;
            prepare(t);
            auto many = package;
            for (int i = 0; i < 65; ++i)
                many.push_back({local, "data/有 空格;$()" + std::to_string(i), 3, hash});
            release(t, many);
            cleanup(t);
            release(t, many);
            check(uploaded == 3 * many.size() && borrowed == int(many.size()) && largestBatch > 1 &&
                  batches >= 4 && execs == 1, "multi-batch reuse or unexpected exec");
            cleanup(t);
        }
        for (const auto* component : {"/a", "/ab"}) {
            Test t;
            prepare(t);
            link = component;
            nodes[link] = {};
            nodes[link + "/有 空格"] = {};
            check(t.session.PublishTemporary(link + root.substr(2), package, t.complete, {}), "short parent");
            pump([&] { return t.calls; });
            check(t.result == Err::StatFailed && removed == 0 && file.empty(), "short symlink ancestor");
        }
        {
            Test t;
            prepare(t);
            stripExec = true;
            check(publish(t), "masked execute");
            pump([&] { return t.calls; });
            check(t.result == Err::PermissionDenied && nodes.size() <= 4 && !nodes.contains(root) &&
                  !nodes.contains(launcher) && !returned,
                  "server ignored executable mode");
        }
        {
            Test t;
            prepare(t);
            check(publish(t), "Linux modified mode");
            pump([&] { return t.calls; });
            nodes.at(launcher).mode = 0600;
            check(t.session.StartLauncher(t.line, t.exited), "Linux start after mode change");
            pump([&] { return t.exits; });
            check(execs == 1 && t.exitError == Err::StatFailed, "host executed after mode change");
            link = "/a";
            check(t.session.CleanupTemporary(t.complete), "Linux changed parent");
            pump([&] { return t.calls == 2; });
            check(t.result == Err::CleanupFailed && nodes.contains(server) && !removed &&
                      t.detail.find("\ndestination=" + root) != std::string::npos, "unsafe cleanup");
        }
    }
    void cases() {
        linuxCases();
        {
            Test t;
            waitRename = true;
            check(t.session.PublishTemporary(dest, t.files, t.complete,
                      [&t](auto*, auto bytes, auto total) { t.progress.emplace_back(bytes, total); }),
                  "Windows progress request");
            pump([] { return renamePending; });
            const auto before = t.progress.size();
            std::this_thread::sleep_for(std::chrono::milliseconds(280));
            tick();
            waitRename = false;
            pump([&] { return t.calls; });
            check(t.result == Err::None && t.transferred == 6 && before && t.progress.size() == before &&
                      t.progress.back().first == 6 && t.progress.back().second == 6,
                  "Windows must retain byte progress and suppress a duplicate final report");
            t.clean();
        }
        {
            Test t;
            link = parent;
            t.begin();
            pump([&] { return t.calls; });
            check(t.result == Err::StatFailed && nodes.size() == 3, "symlink ancestor accepted");
        }
        {
            Test t;
            loseCreate = true;
            t.begin();
            pump([&] { return t.calls; });
            check(t.result == Err::CleanupFailed && t.detail.find("\nstaging=") != std::string::npos,
                  "missing staging path on uncertain mkdir");
        }
        {
            Test t;
            loseRename = true;
            t.begin();
            pump([&] { return t.calls; });
            check(t.result == Err::CleanupFailed &&
                      t.detail.find("\ndestination=" + dest) != std::string::npos &&
                      t.detail.find("\nstaging=") != std::string::npos && removed == 0,
                  "uncertain rename must not claim or remove anything");
        }
        {
            Test t(false);
            check(!t.session.PublishTemporary(dest, t.files, t.complete, {}), "unverified");
        }
        {
            Test t;
            check(!t.session.StartLauncher(t.line, t.exited) && !t.session.CleanupTemporary(t.complete),
                  "no ownership");
            auto invalid = t.files;
            invalid.erase(invalid.begin());
            check(!t.session.PublishTemporary(dest, invalid, t.complete, {}), "missing host");
            check(t.session.Publish(dest, t.files, t.complete, {}), "ordinary");
            pump([&] { return t.calls; });
            check(!t.session.StartLauncher(t.line, t.exited) && !t.session.CleanupTemporary(t.complete),
                  "manual deployment accepted");
            t.session.Close();
            check(nodes.contains(host) && !removed, "manual deployment removed");
        }
        {
            Test t;
            t.publish();
            check(t.session.StartLauncher(t.line, t.exited), "launch");
            check(!t.session.CleanupTemporary(t.complete), "cleanup while launching");
            check(!t.session.SendLauncherLine("bad\nline") &&
                      !t.session.SendLauncherLine(std::string(32769, 'a')),
                  "invalid lines");
            check(t.session.SendLauncherLine("你好"), "send");
            pump([&] { return input == "你好\n"; });
            check(command == "\"C:\\Users\\xxx\\有 "
                             "空格\\gs-play-12345678-1234-1234-1234-123456789abc\\GameSproutDebugHost.exe\"",
                  "exec form");
            output = {"OK\r", "\n\xE4", "\xBD\xA0\nEND\n"};
            closed = true;
            pump([&] { return t.exits; });
            check(t.exits == 1 && t.lines == std::vector<std::string>{"OK", "你", "END"} &&
                      t.exitStatus == 17 && t.exitError == Err::None,
                  "stdout or exit");
            check(!t.session.StartLauncher(t.line, t.exited) && execs == 1, "double launch");
            t.clean();
        }
        {
            Test t;
            t.publish();
            check(t.session.StartLauncher(t.line, t.exited), "launch before channel failure");
            closed = failFree = true;
            pump([&] { return t.exits; });
            check(t.exits == 1 && t.exitError == Err::CloseFailed && t.exitStatus == -1,
                  "channel failure must not report a process exit status");
            failFree = false;
            t.clean();
        }
        {
            Test t;
            t.publish();
            nodes[host].data = "xyz";
            check(t.session.StartLauncher(t.line, t.exited), "bad hash request");
            pump([&] { return t.exits; });
            check(execs == 0 && t.exitError == Err::ReadFailed, "modified host executed");
            t.clean(false);
            check(nodes.contains(host), "changed file removed");
        }
        {
            Test t;
            t.publish();
            link = dest + "/data";
            t.clean(false);
            link.clear();
            t.session.Close();
            check(nodes.contains(dest + "/data/有 空格/test") && !removed, "link followed");
        }
        {
            Test t;
            t.publish();
            nodes[dest + "/foreign"] = {};
            t.clean(false);
            check(nodes.contains(dest + "/foreign"), "unknown file deleted");
        }
        {
            Test t;
            t.publish();
            refuse = true;
            check(t.session.StartLauncher(t.line, t.exited), "refusal request");
            pump([&] { return t.exits; });
            check(t.exitError == Err::OpenFailed && t.exitStatus == -1, "exec refusal");
            t.clean();
        }
        {
            Test t;
            t.publish();
            check(t.session.StartLauncher([&](auto*, auto) { t.session.CancelLauncher(); }, t.exited),
                  "start cancel");
            output = {"ready\nno more\n"};
            pump([&] { return t.exits; });
            check(t.exitError == Err::Cancelled && t.exits == 1, "cancel reentry");
            t.clean();
        }
        {
            Test t;
            t.publish();
            check(t.session.StartLauncher(t.line, t.exited), "launch for close");
            pump([] { return execs; });
            t.session.Close();
            pump([&] { return t.disconnected; });
            check(t.exitError == Err::Cancelled && t.exits == 1 && nodes.size() == 3,
                  "active launcher Close must finish, then clean");
        }
        {
            Test t;
            t.publish();
            check(t.session.StartLauncher(t.line, t.exited), "launch for stdout validation");
            output = {"invalid\xc0\x80\n"};
            pump([&] { return t.exits; });
            check(t.exitError == Err::ReadFailed && t.lines.empty(), "invalid output delivered");
            t.clean();
        }
        {
            Test t;
            t.publish();
            stall = true;
            check(t.session.StartLauncher(t.line, t.exited), "launch for stdin pressure");
            pump([] { return execs; });
            check(t.session.SendLauncherLine(std::string(32767, 'a')) &&
                      t.session.SendLauncherLine(std::string(32767, 'b')) && !t.session.SendLauncherLine(""),
                  "stdin size cap");
            t.session.CancelLauncher();
            stall = false;
            pump([&] { return t.exits; });
            check(t.exits == 1 && t.exitError == Err::Cancelled, "cancelled pending write");
            t.clean();
        }
        {
            Test t;
            waitRename = true;
            t.begin();
            pump([] { return renamePending; });
            t.session.Close();
            waitRename = false;
            pump([&] { return t.disconnected; });
            check(t.calls == 1 && t.result == Err::Cancelled && nodes.size() == 3,
                  "late rename not rolled back");
        }
        {
            Test t;
            waitRename = true;
            t.begin();
            pump([] { return renamePending; });
            t.session.Close();
            auto fn = timeout;
            fn();
            check(t.calls == 1 && t.result == Err::CleanupFailed &&
                      t.detail.find("\ndestination=" + dest) != std::string::npos &&
                      t.detail.find("\nstaging=") != std::string::npos && t.disconnected == 1,
                  "rename uncertainty");
        }
        {
            Test t;
            waitRename = true;
            t.begin();
            pump([] { return renamePending; });
            t.session.Close();
            waitRename = false;
            holdRemove = true;
            pump([] { return nodes.contains(host) && readAgain; });
            auto fn = timeout;
            fn();
            check(t.calls == 1 && t.result == Err::CleanupFailed &&
                      t.detail.find("destination=" + dest) != std::string::npos,
                  "rollback timeout");
        }
        {
            Test t;
            t.files[1]._Sha256[0] = '1';
            holdRemove = true;
            t.begin();
            pump([] { return !file.empty() && file.ends_with("/test"); });
            t.session.Close();
            auto fn = timeout;
            fn();
            check(t.calls == 1 && t.result == Err::CleanupFailed &&
                      t.detail.find("\nstaging=") != std::string::npos &&
                      t.detail.find("\nentry=" + file) != std::string::npos,
                  "cleanup timeout");
        }
        {
            reset();
            struct Sink : ITcpSession {
                int disc = 0;
                int OnReceive(const void*, int n) override { return n; }
                void OnDisconnected() override { ++disc; }
            } sink;
            SshTcpTunnel tunnel({}, &sink);
            check(tunnel.Start(mock<INetApi>(), mock<ITimerApi>()), "tunnel start");
            stall = true;
            std::vector<char> b(4 * 1024 * 1024 + 4, 'a');
            sink.Send(b.data(), static_cast<int>(b.size()));
            check(!sink.disc, "first full frame rejected");
            sink.Send(b.data(), static_cast<int>(b.size()));
            check(sink.disc == 1, "tunnel did not disconnect");
            sink.Close();
            check(sink.disc == 1, "double disconnect");
        }
    }
} // namespace fixture

int main() {
    namespace fs = std::filesystem;
    const auto dir = fs::current_path() /
                     ("offline-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!fs::create_directory(dir))
        return 2;
    const auto payload = dir / "payload.txt";
    const auto delta = dir / "delta.txt";
    int code = 0;
    try {
        const auto bytes = payload.generic_u8string();
        fixture::local.assign(bytes.begin(), bytes.end());
        const auto other = delta.generic_u8string();
        fixture::changed.assign(other.begin(), other.end());
        std::ofstream(payload, std::ios::binary) << "abc";
        std::ofstream(delta, std::ios::binary) << "xyz";
        fixture::cases();
        std::cout << "Offline SFTP state and tunnel checks passed (" << checks << " assertions)\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        code = 1;
    }
    fs::remove(payload);
    fs::remove(delta);
    fs::remove(dir);
    return code;
}
