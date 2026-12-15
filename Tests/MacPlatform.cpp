// Run against a freshly built Foundation dylib, without starting the editor.
#include "FoundationExport.h"
#include "SafeString.hpp"
#include "SafeSystem.hpp"

#include <arpa/inet.h>
#include <mach/mach.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <csignal>
#include <iostream>
#include <thread>

namespace {
using namespace Foundation;
namespace fs = std::filesystem;
namespace SystemUtils = FoundationUtils::SafeSystem;

template<class Predicate>
bool Pump(FoundationApi& api, Predicate done) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!done() && std::chrono::steady_clock::now() < deadline) {
        api.Update();
        std::this_thread::yield();
    }
    return done();
}

bool CheckHost() {
    const auto host = mach_host_self();
    mach_port_urefs_t before = 0, after = 0;
    SystemUtils::Hardware::HostResourceCounters counters;
    bool ok = mach_port_get_refs(mach_task_self(), host, MACH_PORT_RIGHT_SEND, &before) == KERN_SUCCESS;
    for (int i = 0; i < 20 && ok; ++i) {
        ok = SystemUtils::Hardware::ReadHostResourceCounters(".", counters)
            && counters._CpuAvailable && counters._DiskAvailable && counters._MemoryAvailable;
    }
    ok = ok && mach_port_get_refs(mach_task_self(), host, MACH_PORT_RIGHT_SEND, &after) == KERN_SUCCESS;
    mach_port_deallocate(mach_task_self(), host);
    return ok && before == after && !SystemUtils::File::GetCurrentExecutablePath().empty()
        && FoundationUtils::SafeString::UTF8ToGBK("中文") == "\xd6\xd0\xce\xc4"
        && FoundationUtils::SafeString::UnicodeEscapeToWString("\\u4e2d") == L"中";
}

class Session final : public ITcpSession {
public:
    std::string Bytes;
    bool Connected = false;
    bool Closed = false;
    void OnConnected() override { Connected = true; }
    void OnDisconnected() override { Closed = true; }
    int OnReceive(const void* bytes, int size) override {
        Bytes.append(static_cast<const char*>(bytes), size);
        return size;
    }
};

bool CheckTcp(FoundationApi& api, Session& session) {
    const int listener = socket(AF_INET, SOCK_STREAM, 0);
    if (listener < 0) return false;
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t length = sizeof(address);
    pollfd ready{listener, POLLIN, 0};
    const bool connected = bind(listener, reinterpret_cast<sockaddr*>(&address), length) == 0
        && getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length) == 0
        && listen(listener, 1) == 0
        && api.NetApi()->LaunchTcpSession(&session, "127.0.0.1", ntohs(address.sin_port), 8192)
        && Pump(api, [&] { return session.Connected; })
        && poll(&ready, 1, 1000) == 1 && (ready.revents & POLLIN);
    const int peer = connected ? accept(listener, nullptr, nullptr) : -1;
    close(listener);
    if (peer < 0) return false;
    const bool sent = send(peer, "last frame", 10, MSG_NOSIGNAL) == 10;
    close(peer);
    return sent && Pump(api, [&] { return session.Closed; }) && session.Bytes == "last frame";
}

class Timer final : public ITimer {
public:
    int Count = 0;
    void OnTimer(int, UInt64, Int64) override { ++Count; }
};

struct State {
    Session Peer;
    Timer Tick;
    std::string Output, Error;
    bool Echoed = false;
    bool Created = false;
    int Exit = -1;
};

bool CheckSystem(FoundationApi& api, State& state, const fs::path& dir) {
    auto& system = *api.SystemApi();
    SystemProcessStartInfo info;
    info._Executable = "/bin/sh";
    info._WorkingDirectory = dir.string();
    info._CaptureOutput = true;
    info._TerminateWithOwner = true;
    info._Arguments = {"-c", "printf '%s' \"$GS_TEST_VALUE\"; printf err >&2; exit 7"};
    info._Environment = {{"GS_TEST_VALUE", "中文 test"}};
    SystemProcessCallbacks callbacks;
    callbacks._OutputReceived = [&](const auto& text) { state.Output += text; };
    callbacks._ErrorReceived = [&](const auto& text) { state.Error += text; };
    callbacks._Exited = [&](const auto& exit) { state.Exit = static_cast<int>(exit._ExitCode); };
    SystemError error;
    auto* child = system.StartProcess(info, callbacks, &error);
    if (!child || !Pump(api, [&] { return state.Exit != -1; })
        || state.Exit != 7 || state.Output != "中文 test" || state.Error != "err") return false;
    child->Release();
    info._Environment = {{"bad=name", "private-value"}};
    if (system.StartProcess(info, {}, &error) || error._Code != eSystemErrorCode::InvalidArgument
        || error._Message.find("private-value") != std::string::npos) return false;
    info._Environment = {{"GS_TEST_VALUE", "\xff"}};
    if (system.StartProcess(info, {}, &error) || error._Code != eSystemErrorCode::InvalidArgument) return false;
    info._Environment.clear();
    info._Executable = "/";
    if (system.StartProcess(info, {}, &error) || error._Code != eSystemErrorCode::ProcessLaunchFailed) return false;

    SystemIpcServerCallbacks serverCallbacks;
    serverCallbacks._MessageReceived = [](auto* connection, const auto& message) {
        connection->Send(message.data(), message.size());
    };
    auto* server = system.CreateLocalIpcServer(serverCallbacks, &error);
    if (!server) return false;
    SystemIpcConnectionCallbacks clientCallbacks;
    clientCallbacks._MessageReceived = [&](const auto& data) { state.Echoed = data == std::vector<UInt8>{1, 2, 3}; };
    auto* client = system.ConnectLocalIpc(server->GetEndpoint(), clientCallbacks, &error);
    const UInt8 data[]{1, 2, 3};
    if (!client || !client->Send(data, sizeof(data)) || !Pump(api, [&] { return state.Echoed; })) return false;
    client->Release();
    server->Release();
    return true;
}

