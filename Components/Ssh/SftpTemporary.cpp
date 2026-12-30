#include "SftpSession.h"
#include "LinuxHashBatch.h"
#include "SftpPathPolicy.h"
#include "SshRoute.h"

#include <openssl/evp.h>

#include <algorithm>
#include <deque>
#include <new>
#include <utility>

namespace Foundation {
    namespace {
        using Error = eSftpTransferError;
        constexpr std::size_t MaxLine = 32 * 1024;
        constexpr std::size_t MaxPending = 64 * 1024;
    }

    // Each component must be an actual directory. STAT would follow links.
    // Keep the cursor on exactly the same prefix across libssh2 EAGAIN.
    SftpSession::Inspection SftpSession::Inspect(const std::string& path,
        std::size_t& cursor, bool directory, bool parentsOnly, const std::uint64_t* expectedSize,
        unsigned long expectedMode) {
        const auto slash = path.find('/', cursor ? cursor : (SftpPathPolicy::WindowsDrive(path) ? 4 : 1));
        const bool leaf = slash == std::string::npos;
        if (leaf && parentsOnly) {
            cursor = 0;
            return Inspection::Safe;
        }
        LIBSSH2_SFTP_ATTRIBUTES attrs{};
        const auto length = static_cast<unsigned int>(leaf ? path.size() : slash);
        const int status = libssh2_sftp_stat_ex(_Sftp, path.c_str(), length, LIBSSH2_SFTP_LSTAT, &attrs);
        if (status == LIBSSH2_ERROR_EAGAIN) {
            _Route->HandleWouldBlock();
            return Inspection::Wait;
        }
        _Route->NotifyProgress();
        cursor = 0;
        if (status == LIBSSH2_ERROR_SFTP_PROTOCOL) {
            const auto code = libssh2_sftp_last_error(_Sftp);
            if (code == LIBSSH2_FX_NO_SUCH_FILE || code == LIBSSH2_FX_NO_SUCH_PATH)
                return Inspection::Missing;
        }
        if (status || !(attrs.flags & LIBSSH2_SFTP_ATTR_PERMISSIONS)) return Inspection::Unsafe;
        if (leaf && expectedMode && (attrs.permissions & 07777) != expectedMode) return Inspection::Unsafe;
        if (!leaf || directory) {
            if (!LIBSSH2_SFTP_S_ISDIR(attrs.permissions)) return Inspection::Unsafe;
        }
        else {
            if (!LIBSSH2_SFTP_S_ISREG(attrs.permissions)) return Inspection::Unsafe;
            if (expectedSize && (!(attrs.flags & LIBSSH2_SFTP_ATTR_SIZE) || attrs.filesize != *expectedSize))
                return Inspection::Unsafe;
        }
        if (leaf) return Inspection::Safe;
        cursor = slash + 1;
        return Inspection::More;
    }

    SftpSession::Inspection SftpSession::VerifyBatch(LinuxHashBatch& batch, bool& waiting) {
        using Result = LinuxHashBatch::Result;
        const auto result = batch.Drive(_Route->TargetSession());
        // Do not switch operations with a partially opened or written channel.
        waiting = result == Result::Wait || result == Result::More;
        if (result == Result::Wait) {
            _Route->HandleWouldBlock();
            return Inspection::Wait;
        }
        _Route->NotifyProgress();
        if (result == Result::More) return Inspection::More;
        batch.Reset();
        return result == Result::Match ? Inspection::Safe : Inspection::Unsafe;
    }

