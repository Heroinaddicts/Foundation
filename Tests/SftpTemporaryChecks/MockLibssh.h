#pragma once
// Forced include for the offline test target only. The transport substitutes
// have no socket or file system access. Do not link libssh2 into this target.
#include <libssh2.h>
#include <libssh2_sftp.h>
#include <cstddef>

namespace fixture {
    template <class T> T* mock() {
        static int token;
        return reinterpret_cast<T*>(&token);
    }
    extern bool closed, failFree, hashing;
    extern int exitCode, hashExit;
    extern unsigned lastError;
    int stat(const char*, unsigned, int, LIBSSH2_SFTP_ATTRIBUTES*);
    int mkdir(const char*, unsigned, long);
    LIBSSH2_SFTP_HANDLE* open(const char*, unsigned, unsigned, long);
    ssize_t write(const char*, std::size_t);
    ssize_t read(char*, std::size_t);
    int rename(const char*, unsigned, const char*, unsigned, long);
    int remove(const char*, unsigned, bool);
    int start(const char*, unsigned, const char*, unsigned);
    ssize_t channelWrite(const char*, std::size_t);
    unsigned long writeWindow();
    ssize_t channelRead(char*, std::size_t);
    int sendEof();
    bool hashEof();
} // namespace fixture
#define libssh2_sftp_init(...) fixture::mock<LIBSSH2_SFTP>()
#define libssh2_sftp_shutdown(...) 0
#define libssh2_sftp_last_error(...) fixture::lastError
#define libssh2_session_last_errno(...) LIBSSH2_ERROR_SFTP_PROTOCOL
#define libssh2_session_last_error(...) 0
#define libssh2_sftp_stat_ex(s, p, n, k, a) fixture::stat(p, n, k, a)
#define libssh2_sftp_mkdir_ex(s, p, n, m) fixture::mkdir(p, n, m)
#define libssh2_sftp_open_ex(s, p, n, f, m, k) fixture::open(p, n, f, m)
#define libssh2_sftp_read(f, p, n) fixture::read(p, n)
#define libssh2_sftp_write(f, p, n) fixture::write(p, n)
#define libssh2_sftp_close_handle(...) 0
#define libssh2_sftp_unlink_ex(s, p, n) fixture::remove(p, n, false)
#define libssh2_sftp_rmdir_ex(s, p, n) fixture::remove(p, n, true)
#define libssh2_sftp_rename_ex(s, p, n, q, m, f) fixture::rename(p, n, q, m, f)
#define libssh2_sftp_readdir_ex(...) 0
#define libssh2_sftp_statvfs(...) -1
#undef libssh2_channel_open_session
#define libssh2_channel_open_session(...) fixture::mock<LIBSSH2_CHANNEL>()
#define libssh2_channel_direct_tcpip_ex(...) fixture::mock<LIBSSH2_CHANNEL>()
#define libssh2_channel_handle_extended_data2(...) 0
#define libssh2_channel_process_startup(s, r, k, p, n) fixture::start(r, k, p, n)
#define libssh2_channel_write_ex(s, f, p, n) fixture::channelWrite(p, n)
#define libssh2_channel_window_write_ex(s, p) fixture::writeWindow()
#define libssh2_channel_read_ex(s, f, p, n) fixture::channelRead(p, n)
#define libssh2_channel_eof(...) (fixture::hashing ? fixture::hashEof() : fixture::closed)
#define libssh2_channel_send_eof(...) fixture::sendEof()
#define libssh2_channel_close(...) 0
#define libssh2_channel_free(...) (fixture::failFree ? LIBSSH2_ERROR_SOCKET_DISCONNECT : 0)
#define libssh2_channel_get_exit_status(...) (fixture::hashing ? fixture::hashExit : fixture::exitCode)
#define libssh2_channel_get_exit_signal(...) 0
#define libssh2_free(...) ((void)0)
