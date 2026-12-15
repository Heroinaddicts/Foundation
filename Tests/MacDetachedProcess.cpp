#include "SafeSystem.hpp"

#include <cerrno>
#include <chrono>
#include <csignal>
#include <iostream>
#include <thread>
#include <unistd.h>

namespace fs = std::filesystem;
namespace Process = FoundationUtils::SafeSystem::Process;

int main(int argc, char** argv) {
    if (argc == 5) {
        if (std::string(argv[2]) != "空 格 '$HOME'" || *argv[3] != '\0'
            || !fs::equivalent(fs::current_path(), argv[4]) || getsid(0) != getpid()) {
            return 2;
        }
        std::ofstream(argv[1]) << getpid();
        return 0;
    }

    const auto original = fs::current_path();
    const auto directory = fs::temp_directory_path() / ("启动 test " + std::to_string(getpid()));
    if (!fs::create_directory(directory)) return 3;
    Process::DetachedProcessResult result;
    const auto executable = fs::absolute(argv[0]).string();
    bool ok = Process::LaunchDetachedProcess(executable,
        {"pid", "空 格 '$HOME'", "", directory.string()}, directory.string(), false, result);
    if (!ok) {
        std::cerr << result._Diagnostic << '\n';
    } else {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        const auto pid = static_cast<pid_t>(result._ProcessId);
        while (pid > 0 && kill(pid, 0) == 0 && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::yield();
        }
        ok = pid > 0 && kill(pid, 0) == -1 && errno == ESRCH;
        pid_t reported = 0;
        std::ifstream(directory / "pid") >> reported;
        ok = ok && reported == pid && fs::current_path() == original;
    }
    fs::remove(directory / "pid");
    fs::remove(directory);
    ok = ok && !Process::LaunchDetachedProcess(executable, {}, directory.string(), false, result)
        && result._ProcessId == Process::InvalidID && !result._Diagnostic.empty()
        && !Process::LaunchDetachedProcess((directory / "missing").string(), {}, "", false, result)
        && result._ProcessId == Process::InvalidID && !result._Diagnostic.empty();
    return ok ? 0 : 1;
}