    SftpSession::CacheResult SftpSession::ReturnCache(
        CacheReturn& op, const std::string& source, const OwnedEntry& entry) {
        using Step = CacheReturn::Step;
        const auto& target = entry.Cache;
        if (op.Stage != Step::Move) {
            const auto result = Inspect(target, op.Cursor, false, false, &entry.Size, entry.Mode);
            if (result == Inspection::Wait) return CacheResult::Wait;
            if (result == Inspection::More) return CacheResult::More;
            if (result == Inspection::Safe) return CacheResult::Occupied;
            if (result != Inspection::Missing || op.Stage == Step::Confirm) return CacheResult::Failed;
            op.Stage = Step::Move;
            return CacheResult::More;
        }
        // SFTP v3 ordinary rename must not overwrite a concurrent winner.
        const int status = libssh2_sftp_rename_ex(_Sftp, source.c_str(), static_cast<unsigned int>(source.size()),
            target.c_str(), static_cast<unsigned int>(target.size()), 0);
        if (status == LIBSSH2_ERROR_EAGAIN) {
            _Route->HandleWouldBlock();
            return CacheResult::Wait;
        }
        _Route->NotifyProgress();
        if (!status) return CacheResult::Moved;
        if (status != LIBSSH2_ERROR_SFTP_PROTOCOL) return CacheResult::Failed;
        const auto code = libssh2_sftp_last_error(_Sftp);
        if (code == LIBSSH2_FX_OK || code == LIBSSH2_FX_NO_CONNECTION || code == LIBSSH2_FX_CONNECTION_LOST)
            return CacheResult::Failed;
        op.Stage = Step::Confirm;
        return CacheResult::More;
    }

    // Owned only by the verified SFTP session's Update thread. No secondary
    // transport, PTY, shell, worker or caller-specified command is involved.
    struct SftpSession::TemporaryOperation {
        enum class Stage {
            Inventory, Verify, Inspect, OpenFile, Hash, CloseFile, Recheck, Return, Remove,
            OpenChannel, IgnoreStderr, Exec, Stream, SendEof, CloseChannel, FreeChannel
        };
        Stage Step = Stage::Inspect;
        std::size_t Cursor = 0;
        std::size_t ExecutableIndex = 0;
        std::size_t Scan = 0;
        std::size_t BatchStart = 0;
        LinuxHashBatch Hashes;
        CacheReturn Return;
        bool Launch = false;
        bool Closing = false;
        bool Rollback = false;
        bool Cancel = false;
        bool Waiting = false;
        bool Eof = false;
        std::string Command;
        std::string Output;
        struct Input {
            std::string Bytes;
            bool Binary;
        };
        std::deque<Input> Inputs;
        std::function<void(bool)> WriteComplete;
        bool CheckOutput = false;
        std::size_t Queued = 0;
        std::size_t Offset = 0;
        std::uint64_t Read = 0;
        std::array<char, 64 * 1024> Buffer;
        EVP_MD_CTX* Digest = nullptr;
        LIBSSH2_CHANNEL* Channel = nullptr;
        Error Result = Error::None;
        std::string Message;
        int Status = -1;
        fPlatform Query;
        fProcessLine Line;
        fProcessExit Exited;
        fSftpUploadComplete Cleaned;

        TemporaryOperation() = default;
        TemporaryOperation(const TemporaryOperation&) = delete;
        TemporaryOperation& operator=(const TemporaryOperation&) = delete;
        ~TemporaryOperation() {
            EVP_MD_CTX_free(Digest);
            if (Channel) (void)libssh2_channel_free(Channel);
        }

        bool CorrectHash(const OwnedEntry& entry) {
            unsigned char bytes[EVP_MAX_MD_SIZE];
            unsigned int size = 0;
            if (Read != entry.Size || !EVP_DigestFinal_ex(Digest, bytes, &size) || size != 32)
                return false;
            constexpr char hex[] = "0123456789abcdef";
            for (unsigned int i = 0; i < size; ++i) {
                if (entry.Hash[2 * i] != hex[bytes[i] >> 4] || entry.Hash[2 * i + 1] != hex[bytes[i] & 15])
                    return false;
            }
            return true;
        }
    };

