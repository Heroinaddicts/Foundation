#include "SftpSession.h"
#include "LinuxHashBatch.h"

#include "SafeSystem.hpp"
#include "SshRoute.h"
#include "SshDebugPolicy.h"

#include <openssl/evp.h>

#include <algorithm>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <limits>
#include <mutex>
#include <new>
#include <thread>
#include <unordered_map>
#include <utility>

namespace Foundation {
    namespace {
        using Error = eSftpTransferError;
        using FoundationUtils::SafeSystem::File::PathFromUtf8;

        // Never normalize a supplied path into a different remote entry.
        bool ValidComponents(std::string_view path) {
            for (;;) {
                const auto end = path.find('/');
                const auto name = path.substr(0, end);
                if (name.empty() || name.back() == '.' || name.back() == ' '
                    || name.find_first_of("\\:") != std::string_view::npos) {
                    return false;
                }
                if (end == std::string_view::npos) {
                    return true;
                }
                path.remove_prefix(end + 1);
            }
        }

        bool Matches(EVP_MD_CTX* hash, const std::string& expected) {
            unsigned char digest[EVP_MAX_MD_SIZE];
            unsigned int size = 0;
            if (!EVP_DigestFinal_ex(hash, digest, &size) || size != 32) {
                return false;
            }
            constexpr char hex[] = "0123456789abcdef";
            for (unsigned int i = 0; i < size; ++i) {
                if (hex[digest[i] >> 4] != expected[2 * i]
                    || hex[digest[i] & 15] != expected[2 * i + 1]) {
                    return false;
                }
            }
            return true;
        }
    }

    struct SftpSession::PublishOperation {
        enum class Stage {
            Parents, Check, InspectCache, MakeCache, Scan, Verify, CheckEntry, CheckBorrow, Borrow,
            Create, Read, Write, Close, CheckMode, Commit, InspectUndo, VerifyUndo, Return, Remove
        };
        struct Entry {
            std::string _Path;
            bool _Directory;
            // Nonzero only for Linux entries whose creation mode we must
            // explicitly request and verify before committing the directory.
            unsigned long _Mode = 0;
            bool _Hit = false;
        };
        struct Block {
            std::vector<char> _Bytes;
            bool _Last = false;
            const char* _Error = nullptr;
        };

        // The plan is immutable once the reader starts. _Created is the exact
        // prefix acknowledged by the server and the only list used for undo.
        std::vector<SftpPublishFile> _Files;
        std::vector<Entry> _Entries;
        std::vector<OwnedEntry> _TemporaryEntries;
        std::array<std::string, 2> _CacheDirs;
        std::size_t _CacheDir = 0;
        bool _AttemptedDir = false;
        std::size_t _Scan = 0;
        std::size_t _SingleUntil = 0;
        std::vector<std::size_t> _Candidates;
        LinuxHashBatch _Hashes;
        CacheReturn _Return;
        std::size_t _InspectCursor = 0;
        std::string _Destination;
        std::uint64_t _Total = 0;
        std::size_t _Created = 0;
        Stage _Stage = Stage::Check;
        Block _Current;
        std::size_t _Offset = 0;
        Error _Error = Error::None;
        std::string _Message;
        bool _Closing = false;
        bool _Waiting = false;

        // Only _Next, _Ready and _Stop cross the thread boundary, under
        // _Mutex. The reader never touches the session or calls user code.
        std::thread _Reader;
        std::mutex _Mutex;
        std::condition_variable _Space;
        Block _Next;
        bool _Ready = false;
        bool _Stop = false;

        PublishOperation() = default;
        PublishOperation(const PublishOperation&) = delete;
        PublishOperation& operator=(const PublishOperation&) = delete;

        ~PublishOperation() {
            if (_Reader.joinable()) {
                {
                    std::lock_guard lock(_Mutex);
                    _Stop = true;
                }
                _Space.notify_one();
                _Reader.join();
            }
        }

