#pragma once

#if defined(__APPLE__)
#include "ISystemApi.h"

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <crt_externs.h>
#include <fcntl.h>
#include <iconv.h>
#include <map>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

namespace Foundation::MacProcess {
    inline bool ValidText(const std::string& text) {
        if (text.find('\0') != std::string::npos) return false;
        if (text.empty()) return true;
        iconv_t converter = iconv_open("UTF-32LE", "UTF-8");
        if (converter == (iconv_t)-1) return false;
        char* input = const_cast<char*>(text.data());
        size_t left = text.size();
        while (left) {
            char buffer[256];
            char* output = buffer;
            size_t space = sizeof(buffer);
            if (iconv(converter, &input, &left, &output, &space) == static_cast<size_t>(-1)
                && errno != E2BIG) break;
        }
        iconv_close(converter);
        return !left;
    }

    // All allocations and environment changes happen in the parent. Never
    // run setenv or C++ code in a forked copy of a multithreaded editor.
    inline bool PrepareEnvironment(const SystemProcessStartInfo& info,
        std::vector<std::string>& storage, std::vector<char*>& environment) {
        std::map<std::string, std::string> values;
        for (char** item = *_NSGetEnviron(); item && *item; ++item) {
            const std::string entry(*item);
            const auto separator = entry.find('=');
            if (separator != std::string::npos) {
                values[entry.substr(0, separator)] = entry.substr(separator + 1);
            }
        }
        for (const auto& variable : info._Environment) {
            if (variable._Name.empty() || variable._Name.find('=') != std::string::npos
                || !ValidText(variable._Name) || !ValidText(variable._Value)) {
                return false;
            }
            values[variable._Name] = variable._Value;
        }
        storage.reserve(values.size());
        environment.reserve(values.size() + 1);
        for (const auto& [name, value] : values) {
            storage.push_back(name + "=" + value);
            environment.push_back(storage.back().data());
        }
        environment.push_back(nullptr);
        return true;
    }

    // macOS has no parent-death signal. A separate session waits for EOF on
    // a private pipe. Only a numeric process group ID reaches this fixed
    // command, never the executable, its arguments or its environment.
    inline int StartMacOwnerMonitor(pid_t group, int& writer, pid_t& monitor) {
        char groupText[32];
        std::snprintf(groupText, sizeof(groupText), "%d", group);
        char shell[] = "/bin/sh", option[] = "-c", name[] = "FoundationOwner";
        char script[] = "read -r unused; kill -KILL -- \"-$1\"";
        char* arguments[] = {shell, option, script, name, groupText, nullptr};
        char* environment[] = {nullptr};
        int channel[2];
        if (pipe(channel) != 0) return errno;
        if (fcntl(channel[1], F_SETFD, FD_CLOEXEC) < 0) {
            const int code = errno;
            close(channel[0]);
            close(channel[1]);
            return code;
        }
        posix_spawn_file_actions_t actions{};
        posix_spawnattr_t attributes{};
        int code = posix_spawn_file_actions_init(&actions);
        const bool haveActions = !code;
        if (!code) code = posix_spawnattr_init(&attributes);
        const bool haveAttributes = !code;
        if (!code) code = posix_spawnattr_setflags(&attributes,
            POSIX_SPAWN_CLOEXEC_DEFAULT | POSIX_SPAWN_SETSID);
        if (!code) code = posix_spawn_file_actions_adddup2(&actions, channel[0], STDIN_FILENO);
        if (!code) code = posix_spawn(&monitor, shell, &actions, &attributes, arguments, environment);
        if (haveAttributes) posix_spawnattr_destroy(&attributes);
        if (haveActions) posix_spawn_file_actions_destroy(&actions);
        close(channel[0]);
        if (code) close(channel[1]);
        else writer = channel[1];
        return code;
    }

    inline void FinishMacOwnerMonitor(int writer, pid_t monitor) {
        close(writer);
        while (waitpid(monitor, nullptr, 0) < 0 && errno == EINTR) {}
    }

    inline int Spawn(const SystemProcessStartInfo& info, char** arguments,
        char** environment, int output, int diagnostics, pid_t& pid, int& writer, pid_t& monitor) {
        posix_spawn_file_actions_t actions{};
        int code = posix_spawn_file_actions_init(&actions);
        if (code) return code;
        posix_spawnattr_t attributes{};
        code = posix_spawnattr_init(&attributes);
        if (code) {
            posix_spawn_file_actions_destroy(&actions);
            return code;
        }
        short flags = POSIX_SPAWN_CLOEXEC_DEFAULT;
        if (info._TerminateWithOwner) {
            flags |= POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_START_SUSPENDED;
            code = posix_spawnattr_setpgroup(&attributes, 0);
        }
        if (!code) code = posix_spawnattr_setflags(&attributes, flags);
        if (!code && !info._WorkingDirectory.empty()) {
#if __MAC_OS_X_VERSION_MIN_REQUIRED >= 260000
            code = posix_spawn_file_actions_addchdir(&actions, info._WorkingDirectory.c_str());
#else
            code = posix_spawn_file_actions_addchdir_np(&actions, info._WorkingDirectory.c_str());
#endif
        }
        // Keep only standard streams. An unrelated child inheriting a pipe
        // writer would prevent the first process's exit callback forever.
        for (int fd = STDIN_FILENO; !code && fd <= STDERR_FILENO; ++fd) {
            if (info._CaptureOutput && fd != STDIN_FILENO) {
                code = posix_spawn_file_actions_adddup2(&actions,
                    fd == STDOUT_FILENO ? output : diagnostics, fd);
            } else if (fcntl(fd, F_GETFD) != -1) {
                code = posix_spawn_file_actions_addinherit_np(&actions, fd);
            }
        }
        if (!code) {
            code = posix_spawn(&pid, info._Executable.c_str(), &actions, &attributes,
                arguments, environment);
        }
        posix_spawnattr_destroy(&attributes);
        posix_spawn_file_actions_destroy(&actions);
        if (!code && info._TerminateWithOwner) {
            code = StartMacOwnerMonitor(pid, writer, monitor);
            if (!code && kill(pid, SIGCONT) != 0) {
                code = errno;
                FinishMacOwnerMonitor(writer, monitor);
            }
            if (code) {
                kill(pid, SIGKILL);
                while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
            }
        }
        return code;
    }
}
#endif
