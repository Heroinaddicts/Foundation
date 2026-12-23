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
        // A wildcard socket may receive an unassigned loopback alias before
        // Winsock can select that IP_PKTINFO source. Resolve the local route
        // using a temporary UDP association, without sending any datagrams.
        bool ResolveLoopbackRoute(in_addr local, const sockaddr_in& peer) {
            if ((ntohl(local.s_addr) >> 24) != 127 || (ntohl(peer.sin_addr.s_addr) >> 24) != 127)
                return false;
            auto probe = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            if (probe == Tcp::InvalidSocket) return false;
            sockaddr_in source{};
            source.sin_family = AF_INET;
            source.sin_addr = local;
            const bool resolved = !bind(probe, reinterpret_cast<const sockaddr*>(&source), sizeof(source))
                && !connect(probe, reinterpret_cast<const sockaddr*>(&peer), sizeof(peer));
            Tcp::CloseSocket(probe);
            return resolved;
        }

        bool PostDatagramRead(HANDLE port, Tcp::Id key, Udp::EndpointIo& io) {
            io.Read = {};
            io.Source = {};
            io.SourceSize = static_cast<int>(sizeof(io.Source));
            io.Flags = 0;
            io.Buffer = {static_cast<ULONG>(sizeof(io.Bytes)), io.Bytes};
            int result;
            if (io.PacketInfo) {
                io.Message = {};
                io.Message.name = reinterpret_cast<sockaddr*>(&io.Source);
                io.Message.namelen = sizeof(io.Source);
                io.Message.lpBuffers = &io.Buffer;
                io.Message.dwBufferCount = 1;
                io.Message.Control = {sizeof(io.Control), io.Control};
                result = io.ReceiveMessage(io.Socket, &io.Message, nullptr, &io.Read, nullptr);
            } else {
                result = WSARecvFrom(io.Socket, &io.Buffer, 1, nullptr, &io.Flags,
                    reinterpret_cast<sockaddr*>(&io.Source), &io.SourceSize, &io.Read, nullptr);
            }
            if (result == SOCKET_ERROR) {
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
        if (io.PacketInfo) {
            const DWORD enabled = 1;
            GUID id = WSAID_WSARECVMSG;
            if (setsockopt(io.Socket, IPPROTO_IP, IP_PKTINFO, reinterpret_cast<const char*>(&enabled), sizeof(enabled))
                || WSAIoctl(io.Socket, SIO_GET_EXTENSION_FUNCTION_POINTER, &id, sizeof(id),
                    &io.ReceiveMessage, sizeof(io.ReceiveMessage), &bytes, nullptr, nullptr) || !io.ReceiveMessage)
                return false;
        }
        return Associate(io.Socket, key) && PostDatagramRead(_Port, key, io);
#else
#if defined(__linux__)
        const int enabled = 1;
        if (io.PacketInfo && setsockopt(io.Socket, IPPROTO_IP, IP_PKTINFO, &enabled, sizeof(enabled))) return false;
#endif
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

    bool Net::SendUdpIo(Id, Udp::EndpointIo& io, const sockaddr_in& address, const void* data, int size, in_addr local) {
        if (io.Closing || io.Socket == Tcp::InvalidSocket || size < 0
            || size > Udp::EndpointIo::MaxDatagram || (!data && size)) return false;
        // Nonblocking sendto takes the complete datagram or fails. The caller
        // can immediately recycle its bytes even when the kernel is full.
        const char* bytes = size ? static_cast<const char*>(data) : "";
        if (io.PacketInfo) {
            if (local.s_addr == INADDR_ANY) return false;
            auto target = address;
#if defined(_WIN32)
            WSABUF buffer{static_cast<ULONG>(size), const_cast<char*>(bytes)};
            alignas(WSACMSGHDR) char control[WSA_CMSG_SPACE(sizeof(IN_PKTINFO))]{};
            WSAMSG message{};
            message.name = reinterpret_cast<sockaddr*>(&target);
            message.namelen = sizeof(target);
            message.lpBuffers = &buffer;
            message.dwBufferCount = 1;
            message.Control = {sizeof(control), control};
            auto* header = WSA_CMSG_FIRSTHDR(&message);
            header->cmsg_level = IPPROTO_IP;
            header->cmsg_type = IP_PKTINFO;
            header->cmsg_len = WSA_CMSG_LEN(sizeof(IN_PKTINFO));
            IN_PKTINFO info{};
            info.ipi_addr = local;
            std::memcpy(WSA_CMSG_DATA(header), &info, sizeof(info));
            DWORD sent = 0;
            if (WSASendMsg(io.Socket, &message, 0, &sent, nullptr, nullptr) == SOCKET_ERROR) {
                const int error = WSAGetLastError();
                if ((error != WSAEINVAL && error != WSAEADDRNOTAVAIL) || !ResolveLoopbackRoute(local, target))
                    return false;
                if (WSASendMsg(io.Socket, &message, 0, &sent, nullptr, nullptr) == SOCKET_ERROR) return false;
            }
            return sent == static_cast<DWORD>(size);
#elif defined(__linux__)
            iovec buffer{const_cast<char*>(bytes), static_cast<size_t>(size)};
            alignas(cmsghdr) char control[CMSG_SPACE(sizeof(in_pktinfo))]{};
            msghdr message{};
            message.msg_name = &target;
            message.msg_namelen = sizeof(target);
            message.msg_iov = &buffer;
            message.msg_iovlen = 1;
            message.msg_control = control;
            message.msg_controllen = sizeof(control);
            auto* header = CMSG_FIRSTHDR(&message);
            header->cmsg_level = IPPROTO_IP;
            header->cmsg_type = IP_PKTINFO;
            header->cmsg_len = CMSG_LEN(sizeof(in_pktinfo));
            in_pktinfo info{};
            info.ipi_spec_dst = local;
            std::memcpy(CMSG_DATA(header), &info, sizeof(info));
            return sendmsg(io.Socket, &message, 0) == size;
#endif
        }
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
            && io->Source.sin_family == AF_INET) {
            in_addr local{};
            if (io->PacketInfo && io->Message.namelen == sizeof(io->Source)
                && !(io->Message.dwFlags & (MSG_TRUNC | MSG_CTRUNC))) {
                for (auto* c = WSA_CMSG_FIRSTHDR(&io->Message); c; c = WSA_CMSG_NXTHDR(&io->Message, c)) {
                    if (c->cmsg_level != IPPROTO_IP || c->cmsg_type != IP_PKTINFO
                        || c->cmsg_len < WSA_CMSG_LEN(sizeof(IN_PKTINFO))) continue;
                    IN_PKTINFO info{};
                    std::memcpy(&info, WSA_CMSG_DATA(c), sizeof(info));
                    local = info.ipi_addr;
                    break;
                }
            }
            if (!io->PacketInfo || local.s_addr != INADDR_ANY)
                UdpReceived(key, io->Source, io->Bytes, static_cast<int>(bytes), local);
        }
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
            in_addr local{};
            ssize_t size;
#if defined(__linux__)
            if (io->PacketInfo) {
                iovec buffer{bytes, sizeof(bytes)};
                alignas(cmsghdr) char control[CMSG_SPACE(sizeof(in_pktinfo))]{};
                msghdr message{};
                message.msg_name = &source;
                message.msg_namelen = sizeof(source);
                message.msg_iov = &buffer;
                message.msg_iovlen = 1;
                message.msg_control = control;
                message.msg_controllen = sizeof(control);
                size = recvmsg(io->Socket, &message, 0);
                if (size >= 0) {
                    length = message.msg_namelen;
                    if (message.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) continue;
                    for (auto* c = CMSG_FIRSTHDR(&message); c; c = CMSG_NXTHDR(&message, c)) {
                        if (c->cmsg_level != IPPROTO_IP || c->cmsg_type != IP_PKTINFO
                            || c->cmsg_len < CMSG_LEN(sizeof(in_pktinfo))) continue;
                        in_pktinfo info{};
                        std::memcpy(&info, CMSG_DATA(c), sizeof(info));
                        local = info.ipi_addr;
                        break;
                    }
                    if (local.s_addr == INADDR_ANY) continue;
                }
            } else
#endif
            {
                size = recvfrom(io->Socket, bytes, sizeof(bytes), 0, reinterpret_cast<sockaddr*>(&source), &length);
            }
            if (size < 0) {
                if (errno == EINTR) continue;
                // EPOLLERR and EV_EOF can describe a single destination.
                // Only a failed local socket ends the entire endpoint.
                if (errno == EBADF || errno == ENOTSOCK || errno == EINVAL || errno == EFAULT)
                    UdpIoFailed(key);
                return;
            }
            if (length == sizeof(source) && source.sin_family == AF_INET)
                UdpReceived(key, source, bytes, static_cast<int>(size), local);
        }
    }
#endif
}
