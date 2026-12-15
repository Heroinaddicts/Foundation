#include "SftpSession.h"
#include "SshDebugPolicy.h"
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
        std::size_t& cursor, bool directory, bool parentsOnly, const std::uint64_t* expectedSize) {
        const auto slash = path.find('/', cursor ? cursor : 4);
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

    // Owned only by the verified SFTP session's Update thread. No secondary
    // transport, PTY, shell, worker or caller-specified command is involved.
    struct SftpSession::DebugOperation {
        enum class Stage {
            Inspect, OpenFile, Hash, CloseFile, Recheck, Remove,
            OpenChannel, IgnoreStderr, Exec, Stream, SendEof, CloseChannel, FreeChannel
        };
        Stage Step = Stage::Inspect;
        std::size_t Cursor = 0;
        std::size_t HostIndex = 0;
        bool Launch = false;
        bool Closing = false;
        bool Rollback = false;
        bool Cancel = false;
        bool Waiting = false;
        bool Eof = false;
        std::string Command;
        std::string Output;
        std::deque<std::string> Lines;
        std::size_t Queued = 0;
        std::size_t Offset = 0;
        std::uint64_t Read = 0;
        std::array<char, 64 * 1024> Buffer;
        EVP_MD_CTX* Digest = nullptr;
        LIBSSH2_CHANNEL* Channel = nullptr;
        Error Result = Error::None;
        std::string Message;
        int Status = -1;
        fLauncherLine Line;
        fLauncherExit Exited;
        fSftpUploadComplete Cleaned;

        DebugOperation() = default;
        DebugOperation(const DebugOperation&) = delete;
        DebugOperation& operator=(const DebugOperation&) = delete;
        ~DebugOperation() {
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

    bool SftpSession::StartLauncher(const fLauncherLine& line, const fLauncherExit& exited) {
        if (!_Verified || _State != eSftpState::Connected || _Temporary.empty() ||
            _LauncherUsed || !line || !exited) return false;
        const auto& root = _Temporary.front().Path;
        const auto host = root + '/' + LauncherPath;
        const auto it = std::find_if(_Temporary.begin(), _Temporary.end(), [&](const OwnedEntry& entry) {
            return entry.Path == host && !entry.Hash.empty();
        });
        if (it == _Temporary.end()) return false;
        auto* op = new (std::nothrow) DebugOperation;
        if (!op) return false;
        try {
            op->Command = SshDebugPolicy::Command(root);
            if (op->Command.empty()) { delete op; return false; }
            op->Line = line;
            op->Exited = exited;
        }
        catch (...) { delete op; return false; }
        op->Launch = true;
        op->HostIndex = static_cast<std::size_t>(it - _Temporary.begin());
        _LauncherUsed = true;
        _Debug = op;
        _State = eSftpState::Debug;
        _Route->StartCleanupTimeout([this] { CloseTransport(); });
        DriveStateMachine();
        return true;
    }

    bool SftpSession::SendLauncherLine(std::string line) {
        if (!_Debug || !_Debug->Launch || _Debug->Cancel || _Debug->Eof ||
            _Debug->Result != Error::None || line.size() > MaxLine ||
            line.find_first_of("\r\n") != std::string::npos || (!line.empty() && !ValidPath(line)) ||
            _Debug->Lines.size() >= 256 || line.size() + 1 > MaxPending - _Debug->Queued)
            return false;
        line.push_back('\n');
        _Debug->Lines.push_back(std::move(line));
        _Debug->Queued += _Debug->Lines.back().size();
        DriveStateMachine();
        return true;
    }

    bool SftpSession::CancelLauncher() {
        if (!_Debug || !_Debug->Launch || _Debug->Cancel || _Debug->Eof) return false;
        _Debug->Cancel = true;
        _Route->StartCleanupTimeout([this] { CloseTransport(); });
        DriveStateMachine();
        return true;
    }

    bool SftpSession::CleanupTemporary(const fSftpUploadComplete& complete) {
        if (!_Verified || _State != eSftpState::Connected || _Temporary.empty() || !complete) return false;
        return BeginCleanup(false, false, complete);
    }

    bool SftpSession::BeginCleanup(bool closing, bool rollback, const fSftpUploadComplete& complete) {
        auto* op = new (std::nothrow) DebugOperation;
        if (!op) return false;
        try { op->Cleaned = complete; }
        catch (...) { delete op; return false; }
        op->Closing = closing;
        op->Rollback = rollback;
        _LauncherUsed = true;
        _CleanupAttempted = true;
        _Debug = op;
        _State = eSftpState::Debug;
        if (closing) _Route->StartCleanupTimeout([this] { CloseTransport(); });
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

    void SftpSession::CloseDebug() {
        if (_Debug->Closing) return;
        _Debug->Closing = true;
        if (_Debug->Launch && !_Debug->Eof) _Debug->Cancel = true;
        _Route->StartCleanupTimeout([this] { CloseTransport(); });
        DriveStateMachine();
    }

    void SftpSession::AbandonDebug(Error error) {
        if (!_Debug) return;
        EndDebug(_Debug->Launch && error == Error::ConnectionClosed ? error : Error::CleanupFailed,
            "Debug transport closed. Exit or cleanup unconfirmed.");
    }

    void SftpSession::EndDebug(Error error, std::string message, int status) {
        auto* op = std::exchange(_Debug, nullptr);
        const bool launch = op->Launch;
        const bool closing = op->Closing;
        const bool rollback = op->Rollback;
        auto exited = std::move(op->Exited);
        auto cleaned = std::move(op->Cleaned);
        if (error != Error::None && !_Temporary.empty()) {
            message += "\ndestination=" + _Temporary.front().Path;
            message += "\nentry=" + _Temporary[launch ? op->HostIndex : _Temporary.size() - 1].Path;
        }
        delete op;
        const bool active = _State == eSftpState::Debug;
        if (active) {
            _Route->CompleteConnectionSetup();
            _Route->NotifyProgress();
            _State = closing ? eSftpState::Closing : eSftpState::Connected;
        }
        if (rollback) {
            if (error == Error::None)
                CompleteUpload(false, Error::Cancelled, "Cancelled release removed after rename.");
            else CompleteUpload(false, Error::CleanupFailed, message);
        }
        else {
            try {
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

    bool SftpSession::DriveDebug(std::size_t& acknowledgedBytes) {
        using Stage = DebugOperation::Stage;
        auto& op = *_Debug;
        auto& step = op.Step;
        const auto& entry = op.Launch ? _Temporary[op.HostIndex] : _Temporary.back();
        const auto& path = entry.Path;
        const auto length = static_cast<unsigned int>(path.size());
        const bool directory = entry.Hash.empty();
        auto* session = _Route->TargetSession();
        const auto blocked = [&](ssize_t result) {
            op.Waiting = result == LIBSSH2_ERROR_EAGAIN;
            if (op.Waiting) _Route->HandleWouldBlock();
            else _Route->NotifyProgress();
            return op.Waiting;
        };
        const auto fail = [&](Error error, std::string why) {
            if (op.Result == Error::None) {
                op.Result = op.Launch ? error : Error::CleanupFailed;
                op.Message = std::move(why);
            }
            if (_RemoteFile) { step = Stage::CloseFile; return true; }
            if (op.Channel) {
                _Route->StartCleanupTimeout([this] { CloseTransport(); });
                step = step == Stage::Stream ? Stage::SendEof : Stage::CloseChannel;
                return true;
            }
            EndDebug(op.Result, std::move(op.Message));
            return false;
        };
        // An issued SFTP/open/exec/write must finish with the same parameters.
        // A passive stdout read never prevents cancellation.
        if (op.Cancel && !op.Waiting && step < Stage::SendEof && op.Result == Error::None)
            return fail(Error::Cancelled, "Debug launcher cancelled");

        switch (step) {
        case Stage::Inspect:
        case Stage::Recheck: {
            const auto result = Inspect(path, op.Cursor, directory, false, &entry.Size);
            op.Waiting = result == Inspection::Wait;
            if (op.Waiting) return false;
            if (result == Inspection::More) return true;
            if (result != Inspection::Safe)
                return fail(Error::StatFailed, "Missing, changed or unsafe temporary entry");
            if (directory) step = Stage::Remove;
            else if (step == Stage::Inspect) step = Stage::OpenFile;
            else step = op.Launch ? Stage::OpenChannel : Stage::Remove;
            return true;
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
            return true;
        case Stage::Hash: {
            const auto count = libssh2_sftp_read(_RemoteFile, op.Buffer.data(), op.Buffer.size());
            if (blocked(count)) return false;
            if (count < 0) return fail(Error::ReadFailed, "Cannot read temporary file");
            if (!count) {
                if (!op.CorrectHash(entry)) return fail(Error::ReadFailed, "Temporary file SHA-256 changed");
                step = Stage::CloseFile;
                return true;
            }
            const auto n = static_cast<std::size_t>(count);
            if (n > entry.Size - op.Read || !EVP_DigestUpdate(op.Digest, op.Buffer.data(), n))
                return fail(Error::ReadFailed, "Temporary file changed during verification");
            op.Read += n;
            acknowledgedBytes += n;
            return true;
        }
        case Stage::CloseFile: {
            const int result = libssh2_sftp_close_handle(_RemoteFile);
            if (blocked(result)) return false;
            _RemoteFile = nullptr;
            if (result) return fail(Error::CloseFailed, "Cannot close verification handle");
            if (op.Result != Error::None) {
                EndDebug(op.Result, std::move(op.Message));
                return false;
            }
            step = Stage::Recheck;
            return true;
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
                EndDebug(Error::None, {});
                return false;
            }
            step = Stage::Inspect;
            return true;
        }
        case Stage::OpenChannel:
            op.Channel = libssh2_channel_open_session(session);
            if (!op.Channel) {
                if (blocked(libssh2_session_last_errno(session))) return false;
                return fail(Error::OpenFailed, "Cannot open debug channel");
            }
            blocked(0);
            step = Stage::IgnoreStderr;
            return true;
        case Stage::IgnoreStderr: {
            const int result = libssh2_channel_handle_extended_data2(op.Channel, LIBSSH2_CHANNEL_EXTENDED_DATA_IGNORE);
            if (blocked(result)) return false;
            if (result) return fail(Error::OpenFailed, "Cannot isolate launcher stdout");
            step = Stage::Exec;
            return true;
        }
        case Stage::Exec: {
            const int result = libssh2_channel_process_startup(op.Channel, "exec", 4, op.Command.c_str(),
                static_cast<unsigned int>(op.Command.size()));
            if (blocked(result)) return false;
            if (result) return fail(Error::OpenFailed, "Debug host launch refused");
            if (!op.Closing && !op.Cancel) _Route->CompleteConnectionSetup();
            step = Stage::Stream;
            return true;
        }
        case Stage::Stream: {
            if (!op.Lines.empty()) {
                const auto& line = op.Lines.front();
                const auto sent = libssh2_channel_write_ex(op.Channel, 0, line.data() + op.Offset,
                    line.size() - op.Offset);
                if (blocked(sent)) return false;
                if (sent < 0) return fail(Error::WriteFailed, "Debug host input failed");
                if (!sent) { _Route->RequestActivity(); return false; }
                const auto n = static_cast<std::size_t>(sent);
                op.Offset += n;
                op.Queued -= n;
                acknowledgedBytes += n;
                if (op.Offset == line.size()) {
                    op.Lines.pop_front();
                    op.Offset = 0;
                }
                return true;
            }
            const auto received = libssh2_channel_read_ex(op.Channel, 0, op.Buffer.data(), op.Buffer.size());
            if (received == LIBSSH2_ERROR_EAGAIN || received == 0) {
                if (!libssh2_channel_eof(op.Channel)) { _Route->HandleWouldBlock(); return false; }
                op.Eof = true;
                if (!op.Output.empty()) return fail(Error::ReadFailed, "Truncated debug host line");
                _Route->StartCleanupTimeout([this] { CloseTransport(); });
                step = Stage::CloseChannel;
                return true;
            }
            if (received < 0) return fail(Error::ReadFailed, "Debug host stdout failed");
            _Route->NotifyProgress();
            acknowledgedBytes += static_cast<std::size_t>(received);
            for (std::size_t i = 0; i < static_cast<std::size_t>(received); ++i) {
                const char ch = op.Buffer[i];
                if (ch != '\n') {
                    if (op.Output.size() >= MaxLine && !(op.Output.size() == MaxLine && ch == '\r'))
                        return fail(Error::ReadFailed, "Debug host line exceeds 32 KiB");
                    op.Output.push_back(ch);
                    continue;
                }
                if (op.Output.ends_with('\r')) op.Output.pop_back();
                if (op.Output.find('\r') != std::string::npos || (!op.Output.empty() && !ValidPath(op.Output)))
                    return fail(Error::ReadFailed, "Invalid UTF-8 debug host line");
                try { op.Line(this, op.Output); }
                catch (...) { return fail(Error::ReadFailed, "Debug host line callback failed"); }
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
                    op.Message = "Could not confirm debug host exit: " + path;
                }
                else {
                    op.Status = libssh2_channel_get_exit_status(op.Channel);
                    char* signal = nullptr;
                    std::size_t len = 0;
                    libssh2_channel_get_exit_signal(op.Channel, &signal, &len, nullptr, nullptr, nullptr, nullptr);
                    if (signal) {
                        libssh2_free(session, signal);
                        op.Result = Error::CloseFailed;
                        op.Message = "Debug host exited on signal: " + path;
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
                op.Message = "Cannot free debug host channel: " + path;
            }
            EndDebug(op.Result, std::move(op.Message), op.Status);
            return false;
        }
        }
        return false;
    }
}