        bool Prepare(bool temporary) {
            if (!ValidPath(_Destination) || _Destination.front() != '/' || _Files.empty()) {
                return false;
            }
            // OpenSSH on Windows can expose a drive as /C:/...
            std::string_view relative(_Destination);
            relative.remove_prefix(1);
            if (relative.size() >= 3 && relative.substr(1, 2) == ":/"
                && (('a' <= relative.front() && relative.front() <= 'z')
                    || ('A' <= relative.front() && relative.front() <= 'Z'))) {
                relative.remove_prefix(3);
            }
            if (!ValidComponents(relative)) {
                return false;
            }
            const auto root = TemporaryPath(
                _Destination.substr(0, _Destination.rfind('/') + 1), ".gamesprout-publish-");
            if (root.empty() || root == _Destination) {
                return false;
            }
            _Entries.push_back({root, true});
            std::unordered_map<std::string_view, bool> paths;
            for (const auto& file : _Files) {
                const std::string_view name(file._RelativePath);
                if (!ValidPath(file._LocalPath) || !PathFromUtf8(file._LocalPath).is_absolute()
                    || !ValidPath(name) || !ValidComponents(name)
                    || root.size() + 1 + name.size() > 32768
                    || file._Size > (std::numeric_limits<std::uint64_t>::max)() - _Total
                    || file._Sha256.size() != 64
                    || file._Sha256.find_first_not_of("0123456789abcdef") != std::string::npos) {
                    return false;
                }
                _Total += file._Size;
                for (std::size_t start = 0;;) {
                    const auto slash = name.find('/', start);
                    const auto part = name.substr(0, slash);
                    const bool directory = slash != std::string_view::npos;
                    const auto [it, added] = paths.emplace(part, directory);
                    if (added) {
                        _Entries.push_back({root + '/' + std::string(part), directory});
                    }
                    else if (!directory || !it->second) {
                        return false;
                    }
                    if (!directory) {
                        break;
                    }
                    start = slash + 1;
                }
            }
            if (temporary) {
                // Prepare the complete inventory before starting I/O. Transfer
                // it to the session only after the server confirms rename.
                const bool posix = !SshDebugPolicy::WindowsDrive(_Destination);
                std::unordered_map<std::string, std::size_t> occurrences;
                if (posix) {
                    _CacheDirs[0] = _Destination.substr(0, _Destination.rfind('/') + 1) + ".gamesprout-cache";
                    _CacheDirs[1] = _CacheDirs[0] + "/sha256";
                    _Candidates.reserve(64);
                }
                bool launcher = false, server = false;
                std::size_t fileIndex = 0;
                _TemporaryEntries.reserve(_Entries.size());
                for (auto& entry : _Entries) {
                    const auto path = _Destination + entry._Path.substr(root.size());
                    if (path.size() > 32768) return false;
                    if (entry._Directory) {
                        if (posix) entry._Mode = 0700;
                        _TemporaryEntries.push_back({path, 0, {}, entry._Mode, {}});
                        continue;
                    }
                    const auto& file = _Files[fileIndex++];
                    if (!SshDebugPolicy::AllowedRelative(file._RelativePath)) return false;
                    std::string cache;
                    if (posix) {
                        const bool isHost = file._RelativePath == LinuxLauncherPath;
                        const bool isServer = file._RelativePath == SshDebugPolicy::LinuxServer;
                        if (isHost && file._Size) launcher = true;
                        if (isServer && file._Size) server = true;
                        entry._Mode = (isHost || isServer) ? 0700 : 0600;
                        // Duplicate contents need distinct private files, never
                        // hard links shared with another release or permission.
                        const auto key = file._Sha256 + (entry._Mode == 0700 ? ".0700." : ".0600.");
                        cache = _CacheDirs[1] + '/' + key + std::to_string(occurrences[key]++);
                        if (cache.size() > 32768) return false;
                    }
                    else if (file._RelativePath == LauncherPath && file._Size) launcher = true;
                    _TemporaryEntries.push_back({path, file._Size, file._Sha256, entry._Mode, std::move(cache)});
                }
                if (!launcher || (posix && !server)) return false;
                _Stage = Stage::Parents;
            }
            return true;
        }

        bool Put(Block& block) {
            std::unique_lock lock(_Mutex);
            _Space.wait(lock, [this] { return _Stop || !_Ready; });
            if (_Stop) {
                return false;
            }
            std::swap(block, _Next);
            _Ready = true;
            return true;
        }

        bool Take() {
            std::lock_guard lock(_Mutex);
            if (!_Ready) {
                return false;
            }
            std::swap(_Current, _Next);
            _Ready = false;
            _Space.notify_one();
            _Offset = 0;
            return true;
        }