    bool SftpSession::QueryPlatform(const fPlatform& complete) {
        if (!_Verified || _State != eSftpState::Connected || !_Temporary.empty() || !complete) return false;
        auto* op = new (std::nothrow) TemporaryOperation;
        if (!op) return false;
        try {
            op->Query = complete;
            op->Command = SftpPathPolicy::QueryCommand;
        }
        catch (...) { delete op; return false; }
        op->Step = TemporaryOperation::Stage::OpenChannel;
        _Platform = eSftpPlatform::Unknown;
        _Operation = op;
        _State = eSftpState::Temporary;
        _Route->StartCleanupTimeout([this] { CloseTransport(); });
        DriveStateMachine();
        return true;
    }

    bool SftpSession::StartProcess(const fProcessLine& line, const fProcessExit& exited) {
        if (!_Verified || _State != eSftpState::Connected || _Temporary.empty() ||
            _ProcessStarted || !line || !exited) return false;
        const auto& root = _Temporary.front().Path;
        const auto it = std::find_if(_Temporary.begin(), _Temporary.end(), [](const OwnedEntry& entry) {
            return entry.Executable;
        });
        if (it == _Temporary.end() || it->Hash.empty() || !it->Size || !it->Path.starts_with(root)
            || it->Path.size() <= root.size() || it->Path[root.size()] != '/') return false;
        auto* op = new (std::nothrow) TemporaryOperation;
        if (!op) return false;
        try {
            op->Command = SftpPathPolicy::Command(root, std::string_view(it->Path).substr(root.size() + 1));
            if (op->Command.empty()) { delete op; return false; }
            op->Line = line;
            op->Exited = exited;
        }
        catch (...) { delete op; return false; }
        op->Launch = true;
        if (_Temporary.front().Mode) op->Step = TemporaryOperation::Stage::Inventory;
        op->ExecutableIndex = static_cast<std::size_t>(it - _Temporary.begin());
        _LastTransferStage.reset();
        _ProcessStarted = true;
        _Operation = op;
        _State = eSftpState::Temporary;
        _Route->StartCleanupTimeout([this] { CloseTransport(); });
        DriveStateMachine();
        return true;
    }

    bool SftpSession::SendProcessLine(std::string line) {
        if (!_Operation || !_Operation->Launch || _Operation->Cancel || _Operation->Eof ||
            _Operation->Result != Error::None || line.size() > MaxLine ||
            line.find_first_of("\r\n") != std::string::npos || (!line.empty() && !ValidPath(line)) ||
            _Operation->Inputs.size() >= 256 || line.size() + 1 > MaxPending - _Operation->Queued)
            return false;
        line.push_back('\n');
        _Operation->Inputs.push_back({std::move(line), false});
        _Operation->Queued += _Operation->Inputs.back().Bytes.size();
        DriveStateMachine();
        return true;
    }

    bool SftpSession::WriteProcess(std::string bytes, std::function<void(bool)> complete) {
        if (!_Operation || !_Operation->Launch || _Operation->Cancel || _Operation->Closing || _Operation->Eof ||
            _Operation->Result != Error::None || _Temporary.empty() || !_Temporary.front().Mode ||
            _Operation->WriteComplete || !complete || bytes.empty() || bytes.size() > 256 * 1024)
            return false;
        // The deque preserves libssh2's retry buffer while callbacks queue more input.
        try { _Operation->Inputs.push_back({std::move(bytes), true}); }
        catch (...) { return false; }
        _Operation->WriteComplete = std::move(complete);
        DriveStateMachine();
        return true;
    }

    bool SftpSession::CancelProcess() {
        if (!_Operation || !_Operation->Launch || _Operation->Cancel || _Operation->Eof) return false;
        _Operation->Cancel = true;
        _Route->StartCleanupTimeout([this] { CloseTransport(); });
        DriveStateMachine();
        return true;
    }

    bool SftpSession::CleanupTemporary(const fSftpUploadComplete& complete) {
        if (!_Verified || _State != eSftpState::Connected || _Temporary.empty() || !complete) return false;
        return BeginCleanup(false, false, complete);
    }

