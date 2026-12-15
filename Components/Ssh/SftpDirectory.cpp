#include "SftpSession.h"

#include "SshRoute.h"

#include <openssl/rand.h>

#include <limits>
#include <string_view>
#include <utility>

namespace Foundation {
    // libssh2 accepts arbitrary byte strings. The public API exposes only
    // UTF-8 paths and must not truncate names or substitute code points.
    bool SftpSession::ValidPath(std::string_view text) {
        if (text.empty() || text.size() > 32768) {
            return false;
        }
        for (std::size_t i = 0; i < text.size();) {
            const auto lead = static_cast<unsigned char>(text[i++]);
            if (!lead) {
                return false;
            }
            if (lead < 0x80) {
                continue;
            }
            if (lead < 0xc2 || lead > 0xf4) {
                return false;
            }
            const std::size_t count = lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
            if (text.size() - i < count) {
                return false;
            }
            const auto next = static_cast<unsigned char>(text[i]);
            if ((lead == 0xe0 && next < 0xa0) || (lead == 0xed && next >= 0xa0)
                || (lead == 0xf0 && next < 0x90) || (lead == 0xf4 && next >= 0x90)) {
                return false;
            }
            for (std::size_t j = 0; j < count; ++j) {
                if ((text[i++] & 0xc0) != 0x80) {
                    return false;
                }
            }
        }
        return true;
    }

    static std::string ChildPath(const std::string& path, const std::string& name) {
        return path.back() == '/' ? path + name : path + '/' + name;
    }

    std::string SftpSession::TemporaryPath(const std::string& path, const char* prefix) {
        unsigned char nonce[16];
        if (RAND_bytes(nonce, static_cast<int>(sizeof(nonce))) != 1) {
            return {};
        }
        constexpr char digits[] = "0123456789abcdef";
        auto name = ChildPath(path, prefix);
        for (const auto byte : nonce) {
            name += digits[byte >> 4];
            name += digits[byte & 15];
        }
        return name;
    }

    namespace {
        bool HasType(const LIBSSH2_SFTP_ATTRIBUTES& attributes) {
            return (attributes.flags & LIBSSH2_SFTP_ATTR_PERMISSIONS)
                && (attributes.permissions & LIBSSH2_SFTP_S_IFMT);
        }
    }

    bool SftpSession::ListDirectories(std::string path, const fSftpDirectoryComplete& callback) {
        return BeginDirectory(eDirectoryStage::OpenList, std::move(path), callback);
    }

    bool SftpSession::MakeDirectory(std::string path, const fSftpDirectoryComplete& callback) {
        return BeginDirectory(eDirectoryStage::Create, std::move(path), callback);
    }

    bool SftpSession::CheckDirectory(std::string path, const fSftpDirectoryComplete& callback) {
        return BeginDirectory(eDirectoryStage::Check, std::move(path), callback);
    }

    bool SftpSession::BeginDirectory(
        eDirectoryStage stage, std::string path, const fSftpDirectoryComplete& callback) {
        if (_State != eSftpState::Connected || !_Temporary.empty() || !callback || !ValidPath(path)) {
            return false;
        }
        _Directory._Callback = callback;
        _Directory._Path = std::move(path);
        _Directory._Stage = stage;
        _State = eSftpState::Directory;
        DriveStateMachine();
        return true;
    }

    bool SftpSession::DeferCloseForProbe() {
        if (_State != eSftpState::Directory || _Directory._Probe.empty()) {
            return false;
        }
        if (!_Directory._Closing) {
            // The exclusive open may have reached the server even if we
            // haven't received its reply. Drain the outstanding operation,
            // then close and remove only a file we actually created.
            _Directory._Closing = true;
            _Route->StartCleanupTimeout([this]() { CloseTransport(); });
            CompleteDirectory(eSftpTransferError::Cancelled,
                "SFTP check cancelled. Pending probe cleanup: " + _Directory._Probe);
            DriveStateMachine();
        }
        return true;
    }

