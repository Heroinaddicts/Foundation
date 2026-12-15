#pragma once
#include "Header.h"

#include <string_view>

namespace Foundation {
    // Driven on the owning SFTP session's Update thread, using the same live,
    // verified session throughout. Paths are UTF-8 and checked by the caller
    // for ownership and symlinks. Only the constant command goes through exec.
    class LinuxHashBatch {
    public:
        enum class Result { More, Wait, Match, Failed };

        LinuxHashBatch() = default;
        LinuxHashBatch(const LinuxHashBatch&) = delete;
        LinuxHashBatch& operator=(const LinuxHashBatch&) = delete;
        ~LinuxHashBatch() {
            // Transport teardown only. Normal completion drives Free to the end.
            if (_Channel) (void)libssh2_channel_free(_Channel);
        }

        bool Add(const std::string& path, const std::string& hash) {
            constexpr std::size_t overhead = 64 + 2 + 1; // digest, two spaces, LF
            if (_Step != Stage::Collect || _Count >= 64 || hash.size() != 64 ||
                path.size() > Limit - overhead || _Input.size() > Limit - overhead - path.size() ||
                !ValidPath(path)) return false;
            for (char c : hash)
                if (!(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'f')) return false;

            // Allocate both sides before changing either transcript.
            try {
                _Input.reserve(_Input.size() + overhead + path.size());
                _Expected.reserve(_Expected.size() + path.size() + 5);
            }
            catch (...) { return false; }
            _Input.append(hash).append("  ").append(path).push_back('\n');
            _Expected.append(path).append(": OK\n");
            ++_Count;
            return true;
        }

        bool Empty() const { return _Count == 0; }

        void Reset() {
            // An outstanding operation (including open returning EAGAIN) must
            // finish with its original arguments before this storage is reused.
            if (_Step != Stage::Collect && _Step != Stage::Done) return;
            _Step = Stage::Collect;
            _Count = _Sent = _Received = 0;
            _Input.clear();
            _Expected.clear();
            _Failed = false;
        }

        Result Drive(LIBSSH2_SESSION* session) {
            switch (_Step) {
            case Stage::Collect:
                if (!session || Empty()) return Result::Failed;
                _Step = Stage::Open;
                [[fallthrough]];
            case Stage::Open:
                _Channel = libssh2_channel_open_session(session);
                if (!_Channel) {
                    if (libssh2_session_last_errno(session) == LIBSSH2_ERROR_EAGAIN) return Result::Wait;
                    _Failed = true;
                    _Step = Stage::Done;
                    return Result::Failed;
                }
                _Step = Stage::IgnoreStderr;
                return Result::More;
            case Stage::IgnoreStderr:
                return Advance(libssh2_channel_handle_extended_data2(_Channel,
                    LIBSSH2_CHANNEL_EXTENDED_DATA_IGNORE), Stage::Exec);
            case Stage::Exec:
                return Advance(libssh2_channel_process_startup(_Channel, "exec", 4, Command,
                    static_cast<unsigned int>(sizeof(Command) - 1)), Stage::Write);
            case Stage::Write: {
                const auto remaining = _Input.size() - _Sent;
                const auto sent = libssh2_channel_write_ex(_Channel, 0, _Input.data() + _Sent, remaining);
                if (sent == LIBSSH2_ERROR_EAGAIN || sent == 0) return Result::Wait;
                if (sent < 0 || static_cast<std::size_t>(sent) > remaining) return Fail();
                _Sent += static_cast<std::size_t>(sent);
                if (_Sent == _Input.size()) _Step = Stage::SendEof;
                return Result::More;
            }
            case Stage::SendEof:
                return Advance(libssh2_channel_send_eof(_Channel), Stage::Read);
            case Stage::Read: {
                // Continue through EOF even once the expected bytes match.
                const auto n = libssh2_channel_read_ex(_Channel, 0, _Buffer.data(), _Buffer.size());
                if (n == 0 || n == LIBSSH2_ERROR_EAGAIN) {
                    // A temporarily empty read is not EOF. The owning route
                    // schedules retry and enforces the batch deadline.
                    if (!libssh2_channel_eof(_Channel)) return Result::Wait;
                    if (_Received != _Expected.size()) return Fail();
                    _Step = Stage::Close;
                    return Result::More;
                }
                if (n < 0) return Fail();
                const auto bytes = static_cast<std::size_t>(n);
                if (bytes > _Buffer.size() || bytes > _Expected.size() - _Received ||
                    _Expected.compare(_Received, bytes, _Buffer.data(), bytes) != 0) return Fail();
                _Received += bytes;
                return Result::More;
            }
            case Stage::Close: {
                const int closed = libssh2_channel_close(_Channel);
                if (closed == LIBSSH2_ERROR_EAGAIN) return Result::Wait;
                if (closed || libssh2_channel_get_exit_status(_Channel) != 0) _Failed = true;
                if (!_Failed) {
                    char* signal = nullptr;
                    std::size_t length = 0;
                    const int result = libssh2_channel_get_exit_signal(_Channel, &signal, &length,
                        nullptr, nullptr, nullptr, nullptr);
                    if (result || signal || length) _Failed = true;
                    if (signal) libssh2_free(session, signal);
                }
                _Step = Stage::Free;
                return Result::More;
            }
            case Stage::Free: {
                const int freed = libssh2_channel_free(_Channel);
                if (freed == LIBSSH2_ERROR_EAGAIN) return Result::Wait;
                _Channel = nullptr;
                if (freed) _Failed = true;
                _Step = Stage::Done;
                [[fallthrough]];
            }
            case Stage::Done:
                return _Failed ? Result::Failed : Result::Match;
            }
            return Result::Failed;
        }

    private:
        static constexpr std::size_t Limit = 64 * 1024;
        static constexpr char Command[] = "/usr/bin/env LC_ALL=C /usr/bin/sha256sum --check --strict -";
        enum class Stage { Collect, Open, IgnoreStderr, Exec, Write, SendEof, Read, Close, Free, Done };

        static bool ValidPath(std::string_view path) {
            if (!path.starts_with('/')) return false;
            path.remove_prefix(1);
            for (;;) {
                const auto slash = path.find('/');
                const auto name = path.substr(0, slash);
                if (name.empty() || name == "." || name == "..") return false;
                for (unsigned char c : name) if (c < 32 || c == 127 || c == '\\') return false;
                if (slash == std::string_view::npos) return true;
                path.remove_prefix(slash + 1);
            }
        }

        Result Fail() {
            _Failed = true;
            _Step = Stage::Close;
            return Result::More;
        }

        Result Advance(int status, Stage next) {
            if (status == LIBSSH2_ERROR_EAGAIN) return Result::Wait;
            if (status) return Fail();
            _Step = next;
            return Result::More;
        }

        Stage _Step = Stage::Collect;
        LIBSSH2_CHANNEL* _Channel = nullptr;
        std::string _Input;
        std::string _Expected;
        std::array<char, 4096> _Buffer;
        std::size_t _Count = 0;
        std::size_t _Sent = 0;
        std::size_t _Received = 0;
        bool _Failed = false;
    };
}
