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
#include <string_view>

using namespace Foundation;
using Err = eSftpTransferError;
using Stage = eSftpTransferStage;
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
                      dest = parent + "/scratch-17";
    const SftpTemporaryOptions windows{"InspectFiles.exe", {}};
    const SftpTemporaryOptions cached{"probe-tool", ".scratch/assets/primary.bin"};
    const std::string windowsProgram = dest + "/" + windows._Executable;
    const std::string workDir = "/a/有 空格";
    const std::string root = workDir + "/scratch-17";
    const std::string cache = workDir + "/.scratch", slots = cache + "/assets";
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
    bool failInput, zeroInput, retryScheduled, continuous;
    std::size_t quantum, retrySize;
    const char* retryBytes;
    bool pauseCommit;
    bool pauseScan, pauseDigest, scanning, verifying;
    bool pauseExec, pausedStat, pauseWrite, writing;
    std::string pausePath;
    int execs = 0, removed = 0, exitCode = 17;
    unsigned lastError = 0, writeFailure = 0;
    std::function<void()> onActivity, timeout, disconnect;
    // Hold the offered span until an explicit reply. Only a positive,
    // in-range acknowledgement may advance the source buffer.
    struct DelayedFile {
        bool enabled = false, replied = false, zero = false, overreport = false;
        const char* bytes = nullptr;
        std::size_t left = 0, peak = 0, attempts = 0, quantum = 32761;
        void checkBudget() const {
            check(peak && peak <= 256 * 1024, "publish exceeded the 256 KiB slot budget");
        }
    } delayed;
    // SSH window adjustments arrive on the inbound leg without stdout.
    struct ChannelWindow {
        std::size_t limit = 0, credit = 0, emptyWrites = 0;
        bool adjust = false;
    } window;
    unsigned long writeWindow() {
        return window.limit ? static_cast<unsigned long>(window.credit) : 0x7fffffffUL;
    }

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
        failInput = zeroInput = retryScheduled = continuous = false;
        quantum = 2;
        retryBytes = nullptr;
        retrySize = 0;
        pauseCommit = false;
        pauseScan = pauseDigest = scanning = verifying = false;
        pauseExec = pausedStat = pauseWrite = writing = false;
        pausePath.clear();
        lastError = writeFailure = 0;
        delayed = {};
        window = {};
        onActivity = {};
        disconnect = {};
        timeout = {};
    }
    int stat(const char* p, unsigned n, int type, LIBSSH2_SFTP_ATTRIBUTES* attr) {
        check(type == LIBSSH2_SFTP_LSTAT, "followed a link");
        std::string name(p, n);
        if (name == pausePath) {
            pausedStat = true;
            return LIBSSH2_ERROR_EAGAIN;
        }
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
        if (pauseWrite) {
            writing = true;
            return 0;
        }
        if (writeFailure) {
            lastError = writeFailure;
            return LIBSSH2_ERROR_SFTP_PROTOCOL;
        }
        auto n = (std::min)(size, std::size_t(2));
        if (delayed.enabled) {
            ++delayed.attempts;
            if (!delayed.left) {
                delayed.peak = (std::max)(delayed.peak, size);
                delayed.bytes = bytes;
                delayed.left = size;
                delayed.replied = false;
                delayed.zero = true;
            }
            check(bytes == delayed.bytes && size == delayed.left, "publish retry changed span");
            if (!delayed.replied) return LIBSSH2_ERROR_EAGAIN;
            if (delayed.zero) { delayed.zero = false; return 0; }
            if (delayed.overreport) return static_cast<ssize_t>(size + 1);
            n = (std::min)(size, delayed.quantum);
            delayed.left -= n;
            delayed.bytes += n;
        }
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
        if (waitRename || (pauseCommit && std::string(q, qn) == root)) {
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
    int start(const char* req, unsigned reqLen, const char* data, unsigned n) {
        check(std::string_view(req, reqLen) == "exec", "not exec");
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
        if (pauseExec) return LIBSSH2_ERROR_EAGAIN;
        check(command == "/usr/bin/uname -sm" || command == "'" + root + "/probe-tool'" ||
              command == "'" + root + "/archive-reader'" ||
              command == "\"C:\\Users\\xxx\\有 空格\\scratch-17\\InspectFiles.exe\"",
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
        if (retryBytes) check(retryBytes == s && retrySize == n, "write retry arguments changed");
        if (window.limit && !window.credit) ++window.emptyWrites;
        if (stall || (!writeAgain && !continuous) || (window.limit && !window.credit)) {
            retryBytes = s;
            retrySize = n;
            writeAgain = true;
            return LIBSSH2_ERROR_EAGAIN;
        }
        retryBytes = nullptr;
        writeAgain = false;
        if (failInput) return LIBSSH2_ERROR_SOCKET_DISCONNECT;
        if (zeroInput) { zeroInput = false; return 0; }
        const auto used = (std::min)({n, quantum, std::size_t(writeWindow())});
        if (window.limit) window.credit -= used;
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
        if (window.adjust) {
            check(window.limit && !window.credit, "credit granted before window drained");
            window.credit = window.limit;
            window.adjust = false;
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
        fixture::disconnect = [this] { Close(); };
        _ConnectCallback(true, eSshConnectError::None, "");
        return true;
    }
    LIBSSH2_SESSION* SshRoute::TargetSession() const {
        return _State == eRouteState::Connected ? fixture::mock<LIBSSH2_SESSION>() : nullptr;
    }
    void SshRoute::CompleteConnectionSetup() { fixture::timeout = {}; }
    void SshRoute::StartCleanupTimeout(fTimeout t) { fixture::timeout = t; }
    // Simulate an inbound-only SSH wait. The read may consume a window
    // adjustment without producing any application bytes or a new event.
    void SshRoute::HandleWouldBlock() { fixture::retryScheduled = false; }
    void SshRoute::NotifyProgress() { fixture::retryScheduled = false; }
    void SshRoute::RequestActivity() { fixture::retryScheduled = true; }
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
        std::vector<Stage> stages;
        int reports = 0;
        ISftpProgressSession* observer = nullptr;
        void observe() {
            observer = dynamic_cast<ISftpProgressSession*>(static_cast<ISftpSession*>(&session));
            check(observer != nullptr, "transfer progress extension");
            observer->SetTransferProgress([this, owner = std::this_thread::get_id()](Stage stage) {
                if (std::this_thread::get_id() != owner) std::abort();
                ++reports;
                if (stages.empty() || stages.back() != stage) stages.push_back(stage);
            });
        }
        int stalled() const {
            // Already stopped in the mock. Allow the actual throttle to expire,
            // then prove retries alone do not renew either deadline.
            const auto before = reports;
            const auto bytes = progress.size();
            std::this_thread::sleep_for(std::chrono::milliseconds(280));
            for (int i = 0; i < 10; ++i) tick();
            check(reports == before && progress.size() == bytes, "polling renewed deadline");
            return before;
        }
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
        ISftpTemporarySession::fProcessLine line = [this](auto*, const std::string& s) { lines.push_back(s); };
        ISftpTemporarySession::fProcessExit exited = [this](auto*, Err err, int code, const std::string& msg) {
            ++exits;
            exitError = err;
            exitStatus = code;
            detail = msg;
        };
        std::vector<SftpPublishFile> files{{local, windows._Executable, 3, hash},
                                           {local, "data/有 空格/test", 3, hash}};
        Test(bool verified = true)
            : session({}, [](auto...) {}, verified ? std::optional<std::string>("") : std::nullopt) {
            reset();
            check(session.Start(mock<INetApi>(), mock<ITimerApi>()), "start");
            session.RegisterEvent(ISftpSession::eSftpSessionEvent::Disconnected,
                                  [this](auto*) { ++disconnected; });
        }
        ~Test() {
            if (observer && !disconnected) observer->SetTransferProgress({});
            session.Close();
            for (int n = 0; n < 100 && !disconnected; ++n)
                tick();
        }
        void begin() {
            auto* temp = dynamic_cast<ISftpTemporarySession*>(static_cast<ISftpSession*>(&session));
            check(temp && temp->PublishTemporary(dest + "/", files, windows, complete), "begin");
        }
        void publish() {
            begin();
            pump([&] { return calls; });
            check(calls == 1 && result == Err::None && nodes.contains(windowsProgram), "published");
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
        using Platform = eSftpPlatform;
        const auto program = root + "/" + cached._Executable;
        const std::vector<SftpPublishFile> singleFile{{local, cached._Executable, 3, hash}};
        int queries = 0;
        Platform platform = Platform::Unknown;
        Err result = Err::None;
        ISftpPlatformSession::fPlatform reply = [&](auto*, Err err, Platform value, const auto&) {
            ++queries;
            result = err;
            platform = value;
        };
        auto probe = [&](Test& t, const std::string& response = "Linux x86_64\n", int code = 0) {
            const auto before = queries;
            auto* extension = dynamic_cast<ISftpPlatformSession*>(static_cast<ISftpSession*>(&t.session));
            check(extension && extension->QueryPlatform(reply), "platform query");
            pump([] { return command == "/usr/bin/uname -sm"; });
            check(!t.session.QueryPlatform(reply) && !t.session.SendProcessLine("x") &&
                      !t.session.CancelProcess(), "query accepted concurrent operation");
            exitCode = code;
            output = {response.substr(0, 3), response.substr(3)};
            closed = true;
            pump([&] { return queries > before; });
            check(queries == before + 1 && input.empty(), "query completion or input");
            closed = false;
            exitCode = 17;
            command.clear();
        };
        auto publish = [&](Test& t) {
            return t.session.PublishTemporary(root + "/", singleFile, cached, t.complete, {});
        };
        auto prepare = [&](Test& t, Platform cpu = Platform::LinuxAmd64) {
            probe(t, cpu == Platform::LinuxArm64 ? "Linux aarch64\n" : "Linux x86_64\n");
            check(result == Err::None && platform == cpu, "Linux platform");
            nodes.clear();
            nodes["/a"] = {};
            nodes[workDir] = {};
        };
        const auto slot = workDir + "/" + cached._CachePath;
        auto release = [&](Test& t, const std::vector<SftpPublishFile>& manifest,
                           const SftpTemporaryOptions& options = cached) {
            const int before = t.calls;
            t.progress.clear();
            check(t.session.PublishTemporary(root, manifest, options, t.complete,
                      [&t](auto*, auto bytes, auto total) { t.progress.emplace_back(bytes, total); }),
                  "Linux publish request");
            pump([&] { return t.calls > before; });
            check(t.calls == before + 1 && t.result == Err::None && nodes.contains(root + "/" + options._Executable),
                  "Linux published");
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
            check(!t.session.QueryPlatform(reply) && !publish(t) && execs == 0, "unverified platform");
        }
        {
            Test t;
            check(!publish(t), "Linux publish before query");
            probe(t, "Linux aarch64\n");
            check(result == Err::None && platform == Platform::LinuxArm64, "Linux arm64 query");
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
            prepare(t, Platform::LinuxArm64);
            const SftpTemporaryOptions direct{cached._Executable, {}};
            t.observe();
            release(t, singleFile, direct);
            check(t.stages == std::vector<Stage>{Stage::Upload} && nodes.size() == 4 && uploaded == 3,
                  "uncached arm64 upload performed a cache operation");
            check(t.session.StartProcess(t.line, t.exited), "arm64 process");
            pump([] { return execs == 2; });
            check(command == "'" + program + "'", "arm64 executable path");
            closed = true;
            pump([&] { return t.exits; });
            check(t.exits == 1 && t.exitError == Err::None && t.exitStatus == 17, "arm64 process exit");
            cleanup(t);
            check(nodes.size() == 2 && !borrowed && !returned, "implicit cache or cleanup residue");
        }
        // The executable is neither the first nor the last file. All other
        // items have data permissions and are included in digest checks.
        const SftpTemporaryOptions archive{"archive-reader", {}};
        const std::vector<SftpPublishFile> bundle{
            {local, "config/options", 3, hash},
            {changed, archive._Executable, 3, xyzHash},
            {local, "data/index", 3, hash}};
        {
            Test t;
            check(!publish(t) && !t.session.StartProcess(t.line, t.exited) &&
                      !t.session.CleanupTemporary(t.complete) && !t.calls && !t.exits && !execs,
                  "platform or temporary ownership leaked from a previous connection");
            prepare(t);
            t.observe();
            auto many = bundle;
            for (int i = 0; i < 66; ++i)
                many.push_back({local, "data/nested/item-" + std::to_string(i), 3, hash});
            release(t, many, archive);
            check(t.transferred == 3 * many.size() && t.stages == std::vector<Stage>{Stage::Upload} &&
                      nodes.at(root + "/archive-reader").mode == 0700 &&
                      nodes.at(root + "/config/options").mode == 0600 &&
                      nodes.at(root + "/data/nested").mode == 0700 &&
                      nodes.at(root + "/data/nested/item-65").mode == 0600,
                  "multi-file permissions, byte totals or implicit cache");
            check(t.session.StartProcess(t.line, t.exited), "multi-file process");
            pump([&] { return execs == 2 || t.exits; });
            check(!t.exits && command == "'" + root + "/archive-reader'" && batches >= 2 &&
                      largestBatch <= 64 && !downloaded, "non-final executable or digest batches");
            const auto verified = batches;
            closed = true;
            pump([&] { return t.exits; });
            check(t.exits == 1 && t.exitError == Err::None && t.exitStatus == 17, "multi-file exit");
            cleanup(t);
            check(nodes.size() == 2 && batches >= verified + 2 && !returned &&
                  !t.session.StartProcess(t.line, t.exited) && !t.session.CleanupTemporary(t.complete),
                  "cleanup failed to verify or release full manifest");
        }
        {
            Test t;
            prepare(t);
            release(t, bundle, archive);
            const auto modified = root + "/data/index";
            nodes.at(modified).data = "xyz";
            check(t.session.StartProcess(t.line, t.exited), "changed data launch request");
            pump([&] { return t.exits; });
            check(t.exitError == Err::ReadFailed && execs == 1, "ignored changed non-executable at launch");
            check(t.session.CleanupTemporary(t.complete), "changed data cleanup request");
            pump([&] { return t.calls == 2; });
            check(t.result == Err::CleanupFailed && nodes.at(modified).data == "xyz" && !removed,
                  "cleanup removed changed data or started before checking all files");
        }
        for (const auto* relative : {"standalone.blob", "spool/builds/tools/runner.bin"}) {
            Test t;
            prepare(t);
            const SftpTemporaryOptions options{cached._Executable, relative};
            const auto path = workDir + "/" + relative;
            release(t, singleFile, options);
            cleanup(t);
            check(nodes.at(path).data == "abc" && nodes.at(path).mode == 0700 &&
                  !nodes.contains(cache), "caller-specified cache path");
            release(t, singleFile, options);
            check(!nodes.contains(path) && uploaded == 3 && t.transferred == 0, "cache not borrowed");
            cleanup(t);
            check(nodes.at(path).data == "abc", "cache not returned");
        }
        {
            Test t;
            prepare(t);
            for (const auto* relative : {"/absolute", "../other", "./slot", "a//slot", "a/../slot",
                                         "a\\slot", "a/", "scratch-17", "scratch-17/slot"}) {
                check(!t.session.PublishTemporary(root, singleFile, {cached._Executable, relative}, t.complete, {}),
                      "invalid or overlapping cache accepted");
            }
            for (const auto* name : {"", "../runner", "data/runner", "bad&name", "bad'name", "bad\nname"}) {
                check(!t.session.PublishTemporary(root, {{local, name, 3, hash}}, {name, {}}, t.complete, {}),
                      "invalid or non-root executable accepted");
            }
            check(!t.session.PublishTemporary(root, singleFile, {"other", {}}, t.complete, {}) &&
                  !t.calls && !uploaded && nodes.size() == 2 && execs == 1, "invalid options produced work");
            check(t.session.Publish(root, singleFile, t.complete, {}), "Linux ordinary transfer");
            pump([&] { return t.calls; });
            check(t.result == Err::None && nodes.contains(program) &&
                  !t.session.StartProcess(t.line, t.exited) && !t.session.CleanupTemporary(t.complete),
                  "ordinary transfer granted execution or cleanup on a queried session");
            t.session.Close();
            check(nodes.contains(program) && !removed && execs == 1, "ordinary Linux transfer lost on close");
        }
        {
            Test t;
            const auto before = queries;
            check(t.session.QueryPlatform(reply), "pending platform");
            t.session.Close();
            pump([&] { return t.disconnected; });
            check(queries == before + 1 && result == Err::Cancelled && platform == Platform::Unknown,
                  "cancelled query");
        }
        {
            Test t;
            const auto before = queries;
            check(t.session.QueryPlatform(reply), "pending query timeout");
            auto expire = timeout;
            expire();
            check(queries == before + 1 && result == Err::ReadFailed && platform == Platform::Unknown &&
                      t.disconnected == 1, "query deadline");
        }
        {
            Test t;
            t.observe();
            check(!publish(t), "query carried across sessions");
            prepare(t);
            auto invalid = singleFile;
            invalid[0]._RelativePath = "misnamed";
            check(!t.session.PublishTemporary(root, invalid, cached, t.complete, {}), "executable missing from manifest");
            invalid = singleFile;
            invalid[0]._Size = 0;
            check(!t.session.PublishTemporary(root, invalid, cached, t.complete, {}), "empty program");
            invalid = singleFile;
            invalid.push_back({local, "data/file", 3, hash});
            check(!t.session.PublishTemporary(root, invalid, cached, t.complete, {}), "a cache slot must hold exactly one file");
            check(!t.reports, "rejection or platform query reported deployment progress");
            check(publish(t), "Linux release");
            pump([&] { return t.calls; });
            check(t.result == Err::None && t.transferred == 3 && nodes.at(root).mode == 0700 &&
                      nodes.at(program).mode == 0700 && nodes.size() == 6, "Linux modes");
            check(!t.session.QueryPlatform(reply), "probe while release active");
            hashZeroRead = hashZeroWrite = true;
            check(t.session.StartProcess(t.line, t.exited), "Linux launch");
            pump([&] { return execs == 2 || t.exits; });
            check(!t.exits && !hashZeroRead && !hashZeroWrite, "digest zero-byte retry");
            check(command == "'" + program + "'", "Linux exact exec");
            check(t.session.SendProcessLine("stop"), "Linux stdin");
            pump([] { return input == "stop\n"; });
            output = {"ready\n"};
            closed = true;
            pump([&] { return t.exits; });
            check(t.exitError == Err::None && t.exitStatus == 17 && t.lines == std::vector<std::string>{"ready"},
                  "Linux exit");
            cleanup(t);
            check(t.stages == std::vector<Stage>{Stage::CacheCheck, Stage::Upload, Stage::Verify,
                                                Stage::Launch, Stage::Cleanup}, "Linux deployment stages");
            check(uploaded == 3 && returned == 1 && borrowed == 0 && nodes.size() == 5 &&
                  nodes.at(cache).mode == 0700 && nodes.at(slots).mode == 0700 &&
                  nodes.at(slot).mode == 0700, "cold executable cache");
            release(t, singleFile);
            check(uploaded == 3 && t.transferred == 0 && borrowed == 1 && !nodes.contains(slot) &&
                  nodes.at(program).data == "abc" && nodes.at(program).mode == 0700, "warm cache reuse");
            cleanup(t);
            auto delta = singleFile;
            delta.front() = {changed, "probe-tool", 3, xyzHash};
            release(t, delta, {cached._Executable, ".scratch/assets/secondary.bin"});
            check(uploaded == 6 && t.transferred == 3 && borrowed == 1 && nodes.at(program).data == "xyz",
                  "changed program");
            cleanup(t);
            check(nodes.at(slots + "/secondary.bin").data == "xyz", "new program cache");
        }
        {
            Test t;
            prepare(t);
            release(t, singleFile);
            cleanup(t);
            concurrentClaim = slot;
            release(t, singleFile);
            check(t.transferred == 3 && borrowed == 0 && uploaded == 6 && t.progress.back().second == 3,
                  "concurrent claim must update the denominator");
            cleanup(t);
        }
        {
            Test t;
            prepare(t);
            release(t, singleFile);
            cleanup(t);
            auto beginHot = [&] {
                t.observe();
                t.stages.clear();
                t.progress.clear();
                pauseScan = true;
                scanning = false;
                check(t.session.PublishTemporary(root, singleFile, cached, t.complete,
                          [&t](auto*, auto bytes, auto total) { t.progress.emplace_back(bytes, total); }),
                      "watchdog publish request");
                pump([] { return scanning; });
                check(t.stages == std::vector<Stage>{Stage::CacheCheck}, "missing cache stage before scan");
            };
            beginHot();
            const auto beforeScan = t.stalled();
            pauseScan = false;
            pauseDigest = true;
            pump([] { return verifying; });
            check(t.reports == beforeScan + 1 && t.stages.size() == 1, "cache work did not resume or throttle");
            check(!t.progress.empty() && !t.progress.back().first && t.progress.back().second == 3,
                  "real cache scan failed to report zero bytes");
            t.stalled();
            pauseDigest = false;
            waitRename = true;
            pump([] { return renamePending; });
            check(!t.progress.back().first && !t.progress.back().second, "digest hit must report 0/0");
            const auto beforeLoan = t.progress.size();
            check(t.stages == std::vector<Stage>{Stage::CacheCheck, Stage::Upload}, "hot staging boundary");
            const auto staged = t.stalled();
            waitRename = renamePending = false;
            pauseCommit = true;
            pump([] { return renamePending; });
            check(t.progress.size() == beforeLoan + 1 && !t.progress.back().first && !t.progress.back().second,
                  "successful loan must repeat 0/0, throttled");
            check(t.reports == staged + 1 && t.stages.size() == 2, "loan must advance Upload without bytes");
            t.stalled();
            pauseCommit = false;
            pump([&] { return t.calls == 3; });
            check(t.result == Err::None && !t.transferred && uploaded == 3 && !downloaded &&
                      !t.progress.back().first && !t.progress.back().second, "hot progress bytes");
            cleanup(t);
            // An early 0/3 cannot suppress final 0/0 just because offset is unchanged.
            beginHot();
            t.stalled();
            pauseScan = false;
            pump([&] { return t.calls == 5; });
            check(t.result == Err::None && t.progress.size() >= 2 && t.progress.front().second == 3 &&
                      !t.progress.back().first && !t.progress.back().second, "stale final denominator");
            cleanup(t);
        }
        {
            Test t;
            prepare(t);
            release(t, singleFile);
            t.observe();
            pausePath = program;
            check(t.session.StartProcess(t.line, t.exited), "observe launch");
            pump([] { return pausedStat; });
            check(t.stages == std::vector<Stage>{Stage::Verify}, "no verification before program LSTAT");
            const auto inventory = t.stalled();
            pausePath.clear();
            pauseDigest = true;
            pump([] { return verifying; });
            check(t.reports == inventory + 1 && t.stages.size() == 1, "inventory advancement");
            const auto digest = t.stalled();
            pauseDigest = false;
            pauseExec = true;
            pump([&] { return command == "'" + program + "'"; });
            check(t.reports == digest + 2 && t.stages == std::vector<Stage>{Stage::Verify, Stage::Launch},
                  "digest progress followed immediately by first exec");
            const auto launched = t.stalled();
            pauseExec = false;
            output = {"ready\n"};
            closed = true;
            pump([&] { return t.exits; });
            check(t.reports == launched && t.exitError == Err::None, "exec retries or stdout reported progress");
            waitRename = true;
            check(t.session.CleanupTemporary(t.complete), "observe return");
            pump([] { return renamePending; });
            check(t.stages.back() == Stage::Cleanup, "cleanup reused Verify");
            const auto returning = t.stalled();
            waitRename = false;
            pump([&] { return t.calls == 2; });
            check(t.reports == returning + 1 && t.stages.size() == 3 && returned == 1 &&
                  t.result == Err::None, "return did not advance cleanup");
        }
        const auto streamOf = [](Test& t) {
            auto* stream = dynamic_cast<ISftpProcessStreamSession*>(static_cast<ISftpSession*>(&t.session));
            check(stream != nullptr, "missing program stream capability");
            return stream;
        };
        for (std::size_t credit : {128u * 1024, 2u * 1024 * 1024}) {
            int completed = 0;
            std::function<void(bool)> next;
            Test t;
            prepare(t);
            release(t, singleFile);
            auto* stream = streamOf(t);
            check(t.session.StartProcess(t.line, t.exited), "windowed stream");
            pump([] { return execs == 2; });
            constexpr int blocks = 16;
            constexpr std::size_t chunk = 256 * 1024;
            window.limit = window.credit = credit;
            quantum = 32761;
            continuous = true;
            input.reserve(blocks * chunk);
            next = [&](bool ok) {
                if (!ok) { completed = -1; return; }
                if (++completed < blocks && !stream->WriteProcess(
                        std::string(chunk, static_cast<char>(completed)), next)) completed = -1;
            };
            check(stream->WriteProcess(std::string(chunk, '\0'), next), "start windowed write");
            std::size_t grants = 0, deferred = 0, polls = 0;
            for (int step = 0; step < 512 && completed >= 0 && completed < blocks; ++step) {
                if (window.credit) {
                    check(retryScheduled, "budget yield lost stream wakeup");
                    tick();
                    continue;
                }
                // Drain a possible budget yield, then emulate one incoming
                // WINDOW_ADJUST event per RTT with no application response.
                if (retryScheduled) tick();
                if (retryScheduled) ++polls;
                const auto before = input.size();
                window.adjust = true;
                ++grants;
                tick();
                check(!window.adjust, "SSH credit not consumed");
                if (input.size() == before) ++deferred;
            }
            check(completed == blocks && input.size() == blocks * chunk && grants + 1 == blocks * chunk / credit,
                  "wrong number of SSH grants or stream callbacks");
            for (int i = 0; i < blocks; ++i)
                check(input.compare(i * chunk, chunk, std::string(chunk, static_cast<char>(i))) == 0,
                      "short write reordered data");
            std::cout << "WriteProcess 4 MiB, " << credit / 1024 << " KiB credit, simulated 100 ms RTT: " << grants
                      << " grants, " << deferred << " deferred, " << polls << " polling waits, "
                      << (grants + 1) * 100 + deferred * 16 << " ms model time (16 ms retry dispatch)\n";
            // An actual budget yield may defer a write on a preempted host.
            check(!polls && !window.emptyWrites && (grants == 1 || deferred < grants),
                  "polled or delayed a window adjustment");
            closed = true;
            pump([&] { return t.exits; });
            cleanup(t);
        }
        {
            std::vector<int> order;
            Test t;
            prepare(t);
            release(t, singleFile);
            auto* stream = streamOf(t);
            auto rejected = [&](bool) { order.push_back(-1); };
            check(!stream->WriteProcess("x", rejected), "write before launch");
            pauseExec = true;
            check(t.session.StartProcess(t.line, t.exited), "program stream");
            check(!stream->WriteProcess({}, rejected) && !stream->WriteProcess("x", {}) &&
                      !stream->WriteProcess(std::string(262145, 'a'), rejected), "stream input bounds");
            std::string bytes(262144, '\0');
            for (std::size_t i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<char>(i);
            const auto owner = std::this_thread::get_id();
            const auto first = [&](bool done) {
                order.push_back(done && std::this_thread::get_id() == owner ? 1 : -1);
                if (!stream->WriteProcess("z", [&](bool ok) { order.push_back(ok ? 2 : -1); }))
                    order.push_back(-2);
            };
            check(t.session.SendProcessLine("a") && stream->WriteProcess(bytes, first) &&
                      t.session.SendProcessLine("b"), "queue before exec");
            check(!stream->WriteProcess("x", rejected), "overlapping writes");
            pump([] { return !command.empty(); });
            check(input.empty() && order.empty(), "sent before exec");
            quantum = 32768;
            stall = true;
            pauseExec = false;
            output = {"ack\n"};
            pump([&] { return !t.lines.empty(); });
            check(t.lines.front() == "ack" && order.empty() && input.empty(), "ACK during backpressure");
            tick();
            check(retryScheduled, "read masked outbound retry");
            // Credit can already be reserved by a partially sent packet.
            // Never strand a pending libssh2 retry behind a fresh credit check.
            window.limit = 128 * 1024;
            tick();
            check(window.emptyWrites == 1 && retryScheduled, "pending packet lost at zero credit");
            window = {};
            stall = false;
            zeroInput = true;
            pump([&] { return order.size() >= 2; });
            check(order == std::vector<int>{1, 2} && input == "a\n" + bytes + "b\nz",
                  "binary write boundaries, callbacks and reentry");
            closed = true;
            pump([&] { return t.exits; });
            check(!stream->WriteProcess("x", rejected) && order.size() == 2, "write after exit");
            cleanup(t);
        }
        {
            int completed = 0, firstAck = -1;
            std::function<void(bool)> next;
            Test t;
            prepare(t);
            release(t, singleFile);
            auto* stream = streamOf(t);
            check(t.session.StartProcess([&](auto*, const auto& line) {
                if (line == "ack") firstAck = completed;
            }, t.exited), "continuous stream");
            pump([] { return execs == 2; });
            continuous = true;
            quantum = 64;
            constexpr auto blocks = 500;
            next = [&](bool done) {
                if (!done) { completed = -1; return; }
                ++completed;
                if (completed == 1) output = {"ack\n"};
                if (completed < blocks && !stream->WriteProcess("data", next)) completed = -1;
            };
            check(stream->WriteProcess("data", next) && completed < blocks, "unbounded synchronous drive");
            pump([&] { return completed == blocks || completed < 0; });
            check(firstAck == 1 && completed == blocks && input.size() == 4 * blocks,
                  "stdout starved by continuous writes");
            closed = true;
            pump([&] { return t.exits; });
            cleanup(t);
        }
        for (int failure = 0; failure < 7; ++failure) {
            std::vector<int> order;
            Test t;
            prepare(t);
            release(t, singleFile);
            auto* stream = streamOf(t);
            check(t.session.StartProcess(t.line, [&](auto* s, Err err, int status, const std::string& msg) {
                order.push_back(2);
                t.exited(s, err, status, msg);
            }), "start interrupted stream");
            pump([] { return execs == 2; });
            stall = true;
            if (failure == 6) window.limit = 128 * 1024;
            check(stream->WriteProcess("abcdef", [&](bool ok) {
                order.push_back(ok ? -1 : 1);
                throw std::runtime_error("callback may throw");
            }), "start interrupted write");
            if (failure == 0) check(t.session.CancelProcess(), "cancel pending write");
            if (failure == 1) t.session.Close();
            if (failure == 2) failInput = true;
            if (failure == 3) closed = true;
            if (failure == 4) disconnect();
            if (failure == 5) {
                check(t.session.CancelProcess(), "begin cancel timeout");
                auto expire = timeout;
                expire();
            }
            if (failure == 6)
                check(!retryScheduled && !window.emptyWrites && t.session.CancelProcess(), "cancel at zero credit");
            stall = failure == 3;
            pump([&] { return t.exits; });
            check(order == std::vector<int>{1, 2} && t.exits == 1, "pending completion must precede exit once");
            if (failure == 1 || failure == 4 || failure == 5) pump([&] { return t.disconnected; });
            else cleanup(t);
        }
        {
            int completed = 0;
            Test t;
            prepare(t);
            release(t, singleFile);
            auto* stream = streamOf(t);
            check(t.session.StartProcess(t.line, t.exited), "close on write");
            check(stream->WriteProcess(std::string("\0\n", 2), [&](bool ok) {
                completed += ok ? 1 : -1;
                t.session.Close();
            }), "close reentry");
            pump([&] { return t.disconnected; });
            check(completed == 1 && input == std::string("\0\n", 2) && t.exits == 1 &&
                      !nodes.contains(root), "reentrant Close lost completion or cleanup");
        }
        for (const unsigned code : {14u, 15u, 4u}) {
            Test t;
            prepare(t);
            t.observe();
            writeFailure = code;
            check(publish(t), "failed Linux write request");
            pump([&] { return t.calls; });
            check(t.stages == std::vector<Stage>{Stage::CacheCheck, Stage::Upload, Stage::Cleanup},
                  "failed staging did not report rollback");
            check(t.result == Err::WriteFailed && !nodes.contains(root) && t.transferred == 0 &&
                      t.detail.find("SFTP error=" + std::to_string(code)) != std::string::npos &&
                      (t.detail.find("No space") != std::string::npos) == (code == 14) &&
                      (t.detail.find("Quota") != std::string::npos) == (code == 15), "SFTP storage status");
        }
        {
            Test t;
            prepare(t);
            release(t, singleFile);
            cleanup(t);
            nodes.at(slot).data = "xyz";
            release(t, singleFile);
            check(t.transferred == 3 && uploaded == 6 && borrowed == 0 &&
                      nodes.at(slot).data == "xyz", "bad digest was reused");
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
            nodes[slot] = {LIBSSH2_SFTP_S_IFREG, "xyz", 0700};
            release(t, singleFile);
            check(uploaded == 3 && nodes.at(program).data == "abc" && batches > 0,
                  "same-size corrupt cache was trusted");
            cleanup(t);
            check(nodes.at(slot).data == "xyz",
                  "occupied slots overwritten");
        }
        {
            Test t;
            prepare(t);
            release(t, singleFile);
            t.observe();
            nodes.at(program).data = "xyz";
            check(t.session.StartProcess(t.line, t.exited), "modified program launch request");
            pump([&] { return t.exits; });
            check(execs == 1 && t.exitError == Err::ReadFailed, "executed with modified program");
            check(t.stages == std::vector<Stage>{Stage::Verify}, "bad digest reported launch");
            check(t.session.CleanupTemporary(t.complete), "modified release cleanup");
            pump([&] { return t.calls == 2; });
            check(t.result == Err::CleanupFailed && nodes.at(program).data == "xyz" && returned == 0,
                  "modified release removed or returned");
        }
        {
            Test t;
            prepare(t);
            release(t, singleFile);
            cleanup(t);
            waitRename = true;
            check(publish(t), "publish for cache cancellation");
            pump([] { return renamePending; });
            t.session.Close();
            waitRename = false;
            pump([&] { return t.disconnected; });
            check(t.calls == 3 && t.result == Err::Cancelled && nodes.size() == 5 &&
                  borrowed > 0 && returned == 1 + borrowed && !nodes.contains(root),
                  "cancelled borrow not returned");
        }
        {
            Test t;
            prepare(t);
            release(t, singleFile);
            nodes[root + "/foreign"] = {};
            check(t.session.CleanupTemporary(t.complete), "foreign directory cleanup");
            pump([&] { return t.calls == 2; });
            check(t.result == Err::CleanupFailed && nodes.contains(root + "/foreign") && nodes.contains(root),
                  "removed unexpected directory");
        }
        for (const auto* component : {"/a", "/ab"}) {
            Test t;
            prepare(t);
            link = component;
            nodes[link] = {};
            nodes[link + "/有 空格"] = {};
            check(t.session.PublishTemporary(link + root.substr(2), singleFile, cached, t.complete, {}), "short parent");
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
                  !nodes.contains(program) && !returned,
                  "server ignored executable mode");
        }
        {
            Test t;
            prepare(t);
            check(publish(t), "Linux modified mode");
            pump([&] { return t.calls; });
            nodes.at(program).mode = 0600;
            check(t.session.StartProcess(t.line, t.exited), "Linux start after mode change");
            pump([&] { return t.exits; });
            check(execs == 1 && t.exitError == Err::StatFailed, "executable executed after mode change");
            link = "/a";
            check(t.session.CleanupTemporary(t.complete), "Linux changed parent");
            pump([&] { return t.calls == 2; });
            check(t.result == Err::CleanupFailed && nodes.contains(program) && !removed &&
                      t.detail.find("\ndestination=" + root) != std::string::npos, "unsafe cleanup");
        }
    }
    void interruptPublish(SftpPublishFile payload, bool expire) {
        Test t;
        payload._RelativePath = windows._Executable;
        delayed.enabled = true;
        delayed.quantum = 1;
        check(t.session.PublishTemporary(dest, {payload}, windows, t.complete, {}), "start interrupted publish");
        pump([] { return delayed.left != 0; });
        delayed.replied = true;
        tick(); // zero result, still waiting
        check(!uploaded && !retryScheduled, "zero write advanced publish");
        const auto attempts = delayed.attempts;
        tick();
        // A one-byte sink cannot drain the whole block in one drive. A time
        // slice may expire earlier than the 256 operation budget.
        const auto before = uploaded;
        check(before && before <= 256 && delayed.attempts - attempts == before && retryScheduled,
              "short writes exceeded the drive budget or lost continuation");
        delayed.replied = false;
        tick();
        t.session.Close();
        check(!t.calls && !retryScheduled && timeout && uploaded == before, "discarded pending write");
        if (expire) {
            auto fire = timeout;
            fire();
        } else {
            delayed.replied = true;
        }
        pump([&] { return t.disconnected; });
        delayed.checkBudget();
        check(t.disconnected == 1 && t.calls == 1 && t.transferred == uploaded && !nodes.contains(dest),
              "cancelled publish completed twice or committed");
        if (expire)
            check(t.result == Err::CleanupFailed && uploaded == before
                  && t.detail.find("\nentry=" + file) != std::string::npos, "unconfirmed write timeout");
        else
            check(t.result == Err::Cancelled && uploaded == before + 1 && nodes.size() == 3,
                  "cancel did not drain exactly one pending write and roll back");
    }
    void publishWindow(const std::filesystem::path& path) {
        std::string bytes;
        for (int i = 0; i < 64; ++i) bytes.append(65536, static_cast<char>(i));
        bytes.push_back('!'); // one-byte tail past a whole number of full blocks
        std::ofstream(path, std::ios::binary).write(bytes.data(), bytes.size());
        const auto filename = path.generic_u8string();
        const SftpPublishFile payload{{filename.begin(), filename.end()}, "bulk.bin", bytes.size(),
            "27d13d754b1ba99f8e3afc1770968b4cff8258e75c0c0c85470968b07a57ae0f"};
        interruptPublish(payload, false);
        interruptPublish(payload, true);
        {
            Test t;
            delayed.enabled = delayed.overreport = true;
            check(t.session.Publish(dest, {payload}, t.complete, {}), "start invalid acknowledgement");
            pump([] { return delayed.left != 0; });
            delayed.replied = true;
            pump([&] { return t.calls; });
            check(t.calls == 1 && t.result == Err::WriteFailed && !t.transferred && !uploaded && nodes.size() == 3,
                  "accepted more bytes than offered");
        }
        Test t;
        delayed.enabled = true;
        check(t.session.Publish(dest, {payload}, t.complete,
            [&t](auto*, auto n, auto total) { t.progress.emplace_back(n, total); }), "bulk publish");
        pump([] { return delayed.left != 0; });
        t.stalled(); // wait beyond the progress interval without acknowledging data
        check(!uploaded && !t.calls && !retryScheduled, "premature high-latency progress");
        pump([&] {
            if (delayed.left && !delayed.replied) {
                check(!retryScheduled, "polling during inbound-only wait");
                const auto attempts = delayed.attempts;
                const auto before = uploaded;
                tick();
                check(delayed.attempts == attempts + 1 && uploaded == before, "spun on EAGAIN");
                delayed.replied = true;
                tick();
                check(delayed.attempts == attempts + 2 && uploaded == before, "spun on zero write");
            }
            return t.calls != 0;
        });
        check(t.calls == 1 && t.result == Err::None && uploaded == bytes.size() && t.transferred == uploaded
              && nodes.at(dest + "/bulk.bin").data == bytes && !delayed.left, "bulk data mismatch");
        delayed.checkBudget();
        check(!t.progress.empty() && t.progress.back().first == uploaded, "missing final progress");
        std::uint64_t previous = 0;
        for (const auto& [n, total] : t.progress) {
            check(n > previous && n <= total && total == uploaded, "invalid acknowledged progress");
            previous = n;
        }
        std::cout << "SFTP acknowledged " << uploaded << " bytes, largest offer " << delayed.peak << " bytes\n";
    }
    void cases() {
        linuxCases();
        {
            Test t;
            t.observe();
            pauseWrite = true;
            waitRename = true;
            check(t.session.PublishTemporary(dest, t.files, windows, t.complete,
                      [&t](auto*, auto bytes, auto total) { t.progress.emplace_back(bytes, total); }),
                  "Windows progress request");
            pump([] { return writing; });
            const auto beforeWrite = t.stalled();
            pauseWrite = false;
            pump([] { return renamePending; });
            check(t.stages == std::vector<Stage>{Stage::Upload} && t.reports == beforeWrite + 1,
                  "write did not resume Upload after backpressure");
            const auto before = t.progress.size();
            t.stalled();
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
            check(!t.session.PublishTemporary(dest, t.files, windows, t.complete, {}), "unverified");
        }
        {
            Test t;
            t.observe();
            check(!t.session.StartProcess(t.line, t.exited) && !t.session.CleanupTemporary(t.complete),
                  "no ownership");
            auto invalid = t.files;
            invalid.erase(invalid.begin());
            check(!t.session.PublishTemporary(dest, invalid, windows, t.complete, {}), "missing executable");
            for (const auto* name : {"script.cmd", "tool", "bin/tool.exe", "unsafe&name.exe"}) {
                check(!t.session.PublishTemporary(dest, {{local, name, 3, hash}}, {name, {}}, t.complete, {}),
                      "invalid Windows executable accepted");
            }
            check(!t.session.PublishTemporary(dest, {t.files.front()}, {windows._Executable, "file.bin"},
                                              t.complete, {}) && !t.calls && !uploaded,
                  "Windows accepted Linux cache or performed work after rejection");
            check(t.session.Publish(dest, t.files, t.complete, {}), "ordinary");
            pump([&] { return t.calls; });
            check(!t.session.StartProcess(t.line, t.exited) && !t.session.CleanupTemporary(t.complete),
                  "manual deployment accepted");
            t.session.Close();
            check(nodes.contains(windowsProgram) && !removed, "manual deployment removed");
            check(!t.reports, "ordinary publish reported transfer progress");
        }
        {
            Test t;
            t.observe();
            t.publish();
            check(t.session.StartProcess(t.line, t.exited), "launch");
            check(!t.session.CleanupTemporary(t.complete), "cleanup while launching");
            check(!t.session.SendProcessLine("bad\nline") &&
                      !t.session.SendProcessLine(std::string(32769, 'a')),
                  "invalid lines");
            check(t.session.SendProcessLine("你好"), "send");
            pump([&] { return input == "你好\n"; });
            check(command == "\"C:\\Users\\xxx\\有 "
                             "空格\\scratch-17\\InspectFiles.exe\"",
                  "exec form");
            output = {"OK\r", "\n\xE4", "\xBD\xA0\nEND\n"};
            closed = true;
            pump([&] { return t.exits; });
            check(t.exits == 1 && t.lines == std::vector<std::string>{"OK", "你", "END"} &&
                      t.exitStatus == 17 && t.exitError == Err::None,
                  "stdout or exit");
            check(!t.session.StartProcess(t.line, t.exited) && execs == 1, "double launch");
            t.clean();
            check(t.stages == std::vector<Stage>{Stage::Upload, Stage::Verify, Stage::Launch, Stage::Cleanup},
                  "Windows stages");
        }
        {
            Test t;
            t.observe();
            int first = 0, replacement = 0, afterClear = 0;
            bool cancelled = false;
            t.observer->SetTransferProgress([&](Stage stage) {
                if (stage == Stage::Upload) ++first;
                t.observer->SetTransferProgress([&](Stage next) {
                    if (cancelled) ++afterClear;
                    if (next != Stage::Verify) return;
                    ++replacement;
                    t.observer->SetTransferProgress({});
                    cancelled = t.session.CancelProcess();
                });
                throw std::runtime_error("observer failure");
            });
            t.publish();
            check(t.session.StartProcess(t.line, t.exited), "cancel from verification");
            pump([&] { return t.exits; });
            t.clean();
            check(first == 1 && replacement == 1 && cancelled && t.exits == 1 && t.exitError == Err::Cancelled &&
                  !execs && !t.reports && !afterClear, "observer replacement, unsubscribe or cancellation");
        }
        {
            Test t;
            t.observe();
            int notifications = 0;
            t.observer->SetTransferProgress([&](Stage) {
                ++notifications;
                t.session.Close();
            });
            t.begin();
            pump([&] { return t.disconnected; });
            check(notifications == 1 && t.calls == 1 && t.result == Err::Cancelled && nodes.size() == 3,
                  "close from stage callback");
        }
        {
            Test t;
            t.publish();
            check(t.session.StartProcess(t.line, t.exited), "launch before channel failure");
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
            nodes[windowsProgram].data = "xyz";
            check(t.session.StartProcess(t.line, t.exited), "bad hash request");
            pump([&] { return t.exits; });
            check(execs == 0 && t.exitError == Err::ReadFailed, "modified executable executed");
            t.clean(false);
            check(nodes.contains(windowsProgram), "changed file removed");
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
            check(t.session.StartProcess(t.line, t.exited), "refusal request");
            pump([&] { return t.exits; });
            check(t.exitError == Err::OpenFailed && t.exitStatus == -1, "exec refusal");
            t.clean();
        }
        {
            Test t;
            t.publish();
            check(t.session.StartProcess([&](auto*, auto) { t.session.CancelProcess(); }, t.exited),
                  "start cancel");
            output = {"ready\nno more\n"};
            pump([&] { return t.exits; });
            check(t.exitError == Err::Cancelled && t.exits == 1, "cancel reentry");
            t.clean();
        }
        {
            Test t;
            t.publish();
            check(t.session.StartProcess(t.line, t.exited), "launch for close");
            pump([] { return execs; });
            t.session.Close();
            pump([&] { return t.disconnected; });
            check(t.exitError == Err::Cancelled && t.exits == 1 && nodes.size() == 3,
                  "active program Close must finish, then clean");
        }
        {
            Test t;
            t.publish();
            check(t.session.StartProcess(t.line, t.exited), "launch for stdout validation");
            output = {"invalid\xc0\x80\n"};
            pump([&] { return t.exits; });
            check(t.exitError == Err::ReadFailed && t.lines.empty(), "invalid output delivered");
            t.clean();
        }
        {
            Test t;
            t.publish();
            stall = true;
            check(t.session.StartProcess(t.line, t.exited), "launch for stdin pressure");
            auto* stream = dynamic_cast<ISftpProcessStreamSession*>(static_cast<ISftpSession*>(&t.session));
            check(stream && !stream->WriteProcess("x", [](bool) { std::abort(); }), "binary write to Windows");
            pump([] { return execs; });
            check(t.session.SendProcessLine(std::string(32767, 'a')) &&
                      t.session.SendProcessLine(std::string(32767, 'b')) && !t.session.SendProcessLine(""),
                  "stdin size cap");
            t.session.CancelProcess();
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
            pump([] { return nodes.contains(windowsProgram) && readAgain; });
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
    const auto bulk = dir / "bulk.bin";
    int code = 0;
    try {
        const auto bytes = payload.generic_u8string();
        fixture::local.assign(bytes.begin(), bytes.end());
        const auto other = delta.generic_u8string();
        fixture::changed.assign(other.begin(), other.end());
        std::ofstream(payload, std::ios::binary) << "abc";
        std::ofstream(delta, std::ios::binary) << "xyz";
        fixture::publishWindow(bulk);
        fixture::cases();
        std::cout << "Offline SFTP state and tunnel checks passed (" << checks << " assertions)\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        code = 1;
    }
    fs::remove(payload);
    fs::remove(delta);
    fs::remove(bulk);
    fs::remove(dir);
    return code;
}
