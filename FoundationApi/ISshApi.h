#ifndef SSH_API_H
#define SSH_API_H

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace Foundation {
    class ITcpSession;

    enum class eSftpTransferError : std::uint8_t {
        None,
        OpenFailed,
        WriteFailed,
        CloseFailed,
        Cancelled,
        ConnectionClosed,
        StatFailed,
        NotDirectory,
        ReadFailed,
        CreateFailed,
        CleanupFailed,
        NotFound,
        PermissionDenied
    };

    struct SftpUploadRequest {
        std::string _RemotePath;
        std::vector<std::uint8_t> _Content;
        std::uint32_t _Permissions = 0644;
    };

    struct SftpDirectoryResult {
        // ListDirectories returns immediate UTF-8 directory names only,
        // excluding "." and "..", files and symbolic links.
        std::vector<std::string> _Directories;
        bool _Exists = false;
        // CheckDirectory sets these after verifying the remote directory.
        // Space is optional even when the write probe succeeds.
        bool _Writable = false;
        std::optional<std::uint64_t> _AvailableBytes;
    };

    class ISftpSession {
    public:
        enum class eSftpSessionEvent : std::uint8_t {
            Connected,
            Disconnected
        };

        using fSftpSessionEvent = std::function<void(ISftpSession* const)>;
        using fSftpUploadProgress = std::function<void(
            ISftpSession* const,
            std::uint64_t,
            std::uint64_t)>;
        using fSftpUploadComplete = std::function<void(
            ISftpSession* const,
            bool,
            eSftpTransferError,
            std::uint64_t,
            const std::string&)>;
        using fSftpDirectoryComplete = std::function<void(
            ISftpSession* const,
            bool,
            eSftpTransferError,
            const SftpDirectoryResult&,
            const std::string&)>;

        virtual ~ISftpSession() {}

        // Session and transfer callbacks run on the thread that drives
        // Foundation::Update. The provider owns the session; callers
        // borrow it until Disconnected and must never delete it.
        virtual void RegisterEvent(
            eSftpSessionEvent event,
            const fSftpSessionEvent& callback) = 0;

        // Call on the Update thread. Upload and directory operations share a
        // single slot. False means rejected (busy, closed or invalid arguments)
        // with no callback. Accepted operations complete exactly once, even on
        // Close. The result and message are borrowed only during the callback.
        virtual bool Upload(
            SftpUploadRequest request,
            const fSftpUploadComplete& callback,
            const fSftpUploadProgress& progressCallback = {}) = 0;

        virtual void Close() = 0;

        // Paths are UTF-8, relative to the SFTP working directory or absolute.
        // MakeDirectory creates just the final component (mode 0755).
        // CheckDirectory requires an existing directory and exclusively
        // creates, writes, closes and removes a temporary file there.
        virtual bool ListDirectories(
            std::string path,
            const fSftpDirectoryComplete& callback) = 0;
        virtual bool MakeDirectory(
            std::string path,
            const fSftpDirectoryComplete& callback) = 0;
        virtual bool CheckDirectory(
            std::string path,
            const fSftpDirectoryComplete& callback) = 0;
    };

    struct SftpPublishFile {
        std::string _LocalPath;    // Absolute UTF-8 path to a regular file.
        std::string _RelativePath; // UTF-8, '/' separated, relative to destination.
        std::uint64_t _Size = 0;
        std::string _Sha256;       // 64 lowercase hexadecimal digits.
    };

    // Optional extension borrowed via dynamic_cast from ISftpSession*. Same
    // Update thread, single operation slot and callback rules as Upload.
    class ISftpPublishSession {
    public:
        virtual ~ISftpPublishSession() = default;

        // Publish in the supplied order under an exclusive staging directory
        // beside the absolute destination. The parent must exist. No existing
        // destination is replaced. Progress counts total acknowledged bytes.
        // Close cancels before commit. Once the rename has been sent, its
        // result decides success. An unconfirmed rollback/rename reports
        // CleanupFailed. The detail includes UTF-8 lines staging=<path>
        // and/or destination=<path>, plus entry=<path> when known.
        virtual bool Publish(
            std::string destination,
            std::vector<SftpPublishFile> files,
            const ISftpSession::fSftpUploadComplete& complete,
            const ISftpSession::fSftpUploadProgress& progress = {}) = 0;
    };

    enum class eSftpPlatform : std::uint8_t {
        Unknown,
        LinuxAmd64,
        LinuxArm64
    };

    // Optional capability on the verified SFTP session. Uses the same Update
    // thread and single operation slot. False rejects without a callback.
    // An accepted query completes once, including on Close. The message is
    // borrowed for the callback. Failure always reports Unknown.
    class ISftpPlatformSession {
    public:
        using fPlatform = std::function<void(
            ISftpSession*, eSftpTransferError, eSftpPlatform, const std::string&)>;

        virtual ~ISftpPlatformSession() = default;

        // Runs only /usr/bin/uname -sm on the authenticated final endpoint.
        // Each call performs a fresh query. A successful result applies only
        // to this connection. Query again on a new upload connection.
        virtual bool QueryPlatform(const fPlatform& complete) = 0;
    };

    enum class eSftpTransferStage : std::uint8_t {
        CacheCheck, // Linux destination, cache inventory and batch digests.
        Upload,     // Staging, including cache loans and local hash checks (even 0/0).
        Verify,     // Pre-launch LSTAT and content verification.
        Launch,     // First pending or accepted exec, before process readiness.
        Cleanup     // Explicit cleanup or publish rollback, including cache returns.
    };

    // Optional, borrowed via dynamic_cast from ISftpSession*. Register and
    // receive on the Update thread. Replaces the session observer, {} clears
    // it. May run inline before the initiating call returns. May replace or
    // clear itself, cancel the process or request Close. Close/disconnect
    // clears it. Clear before releasing captured state. No replay or result.
    // Temporary deployments only. First progress of each stage is immediate,
    // repeats require actual progress and are limited to one per 250 ms.
    // Launch fires at most once, after the first exec call. Polls, platform
    // queries and running process I/O do not produce reports.
    // The byte progress and operation completion callbacks remain independent.
    class ISftpProgressSession {
    public:
        virtual ~ISftpProgressSession() = default;
        virtual void SetTransferProgress(std::function<void(eSftpTransferStage)> progress) = 0;
    };

    // Linux process stdin after StartProcess, borrowed via dynamic_cast
    // from the verified ISftpSession. Raw chunks of 1 to 262144 bytes,
    // no encoding or newline, ordered with SendProcessLine. One chunk may be
    // in flight. Supply a nonempty callback. False rejects without a callback.
    // True delivers exactly one Update-thread callback, possibly inline.
    // A true result means the entire chunk reached libssh2.
    // An unfinished write completes false before the process exit callback.
    // The completion may submit the next chunk, cancel the process or close.
    class ISftpProcessStreamSession {
    public:
        virtual ~ISftpProcessStreamSession() = default;
        virtual bool WriteProcess(std::string bytes, std::function<void(bool)> complete) = 0;
    };

    struct SftpTemporaryOptions {
        // Exact nonempty file in the manifest root. A filename only, no
        // subdirectories, shell syntax or arguments. Windows requires .exe.
        std::string _Executable;
        // Optional private cache file relative to the destination parent.
        // Only for single-file Linux transfers. Must be outside destination.
        std::string _CachePath;
    };

    // Optional temporary transfer. Borrow via dynamic_cast from the
    // ISftpSession returned by ConnectSftpVerified. Uses the same Update
    // thread, SSH route and operation slot as Publish. No general command API.
    class ISftpTemporarySession {
    public:
        using fProcessLine = std::function<void(ISftpSession*, const std::string&)>;
        using fProcessExit = std::function<void(
            ISftpSession*, eSftpTransferError, int, const std::string&)>;

        virtual ~ISftpTemporarySession() = default;

        // Absolute /C:/... on Windows, /... on Linux (one optional trailing
        // slash). Linux requires a successful QueryPlatform on this session.
        // Linux directories and the selected executable use mode 0700,
        // other files 0600. Progress counts acknowledged upload bytes and the
        // current transfer total, excluding confirmed cache hits. As Linux
        // scanning, verification and borrowing advance, time-throttled reports
        // can repeat unchanged values, even (0,0). Waiting alone does not
        // produce reports. The total may fall as hits are found and may rise
        // after a concurrent cache claim, even after a prior 100% report.
        // With a progress callback, every successful publish reports a final
        // (N,N) before completion, including (0,0) on a full hit. The success
        // callback reports the same N. Compare against the latest total, not
        // the manifest size. Only completion confirms the rename. Failed or
        // cancelled transfers need not reach their last total. Only a successful
        // temporary publish grants a launch/cleanup association on this session.
        // While owned, other SFTP operations are rejected. Explicit cleanup
        // reports its outcome. Close without one attempts best-effort rollback.
        virtual bool PublishTemporary(
            std::string destination,
            std::vector<SftpPublishFile> files,
            SftpTemporaryOptions options,
            const ISftpSession::fSftpUploadComplete& complete,
            const ISftpSession::fSftpUploadProgress& progress = {}) = 0;

        // Single launch, no terminal or arguments. False rejects without a
        // callback. True delivers one exit callback, including on Close.
        // Lines are borrowed UTF-8 without CR/LF. A normal channel close reports
        // None and the SSH exit status (including nonzero). -1 on failure.
        virtual bool StartProcess(const fProcessLine& line, const fProcessExit& exited) = 0;
        // Accepted from StartProcess until cancellation/EOF. False for an
        // invalid line, a full queue or no active launch. Adds LF on the wire.
        // Limit 32 KiB per line, 64 KiB including LF and 256 pending lines.
        virtual bool SendProcessLine(std::string line) = 0;
        // Asynchronous cancellation. Closing stdin/channel is not proof that
        // the remote process exited. Wait for the exit callback before cleanup.
        virtual bool CancelProcess() = 0;
        // Only recorded entries, never a caller-supplied path or ordinary
        // Publish result. A verified Linux file may return to its private
        // cache slot. Completion reports zero bytes and any residual path (cache=
        // is also supplied when a cache move cannot be confirmed).
        virtual bool CleanupTemporary(const ISftpSession::fSftpUploadComplete& complete) = 0;
    };

    enum class eSshAuthType : std::uint8_t {
        Password,
        PublicKey
    };

    enum class eSshHostKeyPolicy : std::uint8_t {
        Strict,
        AcceptNew,
        Insecure
    };

    enum class eSshConnectError : std::uint8_t {
        None,
        InvalidOptions,
        TcpConnectFailed,
        HandshakeFailed,
        HostKeyRejected,
        AuthenticationFailed,
        TunnelFailed,
        ChannelFailed,
        Cancelled,
        InternalError,
        Timeout,
        HostKeyUnknown
    };

    struct SshEndpointOptions {
        std::string _Host;
        std::uint16_t _Port = 22;
        std::string _UserName;
        eSshAuthType _AuthType = eSshAuthType::Password;
        std::string _Password;
        std::string _PublicKeyPath;
        std::string _PrivateKeyPath;
        std::string _PrivateKeyPassphrase;
        eSshHostKeyPolicy _HostKeyPolicy = eSshHostKeyPolicy::Strict;
        std::string _KnownHostsPath;
    };

    struct SshConnectOptions {
        // The target is the final authenticated SSH endpoint. Shell and SFTP
        // sessions are opened there; TCP tunnels open their final direct-tcpip
        // channel there. Jump hosts are ordered from the client-facing host to
        // the target-facing host. An empty list means direct connect.
        SshEndpointOptions _Target;
        std::vector<SshEndpointOptions> _JumpHosts;

        // One deadline covers TCP connect, every jump handshake and
        // authentication, inter-hop tunnel creation, and the final session
        // setup: shell channel/PTY/shell request, SFTP subsystem initialization,
        // or a TCP tunnel's final direct-tcpip channel.
        std::uint32_t _TimeoutMilliseconds = 10000;

        // Prefer delayed zlib after authentication, only from the client to
        // the final SSH endpoint. Applies to all channels on that connection.
        // Jump hosts and downloads stay uncompressed. Falls back to none.
        bool _PreferUploadCompression = false;
    };

    struct SshTcpTunnelOptions {
        // Establishes and authenticates the SSH connection chain first.
        SshConnectOptions _Connection;

        // Resolved by the final SSH server. Loopback is the safe default for
        // services that should not be exposed on the target network.
        std::string _DestinationHost = "127.0.0.1";
        std::uint16_t _DestinationPort = 0;

        // Queuing more than 8 MiB not yet accepted by the SSH channel disconnects
        // the tunnel. ITcpPipe::Send cannot signal retry or partial acceptance.
        // Maximum bytes retained while the consumer reports zero or partial
        // consumption. Reaching this limit without progress closes the tunnel.
        int _ReceiveBufferSize = 64 * 1024;
    };

    class ISshSession {
    public:
        enum class eSshSessionEvent : std::uint8_t {
            Connected,
            Disconnected,
            Receive
        };

        using fSshSessionEvent = std::function<void(
            ISshSession * const,
            const void * const,
            std::uint32_t)>;

        virtual ~ISshSession() {}

        virtual void RegisterEvent(
            eSshSessionEvent event,
            const fSshSessionEvent & callback) = 0;
        virtual bool Send(const void * data, std::uint32_t size) = 0;
        // Requests a PTY size change without waiting for the remote peer. The
        // implementation serializes the request with channel I/O.
        virtual bool ResizeTerminal(std::uint32_t columns, std::uint32_t rows) = 0;
        virtual void Close() = 0;
    };

    class ISshApi {
    public:
        using fSshConnect = std::function<void(
            bool,
            ISshSession * const,
            eSshConnectError,
            const std::string &)>;
        using fSftpConnect = std::function<void(
            bool,
            ISftpSession* const,
            eSshConnectError,
            const std::string&)>;

        virtual ~ISshApi() {}

        virtual void Connect(
            const SshConnectOptions & options,
            const fSshConnect & callback) = 0;
        virtual void ConnectSftp(
            const SshConnectOptions& options,
            const fSftpConnect& callback) = 0;

        // Binds session to a direct-tcpip channel opened by the final SSH
        // server after the complete jump-host chain is authenticated. The
        // caller owns session; Foundation owns the backing pipe until close.
        virtual bool LaunchTcpTunnel(
            ITcpSession* session,
            const SshTcpTunnelOptions& options) = 0;
    };

    // Discover via dynamic_cast from ISshApi*. This extension also indicates
    // that the returned sessions implement the directory operations.
    class ISftpVerifiedApi {
    public:
        virtual ~ISftpVerifiedApi() = default;

        // Strict at every hop. Initially pass an empty confirmation. On
        // HostKeyUnknown the message is "<index> SHA256:<unpadded base64>",
        // where jumps are zero-based and the target follows the last jump.
        // After explicit verification, retry the SAME endpoint chain with
        // that exact string. Only an unknown matching key may be saved to
        // the endpoint's known-hosts file. A changed key is always rejected.
        // AuthenticationFailed also prefixes its message with "<index> ".
        virtual void ConnectSftpVerified(
            const SshConnectOptions& options,
            const std::string& confirmedHostKey,
            const ISshApi::fSftpConnect& callback) = 0;
    };

    // Optional shell extension. Discover via dynamic_cast from ISshApi*.
    // Use the same strict per-hop confirmation and indexed error messages
    // as ISftpVerifiedApi. An empty confirmation requests verification.
    // Retry only the identical chain with the explicitly confirmed message.
    class ISshVerifiedApi {
    public:
        virtual ~ISshVerifiedApi() = default;

        // Shells opened by this extension accept up to 8 MiB of bytes not
        // yet written to the SSH channel. Send returns false for an entire
        // request that would exceed this limit. No prefix is accepted and
        // the connection stays open. Channel progress restores capacity.
        // Closing the channel discards pending bytes and frees the queue.
        static constexpr std::uint32_t MaxPendingSendBytes = 8 * 1024 * 1024;

        // Call on the Foundation update thread. Arguments are copied for
        // asynchronous use. Completion runs on that thread and can be inline
        // on failure. The message is borrowed for the callback. A successful
        // session belongs to Foundation until disconnect or shutdown. Close
        // it if the request is no longer wanted when completion arrives.
        virtual void ConnectSshVerified(
            const SshConnectOptions& options,
            const std::string& confirmedHostKey,
            const ISshApi::fSshConnect& callback) = 0;
    };
}

#endif // SSH_API_H
