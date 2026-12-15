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
    };
    std::map<std::string, Node> nodes;
    const std::string parent = "/C:/Users/xxx/有 空格",
                      dest = parent + "/gs-play-12345678-1234-1234-1234-123456789abc";
    const std::string host = dest + "/" + ISftpDebugSession::LauncherPath;
    std::string file, command, input, link;
    std::deque<std::string> output;
    std::size_t offset = 0;
    bool waitRename = false, renamePending = false, holdRemove = false, closed = false, refuse = false,
         stall = false;
    bool readAgain = false, writeAgain = false, loseRename = false, loseCreate = false, failFree = false;
    int execs = 0, removed = 0;
    unsigned lastError = 0;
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
        failFree = loseCreate = loseRename = false;
        output.clear();
        waitRename = renamePending = holdRemove = closed = refuse = stall = readAgain = writeAgain = false;
        offset = 0;
        execs = removed = 0;
        lastError = 0;
        onActivity = {};
        timeout = {};
    }
    int stat(const char* p, unsigned n, int type, LIBSSH2_SFTP_ATTRIBUTES* attr) {
        check(type == LIBSSH2_SFTP_LSTAT, "followed a link");
        std::string name(p, n);
        auto i = nodes.find(name);
        if (i == nodes.end()) {
            lastError = LIBSSH2_FX_NO_SUCH_FILE;
            return LIBSSH2_ERROR_SFTP_PROTOCOL;
        }
        attr->flags = LIBSSH2_SFTP_ATTR_PERMISSIONS | LIBSSH2_SFTP_ATTR_SIZE;
        attr->permissions = (name == link ? LIBSSH2_SFTP_S_IFLNK : i->second.type) | 0700;
        attr->filesize = i->second.data.size();
        return 0;
    }
    int mkdir(const char* p, unsigned n) {
        if (loseCreate)
            return LIBSSH2_ERROR_SOCKET_DISCONNECT;
        return nodes.emplace(std::string(p, n), Node{}).second ? 0 : LIBSSH2_ERROR_SFTP_PROTOCOL;
    }
    LIBSSH2_SFTP_HANDLE* open(const char* p, unsigned n, unsigned flags) {
        file.assign(p, n);
        offset = 0;
        if (flags == LIBSSH2_FXF_READ) {
            check(nodes.contains(file), "read missing");
        } else {
            check((flags & LIBSSH2_FXF_EXCL) != 0, "not exclusive");
            check(!nodes.contains(file), "unexpected overwrite");
            nodes[file] = {LIBSSH2_SFTP_S_IFREG, {}};
        }
        return mock<LIBSSH2_SFTP_HANDLE>();
    }
    ssize_t write(const char* bytes, std::size_t size) {
        auto n = (std::min)(size, std::size_t(2));
        nodes.at(file).data.append(bytes, n);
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
        return n;
    }
    int rename(const char* p, unsigned pn, const char* q, unsigned qn) {
        if (loseRename)
            return LIBSSH2_ERROR_SOCKET_DISCONNECT;
        if (waitRename) {
            renamePending = true;
            return LIBSSH2_ERROR_EAGAIN;
        }
        std::string from(p, pn), to(q, qn);
        if (nodes.contains(to))
            return LIBSSH2_ERROR_SFTP_PROTOCOL;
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
        command.assign(data, n);
        ++execs;
        return refuse ? -1 : 0;
    }
    ssize_t channelWrite(const char* s, std::size_t n) {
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
    ssize_t channelRead(char* p, std::size_t capacity) {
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
    const std::string hash = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
    std::string local;
    struct Test {
        SftpSession session;
        int calls = 0, disconnected = 0, exits = 0, exitStatus = 0;
        Err result = Err::None, exitError = Err::None;
        std::string detail;
        std::vector<std::string> lines;
        ISftpSession::fSftpUploadComplete complete = [this](auto*, bool ok, Err err, auto,
                                                            const std::string& message) {
            ++calls;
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
    void cases() {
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
    int code = 0;
    try {
        const auto bytes = payload.generic_u8string();
        fixture::local.assign(bytes.begin(), bytes.end());
        std::ofstream(payload, std::ios::binary) << "abc";
        fixture::cases();
        std::cout << "Offline SFTP state and tunnel checks passed (" << checks << " assertions)\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        code = 1;
    }
    fs::remove(payload);
    fs::remove(dir);
    return code;
}