    bool SftpSession::BeginCleanup(bool closing, bool rollback, const fSftpUploadComplete& complete) {
        auto* op = new (std::nothrow) TemporaryOperation;
        if (!op) return false;
        try { op->Cleaned = complete; }
        catch (...) { delete op; return false; }
        op->Closing = closing;
        op->Rollback = rollback;
        if (_Temporary.front().Mode) op->Step = TemporaryOperation::Stage::Inventory;
        _ProcessStarted = true;
        _CleanupAttempted = true;
        _LastTransferStage.reset();
        _Operation = op;
        _State = eSftpState::Temporary;
        if (closing || _Temporary.front().Mode) _Route->StartCleanupTimeout([this] { CloseTransport(); });
        DriveStateMachine();
        return true;
    }

    void SftpSession::RollbackCommitted() {
        // Close raced a successful rename. Retain the publish completion until
        // the committed inventory has been unwound, including its root.
        if (!BeginCleanup(true, true, {})) {
            _State = eSftpState::Closing;
            CompleteUpload(false, Error::CleanupFailed, "Cannot clean cancelled release.\ndestination=" + _Temporary.front().Path);
            CloseTransport();
        }
    }

    void SftpSession::CloseTemporary() {
        if (_Operation->Closing) return;
        _Operation->Closing = true;
        if ((_Operation->Launch || _Operation->Query) && !_Operation->Eof) _Operation->Cancel = true;
        _Route->StartCleanupTimeout([this] { CloseTransport(); });
        DriveStateMachine();
    }

    void SftpSession::AbandonTemporary(Error error) {
        if (!_Operation) return;
        if (_Operation->Query) {
            const bool expired = !_Operation->Closing && _State == eSftpState::Closing;
            EndTemporary(expired ? Error::ReadFailed : error, expired ?
                "Platform query timed out." : "Platform query interrupted.");
            return;
        }
        EndTemporary(_Operation->Launch && error == Error::ConnectionClosed ? error : Error::CleanupFailed,
            "SFTP transport closed. Exit or cleanup unconfirmed.");
    }

    void SftpSession::EndTemporary(Error error, std::string message, int status) {
        auto* op = std::exchange(_Operation, nullptr);
        const bool launch = op->Launch;
        const bool closing = op->Closing;
        const bool rollback = op->Rollback;
        auto query = std::move(op->Query);
        if (query && error == Error::None) {
            if (closing) {
                error = Error::Cancelled;
                message = "Platform query cancelled.";
            }
            else if (status != 0) {
                error = Error::ReadFailed;
                message = "Platform query returned a nonzero status.";
            }
            else {
                _Platform = SftpPathPolicy::Platform(op->Output);
                if (_Platform == eSftpPlatform::Unknown) {
                    error = Error::ReadFailed;
                    message = "Expected Linux x86_64 or Linux aarch64 from the remote system.";
                }
            }
        }
        auto write = std::move(op->WriteComplete);
        auto exited = std::move(op->Exited);
        auto cleaned = std::move(op->Cleaned);
        if (error != Error::None && !_Temporary.empty()) {
            message += "\ndestination=" + _Temporary.front().Path;
            auto index = launch ? op->ExecutableIndex : _Temporary.size() - 1;
            if (op->Step == TemporaryOperation::Stage::Inventory && op->Scan < _Temporary.size()) index = op->Scan;
            if (op->Step == TemporaryOperation::Stage::Verify) index = op->BatchStart;
            message += "\nentry=" + _Temporary[index].Path;
            if (op->Step == TemporaryOperation::Stage::Return) message += "\ncache=" + _Temporary[index].Cache;
        }
        delete op;
        const bool active = _State == eSftpState::Temporary;
        if (active) {
            _Route->CompleteConnectionSetup();
            _Route->NotifyProgress();
            _State = closing ? eSftpState::Closing : eSftpState::Connected;
        }
        if (write) {
            try { write(false); }
            catch (...) {}
        }
        if (rollback) {
            if (error == Error::None)
                CompleteUpload(false, Error::Cancelled, "Cancelled release removed after rename.");
            else CompleteUpload(false, Error::CleanupFailed, message);
        }
        else {
            try {
                if (query) query(this, error, _Platform, message);
                if (exited) exited(this, error, error == Error::None ? status : -1, message);
                if (cleaned) cleaned(this, error == Error::None, error, 0, message);
            }
            catch (...) {}
        }
        if (active && closing) {
            if (launch && !_Temporary.empty() && BeginCleanup(true, false, {})) return;
            CloseTransport();
        }
    }