    void SftpSession::RecordDirectoryError(eSftpTransferError error, const std::string& message) {
        if (error != eSftpTransferError::CleanupFailed) {
            switch (libssh2_sftp_last_error(_Sftp)) {
            case LIBSSH2_FX_NO_SUCH_FILE:
            case LIBSSH2_FX_NO_SUCH_PATH:
                error = eSftpTransferError::NotFound;
                break;
            case LIBSSH2_FX_PERMISSION_DENIED:
                error = eSftpTransferError::PermissionDenied;
                break;
            default:
                break;
            }
        }
        _Directory._Error = error;
        _Directory._Message = GetSftpError(message);
    }

    void SftpSession::CompleteDirectory(eSftpTransferError error, const std::string& message) {
        auto callback = std::move(_Directory._Callback);
        _Directory._Callback = nullptr;
        if (!callback) {
            return;
        }
        auto result = std::move(_Directory._Result);
        if (!_Directory._Closing) {
            _Directory = {};
        }
        try {
            callback(this, error == eSftpTransferError::None, error, result, message);
        }
        catch (...) {
        }
    }

    void SftpSession::FinishDirectory() {
        if (_Directory._Closing) {
            CloseTransport();
            return;
        }
        _State = eSftpState::Connected;
        auto message = std::move(_Directory._Message);
        CompleteDirectory(_Directory._Error, message);
    }

