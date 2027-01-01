#include "SystemFileWatchers.h"
#include "SafeQueue.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <map>
#include <set>
#include <sys/stat.h>
#include <thread>
#include <utility>
#include <vector>

#include <uv.h>

#if defined(_WIN32)
#include <winternl.h>
#include <optional>
#include <string_view>
#endif

namespace Foundation {
    namespace {
        std::filesystem::path NativePath(const std::string& value) {
            return std::filesystem::path(std::u8string(value.begin(), value.end()));
        }

        std::string Utf8Path(const std::filesystem::path& value) {
            const std::u8string text = value.generic_u8string();
            return std::string(text.begin(), text.end());
        }

        bool ExtensionCaseOnly(const std::string& oldPath, const std::string& newPath) {
            const std::filesystem::path oldName = NativePath(oldPath), newName = NativePath(newPath);
            if (oldName.parent_path() != newName.parent_path() || oldName.stem() != newName.stem()) {
                return false;
            }
            const std::string oldExtension = Utf8Path(oldName.extension());
            const std::string newExtension = Utf8Path(newName.extension());
            if (oldExtension.empty() || oldExtension == newExtension ||
                oldExtension.size() != newExtension.size()) {
                return false;
            }
            const auto fold = [](unsigned char value) {
                return value >= 'A' && value <= 'Z' ? value + ('a' - 'A') : value;
            };
            for (std::size_t i = 0; i < oldExtension.size(); ++i) {
                if (fold(oldExtension[i]) != fold(newExtension[i])) {
                    return false;
                }
            }
            return true;
        }

        using FileIdentity = std::pair<uint64_t, uint64_t>;

        struct Entry {
            bool Directory = false;
            FileIdentity Identity{}; // Device and inode/file ID; hard links share this.
            std::uintmax_t Size = 0;
            uv_timespec_t Modified{};
            uv_timespec_t Changed{};
            uv_timespec_t Birth{};
        };

        enum class EntryResult { Present, Missing, Failed, Other };

        EntryResult FileError(const int error) {
            return error == UV_ENOENT || error == UV_ENOTDIR
                ? EntryResult::Missing : EntryResult::Failed;
        }

        EntryResult RealPath(const std::string& path, std::string& actual);

#if defined(_WIN32)
        uv_timespec_t FileTime(const LARGE_INTEGER ticks) {
            constexpr auto ticksPerSecond = 10000000LL;
            constexpr auto epochSeconds = 11644473600LL; // 1601 to 1970.
            return {static_cast<long>(ticks.QuadPart / ticksPerSecond - epochSeconds),
                    static_cast<long>(ticks.QuadPart % ticksPerSecond * 100)};
        }

        // A metadata handle on a regular file can block an atomic replacement even
        // with FILE_SHARE_DELETE. Query its parent index by name, or page through
        // that same index once for the initial snapshot and overflow recovery.
        using QueryDirectory = NTSTATUS (NTAPI*)(HANDLE, HANDLE, PIO_APC_ROUTINE, PVOID, PIO_STATUS_BLOCK,
                                                 PVOID, ULONG, FILE_INFORMATION_CLASS, BOOLEAN, PUNICODE_STRING, BOOLEAN);