    bool SftpSession::DriveTemporary(std::size_t& acknowledgedBytes) {
        using Stage = TemporaryOperation::Stage;
        auto& op = *_Operation;
        auto& step = op.Step;
        // The read-only query runs before any release exists. It enters at
        // OpenChannel and shares only channel I/O, deadline and close logic.
        const auto* entry = op.Query ? nullptr : &(op.Launch ? _Temporary[op.ExecutableIndex] : _Temporary.back());
        const auto& path = entry ? entry->Path : op.Command;
        const auto length = static_cast<unsigned int>(path.size());
        const bool directory = entry && entry->Hash.empty();
        auto* session = _Route->TargetSession();
        // Finish mutating the operation before yielding to an observer. A
        // cleanup inventory (including its hash checks) stays in Cleanup.
        const auto advanced = [&] {
            if (!op.Cancel && !op.Closing)
                NotifyTransferProgress(op.Launch ? eSftpTransferStage::Verify : eSftpTransferStage::Cleanup);
            return true;
        };
        const auto renewLinuxDeadline = [&]() {
            // Leave the hard cancellation deadline intact. Successful file
            // checks give the next item its own timeout on high-latency links.
            if (op.Closing || op.Cancel || !entry || !entry->Mode) return;
            _Route->CompleteConnectionSetup();
            _Route->StartCleanupTimeout([this] { CloseTransport(); });
        };
        const auto blocked = [&](ssize_t result) {
            op.Waiting = result == LIBSSH2_ERROR_EAGAIN;
            if (op.Waiting) _Route->HandleWouldBlock();
            else _Route->NotifyProgress();
            return op.Waiting;
        };
        const auto fail = [&](Error error, std::string why) {
            if (op.Result == Error::None) {
                op.Result = (op.Launch || op.Query) ? error : Error::CleanupFailed;
                op.Message = std::move(why);
            }
            if (_RemoteFile) { step = Stage::CloseFile; return true; }
            if (op.Channel) {
                _Route->StartCleanupTimeout([this] { CloseTransport(); });
                step = step == Stage::Stream ? Stage::SendEof : Stage::CloseChannel;
                return true;
            }
            EndTemporary(op.Result, std::move(op.Message));
            return false;
        };
        // An issued SFTP/open/exec/write must finish with the same parameters.
        // A passive stdout read never prevents cancellation.
        if (op.Cancel && !op.Waiting && step < Stage::SendEof && op.Result == Error::None)
            return fail(Error::Cancelled, op.Query ? "Platform query cancelled" : "Remote process cancelled");

        switch (step) {
        case Stage::Inventory: {
            // Verify the complete manifest before starting the process or
            // removing any entries. The selected executable may be anywhere
            // in file order. Hash batches are bounded by both count and size.
            if (op.Scan == _Temporary.size()) {
                step = op.Hashes.Empty() ? Stage::Recheck : Stage::Verify;
                return true;
            }
            const auto& item = _Temporary[op.Scan];
            const bool folder = item.Hash.empty();
            const auto result = Inspect(item.Path, op.Cursor, folder, false,
                folder ? nullptr : &item.Size, item.Mode);
            op.Waiting = result == Inspection::Wait;
            if (op.Waiting) return false;
            if (result == Inspection::More) return advanced();
            if (result != Inspection::Safe)
                return fail(Error::StatFailed, "Unsafe or modified temporary entry");
            renewLinuxDeadline();
            if (!folder) {
                if (op.Hashes.Empty()) op.BatchStart = op.Scan;
                if (!op.Hashes.Add(item.Path, item.Hash)) {
                    if (op.Hashes.Empty()) return fail(Error::ReadFailed, "Cannot encode Linux digest check");
                    step = Stage::Verify;
                    return advanced(); // retry this entry with an empty batch
                }
            }
            ++op.Scan;
            return advanced();
        }
        case Stage::Verify: {
            const auto result = VerifyBatch(op.Hashes, op.Waiting);
            if (result == Inspection::Wait) return false;
            if (result == Inspection::More) return advanced();
            if (result != Inspection::Safe)
                return fail(Error::ReadFailed, "Linux SHA-256 verification failed for batch starting at entry");
            renewLinuxDeadline();
            step = Stage::Inventory;
            return advanced();
        }
        case Stage::Inspect:
        case Stage::Recheck: {
            const auto result = Inspect(path, op.Cursor, directory, false, &entry->Size, entry->Mode);
            op.Waiting = result == Inspection::Wait;
            if (op.Waiting) return false;
            if (result == Inspection::More) return advanced();
            if (result != Inspection::Safe)
                return fail(Error::StatFailed, "Missing, changed or unsafe temporary entry");
            renewLinuxDeadline();
            if (directory) step = Stage::Remove;
            else if (step == Stage::Inspect) step = Stage::OpenFile;
            else if (op.Launch) step = Stage::OpenChannel;
            else step = entry->Cache.empty() ? Stage::Remove : Stage::Return;
            return advanced();
        }
        case Stage::OpenFile:
            _RemoteFile = libssh2_sftp_open_ex(_Sftp, path.c_str(), length, LIBSSH2_FXF_READ, 0,
                LIBSSH2_SFTP_OPENFILE);
            if (!_RemoteFile) {
                if (blocked(libssh2_session_last_errno(session))) return false;
                return fail(Error::OpenFailed, "Cannot verify temporary file");
            }
            blocked(0);
            op.Read = 0;
            if (!op.Digest) op.Digest = EVP_MD_CTX_new();
            if (!op.Digest || !EVP_DigestInit_ex(op.Digest, EVP_sha256(), nullptr))
                return fail(Error::ReadFailed, "Cannot initialize SHA-256");
            step = Stage::Hash;
            return advanced();
        case Stage::Hash: {
            const auto count = libssh2_sftp_read(_RemoteFile, op.Buffer.data(), op.Buffer.size());
            if (blocked(count)) return false;
            if (count < 0) return fail(Error::ReadFailed, "Cannot read temporary file");
            if (!count) {
                if (!op.CorrectHash(*entry)) return fail(Error::ReadFailed, "Temporary file SHA-256 changed");
                step = Stage::CloseFile;
                return advanced();
            }
            const auto n = static_cast<std::size_t>(count);
            if (n > entry->Size - op.Read || !EVP_DigestUpdate(op.Digest, op.Buffer.data(), n))
                return fail(Error::ReadFailed, "Temporary file changed during verification");
            op.Read += n;
            acknowledgedBytes += n;
            return advanced();
        }
        case Stage::CloseFile: {
            const int result = libssh2_sftp_close_handle(_RemoteFile);
            if (blocked(result)) return false;
            _RemoteFile = nullptr;
            if (result) return fail(Error::CloseFailed, "Cannot close verification handle");
            if (op.Result != Error::None) {
                EndTemporary(op.Result, std::move(op.Message));
                return false;
            }
            step = Stage::Recheck;
            return advanced();
        }
        case Stage::Return: {
            const auto result = ReturnCache(op.Return, path, *entry);
            if (result == CacheResult::Wait) return false;
            if (result == CacheResult::More) return advanced();
            if (result == CacheResult::Failed) return fail(Error::CleanupFailed, "Linux cache return unconfirmed");
            op.Return = {};
            if (result == CacheResult::Occupied) {
                // The winner is not ours. Recheck and remove only our copy.
                _Temporary.back().Cache.clear();
            }
            else _Temporary.pop_back(); // a file always has a parent directory
            step = Stage::Recheck;
            return advanced();
        }
        case Stage::Remove: {
            // Only the exact acknowledged manifest, in reverse, never a walk
            // or recursive delete. RMDIR cannot remove unexpected contents.
            const int result = directory ? libssh2_sftp_rmdir_ex(_Sftp, path.c_str(), length)
                : libssh2_sftp_unlink_ex(_Sftp, path.c_str(), length);
            if (blocked(result)) return false;
            if (result) return fail(Error::CleanupFailed,
                directory ? "Cannot remove temporary directory (nonempty or denied)" : "Cannot remove temporary file");
            _Temporary.pop_back();
            if (_Temporary.empty()) {
                EndTemporary(Error::None, {});
                return false;
            }
            step = _Temporary.front().Mode ? Stage::Recheck : Stage::Inspect;
            return advanced();
        }
        case Stage::OpenChannel:
            op.Channel = libssh2_channel_open_session(session);
            if (!op.Channel) {
                if (blocked(libssh2_session_last_errno(session))) return false;
                return fail(Error::OpenFailed, "Cannot open process channel");
            }
            blocked(0);
            step = Stage::IgnoreStderr;
            return true;
        case Stage::IgnoreStderr: {
            const int result = libssh2_channel_handle_extended_data2(op.Channel, LIBSSH2_CHANNEL_EXTENDED_DATA_IGNORE);
            if (blocked(result)) return false;
            if (result) return fail(Error::OpenFailed, "Cannot isolate process stdout");
            step = Stage::Exec;
            return true;
        }
        case Stage::Exec: {
            // A pending first request marks the actual launch boundary.
            // Retrying it (including eventual acceptance) is not a heartbeat.
            const bool firstLaunch = op.Launch && !op.Waiting;
            const int result = libssh2_channel_process_startup(op.Channel, "exec", 4, op.Command.c_str(),
                static_cast<unsigned int>(op.Command.size()));
            if (blocked(result)) {
                if (firstLaunch) NotifyTransferProgress(eSftpTransferStage::Launch);
                return false;
            }
            if (result) return fail(Error::OpenFailed, op.Query ?
                "Platform query refused" : "Remote process launch refused");
            if (!op.Query && !op.Closing && !op.Cancel) _Route->CompleteConnectionSetup();
            step = Stage::Stream;
            if (firstLaunch) NotifyTransferProgress(eSftpTransferStage::Launch);
            return true;
        }
        case Stage::Stream: {
            // Alternate writes with stdout on Linux. A full SSH window can
            // require incoming ACKs even before the current write completes.
            const bool poll = std::exchange(op.CheckOutput, false);
            const bool duplex = entry && entry->Mode;
            // Only a fresh write can wait for remote credit. A write that
            // returned EAGAIN may still own an outbound transport packet and
            // must be retried with its original buffer, even at zero credit.
            const bool noCredit = duplex && !op.Waiting && !op.Inputs.empty()
                && libssh2_channel_window_write_ex(op.Channel, nullptr) == 0;
            bool stalled = false;
            if (!poll && !noCredit && !op.Inputs.empty()) {
                const auto& input = op.Inputs.front();
                const auto remaining = input.Bytes.size() - op.Offset;
                const auto sent = libssh2_channel_write_ex(op.Channel, 0,
                    input.Bytes.data() + op.Offset, remaining);
                if (blocked(sent) || !sent) {
                    if (!sent) _Route->RequestActivity();
                    if (!duplex || op.Cancel) return false;
                    stalled = true;
                }
                else {
                    if (sent < 0 || static_cast<std::size_t>(sent) > remaining)
                        return fail(Error::WriteFailed, "Remote process input failed");
                    const auto n = static_cast<std::size_t>(sent);
                    op.Offset += n;
                    if (!input.Binary) op.Queued -= n;
                    acknowledgedBytes += n;
                    op.CheckOutput = duplex;
                    if (n == remaining) {
                        const bool binary = input.Binary;
                        op.Inputs.pop_front();
                        op.Offset = 0;
                        if (binary) {
                            auto complete = std::exchange(op.WriteComplete, {});
                            try { complete(!op.Cancel && !op.Closing); }
                            catch (...) {}
                        }
                    }
                    return true;
                }
            }
            const auto received = libssh2_channel_read_ex(op.Channel, 0, op.Buffer.data(), op.Buffer.size());
            if (received == LIBSSH2_ERROR_EAGAIN || received == 0) {
                if (!libssh2_channel_eof(op.Channel)) {
                    if (noCredit) {
                        // WINDOW_ADJUST can be consumed without stdout. Use
                        // that credit in this drive, or wait for inbound data
                        // without scheduling another empty write every tick.
                        if (libssh2_channel_window_write_ex(op.Channel, nullptr)) return true;
                        _Route->HandleWouldBlock();
                        return false;
                    }
                    if (poll && !op.Inputs.empty()) return true;
                    // A read can mask a previous outbound retry direction.
                    if (stalled) _Route->RequestActivity();
                    else _Route->HandleWouldBlock();
                    return false;
                }
                op.Eof = true;
                if (!op.Query && !op.Output.empty()) return fail(Error::ReadFailed, "Truncated remote process line");
                _Route->StartCleanupTimeout([this] { CloseTransport(); });
                step = Stage::CloseChannel;
                return true;
            }
            if (received < 0) return fail(Error::ReadFailed, "Remote process stdout failed");
            _Route->NotifyProgress();
            acknowledgedBytes += static_cast<std::size_t>(received);
            if (op.Query) {
                if (op.Output.size() + static_cast<std::size_t>(received) > 32)
                    return fail(Error::ReadFailed, "Oversized platform response");
                op.Output.append(op.Buffer.data(), static_cast<std::size_t>(received));
                return true;
            }
            for (std::size_t i = 0; i < static_cast<std::size_t>(received); ++i) {
                const char ch = op.Buffer[i];
                if (ch != '\n') {
                    if (op.Output.size() >= MaxLine && !(op.Output.size() == MaxLine && ch == '\r'))
                        return fail(Error::ReadFailed, "Remote process line exceeds 32 KiB");
                    op.Output.push_back(ch);
                    continue;
                }
                if (op.Output.ends_with('\r')) op.Output.pop_back();
                if (op.Output.find('\r') != std::string::npos || (!op.Output.empty() && !ValidPath(op.Output)))
                    return fail(Error::ReadFailed, "Invalid UTF-8 remote process line");
                try { op.Line(this, op.Output); }
                catch (...) { return fail(Error::ReadFailed, "Remote process line callback failed"); }
                op.Output.clear();
                if (op.Cancel) break;
            }
            return true;
        }
        case Stage::SendEof: {
            const int result = libssh2_channel_send_eof(op.Channel);
            if (blocked(result)) return false;
            step = Stage::CloseChannel;
            return true;
        }
        case Stage::CloseChannel: {
            const int result = libssh2_channel_close(op.Channel);
            if (blocked(result)) return false;
            if (op.Result == Error::None) {
                if (result) {
                    op.Result = Error::CloseFailed;
                    op.Message = "Could not confirm remote process exit: " + path;
                }
                else {
                    op.Status = libssh2_channel_get_exit_status(op.Channel);
                    char* signal = nullptr;
                    std::size_t len = 0;
                    libssh2_channel_get_exit_signal(op.Channel, &signal, &len, nullptr, nullptr, nullptr, nullptr);
                    if (signal) {
                        libssh2_free(session, signal);
                        op.Result = Error::CloseFailed;
                        op.Message = "Remote process exited on signal: " + path;
                        op.Status = -1;
                    }
                }
            }
            step = Stage::FreeChannel;
            return true;
        }
        case Stage::FreeChannel: {
            const int result = libssh2_channel_free(op.Channel);
            if (blocked(result)) return false;
            op.Channel = nullptr;
            if (result && op.Result == Error::None) {
                op.Result = Error::CloseFailed;
                op.Message = "Cannot free remote process channel: " + path;
            }
            EndTemporary(op.Result, std::move(op.Message), op.Status);
            return false;
        }
        }
        return false;
    }
}