    // Each call performs at most one libssh2 operation. The enclosing driver
    // owns the per-update work budget, retries and callback reentrancy.
    bool SftpSession::DriveDirectory() {
        using Stage = eDirectoryStage;
        using Error = eSftpTransferError;
        auto& op = _Directory;
        auto& stage = op._Stage;
        const auto length = static_cast<unsigned int>(op._Path.size());
        const auto blocked = [this](ssize_t result) {
            if (result == LIBSSH2_ERROR_EAGAIN) {
                _Route->HandleWouldBlock();
                return true;
            }
            _Route->NotifyProgress();
            return false;
        };

        switch (stage) {
        case Stage::OpenList:
        case Stage::OpenProbe: {
            const bool listing = stage == Stage::OpenList;
            if (!listing && op._Probe.empty()) {
                op._Probe = TemporaryPath(op._Path, ".gamesprout-write-");
                if (op._Probe.empty()) {
                    op._Error = Error::OpenFailed;
                    op._Message = "Cannot generate a temporary SFTP file name.";
                    break;
                }
            }
            const auto& path = listing ? op._Path : op._Probe;
            _RemoteFile = libssh2_sftp_open_ex(_Sftp, path.c_str(),
                static_cast<unsigned int>(path.size()),
                listing ? 0 : LIBSSH2_FXF_WRITE | LIBSSH2_FXF_CREAT | LIBSSH2_FXF_EXCL,
                listing ? 0 : 0600, listing ? LIBSSH2_SFTP_OPENDIR : LIBSSH2_SFTP_OPENFILE);
            if (blocked(_RemoteFile ? 0 : libssh2_session_last_errno(_Route->TargetSession()))) {
                return false;
            }
            if (!_RemoteFile) {
                RecordDirectoryError(Error::OpenFailed, listing
                    ? "Cannot open the SFTP directory." : "Cannot create the SFTP write probe.");
                break;
            }
            op._Result._Exists = true;
            stage = listing ? Stage::ReadList : (op._Closing ? Stage::CloseProbe : Stage::WriteProbe);
            return true;
        }
        case Stage::ReadList: {
            char name[4096];
            LIBSSH2_SFTP_ATTRIBUTES attributes{};
            const int count = libssh2_sftp_readdir_ex(_RemoteFile, name, sizeof(name),
                nullptr, 0, &attributes);
            if (blocked(count)) {
                return false;
            }
            if (count <= 0) {
                if (count < 0) {
                    RecordDirectoryError(Error::ReadFailed, "Cannot read the SFTP directory.");
                }
                stage = Stage::CloseList;
                return true;
            }
            if (static_cast<std::size_t>(count) >= sizeof(name)
                || !ValidPath(std::string_view(name, count))
                || std::string_view(name, count).find('/') != std::string_view::npos) {
                op._Error = Error::ReadFailed;
                op._Message = "Invalid UTF-8 or malformed SFTP directory entry.";
                stage = Stage::CloseList;
                return true;
            }
            std::string entry(name, count);
            if (entry != "." && entry != "..") {
                if (!HasType(attributes)) {
                    op._Entry = std::move(entry);
                    stage = Stage::StatEntry;
                }
                else if (LIBSSH2_SFTP_S_ISDIR(attributes.permissions)) {
                    op._Result._Directories.push_back(std::move(entry));
                }
            }
            return true;
        }
        case Stage::StatEntry:
        case Stage::Check: {
            const bool entry = stage == Stage::StatEntry;
            const auto path = entry ? ChildPath(op._Path, op._Entry) : op._Path;
            LIBSSH2_SFTP_ATTRIBUTES attributes{};
            const int status = libssh2_sftp_stat_ex(_Sftp, path.c_str(),
                static_cast<unsigned int>(path.size()), entry ? LIBSSH2_SFTP_LSTAT : LIBSSH2_SFTP_STAT,
                &attributes);
            if (blocked(status)) {
                return false;
            }
            if (status != 0) {
                RecordDirectoryError(Error::StatFailed, "Cannot inspect the SFTP path.");
            }
            else if (!HasType(attributes)) {
                op._Error = Error::StatFailed;
                op._Message = "SFTP server did not report the file type.";
            }
            if (entry) {
                if (op._Error == Error::None && LIBSSH2_SFTP_S_ISDIR(attributes.permissions)) {
                    op._Result._Directories.push_back(std::move(op._Entry));
                }
                stage = op._Error == Error::None ? Stage::ReadList : Stage::CloseList;
                return true;
            }
            if (op._Error != Error::None) {
                break;
            }
            if (!LIBSSH2_SFTP_S_ISDIR(attributes.permissions)) {
                op._Error = Error::NotDirectory;
                op._Message = "The SFTP path is not a directory.";
                break;
            }
            op._Result._Exists = true;
            stage = Stage::OpenProbe;
            return true;
        }
        case Stage::Create: {
            const int status = libssh2_sftp_mkdir_ex(_Sftp, op._Path.c_str(), length, 0755);
            if (blocked(status)) {
                return false;
            }
            if (status != 0) {
                RecordDirectoryError(Error::CreateFailed, "Cannot create the SFTP directory.");
            }
            else {
                op._Result._Exists = true;
            }
            break;
        }
        case Stage::WriteProbe: {
            static constexpr char byte = '\n';
            const auto count = libssh2_sftp_write(_RemoteFile, &byte, 1);
            if (blocked(count)) {
                return false;
            }
            if (count != 1) {
                RecordDirectoryError(Error::WriteFailed, "Cannot write the SFTP probe.");
            }
            stage = Stage::CloseProbe;
            return true;
        }
        case Stage::CloseList:
        case Stage::CloseProbe: {
            const int status = libssh2_sftp_close_handle(_RemoteFile);
            if (blocked(status)) {
                return false;
            }
            _RemoteFile = nullptr;
            if (status != 0 && op._Error == Error::None) {
                RecordDirectoryError(Error::CloseFailed, "Cannot close the SFTP handle.");
            }
            if (stage == Stage::CloseProbe) {
                stage = Stage::RemoveProbe;
                return true;
            }
            break;
        }
        case Stage::RemoveProbe: {
            const int status = libssh2_sftp_unlink_ex(_Sftp, op._Probe.c_str(),
                static_cast<unsigned int>(op._Probe.size()));
            if (blocked(status)) {
                return false;
            }
            if (status != 0) {
                RecordDirectoryError(Error::CleanupFailed, "Cannot remove SFTP probe: " + op._Probe);
                break;
            }
            op._Probe.clear();
            if (op._Closing || op._Error != Error::None) {
                break;
            }
            op._Result._Writable = true;
            stage = Stage::Capacity;
            return true;
        }
        case Stage::Capacity: {
            LIBSSH2_SFTP_STATVFS stats{};
            const int status = libssh2_sftp_statvfs(_Sftp, op._Path.c_str(), length, &stats);
            if (blocked(status)) {
                return false;
            }
            if (status == 0 && stats.f_frsize
                && stats.f_bavail <= (std::numeric_limits<std::uint64_t>::max)() / stats.f_frsize) {
                op._Result._AvailableBytes = stats.f_bavail * stats.f_frsize;
            }
            break;
        }
        }
        FinishDirectory();
        return false;
    }
}
