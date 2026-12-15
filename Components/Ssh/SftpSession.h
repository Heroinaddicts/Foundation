#ifndef SFTP_SESSION_IMPLEMENTATION_H
#define SFTP_SESSION_IMPLEMENTATION_H

#include "Header.h"

#include <chrono>
#include <string_view>

namespace Foundation {
    class SshRoute;
    class LinuxHashBatch;

    class SftpSession final : public ISftpSession, public ISftpPublishSession, public ISftpDebugSession,
                              public ISftpDebugPlatformSession, public ISftpDebugProgressSession,
                              public ISftpDebugStreamSession {
    public:
        SftpSession(
            const SshConnectOptions& options,
            const ISshApi::fSftpConnect& connectCallback,
            std::optional<std::string> confirmation = std::nullopt);
        ~SftpSession() override;

        SftpSession(const SftpSession&) = delete;
        SftpSession& operator=(const SftpSession&) = delete;

        bool Start(INetApi* netApi, ITimerApi* timerApi);
        bool CanDestroy() const;

        void RegisterEvent(
            eSftpSessionEvent event,
            const fSftpSessionEvent& callback) override;
        bool Upload(
            SftpUploadRequest request,
            const fSftpUploadComplete& callback,
            const fSftpUploadProgress& progressCallback) override;
        bool Publish(
            std::string destination,
            std::vector<SftpPublishFile> files,
            const fSftpUploadComplete& complete,
            const fSftpUploadProgress& progress) override;
        bool PublishTemporary(
            std::string destination, std::vector<SftpPublishFile> files,
            const fSftpUploadComplete& complete, const fSftpUploadProgress& progress) override;
        bool QueryDebugPlatform(const fPlatform& complete) override;
        void SetDebugProgress(std::function<void(eSftpDebugStage)> progress) override;
        bool StartLauncher(const fLauncherLine& line, const fLauncherExit& exited) override;
        bool WriteLauncher(std::string bytes, std::function<void(bool)> complete) override;
        bool SendLauncherLine(std::string line) override;
        bool CancelLauncher() override;
        bool CleanupTemporary(const fSftpUploadComplete& complete) override;
        void Close() override;
        bool ListDirectories(std::string path, const fSftpDirectoryComplete& callback) override;
        bool MakeDirectory(std::string path, const fSftpDirectoryComplete& callback) override;
        bool CheckDirectory(std::string path, const fSftpDirectoryComplete& callback) override;

    private:
        enum class eSftpState {
            Created,
            InitializingSftp,
            Connected,
            OpeningRemoteFile,
            WritingRemoteFile,
            ClosingRemoteFile,
            Directory,
            Publishing,
            Debug,
            Closing,
            Closed,
            Failed
        };

        enum class eDirectoryStage {
            OpenList, ReadList, StatEntry, CloseList,
            Create, Check, OpenProbe, WriteProbe, CloseProbe, RemoveProbe, Capacity
        };

        // Owned by the Update thread. Keep request parameters stable while
        // libssh2 is waiting for a packet and throughout asynchronous cleanup.
        struct DirectoryOperation {
            eDirectoryStage _Stage = eDirectoryStage::Check;
            std::string _Path;
            std::string _Entry;
            std::string _Probe;
            SftpDirectoryResult _Result;
            fSftpDirectoryComplete _Callback;
            eSftpTransferError _Error = eSftpTransferError::None;
            std::string _Message;
            bool _Closing = false;
        };

        bool BeginDirectory(
            eDirectoryStage stage, std::string path, const fSftpDirectoryComplete& callback);
        bool DriveDirectory();
        bool DeferCloseForProbe();
        void FinishDirectory();
        void CompleteDirectory(eSftpTransferError error, const std::string& message);
        void RecordDirectoryError(eSftpTransferError error, const std::string& message);
        static bool ValidPath(std::string_view text);
        static std::string TemporaryPath(const std::string& path, const char* prefix);

        struct PublishOperation;
        bool BeginPublish(
            std::string destination, std::vector<SftpPublishFile> files,
            const fSftpUploadComplete& complete, const fSftpUploadProgress& progress, bool temporary);
        bool DrivePublish(std::size_t& acknowledgedBytes);
        void CancelPublish();
        void AbandonPublish(eSftpTransferError error);
        struct OwnedEntry {
            std::string Path;
            std::uint64_t Size = 0;
            std::string Hash; // empty only for directories
            unsigned long Mode = 0;
            std::string Cache;
        };
        enum class Inspection { Wait, More, Safe, Missing, Unsafe };
        Inspection Inspect(const std::string& path, std::size_t& cursor,
            bool directory, bool parentsOnly, const std::uint64_t* expectedSize = nullptr,
            unsigned long expectedMode = 0);
        Inspection VerifyBatch(LinuxHashBatch& batch, bool& waiting);
        struct CacheReturn {
            enum class Step { Check, Move, Confirm };
            Step Stage = Step::Check;
            std::size_t Cursor = 0;
        };
        enum class CacheResult { Wait, More, Moved, Occupied, Failed };
        CacheResult ReturnCache(CacheReturn& operation, const std::string& source, const OwnedEntry& entry);
        struct DebugOperation;
        bool DriveDebug(std::size_t& acknowledgedBytes);
        void EndDebug(eSftpTransferError error, std::string message, int status = -1);
        void AbandonDebug(eSftpTransferError error);
        void CloseDebug();
        bool BeginCleanup(bool closing, bool rollback, const fSftpUploadComplete& complete);
        void RollbackCommitted();
        void CloseTransport();

        void OnRouteConnected(
            bool succeed,
            eSshConnectError error,
            const std::string& message);
        void OnRouteDisconnected();
        void OnConnectTimeout();
        void DriveStateMachine();
        void NotifyEvent(eSftpSessionEvent event);
        void NotifyUploadProgress(bool force = false, bool cacheAdvanced = false);
        void NotifyDebugProgress(eSftpDebugStage stage);
        void CompleteConnect(
            bool success,
            eSshConnectError error,
            const std::string& message);
        void CompleteUpload(
            bool success,
            eSftpTransferError error,
            const std::string& message);
        void FailConnect(eSshConnectError error, const std::string& message);
        void FailUpload(
            eSftpTransferError error,
            const std::string& message);
        void CleanupSftpHandles();
        std::string GetSessionError(const std::string& fallback) const;
        std::string GetSftpError(const std::string& fallback) const;

        static constexpr std::size_t s_EventCount = 2;
        static constexpr std::size_t s_UploadWriteWindowSize = 4 * 1024 * 1024;
        static constexpr std::size_t s_DriveAcknowledgedByteBudget =
            4 * 1024 * 1024;
        static constexpr int s_DriveOperationBudget = 256;
        static constexpr std::chrono::milliseconds s_DriveTimeBudget{2};
        static constexpr std::size_t s_ProgressByteInterval = 256 * 1024;
        static constexpr std::chrono::milliseconds s_ProgressTimeInterval{250};

        SshConnectOptions _Options;
        ISshApi::fSftpConnect _ConnectCallback;
        std::optional<std::string> _Confirmation;
        const bool _Verified;
        // Update-thread only. Never carried between authenticated routes.
        eSftpDebugPlatform _Platform = eSftpDebugPlatform::Unknown;
        std::function<void(eSftpDebugStage)> _DebugProgress;
        std::optional<eSftpDebugStage> _LastDebugStage;
        std::chrono::steady_clock::time_point _LastDebugProgressTime{};
        bool _DebugProgressReplaced = false;
        std::vector<OwnedEntry> _Temporary;
        DebugOperation* _Debug = nullptr;
        bool _LauncherUsed = false;
        bool _CleanupAttempted = false;
        std::array<std::vector<fSftpSessionEvent>, s_EventCount> _Events;
        DirectoryOperation _Directory;
        PublishOperation* _Publish = nullptr;
        SftpUploadRequest _UploadRequest;
        fSftpUploadComplete _UploadCallback;
        fSftpUploadProgress _UploadProgressCallback;
        std::uint64_t _UploadTotal = 0;
        std::uint64_t _UploadOffset = 0;
        std::uint64_t _LastUploadProgressOffset = 0;
        std::uint64_t _LastUploadProgressTotal = 0;
        std::chrono::steady_clock::time_point _LastUploadProgressTime;
        SshRoute* _Route = nullptr;
        LIBSSH2_SFTP* _Sftp = nullptr;
        LIBSSH2_SFTP_HANDLE* _RemoteFile = nullptr;
        eSftpState _State = eSftpState::Created;
        bool _ConnectCallbackCalled = false;
        bool _Connected = false;
        bool _DisconnectEventCalled = false;
        bool _UploadActive = false;
        bool _UploadProgressReported = false;
        bool _CanDestroy = false;
        bool _Driving = false;
        bool _DrivePending = false;
    };
}

#endif // SFTP_SESSION_IMPLEMENTATION_H
