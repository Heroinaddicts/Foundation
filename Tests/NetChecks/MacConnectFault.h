#pragma once

#include <atomic>
#include <cerrno>
#include <netinet/in.h>
#include <sys/socket.h>

// The owner arms one bound loopback port. The worker consumes it on connect.
// All other sockets, including the separate unresponsive-peer check, use TCP.
namespace Foundation {
    inline std::atomic<unsigned> refusedPort{0};

    inline constexpr auto connect = [](int socket, const sockaddr* address, socklen_t length) {
        if (length == sizeof(sockaddr_in) && address->sa_family == AF_INET) {
            const auto& peer = *reinterpret_cast<const sockaddr_in*>(address);
            unsigned port = ntohs(peer.sin_port);
            if (port && peer.sin_addr.s_addr == htonl(INADDR_LOOPBACK) &&
                refusedPort.compare_exchange_strong(port, 0)) {
                errno = ECONNREFUSED;
                return -1;
            }
        }
        return ::connect(socket, address, length);
    };
}
