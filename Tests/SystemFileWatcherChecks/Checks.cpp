#include "SystemFileWatchers.h"

#include <windows.h>
#include <array>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <thread>

namespace {
    using namespace Foundation;
    namespace fs = std::filesystem;
    using namespace std::chrono_literals;
    using Action = eFileSystemAction;
    using Events = std::vector<FileSystemWatcherEvent>;

    std::string Utf8(const fs::path& path) {
        const auto value = path.generic_u8string();
        return {value.begin(), value.end()};
    }

    void Write(const fs::path& path, unsigned index) {
        std::array<unsigned, 400> contents;
        contents.fill(index);
        std::ofstream out;
        out.exceptions(std::ios::badbit | std::ios::failbit);
        out.open(path, std::ios::binary);
        out.write(reinterpret_cast<const char*>(contents.data()), sizeof(contents));
        out.close();
    }

    void Watch(SystemFileWatchers& service, const fs::path& path, Events& events) {
        std::string error;
        if (!service.Add(Utf8(path), nullptr, [&](const auto& event, const auto&, const auto&, void*) {
            events.push_back(event);
        }, error)) {
            throw std::runtime_error("watch registration failed: " + error);
        }
    }

    void Expect(SystemFileWatchers& service, Events& events, Action action,
                const fs::path& path, const fs::path& old = {}, eWatcherType type = eWatcherType::File) {
        const auto end = std::chrono::steady_clock::now() + 5s;
        do {
            service.Dispatch();
            for (const auto& event : events) {
                if (event.Action == action && event.Type == type && event.Path == Utf8(path) &&
                    event.OldPath == Utf8(old)) {
                    events.clear();
                    return;
                }
            }
            std::this_thread::sleep_for(5ms);
        } while (std::chrono::steady_clock::now() < end);
        throw std::runtime_error("missing action " + std::to_string(static_cast<int>(action)) +
                                 " for " + Utf8(path) + " from " + Utf8(old));
    }

    void CheckSnapshot(const fs::path& root) {
        // More than one directory page. Identity from the snapshot must match
        // subsequent named lookups, even for the last entries.
        for (int i = 0; i < 320; ++i) Write(root / ("seed-" + std::to_string(i)), i);
        Events events, children;
        SystemFileWatchers service;
        Watch(service, root, events);
        for (const int index : {0, 180, 319}) {
            const auto from = root / ("seed-" + std::to_string(index));
            const auto to = root / ("new-" + std::to_string(index));
            fs::rename(from, to);
            Expect(service, events, Action::Rename, to, from);
        }
        const auto folder = root / L"child";
        const auto item = folder / L"item";
        fs::create_directory(folder);
        Write(item, 1);
        Expect(service, events, Action::Create, folder, {}, eWatcherType::Directory);
        Watch(service, folder, children);
        fs::remove(item);
        fs::remove(folder);
        Expect(service, children, Action::Delete, item);
        Expect(service, events, Action::Delete, folder, {}, eWatcherType::Directory);
        service.Stop();
    }

    void CheckRemoval(const fs::path& root) {
        const auto parent = root / L"parent";
        const auto watched = parent / L"watched";
        const auto item = watched / L"file";
        fs::create_directories(watched);
        Write(item, 1);
        Events events;
        SystemFileWatchers service;
        Watch(service, watched, events);
        fs::remove(item);
        fs::remove(watched);
        fs::remove(parent);
        Expect(service, events, Action::Delete, item);
        service.Stop();
    }

    void CheckReplacements(const fs::path& root) {
        const auto target = root / L"条目.dat";
        Write(target, 0);
        Events directory, file;
        SystemFileWatchers service;
        Watch(service, root, directory);
        Watch(service, root / L"条目.DAT", file);

        // The worker must observe changes without holding the file being replaced.
        unsigned count = 0;
        for (const auto delay : {0ms, 2ms, 4ms}) {
            for (int i = 0; i < (delay == 0ms ? 2048 : 64); ++i) {
                const auto temp = root / (L"write-" + std::to_wstring(++count));
                Write(temp, count);
                if (!MoveFileExW(temp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING)) {
                    const DWORD error = GetLastError();
                    throw std::runtime_error("replacement " + std::to_string(count) +
                                             " failed with Win32 error " + std::to_string(error));
                }
                service.Dispatch();
                std::this_thread::sleep_for(delay);
            }
        }
        Expect(service, directory, Action::Modify, target);
        Expect(service, file, Action::Modify, target);
        std::array<unsigned, 400> contents{};
        std::ifstream input(target, std::ios::binary);
        if (!input.read(reinterpret_cast<char*>(contents.data()), sizeof(contents)) || input.peek() != EOF) {
            throw std::runtime_error("wrong replacement size");
        }
        input.close();
        for (const unsigned value : contents) {
            if (value != count) throw std::runtime_error("wrong replacement contents");
        }
        std::printf("%u atomic replacements succeeded\n", count);

        const auto link = root / L"link.dat";
        fs::create_hard_link(target, link);
        Expect(service, directory, Action::Create, link);
        const auto upper = root / L"条目.DAT";
        fs::rename(target, upper);
        Expect(service, directory, Action::Modify, upper, target);
        Expect(service, file, Action::Modify, upper, target);
        const auto renamed = root / L"renamed.DAT";
        fs::rename(upper, renamed);
        Expect(service, directory, Action::Rename, renamed, upper);
        Expect(service, file, Action::Rename, renamed, upper);
        fs::remove(renamed);
        Expect(service, directory, Action::Delete, renamed);
        Expect(service, file, Action::Delete, renamed);
        const auto folder = root / L"folder", moved = root / L"moved";
        fs::create_directory(folder);
        Expect(service, directory, Action::Create, folder, {}, eWatcherType::Directory);
        fs::rename(folder, moved);
        Expect(service, directory, Action::Rename, moved, folder, eWatcherType::Directory);
        fs::remove(moved);
        Expect(service, directory, Action::Delete, moved, {}, eWatcherType::Directory);
        service.Stop();
    }
}

int main() {
    const auto root = fs::current_path() / ("watch-" + std::to_string(GetCurrentProcessId()));
    if (!fs::create_directory(root)) return 1;
    int result = 0;
    try {
        CheckReplacements(root);
        CheckSnapshot(root);
        CheckRemoval(root);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        result = 1;
    }
    fs::remove_all(root);
    return result;
}
