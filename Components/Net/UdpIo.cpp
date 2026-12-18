#include "UdpIo.h"
#include "Net.h"

#if defined(_WIN32)
#include <mstcpip.h>
#else
#include <cerrno>
#include <fcntl.h>
#endif

namespace Foundation {
    namespace {
#if defined(_WIN32)
        bool PostDatagramRead(HANDLE port, Tcp::Id key, Udp::EndpointIo& io) {
            io.Read = {};
            io.Source = {};
            io.SourceSize = static_cast<int>(sizeof(io.Source));
            io.Flags = 0;
            io.Buffer = {static_cast<ULONG>(sizeof(io.Bytes)), io.Bytes};
            if (WSARecvFrom(io.Socket, &io.Buffer, 1, nullptr, &io.Flags,
                    reinterpret_cast<sockaddr*>(&io.Source), &io.SourceSize, &io.Read, nullptr) == SOCKET_ERROR) {
                const int error = WSAGetLastError();
                if (error != WSA_IO_PENDING) {
                    // Providers can report an earlier peer's ICMP error on
                    // submission. Retry through the port without spinning or
                    // reporting a zero-length datagram to another peer.
                    if (error != WSAECONNRESET && error != WSAENETRESET && error != WSAECONNREFUSED
                        && error != WSAEHOSTUNREACH && error != WSAENETUNREACH && error != WSAEMSGSIZE)
                        return false;
                    io.SourceSize = 0;
                    if (!PostQueuedCompletionStatus(port, 0, key, &io.Read)) return false;
                }
            }
            // Immediate success also queues an IOCP completion.
            io.Receiving = true;
            return true;
        }
#else
        bool EnsureDatagramCapacity(int socket, int option) {
            // BSD datagram sockets can default to a limit below the largest
            // IPv4 payload. Preserve larger buffers selected by the system.
            constexpr int capacity = 64 * 1024;
            int current = 0;
            socklen_t length = sizeof(current);
            return !getsockopt(socket, SOL_SOCKET, option, &current, &length)
                && (current >= capacity || !setsockopt(socket, SOL_SOCKET, option, &capacity, sizeof(capacity)));
        }
#endif
    }

    bool Net::OpenUdpIo(Id key, Udp::EndpointIo& io) {
        if (io.Socket == Tcp::InvalidSocket || io.Closing || IsStopRequested()) return false;
#if defined(_WIN32)
        u_long nonblocking = 1;
        if (ioctlsocket(io.Socket, FIONBIO, &nonblocking)) return false;
        BOOL reportReset = FALSE;
        DWORD bytes = 0;
        WSAIoctl(io.Socket, SIO_UDP_CONNRESET, &reportReset, sizeof(reportReset),
                 nullptr, 0, &bytes, nullptr, nullptr);
        return Associate(io.Socket, key) && PostDatagramRead(_Port, key, io);
#else
        const int flags = fcntl(io.Socket, F_GETFL);
        return flags != -1 && fcntl(io.Socket, F_SETFL, flags | O_NONBLOCK) != -1
            && fcntl(io.Socket, F_SETFD, FD_CLOEXEC) != -1
            && EnsureDatagramCapacity(io.Socket, SO_SNDBUF) && EnsureDatagramCapacity(io.Socket, SO_RCVBUF)
            && _Poller.Watch(io.Socket, key, 0, Tcp::Readable);
#endif
    }

    void Net::CloseUdpIo(Id key, Udp::EndpointIo& io) {
        if (io.Closing) return;
        io.Closing = true;
        Tcp::CloseSocket(io.Socket);
#if defined(_WIN32)
        if (io.Receiving) return; // closesocket cancels the read, not its completion.
#endif
        UdpIoClosed(key);
    }

    bool Net::SendUdpIo(Id, Udp::EndpointIo& io, const sockaddr_in& address, const void* data, int size) {
        if (io.Closing || io.Socket == Tcp::InvalidSocket || size < 0
            || size > Udp::EndpointIo::MaxDatagram || (!data && size)) return false;
        // Nonblocking sendto takes the complete datagram or fails. The caller
        // can immediately recycle its bytes even when the kernel is full.
        const char* bytes = size ? static_cast<const char*>(data) : "";
        return sendto(io.Socket, bytes, size, 0,
                      reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == size;
    }

#if defined(_WIN32)
    void Net::CompleteUdpIo(Id key, OVERLAPPED* op, DWORD error, DWORD bytes) {
        auto* io = FindUdpIo(key);
        if (!io || !io->Receiving || op != &io->Read) return;
        io->Receiving = false;
        if (io->Closing) {
            UdpIoClosed(key);
            return;
        }
        if (IsStopRequested()) return;
        // A failed receive may only describe a remote destination. Repost on
        // the shared socket, which will reject a permanently invalid handle.
        if (!error && bytes <= sizeof(io->Bytes) && io->SourceSize == static_cast<int>(sizeof(io->Source))
            && io->Source.sin_family == AF_INET)
            UdpReceived(key, io->Source, io->Bytes, static_cast<int>(bytes));
        if (!io->Closing && !IsStopRequested() && !PostDatagramRead(_Port, key, *io)) UdpIoFailed(key);
    }
#else
    void Net::ProcessUdpIo(Id key, unsigned flags) {
        auto* io = FindUdpIo(key);
        if (!io || io->Closing || !(flags & (Tcp::Readable | Tcp::Hangup))) return;
        // Both pollers are level triggered. Bound work for a busy endpoint so
        // other sockets, controls and timers get a turn under sustained load.
        char bytes[Udp::EndpointIo::MaxDatagram];
        for (int i = 0; i < 16 && !io->Closing && !IsStopRequested(); ++i) {
            sockaddr_in source{};
            socklen_t length = sizeof(source);
            const auto size = recvfrom(io->Socket, bytes, sizeof(bytes), 0,
                                       reinterpret_cast<sockaddr*>(&source), &length);
            if (size < 0) {
                if (errno == EINTR) continue;
                // EPOLLERR and EV_EOF can describe a single destination.
                // Only a failed local socket ends the entire endpoint.
                if (errno == EBADF || errno == ENOTSOCK || errno == EINVAL || errno == EFAULT)
                    UdpIoFailed(key);
                return;
            }
            if (length == sizeof(source) && source.sin_family == AF_INET)
                UdpReceived(key, source, bytes, static_cast<int>(size));
        }
    }
#endif
}