// Exit without Foundation cleanup. The child has a bounded lifetime even if
// the owner monitor regresses. Only the private test directory carries its PID.
[[noreturn]] void RunOwner(const char* library, const fs::path& pidPath) {
    auto* api = GetFoundationApi(library);
    if (!api || !api->Initialize(0, nullptr) || !api->Launch()) _exit(1);
    SystemProcessStartInfo info;
    info._Executable = "/bin/sleep";
    info._Arguments = {"8"};
    info._TerminateWithOwner = true;
    auto* child = api->SystemApi()->StartProcess(info, {});
    if (!child) _exit(2);
    std::ofstream(pidPath) << child->GetProcessId();
    _exit(0);
}

bool CheckOwner(FoundationApi& api, State& state, const fs::path& dir, const char* library) {
    SystemProcessStartInfo info;
    info._Executable = SystemUtils::File::GetCurrentExecutablePath();
    info._Arguments = {library, "--owner", (dir / "child.pid").string()};
    state.Exit = -1;
    SystemProcessCallbacks callbacks;
    callbacks._Exited = [&](const auto& exit) { state.Exit = static_cast<int>(exit._ExitCode); };
    auto* owner = api.SystemApi()->StartProcess(info, callbacks);
    if (!owner || !Pump(api, [&] { return state.Exit != -1; }) || state.Exit != 0) return false;
    owner->Release();
    pid_t pid = 0;
    std::ifstream(dir / "child.pid") >> pid;
    return pid > 1 && Pump(api, [&] { return kill(pid, 0) == -1 && errno == ESRCH; });
}

bool CheckFiles(FoundationApi& api, State& state, const fs::path& dir) {
    if (!api.SystemApi()->FileSystemWatcher(dir.string(), nullptr,
        [&](const auto& event, const auto& name, const auto& ext, void*) {
            if (event.Action == eFileSystemAction::Create && name == "映射" && ext == "txt") state.Created = true;
        })) return false;
    const auto file = dir / "映射.txt";
    std::ofstream(file) << "abc";
    if (!Pump(api, [&] { return state.Created; })) return false;
    auto* mapping = api.MemoryApi()->CreateMMap(file.string(), eAccess::ReadWrite);
    if (!mapping || mapping->Length() != 3) return false;
    *static_cast<char*>(mapping->Address()) = 'z';
    api.MemoryApi()->CloseMMap(mapping);
    std::string value;
    std::ifstream(file) >> value;
    return value == "zbc";
}
}

int main(int argc, char** argv) {
    if (argc == 4 && std::string(argv[2]) == "--owner") RunOwner(argv[1], argv[3]);
    if (argc != 2 || !CheckHost()) return 1;
    const auto dir = fs::temp_directory_path() / ("Foundation test " + std::to_string(getpid()));
    if (!fs::create_directory(dir)) return 2;
    State state; // Callback targets outlive ReleaseFoundation, including on failure.
    auto* api = Foundation::GetFoundationApi(argv[1]);
    int result = 0;
    if (!api || !api->Initialize(argc, argv) || !api->Launch()) result = 3;
    else if (!CheckSystem(*api, state, dir)) result = 4;
    else if (!CheckOwner(*api, state, dir, argv[1])) result = 9;
    else if (!CheckFiles(*api, state, dir)) result = 5;
    else if (!CheckTcp(*api, state.Peer)) result = 6;
    else {
        api->TimerApi()->StartTimer(&state.Tick, 1, 2, 1, 2, 0, __FILE__, __LINE__);
        if (!Pump(*api, [&] { return state.Tick.Count == 1; })) result = 7;
    }
    if (api) {
        const auto library = fs::path(argv[1]) / "libFoundation.dylib";
        void* handle = dlopen(library.c_str(), RTLD_NOLOAD | RTLD_NOW);
        const auto release = handle ? reinterpret_cast<Foundation::fReleaseFoundation>(
            dlsym(handle, "ReleaseFoundation")) : nullptr;
        if (release) release(api);
        else {
            api->Release();
            result = 8;
        }
        if (handle) dlclose(handle);
    }
    fs::remove(dir / "child.pid");
    fs::remove(dir / "映射.txt");
    fs::remove(dir);
    std::cout << "MacPlatform result " << result << '\n';
    return result;
}