        Entry IndexedEntry(const FILE_ID_BOTH_DIR_INFO& info, DWORD volume) {
            Entry entry;
            entry.Directory = (info.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            entry.Identity = {volume, static_cast<uint64_t>(info.FileId.QuadPart)};
            entry.Size = info.EndOfFile.QuadPart;
            entry.Modified = FileTime(info.LastWriteTime);
            entry.Changed = FileTime(info.ChangeTime);
            entry.Birth = FileTime(info.CreationTime);
            return entry;
        }

        template<class Visit>
        std::optional<EntryResult> ReadIndex(std::filesystem::path parent, std::wstring name, Visit visit) {
            static const auto ntdll = GetModuleHandleW(L"ntdll.dll");
            static const auto query = reinterpret_cast<QueryDirectory>(GetProcAddress(ntdll, "NtQueryDirectoryFile"));
            static const auto toError = reinterpret_cast<decltype(&RtlNtStatusToDosError)>(
                GetProcAddress(ntdll, "RtlNtStatusToDosError"));
            if (!query || !toError) return std::nullopt;

            const HANDLE directory = CreateFileW(parent.make_preferred().c_str(), FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
            if (directory == INVALID_HANDLE_VALUE) return FileError(uv_translate_sys_error(GetLastError()));

            const auto read = [&]() -> std::optional<EntryResult> {
                BY_HANDLE_FILE_INFORMATION volume{};
                if (!GetFileInformationByHandle(directory, &volume)) return EntryResult::Failed;
                const auto length = static_cast<USHORT>(name.size() * sizeof(wchar_t));
                UNICODE_STRING filter{length, length, name.data()};
                constexpr auto idBoth = static_cast<FILE_INFORMATION_CLASS>(37); // FileIdBothDirectoryInformation
                constexpr auto header = offsetof(FILE_ID_BOTH_DIR_INFO, FileName);
                alignas(FILE_ID_BOTH_DIR_INFO) unsigned char buffer[16 * 1024];
                for (bool first = true; ; first = false) {
                    IO_STATUS_BLOCK io{};
                    const NTSTATUS status = query(directory, nullptr, nullptr, nullptr, &io, buffer, sizeof(buffer),
                                                  idBoth, !name.empty(), name.empty() ? nullptr : &filter, first);
                    if (status != 0) {
                        const DWORD error = toError(status);
                        if (error == ERROR_NO_MORE_FILES && name.empty()) return EntryResult::Present;
                        if (first && (error == ERROR_INVALID_FUNCTION || error == ERROR_NOT_SUPPORTED)) return std::nullopt;
                        return FileError(uv_translate_sys_error(error));
                    }
                    if (io.Information < header || io.Information > sizeof(buffer)) return EntryResult::Failed;
                    for (size_t pos = 0; ; ) {
                        const auto& info = *reinterpret_cast<const FILE_ID_BOTH_DIR_INFO*>(buffer + pos);
                        const auto left = io.Information - pos;
                        if (left < header || !info.FileNameLength || info.FileNameLength % sizeof(wchar_t) ||
                            info.FileNameLength > left - header) return EntryResult::Failed;
                        const auto state = visit(info, volume.dwVolumeSerialNumber);
                        if (state != EntryResult::Present || !name.empty()) return state;
                        const auto next = info.NextEntryOffset;
                        if (!next) break;
                        if (next < header + info.FileNameLength || next >= left || next % alignof(FILE_ID_BOTH_DIR_INFO)) {
                            return EntryResult::Failed;
                        }
                        pos += next;
                    }
                }
            };
            try {
                const auto result = read();
                CloseHandle(directory);
                return result;
            } catch (...) {
                CloseHandle(directory);
                throw;
            }
        }

        std::optional<EntryResult> ReadWindowsFile(const std::string& path, Entry* entry, std::string* actual) {
            const auto native = NativePath(path);
            const auto name = native.filename().wstring();
            if (name.empty() || name == L"." || name == L"..") return std::nullopt;
            if (name.size() > MAX_PATH || name.find_first_of(L"*?<>\"") != std::wstring::npos) {
                return EntryResult::Failed;
            }
            const auto parent = native.has_parent_path() ? native.parent_path() : std::filesystem::path(L".");
            return ReadIndex(parent, name, [&](const FILE_ID_BOTH_DIR_INFO& info, DWORD volume) -> std::optional<EntryResult> {
                // Retain libuv's directory canonicalization and reparse point checks.
                if (info.FileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) return std::nullopt;
                if (entry) *entry = IndexedEntry(info, volume);
                if (actual) {
                    std::string resolved;
                    const auto state = RealPath(Utf8Path(parent), resolved);
                    if (state != EntryResult::Present) return state;
                    const std::wstring spelling(info.FileName, info.FileNameLength / sizeof(wchar_t));
                    *actual = Utf8Path(NativePath(resolved) / spelling);
                }
                return EntryResult::Present;
            });
        }
#endif

        EntryResult ReadEntry(const std::string& path, Entry& entry, std::string* actual = nullptr) {
#if defined(_WIN32)
            if (const auto state = ReadWindowsFile(path, &entry, actual)) return *state;
#endif
            uv_fs_t request{};
            const int result = uv_fs_lstat(nullptr, &request, path.c_str(), nullptr);
            const uv_stat_t status = request.statbuf;
            uv_fs_req_cleanup(&request);
            if (result < 0) {
                return FileError(result);
            }
#if defined(_WIN32)
            const auto type = status.st_mode & _S_IFMT;
            entry.Directory = type == _S_IFDIR;
            const bool regular = type == _S_IFREG;
#else
            entry.Directory = S_ISDIR(status.st_mode);
            const bool regular = S_ISREG(status.st_mode);
#endif
            if (!entry.Directory && !regular) {
                return EntryResult::Other; // Do not follow symlinks out of the watched tree.
            }
            entry.Identity = {status.st_dev, status.st_ino};
            entry.Size = status.st_size;
            entry.Modified = status.st_mtim;
            entry.Changed = status.st_ctim;
            entry.Birth = status.st_birthtim;
            return actual ? RealPath(path, *actual) : EntryResult::Present;
        }

        EntryResult ResolvePath(const std::string& path, std::string& actual) {
#if defined(_WIN32)
            if (const auto state = ReadWindowsFile(path, nullptr, &actual)) return *state;
#endif
            return RealPath(path, actual);
        }

        EntryResult RealPath(const std::string& path, std::string& actual) {
            uv_fs_t request{};
            const int result = uv_fs_realpath(nullptr, &request, path.c_str(), nullptr);
            if (result < 0) {
                uv_fs_req_cleanup(&request);
                return FileError(result);
            }
            try {
                // realpath returns the filesystem's spelling on macOS/Windows.
                actual = Utf8Path(NativePath(static_cast<const char*>(request.ptr)).lexically_normal());
            } catch (...) {
                uv_fs_req_cleanup(&request);
                throw;
            }
            uv_fs_req_cleanup(&request);
            return EntryResult::Present;
        }

        bool SameTime(const uv_timespec_t& left, const uv_timespec_t& right) {
            return left.tv_sec == right.tv_sec && left.tv_nsec == right.tv_nsec;
        }

        bool FileChanged(const Entry& previous, const Entry& current) {
            return previous.Identity != current.Identity || previous.Size != current.Size ||
                !SameTime(previous.Modified, current.Modified) ||
                !SameTime(previous.Changed, current.Changed) ||
                !SameTime(previous.Birth, current.Birth);
        }

        bool ScanChildren(const std::string& path, std::map<std::string, Entry>& entries) {
            std::map<std::string, Entry> result;
#if defined(_WIN32)
            const auto parent = NativePath(path);
            const auto scan = ReadIndex(parent, {}, [&](const FILE_ID_BOTH_DIR_INFO& info, DWORD volume) {
                const std::wstring_view name(info.FileName, info.FileNameLength / sizeof(wchar_t));
                if (name == L"." || name == L"..") return EntryResult::Present;
                const auto child = Utf8Path(parent / name);
                Entry entry = IndexedEntry(info, volume);
                if (info.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
                    const auto state = ReadEntry(child, entry);
                    if (state == EntryResult::Failed) return state;
                    if (state != EntryResult::Present) return EntryResult::Present;
                }
                result.emplace(child, entry);
                return EntryResult::Present;
            });
            if (scan) {
                if (*scan != EntryResult::Present) return false;
                entries.swap(result);
                return true;
            }
#endif
            std::error_code error;
            std::filesystem::directory_iterator iterator(NativePath(path), error);
            const std::filesystem::directory_iterator end;
            if (error) {
                return false;
            }
            while (iterator != end) {
                const std::string child = Utf8Path(iterator->path());
                Entry entry;
                const EntryResult state = ReadEntry(child, entry);
                if (state == EntryResult::Failed) {
                    return false; // An unreadable directory must not look empty.
                }
                if (state == EntryResult::Present) {
                    result.emplace(child, entry);
                }
                iterator.increment(error);
                if (error) {
                    return false;
                }
            }
            entries.swap(result);
            return true;
        }

    }

    struct SystemFileWatchers::State {

        struct Watch;

        struct Handle {
#if defined(_WIN32)
            uv_async_t Native{};
            HANDLE Directory = INVALID_HANDLE_VALUE;
            PTP_IO Io = nullptr;
            OVERLAPPED Request{};
            alignas(FILE_NOTIFY_INFORMATION) unsigned char Buffer[4096];
            std::atomic<int> Received{0}; // Bytes, zero for overflow, or a negative libuv error.
            bool ReadFailed = false; // Worker only. Recover on its existing directory check.
#else
            uv_fs_event_t Native{};
#endif
            Watch* Owner = nullptr;
            bool Parent = false;
            bool Initialized = false;
        };

        struct Watch {
            State* Service = nullptr;
            UInt64 ID = 0;
            std::string Path;
            std::string ParentPath;
            Entry Self;
            Entry DirectoryCheckpoint; // Metadata corresponding to the last full child snapshot.
            std::map<std::string, Entry> Children;
            std::map<FileIdentity, std::set<std::string>> PathsByIdentity;
            std::set<std::string> DirtyChildren;
            std::set<std::string> ParentCandidates;
            bool RescanChildren = false;
            bool RescanParent = false;
            Handle ParentHandle;
            Handle ContentsHandle;
            unsigned OpenHandles = 0;
            bool Closing = false;
        };

        struct Registration {
            void* Context = nullptr; // Borrowed until Stop(), not owned by Foundation.
            fOnWatcherCallback Callback;
        };

        struct Event {
            UInt64 ID;
            FileSystemWatcherEvent Data;
            std::string Name;
            std::string Extension;
            bool Terminal = false;
            bool Notify = true;
        };

        struct Command {
            UInt64 ID = 0;
            std::string Path;
            std::atomic<bool> Done{false};
            bool Success = false;
            std::string Error;
        };

        const std::thread::id OwnerThread = std::this_thread::get_id();
        // Registrations and dispatch state are touched exclusively by OwnerThread.
        std::map<UInt64, Registration> Registrations;
        UInt64 NextID = 0;
        bool Started = false;
        bool Stopped = false;
        bool Dispatching = false;

        uv_loop_t Loop{};
        uv_async_t Wakeup{};
        uv_timer_t BatchTimer{};
        std::set<UInt64> DirtyWatches; // Worker-only; unchanged directory contents are never scanned.
        std::chrono::steady_clock::time_point LastDirectoryCheck{};
        std::thread Worker;
        // Native handle ownership and Watches belong exclusively to Worker.
        std::map<UInt64, Watch*> Watches;
        std::map<std::string, std::set<UInt64>> DirectoryWatches;
        std::atomic<bool> StopRequested{false};
        // The main thread submits one synchronous registration at a time.
        // This member outlives Worker, including its final Done.notify_one().
        Command RegistrationCommand;
        std::atomic<Command*> PendingCommand{nullptr};
        // Worker produces; the main thread consumes in Dispatch(), or drains
        // after joining Worker in Stop(). Queue ownership transfers Event*.
        FoundationUtils::SafeQueue::SpscQueue<Event*> Events;

        ~State() {
            Stop();
        }

        static void HandleClosed(uv_handle_t* native) {
            Handle* handle = static_cast<Handle*>(native->data);
            Watch* watch = handle->Owner;
            if (--watch->OpenHandles == 0) {
                delete watch;
            }
        }

        void CloseWatch(Watch* watch) {
            if (watch->Closing) {
                return;
            }
            watch->Closing = true;
            Watches.erase(watch->ID);
            if (watch->Self.Directory) {
                const auto indexed = DirectoryWatches.find(watch->Path);
                if (indexed != DirectoryWatches.end()) {
                    indexed->second.erase(watch->ID);
                    if (indexed->second.empty()) {
                        DirectoryWatches.erase(indexed);
                    }
                }
            }
            DirtyWatches.erase(watch->ID);
            for (Handle* handle : {&watch->ParentHandle, &watch->ContentsHandle}) {
                if (handle->Initialized) {
#if defined(_WIN32)
                    if (handle->Io) {
                        CancelIoEx(handle->Directory, &handle->Request);
                        WaitForThreadpoolIoCallbacks(handle->Io, FALSE);
                        CloseThreadpoolIo(handle->Io);
                    }
                    if (handle->Directory != INVALID_HANDLE_VALUE) CloseHandle(handle->Directory);
#else
                    uv_fs_event_stop(&handle->Native);
#endif
                    uv_close(reinterpret_cast<uv_handle_t*>(&handle->Native), &HandleClosed);
                }
            }
            if (watch->OpenHandles == 0) {
                delete watch;
            }
        }

        void Queue(Event* event) {
            try {
                Events.Push(event);
            } catch (...) {
                delete event;
                throw;
            }
        }

        void Queue(Watch* watch, const std::string& path,
                   const eFileSystemAction action, const bool directory,
                   const bool terminal = false, const std::string& oldPath = {}) {
            const std::filesystem::path entryPath = NativePath(path);
            std::string extension = directory ? std::string() : Utf8Path(entryPath.extension());
            if (!extension.empty()) {
                extension.erase(0, 1);
            }
            std::string name = Utf8Path(directory || extension.empty()
                ? entryPath.filename() : entryPath.stem());
            Queue(new Event{watch->ID,
                {directory ? eWatcherType::Directory : eWatcherType::File,
                 action, path, oldPath},
                std::move(name), std::move(extension), terminal});
        }

        void EndDirectoryWatch(Watch* watch, const bool removed) {
            if (removed) {
                // The directory is already gone: use the last known direct children.
                // RemoveChild also finishes registered descendants before their parent.
                while (!watch->Children.empty()) {
                    RemoveChild(watch, watch->Children.begin()->first);
                }
            }
            // Retire the main-thread registration without reporting the root itself.
            Queue(new Event{watch->ID, {}, {}, {}, true, false});
            CloseWatch(watch);
        }

        void RetireDirectoryTree(const std::string& path, const bool removed) {
            // Copy IDs before closing watches; closing changes both worker indexes.
            std::vector<std::pair<std::size_t, UInt64>> pending;
            const auto root = DirectoryWatches.find(path);
            if (root != DirectoryWatches.end()) {
                for (const UInt64 id : root->second) {
                    pending.emplace_back(path.size(), id);
                }
            }
            const std::string prefix = path.back() == '/' ? path : path + '/';
            for (auto entry = DirectoryWatches.lower_bound(prefix);
                 entry != DirectoryWatches.end() && entry->first.starts_with(prefix); ++entry) {
                for (const UInt64 id : entry->second) {
                    pending.emplace_back(entry->first.size(), id);
                }
            }
            std::sort(pending.begin(), pending.end(), [](const auto& left, const auto& right) {
                return left.first != right.first ? left.first > right.first : left.second < right.second;
            });
            for (const auto& [depth, id] : pending) {
                const auto found = Watches.find(id);
                if (found != Watches.end()) {
                    EndDirectoryWatch(found->second, removed);
                }
            }
        }

        bool RenameSelf(Watch* watch, const std::string& actual, const Entry& current) {
            const bool terminal =
                NativePath(actual).parent_path() != NativePath(watch->Path).parent_path();
            const auto action = ExtensionCaseOnly(watch->Path, actual)
                ? eFileSystemAction::Modify : eFileSystemAction::Rename;
            Queue(watch, actual, action, current.Directory, terminal, watch->Path);
            if (terminal) {
                CloseWatch(watch);
                return false;
            }
            watch->Path = actual; // Parent handle stays valid for same-directory file renames.
            watch->Self = current;
            return true;
        }

        bool CheckSelf(Watch* watch, const std::set<std::string>& candidates, bool rescanParent) {
            Entry current;
            std::string actual;
            const EntryResult state = ReadEntry(watch->Path, current, &actual);
            if (state == EntryResult::Failed) {
                return false;
            }
            if (state == EntryResult::Missing) {
                std::set<std::string> possible = candidates;
                if (rescanParent || watch->Self.Directory) {
                    std::map<std::string, Entry> siblings;
                    if (ScanChildren(watch->ParentPath, siblings)) {
                        for (const auto& [path, entry] : siblings) {
                            if (entry.Identity == watch->Self.Identity) {
                                possible.insert(path);
                            }
                        }
                    }
                }
                for (const auto& path : possible) {
                    if (ReadEntry(path, current) == EntryResult::Present &&
                        current.Identity == watch->Self.Identity &&
                        current.Directory == watch->Self.Directory &&
                        ResolvePath(path, actual) == EntryResult::Present) {
                        if (watch->Self.Directory) {
                            // Its contents still exist under the new name; do not
                            // turn a directory rename into fictitious file deletions.
                            RetireDirectoryTree(watch->Path, false);
                            return false;
                        }
                        return RenameSelf(watch, actual, current);
                    }
                }
            }
            if (watch->Self.Directory) {
                if (state != EntryResult::Present || !current.Directory ||
                    current.Identity != watch->Self.Identity || actual != watch->Path) {
                    const bool removed = state != EntryResult::Present || !current.Directory ||
                        current.Identity != watch->Self.Identity;
                    RetireDirectoryTree(watch->Path, removed);
                    return false;
                }
                watch->Self = current;
                return true;
            }
            if (state != EntryResult::Present || current.Directory != watch->Self.Directory ||
                (actual != watch->Path && current.Identity != watch->Self.Identity)) {
                Queue(watch, watch->Path, eFileSystemAction::Delete, watch->Self.Directory, true);
                CloseWatch(watch);
                return false;
            }
            if (actual != watch->Path) {
                return RenameSelf(watch, actual, current);
            }
            if (!current.Directory && FileChanged(watch->Self, current)) {
                Queue(watch, watch->Path, eFileSystemAction::Modify, false);
            }
            watch->Self = current;
            return true;
        }

        void RemoveIndex(Watch* watch, const FileIdentity& identity, const std::string& path) {
            const auto found = watch->PathsByIdentity.find(identity);
            if (found != watch->PathsByIdentity.end()) {
                found->second.erase(path);
                if (found->second.empty()) {
                    watch->PathsByIdentity.erase(found);
                }
            }
        }

        void RemoveChild(Watch* watch, const std::string& path) {
            const auto found = watch->Children.find(path);
            if (found != watch->Children.end()) {
                if (found->second.Directory) {
                    RetireDirectoryTree(path, true);
                }
                Queue(watch, path, eFileSystemAction::Delete, found->second.Directory);
                RemoveIndex(watch, found->second.Identity, path);
                watch->Children.erase(found);
            }
        }

        bool RelocateChild(Watch* watch, const std::string& path, const Entry& current) {
            const auto names = watch->PathsByIdentity.find(current.Identity);
            if (names == watch->PathsByIdentity.end() || current.Identity.second == 0) {
                return false;
            }
            const auto existing = watch->Children.find(path);
            if (existing != watch->Children.end() && existing->second.Identity == current.Identity) {
                return false; // An existing hard-link name is not a newly renamed entry.
            }
            std::string oldPath;
            for (const std::string& candidate : names->second) {
                if (candidate == path) {
                    continue;
                }
                std::string actual;
                const EntryResult state = ResolvePath(candidate, actual);
                if (state == EntryResult::Missing ||
                    (state == EntryResult::Present && actual != candidate)) {
                    if (!oldPath.empty()) {
                        return false; // Ambiguous deleted hard links: do not guess asset identity.
                    }
                    oldPath = candidate;
                }
            }
            if (oldPath.empty()) {
                return false;
            }
            if (existing != watch->Children.end()) {
                RemoveChild(watch, path); // A rename may overwrite an unrelated destination.
            }
            const auto previous = watch->Children.find(oldPath);
            const Entry oldEntry = previous->second;
            RemoveIndex(watch, oldEntry.Identity, oldPath);
            watch->Children.erase(previous);
            watch->Children.emplace(path, current);
            watch->PathsByIdentity[current.Identity].insert(path);
            if (current.Directory) {
                RetireDirectoryTree(oldPath, false);
                Queue(watch, path, eFileSystemAction::Rename, true, false, oldPath);
            } else {
                const auto action = ExtensionCaseOnly(oldPath, path)
                    ? eFileSystemAction::Modify : eFileSystemAction::Rename;
                Queue(watch, path, action, false, false, oldPath);
            }
            return true;
        }

        void ObservePresentChild(Watch* watch, const std::string& actual, const Entry& current) {
            if (RelocateChild(watch, actual, current)) {
                return;
            }
            auto previous = watch->Children.find(actual);
            if (previous != watch->Children.end() && previous->second.Directory != current.Directory) {
                RemoveChild(watch, actual);
                previous = watch->Children.end();
            }
            if (previous == watch->Children.end()) {
                Queue(watch, actual, eFileSystemAction::Create, current.Directory);
                watch->Children.emplace(actual, current);
            } else {
                if (!current.Directory && FileChanged(previous->second, current)) {
                    Queue(watch, actual, eFileSystemAction::Modify, false);
                }
                if (previous->second.Identity != current.Identity) {
                    RemoveIndex(watch, previous->second.Identity, actual);
                }
                previous->second = current;
            }
            watch->PathsByIdentity[current.Identity].insert(actual);
        }

        EntryResult ObserveChild(Watch* watch, const std::string& path) {
            Entry current;
            std::string actual;
            const EntryResult state = ReadEntry(path, current, &actual);
            if (state != EntryResult::Present) {
                return state;
            }
            if (NativePath(actual).parent_path() != NativePath(watch->Path)) {
                return EntryResult::Failed;
            }
            ObservePresentChild(watch, actual, current);
            return EntryResult::Present;
        }

        void Rescan(Watch* watch) {
            std::map<std::string, Entry> current;
            if (!ScanChildren(watch->Path, current)) {
                return;
            }
            // Pair identities before removing disappeared paths, also in overflow recovery.
            for (const auto& [path, entry] : current) {
                RelocateChild(watch, path, entry);
            }
            for (auto previous = watch->Children.begin(); previous != watch->Children.end();) {
                const auto old = previous++;
                const auto found = current.find(old->first);
                if (found == current.end() || found->second.Directory != old->second.Directory) {
                    RemoveChild(watch, old->first);
                }
            }
            for (const auto& [path, entry] : current) {
                ObservePresentChild(watch, path, entry);
            }
            watch->DirectoryCheckpoint = watch->Self;
        }

        static void FlushChanges(uv_timer_t* timer) {
            State* service = static_cast<State*>(timer->data);
            std::set<UInt64> pending;
            std::vector<std::pair<std::size_t, UInt64>> ordered;
            try {
                const auto now = std::chrono::steady_clock::now();
                if (now - service->LastDirectoryCheck >= std::chrono::seconds(1)) {
                    service->LastDirectoryCheck = now;
                    // Native backends can omit a rename notification entirely. Check
                    // directory metadata in Worker; enumerate children only on change.
                    for (const auto & [id, watch] : service->Watches) {
#if defined(_WIN32)
                        if (watch->ParentHandle.ReadFailed || watch->ContentsHandle.ReadFailed) {
                            // Reconcile the gap even when the replacement read succeeds.
                            // This includes file watches whose parent notifications stopped.
                            for (Handle* handle : {&watch->ParentHandle, &watch->ContentsHandle}) {
                                if (handle->ReadFailed) handle->ReadFailed = StartRead(*handle) != 0;
                            }
                            watch->RescanParent = true;
                            watch->RescanChildren = watch->Self.Directory;
                            service->DirtyWatches.insert(id);
                        }
#endif
                        if (!watch->Self.Directory || watch->Closing) continue;
                        Entry current;
                        const EntryResult result = ReadEntry(watch->Path, current);
                        if (result == EntryResult::Failed) continue;
                        // CheckSelf may refresh Self on a parent-only notification.
                        // That does not prove the child snapshot is up to date.
                        if (result != EntryResult::Present || FileChanged(watch->DirectoryCheckpoint, current)) {
                            watch->RescanChildren = true;
                            watch->RescanParent = true;
                            service->DirtyWatches.insert(id);
                            const auto parent = service->DirectoryWatches.find(watch->ParentPath);
                            if (parent != service->DirectoryWatches.end()) for (UInt64 parentID : parent->second) {
                                service->Watches.at(parentID)->RescanChildren = true;
                                service->DirtyWatches.insert(parentID);
                            }
                        }
                    }
                }
                pending.swap(service->DirtyWatches);
                for (const UInt64 id : pending) {
                    const auto found = service->Watches.find(id);
                    if (found != service->Watches.end()) {
                        ordered.emplace_back(found->second->Path.size(), id);
                    }
                }
                // Ancestors reconcile first, so directory renames can retire old
                // subtree watches before those watches mistake the move for removal.
                std::sort(ordered.begin(), ordered.end());
            } catch (...) {
                service->DirtyWatches.merge(pending);
                uv_timer_start(&service->BatchTimer, &FlushChanges, 30, 1000);
                std::fputs("[Foundation][System] Failed to order filesystem changes.\n", stderr);
                return;
            }
            for (const auto& [depth, id] : ordered) {
                const auto found = service->Watches.find(id);
                if (found == service->Watches.end()) {
                    continue;
                }
                Watch* watch = found->second;
                try {
                    std::set<std::string> children, parents;
                    children.swap(watch->DirtyChildren);
                    parents.swap(watch->ParentCandidates);
                    const bool rescan = watch->RescanChildren;
                    const bool rescanParent = watch->RescanParent;
                    watch->RescanChildren = false;
                    watch->RescanParent = false;
                    if (!service->CheckSelf(watch, parents, rescanParent) || !watch->Self.Directory) {
                        continue;
                    }
                    if (rescan) {
                        service->Rescan(watch);
                    } else {
                        std::set<std::string> missing;
                        for (const auto& path : children) {
                            const EntryResult state = service->ObserveChild(watch, path);
                            if (state == EntryResult::Missing || state == EntryResult::Other) {
                                missing.insert(path);
                            }
                        }
                        // Present/new paths get the first chance to claim an old file identity.
                        for (const auto& path : missing) {
                            const EntryResult state = service->ObserveChild(watch, path);
                            if (state == EntryResult::Missing || state == EntryResult::Other) {
                                service->RemoveChild(watch, path);
                            }
                        }
                    }
                } catch (...) {
                    std::fputs("[Foundation][System] Failed to reconcile filesystem changes.\n", stderr);
                }
            }
        }

        static void Changed(Handle* handle, const char* filename, int status) {
            Watch* watch = handle->Owner;
            if (watch->Closing) {
                return;
            }
            try {
                if (handle->Parent) {
                    if (!filename || status < 0) {
                        watch->RescanParent = true;
                    } else {
                        const std::filesystem::path relative = NativePath(filename).lexically_normal();
                        if (!relative.empty() && relative != "." && relative != ".." &&
                            !relative.is_absolute() && !relative.has_parent_path()) {
                            watch->ParentCandidates.insert(Utf8Path(NativePath(watch->ParentPath) / relative));
                        } else {
                            watch->RescanParent = true;
                        }
                    }
                } else if (!filename || status < 0) {
                    watch->RescanChildren = true;
                } else {
                    const std::filesystem::path relative = NativePath(filename).lexically_normal();
                    if (relative.empty() || relative == "." || relative == ".." ||
                        relative.is_absolute() || relative.has_parent_path()) {
                        // Some backends coalesce a directory rename into a descendant
                        // notification. Reconcile direct children instead of dropping it;
                        // callbacks still describe only the watched directory's children.
                        watch->RescanChildren = true;
                    } else {
                        watch->DirtyChildren.insert(Utf8Path(NativePath(watch->Path) / relative));
                    }
                }
                State* service = watch->Service;
                service->DirtyWatches.insert(watch->ID);
                if (!uv_is_active(reinterpret_cast<uv_handle_t*>(&service->BatchTimer))
                    || uv_timer_get_due_in(&service->BatchTimer) > 30) {
                    uv_timer_start(&service->BatchTimer, &FlushChanges, 30, 1000);
                }
            } catch (...) {
                std::fputs("[Foundation][System] Failed to queue a filesystem change.\n", stderr);
            }
        }

#if defined(_WIN32)
        // libuv's Windows event backend can touch a changed child to expand its
        // name before our callback runs. Take the directory notifications as-is.
        // Only one read is pending per handle. The completion publishes the buffer
        // and wakes Worker, which owns parsing, rearming and closing the handle.
        static void CALLBACK DirectoryRead(PTP_CALLBACK_INSTANCE, void* context, void*, ULONG result,
                                           ULONG_PTR bytes, PTP_IO) noexcept {
            auto* handle = static_cast<Handle*>(context);
            const int received = result == ERROR_SUCCESS ? static_cast<int>(bytes)
                : result == ERROR_NOTIFY_ENUM_DIR ? 0 : uv_translate_sys_error(result);
            handle->Received.store(received, std::memory_order_release);
            uv_async_send(&handle->Native);
        }

        static int StartRead(Handle& handle) {
            constexpr DWORD filter = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                FILE_NOTIFY_CHANGE_ATTRIBUTES | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE |
                FILE_NOTIFY_CHANGE_CREATION | FILE_NOTIFY_CHANGE_SECURITY;
            handle.Request = {};
            StartThreadpoolIo(handle.Io);
            if (ReadDirectoryChangesW(handle.Directory, handle.Buffer, sizeof(handle.Buffer), FALSE,
                                      filter, nullptr, &handle.Request, nullptr)) return 0;
            const DWORD error = GetLastError();
            CancelThreadpoolIo(handle.Io);
            return uv_translate_sys_error(error);
        }

        static void DirectoryReady(uv_async_t* native) {
            auto* handle = static_cast<Handle*>(native->data);
            const int received = handle->Received.load(std::memory_order_acquire);
            const DWORD bytes = received > 0 ? static_cast<DWORD>(received) : 0;
            constexpr auto header = offsetof(FILE_NOTIFY_INFORMATION, FileName);
            bool complete = false;
            try {
                for (DWORD pos = 0; bytes <= sizeof(handle->Buffer) && bytes - pos >= header;) {
                    const auto& record = *reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(handle->Buffer + pos);
                    const DWORD next = record.NextEntryOffset;
                    if (!record.FileNameLength || record.FileNameLength % sizeof(wchar_t) ||
                        record.FileNameLength > bytes - pos - header) break;
                    const std::string name = Utf8Path(std::wstring(record.FileName, record.FileNameLength / sizeof(wchar_t)));
                    Changed(handle, name.c_str(), 0);
                    if (!next) {
                        complete = true;
                        break;
                    }
                    if (next < header + record.FileNameLength || next > bytes - pos || next % alignof(FILE_NOTIFY_INFORMATION)) break;
                    pos += next;
                }
            } catch (...) {
                // A partial or unrepresentable batch requires the same rescan as overflow.
            }
            const int error = received < 0 ? received : StartRead(*handle);
            if (error != 0) {
                // Deleting an open watched directory terminates its pending read.
                // Reconcile cached children as usual, without rearming a dead handle.
                FILE_STANDARD_INFO info{};
                if (!GetFileInformationByHandleEx(handle->Directory, FileStandardInfo, &info, sizeof(info)) ||
                    !info.DeletePending) {
                    handle->ReadFailed = true;
                    std::fprintf(stderr, "[Foundation][System] Directory read failed, scheduling recovery: %s\n",
                                 uv_strerror(error));
                }
                complete = false;
            }
            if (!complete) Changed(handle, nullptr, -1);
        }
#endif

        bool StartHandle(Watch* watch, Handle& handle, bool parent, std::string& error) {
            handle.Owner = watch;
            handle.Parent = parent;
#if defined(_WIN32)
            int result = uv_async_init(&Loop, &handle.Native, &DirectoryReady);
#else
            int result = uv_fs_event_init(&Loop, &handle.Native);
#endif
            if (result == 0) {
                handle.Initialized = true;
                ++watch->OpenHandles;
                handle.Native.data = &handle;
                const std::string& path = parent ? watch->ParentPath : watch->Path;
#if defined(_WIN32)
                handle.Directory = CreateFileW(NativePath(path).make_preferred().c_str(), FILE_LIST_DIRECTORY,
                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                    FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
                if (handle.Directory == INVALID_HANDLE_VALUE) {
                    result = uv_translate_sys_error(GetLastError());
                } else {
                    handle.Io = CreateThreadpoolIo(handle.Directory, &DirectoryRead, &handle, nullptr);
                    result = handle.Io ? StartRead(handle) : uv_translate_sys_error(GetLastError());
                }
#else
                result = uv_fs_event_start(&handle.Native, [](uv_fs_event_t* native, const char* name, int, int status) {
                    Changed(static_cast<Handle*>(native->data), name, status);
                }, path.c_str(), 0);
#endif
            }
            if (result != 0) {
                error = uv_strerror(result);
                return false;
            }
            return true;
        }

        bool Register(Command& command) {
            Watch* watch = new Watch();
            watch->Service = this;
            watch->ID = command.ID;
            try {
                if (ResolvePath(command.Path, watch->Path) != EntryResult::Present) {
                    command.Error = "Cannot resolve the filesystem watcher target.";
                    delete watch;
                    return false;
                }
                watch->ParentPath = Utf8Path(NativePath(watch->Path).parent_path());
                if (ReadEntry(watch->Path, watch->Self) != EntryResult::Present) {
                    command.Error = "The target must be an accessible regular file or directory.";
                    delete watch;
                    return false;
                }
                watch->DirectoryCheckpoint = watch->Self;
                if (!StartHandle(watch, watch->ParentHandle, true, command.Error) ||
                    (watch->Self.Directory &&
                     (!StartHandle(watch, watch->ContentsHandle, false, command.Error) ||
                      !ScanChildren(watch->Path, watch->Children)))) {
                    if (command.Error.empty()) {
                        command.Error = "Cannot read the initial directory state.";
                    }
                    CloseWatch(watch);
                    return false;
                }
                for (const auto& [path, entry] : watch->Children) {
                    watch->PathsByIdentity[entry.Identity].insert(path);
                }
                Watches.emplace(watch->ID, watch);
                if (watch->Self.Directory) {
                    DirectoryWatches[watch->Path].insert(watch->ID);
                }
                return true;
            } catch (...) {
                CloseWatch(watch);
                throw;
            }
        }

        static void CommandsReady(uv_async_t* handle) {
            State* service = static_cast<State*>(handle->data);
            Command* command = service->PendingCommand.exchange(nullptr, std::memory_order_acquire);
            if (command) {
                try {
                    command->Success = service->Register(*command);
                } catch (...) {
                    command->Success = false;
                    // Never let exceptions cross libuv's C callback boundary.
                    try { command->Error = "Failed to allocate filesystem watcher state."; }
                    catch (...) {}
                }
                command->Done.store(true, std::memory_order_release);
                command->Done.notify_one();
            }
            if (service->StopRequested.load()) {
                while (!service->Watches.empty()) {
                    service->CloseWatch(service->Watches.begin()->second);
                }
                uv_timer_stop(&service->BatchTimer);
                uv_close(reinterpret_cast<uv_handle_t*>(&service->BatchTimer), nullptr);
                service->DirtyWatches.clear();
                uv_close(reinterpret_cast<uv_handle_t*>(&service->Wakeup), nullptr);
            }
        }

        bool Start(std::string& error) {
            int result = uv_loop_init(&Loop);
            if (result != 0) {
                error = uv_strerror(result);
                return false;
            }
            result = uv_async_init(&Loop, &Wakeup, &CommandsReady);
            if (result != 0) {
                error = uv_strerror(result);
                uv_loop_close(&Loop);
                return false;
            }
            Wakeup.data = this;
            result = uv_timer_init(&Loop, &BatchTimer);
            if (result != 0) {
                error = uv_strerror(result);
                uv_close(reinterpret_cast<uv_handle_t*>(&Wakeup), nullptr);
                uv_run(&Loop, UV_RUN_DEFAULT);
                uv_loop_close(&Loop);
                return false;
            }
            BatchTimer.data = this;
            uv_timer_start(&BatchTimer, &FlushChanges, 1000, 1000);
            try {
                Worker = std::thread([this]() { uv_run(&Loop, UV_RUN_DEFAULT); });
            } catch (...) {
                uv_close(reinterpret_cast<uv_handle_t*>(&BatchTimer), nullptr);
                uv_close(reinterpret_cast<uv_handle_t*>(&Wakeup), nullptr);
                uv_run(&Loop, UV_RUN_DEFAULT);
                uv_loop_close(&Loop);
                throw;
            }
            Started = true;
            return true;
        }

        void Submit(Command& command) {
            PendingCommand.store(&command, std::memory_order_release);
            uv_async_send(&Wakeup);
            // Keep bool registration synchronous without a mutex or busy wait.
            command.Done.wait(false, std::memory_order_acquire);
        }

        bool Add(const std::string& path, void* context,
                 fOnWatcherCallback callback, std::string& error) {
            error.clear();
            if (OwnerThread != std::this_thread::get_id() || Stopped || !callback ||
                path.empty() || path.find('\0') != std::string::npos) {
                error = "Register on the owner thread with a valid path and callback before shutdown.";
                return false;
            }
            if (!Started && !Start(error)) {
                return false;
            }
            Command& command = RegistrationCommand;
            command.ID = ++NextID;
            command.Path = path;
            command.Success = false;
            command.Error.clear();
            command.Done.store(false, std::memory_order_relaxed);
            Registrations.emplace(command.ID, Registration{context, std::move(callback)});
            try {
                Submit(command);
            } catch (...) {
                Registrations.erase(command.ID);
                throw;
            }
            if (!command.Success) {
                Registrations.erase(command.ID);
                error = command.Error;
            }
            return command.Success;
        }

        void Dispatch() {
            if (OwnerThread != std::this_thread::get_id() || Stopped || Dispatching) {
                return;
            }
            Dispatching = true;
            struct Guard {
                State* Service;
                ~Guard() {
                    Service->Dispatching = false;
                    if (Service->Stopped) {
                        Service->Registrations.clear();
                    }
                }
            } guard{this};
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1);
            while (!Stopped) {
                Event* queued = nullptr;
                if (!Events.Pull(queued)) {
                    break;
                }
                Event event = std::move(*queued);
                delete queued;
                const auto found = Registrations.find(event.ID);
                if (found == Registrations.end()) {
                    continue;
                }
                if (event.Notify) {
                    Registration& registration = found->second;
                    try {
                        registration.Callback(event.Data, event.Name, event.Extension, registration.Context);
                    } catch (...) {
                        std::fputs("[Foundation][System] Filesystem watcher callback threw.\n", stderr);
                    }
                }
                if (event.Terminal) {
                    Registrations.erase(found);
                }
                if (std::chrono::steady_clock::now() >= deadline) {
                    break;
                }
            }
        }

        void Stop() {
            // The owner must stop the producer before releasing callback contexts.
            // No user callback is ever executed by Worker or during Stop().
            if (Stopped) {
                return;
            }
            FoundationAssert(OwnerThread == std::this_thread::get_id(),
                             "Stop filesystem watchers on their owner thread");
            if (OwnerThread != std::this_thread::get_id()) {
                return;
            }
            Stopped = true;
            if (!Dispatching) {
                Registrations.clear();
            }
            if (Started) {
                // Shutdown must not allocate: destructors also take this path.
                StopRequested.store(true);
                uv_async_send(&Wakeup);
                Worker.join();
                uv_loop_close(&Loop);
                Started = false;
            }
            Event* event = nullptr;
            while (Events.Pull(event)) {
                delete event;
            }
        }
    };

    SystemFileWatchers::SystemFileWatchers() : _State(new State()) {}

    SystemFileWatchers::~SystemFileWatchers() {
        delete _State;
    }

    bool SystemFileWatchers::Add(const std::string& path, void* context,
                                 fOnWatcherCallback callback, std::string& error) {
        return _State->Add(path, context, std::move(callback), error);
    }

    void SystemFileWatchers::Dispatch() {
        _State->Dispatch();
    }

    void SystemFileWatchers::Stop() {
        _State->Stop();
    }
}