        const char* ReadFiles(EVP_MD_CTX* hash) {
            Block block;
            for (const auto& file : _Files) {
                const auto path = PathFromUtf8(file._LocalPath);
                if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(path))
                    || std::filesystem::file_size(path) != file._Size) {
                    return "Not a regular file or size changed";
                }
                std::ifstream input(path, std::ios::binary);
                if (!input || !EVP_DigestInit_ex(hash, EVP_sha256(), nullptr)) {
                    return "Cannot start reading or hashing local file";
                }
                std::uint64_t left = file._Size;
                do {
                    const auto count = static_cast<std::size_t>(
                        (std::min<std::uint64_t>)(left, 256 * 1024));
                    block._Bytes.resize(count);
                    if (count && (!input.read(block._Bytes.data(), count)
                        || !EVP_DigestUpdate(hash, block._Bytes.data(), count))) {
                        return "Cannot read or hash local file";
                    }
                    left -= count;
                    block._Last = left == 0;
                    if (block._Last && (input.peek() != std::char_traits<char>::eof()
                        || input.bad() || !Matches(hash, file._Sha256))) {
                        return "Local file size or SHA-256 changed";
                    }
                    if (!Put(block)) {
                        return nullptr;
                    }
                } while (left);
            }
            return nullptr;
        }

        void Read() {
            EVP_MD_CTX* hash = EVP_MD_CTX_new();
            Block failure;
            try {
                failure._Error = hash ? ReadFiles(hash) : "Cannot initialize SHA-256";
            }
            catch (...) {
                failure._Error = "Cannot read local file";
            }
            EVP_MD_CTX_free(hash);
            if (failure._Error) {
                Put(failure);
            }
        }
    };

    bool SftpSession::Publish(
        std::string destination, std::vector<SftpPublishFile> files,
        const fSftpUploadComplete& complete, const fSftpUploadProgress& progress) {
        return BeginPublish(std::move(destination), std::move(files), complete, progress, false);
    }

    bool SftpSession::PublishTemporary(
        std::string destination, std::vector<SftpPublishFile> files,
        const fSftpUploadComplete& complete, const fSftpUploadProgress& progress) {
#ifndef _WIN32
        (void)destination; (void)files; (void)complete; (void)progress;
        return false;
#else
        if (destination.ends_with('/')) destination.pop_back();
        if (!_Verified || !SshDebugPolicy::AllowedDirectory(destination)) return false;
        if (SshDebugPolicy::WindowsDrive(destination)) {
            if (_Platform != eSftpDebugPlatform::Unknown) return false;
        }
        else if (_Platform != eSftpDebugPlatform::LinuxAmd64) return false;
        return BeginPublish(std::move(destination), std::move(files), complete, progress, true);
#endif
    }

    bool SftpSession::BeginPublish(
        std::string destination, std::vector<SftpPublishFile> files,
        const fSftpUploadComplete& complete, const fSftpUploadProgress& progress, bool temporary) {
        if (_State != eSftpState::Connected || !_Temporary.empty() || !complete) {
            return false;
        }
        auto* op = new (std::nothrow) PublishOperation;
        if (!op) {
            return false;
        }
        try {
            op->_Destination = std::move(destination);
            op->_Files = std::move(files);
            if (!op->Prepare(temporary)) {
                delete op;
                return false;
            }
            _UploadCallback = complete;
            _UploadProgressCallback = progress;
            op->_Reader = std::thread([op] { op->Read(); });
        }
        catch (...) {
            delete op;
            _UploadCallback = nullptr;
            _UploadProgressCallback = nullptr;
            return false;
        }
        _Publish = op;
        _UploadActive = true;
        _UploadTotal = op->_Total;
        _LastUploadProgressTime = std::chrono::steady_clock::now();
        _State = eSftpState::Publishing;
        DriveStateMachine();
        return true;
    }

    void SftpSession::CancelPublish() {
        if (!_Publish->_Closing) {
            _Publish->_Closing = true;
            _Route->StartCleanupTimeout([this] { CloseTransport(); });
            DriveStateMachine();
        }
    }

    void SftpSession::AbandonPublish(Error error) {
        if (!_Publish) {
            return;
        }
        using Stage = PublishOperation::Stage;
        const bool rename = _Publish->_Stage == Stage::Commit && _Publish->_Waiting;
        const bool borrowing = _Publish->_Waiting && _Publish->_Stage == Stage::Borrow;
        const bool creating = _Publish->_Waiting && (_Publish->_Stage == Stage::Create || borrowing);
        const bool makingCache = _Publish->_Waiting && _Publish->_Stage == Stage::MakeCache;
        const bool possible = _Publish->_Created || creating
            || _Publish->_Error == Error::CleanupFailed;
        std::string message = "SFTP publish interrupted before creating any entries.";
        if (!possible && !_Publish->_Closing && _Publish->_Stage == Stage::Verify
            && error == Error::Cancelled && _State == eSftpState::Closing) {
            error = Error::ReadFailed;
            message = "Linux cache verification timed out before staging.";
        }
        if (makingCache) {
            error = Error::CleanupFailed;
            message = "Cache directory creation unconfirmed.\ncache=" + _Publish->_CacheDirs[_Publish->_CacheDir];
        }
        else if (rename || possible) {
            error = Error::CleanupFailed;
            message = rename ? "SFTP rename result unknown." : "SFTP staging cleanup unconfirmed.";
            if (rename) message += "\ndestination=" + _Publish->_Destination;
            message += "\nstaging=" + _Publish->_Entries.front()._Path;
            if (!rename && (creating || _Publish->_Created)) {
                const auto index = creating ? _Publish->_Created : _Publish->_Created - 1;
                message += "\nentry=" + _Publish->_Entries[index]._Path;
                if (borrowing || _Publish->_Stage == Stage::Return)
                    message += "\ncache=" + _Publish->_TemporaryEntries[index].Cache;
            }
        }
        delete std::exchange(_Publish, nullptr);
        CompleteUpload(false, error, message);
    }

    bool SftpSession::DrivePublish(std::size_t& acknowledgedBytes) {
        using Stage = PublishOperation::Stage;
        auto& op = *_Publish;
        auto& stage = op._Stage;
        const auto& destination = op._Destination;
        const auto& root = op._Entries.front()._Path;
        const bool temporary = !op._TemporaryEntries.empty();
        const auto undo = temporary ? Stage::InspectUndo : Stage::Remove;
        // Only call after advancing a Linux release. A retry, a timer tick or
        // an empty reader slot is not evidence that the peer is progressing.
        const auto cacheAdvanced = [&] {
            if (!op._CacheDirs[0].empty() && !op._Closing && op._Error == Error::None)
                NotifyUploadProgress(false, true);
        };
        const auto confirmedRejection = [&](int status) {
            if (status != LIBSSH2_ERROR_SFTP_PROTOCOL) return false;
            const auto code = libssh2_sftp_last_error(_Sftp);
            return code != LIBSSH2_FX_OK && code != LIBSSH2_FX_NO_CONNECTION
                && code != LIBSSH2_FX_CONNECTION_LOST;
        };
        const auto storageError = [&](ssize_t status, std::string text) {
            // Generic v3 FX_FAILURE is ambiguous. Only annotate explicit
            // FX_NO_SPACE_ON_FILESYSTEM (14) and FX_QUOTA_EXCEEDED (15).
            if (!op._CacheDirs[0].empty() && status == LIBSSH2_ERROR_SFTP_PROTOCOL) {
                const auto code = libssh2_sftp_last_error(_Sftp);
                if (code == 14) text += " No space left on target filesystem.";
                if (code == 15) text += " Quota exceeded on target filesystem.";
            }
            return GetSftpError(text);
        };
        const auto blocked = [&](ssize_t status) {
            op._Waiting = status == LIBSSH2_ERROR_EAGAIN;
            if (op._Waiting) {
                _Route->HandleWouldBlock();
            }
            else {
                _Route->NotifyProgress();
            }
            return op._Waiting;
        };
        const auto fail = [&](Error error, std::string message) {
            if (op._Error == Error::None) {
                op._Error = error;
                op._Message = std::move(message);
            }
            op._InspectCursor = 0;
            stage = _RemoteFile ? Stage::Close : undo;
        };

        // Drain exactly the outstanding request before switching to cleanup.
        // In particular, a pending mkdir/open can still acquire ownership.
        if (op._Closing && !op._Waiting && op._Error == Error::None) {
            fail(Error::Cancelled, "SFTP publish cancelled.");
        }
        switch (stage) {
        case Stage::Parents: {
            const auto result = op._Created ? Inspect(root, op._InspectCursor, true, false)
                : Inspect(destination, op._InspectCursor, true, true);
            if (result == Inspection::Wait) { op._Waiting = true; return false; }
            op._Waiting = false;
            if (result == Inspection::More) return true;
            if (result != Inspection::Safe) fail(Error::StatFailed, "Unsafe SFTP parent: " + destination);
            else stage = Stage::Check;
            return true;
        }
        case Stage::Check: {
            LIBSSH2_SFTP_ATTRIBUTES attributes{};
            const int status = libssh2_sftp_stat_ex(_Sftp, destination.c_str(),
                static_cast<unsigned int>(destination.size()), LIBSSH2_SFTP_LSTAT, &attributes);
            if (blocked(status)) {
                return false;
            }
            if (status == 0) {
                fail(Error::CreateFailed, "SFTP destination already exists: " + destination);
            }
            // A transport error can leave the previous LSTAT's status in
            // libssh2. Only a fresh SFTP response can establish absence.
            else if (status != LIBSSH2_ERROR_SFTP_PROTOCOL
                || (libssh2_sftp_last_error(_Sftp) != LIBSSH2_FX_NO_SUCH_FILE
                    && libssh2_sftp_last_error(_Sftp) != LIBSSH2_FX_NO_SUCH_PATH)) {
                fail(Error::StatFailed, GetSftpError("Cannot check SFTP destination " + destination));
            }
            else {
                if (op._Created) stage = Stage::Commit;
                else stage = op._CacheDirs[0].empty() ? Stage::Create : Stage::InspectCache;
            }
            return true;
        }
        case Stage::InspectCache: {
            const auto& path = op._CacheDirs[op._CacheDir];
            const auto result = Inspect(path, op._InspectCursor, true, false, nullptr, 0700);
            op._Waiting = result == Inspection::Wait;
            if (op._Waiting) return false;
            if (result == Inspection::More) return true;
            if (result == Inspection::Missing && !op._AttemptedDir) stage = Stage::MakeCache;
            else if (result != Inspection::Safe)
                fail(Error::PermissionDenied, "Expected a private Linux cache directory.\ncache=" + path);
            else {
                op._AttemptedDir = false;
                if (++op._CacheDir == op._CacheDirs.size()) stage = Stage::Scan;
                cacheAdvanced();
            }
            return true;
        }
        case Stage::MakeCache: {
            const auto& path = op._CacheDirs[op._CacheDir];
            const int status = libssh2_sftp_mkdir_ex(_Sftp, path.c_str(), static_cast<unsigned int>(path.size()), 0700);
            if (blocked(status)) return false;
            if (status && !confirmedRejection(status))
                fail(Error::CleanupFailed, "Cache directory creation unconfirmed.\ncache=" + path);
            else {
                // A competing session may have created the directory first.
                op._AttemptedDir = true;
                stage = Stage::InspectCache;
            }
            return true;
        }
        case Stage::Scan: {
            if (op._Scan == op._Entries.size()) {
                stage = op._Hashes.Empty() ? Stage::Create : Stage::Verify;
                return true;
            }
            auto& item = op._TemporaryEntries[op._Scan];
            if (item.Cache.empty()) { ++op._Scan; return true; }
            const auto result = Inspect(item.Cache, op._InspectCursor, false, false, &item.Size, item.Mode);
            op._Waiting = result == Inspection::Wait;
            if (op._Waiting) return false;
            if (result == Inspection::More) return true;
            if (result == Inspection::Safe) {
                if (!op._Hashes.Add(item.Cache, item.Hash)) {
                    if (op._Hashes.Empty()) fail(Error::ReadFailed, "Cannot encode cache check");
                    else stage = Stage::Verify;
                    return true;
                }
                op._Candidates.push_back(op._Scan);
                if (op._Scan < op._SingleUntil) stage = Stage::Verify;
            }
            else if (result != Inspection::Missing) item.Cache.clear(); // leave an unknown slot untouched
            ++op._Scan;
            cacheAdvanced();
            return true;
        }
        case Stage::Verify: {
            if (!op._Waiting && !op._Closing) _Route->StartCleanupTimeout([this] { CloseTransport(); });
            const auto result = VerifyBatch(op._Hashes, op._Waiting);
            if (result == Inspection::Wait) return false;
            if (result == Inspection::More) return true;
            if (!op._Closing) _Route->CompleteConnectionSetup();
            if (result == Inspection::Safe) {
                for (const auto index : op._Candidates) {
                    op._Entries[index]._Hit = true;
                    _UploadTotal -= op._TemporaryEntries[index].Size;
                }
            }
            else if (op._Candidates.size() > 1) {
                // Isolate bad/contended entries without re-uploading the
                // other files from this batch. No partial transcript is trusted.
                op._SingleUntil = op._Scan;
                op._Scan = op._Candidates.front();
            }
            else op._TemporaryEntries[op._Candidates.front()].Cache.clear();
            op._Candidates.clear();
            stage = Stage::Scan;
            cacheAdvanced();
            return true;
        }
        case Stage::CheckEntry: {
            if (op._Created == op._Entries.size()) { stage = Stage::Create; return true; }
            const auto& entry = op._Entries[op._Created];
            const auto result = Inspect(entry._Path, op._InspectCursor, entry._Directory, true);
            if (result == Inspection::Wait) { op._Waiting = true; return false; }
            op._Waiting = false;
            if (result == Inspection::More) return true;
            if (result != Inspection::Safe) fail(Error::StatFailed, "Unsafe staging parent: " + entry._Path);
            else stage = entry._Hit ? Stage::CheckBorrow : Stage::Create;
            return true;
        }
        case Stage::CheckBorrow: {
            auto& item = op._TemporaryEntries[op._Created];
            const auto result = Inspect(item.Cache, op._InspectCursor, false, false, &item.Size, item.Mode);
            op._Waiting = result == Inspection::Wait;
            if (op._Waiting) return false;
            if (result == Inspection::More) return true;
            if (result == Inspection::Safe) stage = Stage::Borrow;
            else {
                if (result != Inspection::Missing) item.Cache.clear();
                _UploadTotal += item.Size;
                op._Entries[op._Created]._Hit = false;
                stage = Stage::Create;
            }
            return true;
        }
        case Stage::Borrow: {
            auto& entry = op._Entries[op._Created];
            auto& item = op._TemporaryEntries[op._Created];
            const int status = libssh2_sftp_rename_ex(_Sftp, item.Cache.c_str(),
                static_cast<unsigned int>(item.Cache.size()), entry._Path.c_str(),
                static_cast<unsigned int>(entry._Path.size()), 0);
            if (blocked(status)) return false;
            if (!status) {
                ++op._Created;
                stage = Stage::Read;
                cacheAdvanced();
            }
            else if (confirmedRejection(status)) {
                // A cache hit is only a hint until rename grants exclusive ownership.
                _UploadTotal += item.Size;
                entry._Hit = false;
                stage = Stage::Create;
            }
            else {
                fail(Error::CleanupFailed, "Cache loan unconfirmed.\ncache=" + item.Cache + "\nentry=" + entry._Path);
            }
            return true;
        }
        case Stage::Create: {
            if (op._Created == op._Entries.size()) {
                stage = temporary ? Stage::Parents : Stage::Check;
                NotifyUploadProgress(true);
                return true;
            }
            const auto& entry = op._Entries[op._Created];
            const auto& path = entry._Path;
            const auto length = static_cast<unsigned int>(path.size());
            if (entry._Directory) {
                const int status = libssh2_sftp_mkdir_ex(_Sftp, path.c_str(), length,
                    entry._Mode ? static_cast<long>(entry._Mode) : 0755);
                if (blocked(status)) {
                    return false;
                }
                if (status) {
                    if (confirmedRejection(status))
                        fail(Error::CreateFailed, storageError(status, "Cannot create SFTP directory " + path));
                    else
                        fail(Error::CleanupFailed, "SFTP directory creation unconfirmed.\nentry=" + path);
                    return true;
                }
                if (entry._Mode) stage = Stage::CheckMode;
                else if (temporary) stage = Stage::CheckEntry;
            }
            else {
                _RemoteFile = libssh2_sftp_open_ex(_Sftp, path.c_str(), length,
                    LIBSSH2_FXF_WRITE | LIBSSH2_FXF_CREAT | LIBSSH2_FXF_EXCL,
                    entry._Mode ? static_cast<long>(entry._Mode) : 0644, LIBSSH2_SFTP_OPENFILE);
                if (!_RemoteFile) {
                    const int status = libssh2_session_last_errno(_Route->TargetSession());
                    if (blocked(status)) {
                        return false;
                    }
                    if (confirmedRejection(status))
                        fail(Error::OpenFailed, storageError(status, "Cannot create SFTP file " + path));
                    else
                        fail(Error::CleanupFailed, "SFTP file creation unconfirmed.\nentry=" + path);
                    return true;
                }
                blocked(0);
                stage = Stage::Read;
            }
            ++op._Created;
            return true;
        }
        case Stage::Read:
            if (!op.Take()) {
                _Route->RequestActivity();
                return false;
            }
            if (op._Current._Error) {
                fail(Error::ReadFailed, std::string(op._Current._Error) + ": "
                    + op._Entries[op._Created - 1]._Path.substr(root.size() + 1));
            }
            else if (op._Entries[op._Created - 1]._Hit) {
                // Keep the reader's independent local SHA-256 check. Cached
                // blocks do not enter the network or upload byte counters.
                acknowledgedBytes += op._Current._Bytes.size();
                if (op._Current._Last) stage = Stage::CheckMode;
                cacheAdvanced();
            }
            else stage = op._Current._Bytes.empty() ? Stage::Close : Stage::Write;
            return true;
        case Stage::Write: {
            const auto& bytes = op._Current._Bytes;
            const auto count = libssh2_sftp_write(_RemoteFile,
                bytes.data() + op._Offset, bytes.size() - op._Offset);
            if (blocked(count == 0 ? LIBSSH2_ERROR_EAGAIN : count)) {
                return false;
            }
            if (count < 0) {
                fail(Error::WriteFailed, storageError(count, "Cannot write SFTP file "
                    + op._Entries[op._Created - 1]._Path));
                return true;
            }
            const auto written = static_cast<std::size_t>(count);
            acknowledgedBytes += written;
            _UploadOffset += written;
            op._Offset += written;
            if (op._Offset == bytes.size()) {
                stage = op._Current._Last ? Stage::Close : Stage::Read;
            }
            NotifyUploadProgress();
            return true;
        }
        case Stage::Close: {
            const int status = libssh2_sftp_close_handle(_RemoteFile);
            if (blocked(status)) {
                return false;
            }
            _RemoteFile = nullptr;
            if (status) {
                fail(Error::CloseFailed, storageError(status, "Cannot close SFTP file "
                    + op._Entries[op._Created - 1]._Path));
            }
            if (op._Error != Error::None) stage = undo;
            else if (op._Entries[op._Created - 1]._Mode) stage = Stage::CheckMode;
            else stage = temporary ? Stage::CheckEntry : Stage::Create;
            return true;
        }
        case Stage::CheckMode: {
            // Verify the server actually honored OPEN/MKDIR. Never apply
            // chmod to a path that could have been replaced after close.
            const auto& entry = op._Entries[op._Created - 1];
            const auto result = Inspect(entry._Path, op._InspectCursor, entry._Directory, false, nullptr, entry._Mode);
            if (result == Inspection::Wait) { op._Waiting = true; return false; }
            op._Waiting = false;
            if (result == Inspection::More) return true;
            if (result != Inspection::Safe)
                fail(Error::PermissionDenied, "Cannot verify Linux entry type and mode: " + entry._Path);
            else {
                stage = temporary ? Stage::CheckEntry : Stage::Create;
                cacheAdvanced();
            }
            return true;
        }
        case Stage::Commit: {
            // The convenience rename macro requests overwrite and native
            // semantics. Use ordinary SFTP rename with no overwrite flag.
            const int status = libssh2_sftp_rename_ex(_Sftp, root.c_str(),
                static_cast<unsigned int>(root.size()), destination.c_str(),
                static_cast<unsigned int>(destination.size()), LIBSSH2_SFTP_RENAME_ATOMIC);
            if (blocked(status)) {
                return false;
            }
            if (status && !confirmedRejection(status)) {
                // No authoritative SFTP reply: neither path is safe to claim
                // or delete. The caller must see both possible locations.
                op._Error = Error::CleanupFailed;
                op._Message = "SFTP rename result unknown.\ndestination=" + destination;
                break;
            }
            if (status) {
                fail(Error::CreateFailed, storageError(status, "Cannot publish SFTP directory " + destination));
                return true;
            }
            break;
        }
        case Stage::InspectUndo: {
            if (!op._Created) break;
            const auto& entry = op._Entries[op._Created - 1];
            const auto result = Inspect(entry._Path, op._InspectCursor, entry._Directory, false,
                entry._Hit ? &op._TemporaryEntries[op._Created - 1].Size : nullptr, entry._Hit ? entry._Mode : 0);
            if (result == Inspection::Wait) { op._Waiting = true; return false; }
            op._Waiting = false;
            if (result == Inspection::More) return true;
            if (result == Inspection::Safe) stage = entry._Hit ? Stage::VerifyUndo : Stage::Remove;
            else {
                if (result != Inspection::Missing && op._Error != Error::CleanupFailed) {
                    op._Error = Error::CleanupFailed;
                    op._Message += " Unsafe staging entry left.\nentry=" + entry._Path;
                }
                --op._Created;
            }
            return true;
        }
        case Stage::VerifyUndo: {
            if (!op._Waiting && !op._Closing) _Route->StartCleanupTimeout([this] { CloseTransport(); });
            const auto index = op._Created - 1;
            const auto& item = op._TemporaryEntries[index];
            const auto& path = op._Entries[index]._Path;
            const auto result = op._Hashes.Empty() && !op._Hashes.Add(path, item.Hash)
                ? Inspection::Unsafe : VerifyBatch(op._Hashes, op._Waiting);
            if (result == Inspection::Wait) return false;
            if (result == Inspection::More) return true;
            if (!op._Closing) _Route->CompleteConnectionSetup();
            if (result == Inspection::Safe) stage = Stage::Return;
            else {
                op._Error = Error::CleanupFailed;
                op._Message += " Borrowed content changed.\nentry=" + path;
                --op._Created;
                stage = undo;
            }
            return true;
        }
        case Stage::Return: {
            const auto index = op._Created - 1;
            const auto& item = op._TemporaryEntries[index];
            const auto& path = op._Entries[index]._Path;
            const auto result = ReturnCache(op._Return, path, item);
            op._Waiting = result == CacheResult::Wait;
            if (op._Waiting) return false;
            if (result == CacheResult::More) return true;
            op._Return = {};
            if (result == CacheResult::Occupied) op._Entries[index]._Hit = false;
            else {
                if (result == CacheResult::Failed) {
                    op._Error = Error::CleanupFailed;
                    op._Message += " Cache return unconfirmed.\nentry=" + path + "\ncache=" + item.Cache;
                }
                --op._Created;
            }
            stage = undo;
            return true;
        }
        case Stage::Remove: {
            if (!op._Created) {
                break;
            }
            const auto& entry = op._Entries[op._Created - 1];
            const auto& path = entry._Path;
            const auto length = static_cast<unsigned int>(path.size());
            const int status = entry._Directory
                ? libssh2_sftp_rmdir_ex(_Sftp, path.c_str(), length)
                : libssh2_sftp_unlink_ex(_Sftp, path.c_str(), length);
            if (blocked(status)) {
                return false;
            }
            if (status && op._Error != Error::CleanupFailed) {
                op._Error = Error::CleanupFailed;
                op._Message += " Staging cleanup incomplete.\nentry=" + path;
            }
            --op._Created;
            stage = undo;
            return true;
        }
        }
        const bool closing = op._Closing;
        const auto error = op._Error;
        auto message = std::move(op._Message);
        if (error == Error::CleanupFailed) message += "\nstaging=" + root;
        if (temporary && error == Error::None) {
            _Temporary = std::move(op._TemporaryEntries);
            _LauncherUsed = false;
            _CleanupAttempted = false;
        }
        delete std::exchange(_Publish, nullptr);
        if (closing && !_Temporary.empty()) {
            RollbackCommitted();
            return false;
        }
        _State = closing ? eSftpState::Closing : eSftpState::Connected;
        CompleteUpload(error == Error::None, error, message);
        if (closing) {
            CloseTransport();
        }
        return false;
    }
}
