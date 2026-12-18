#pragma once

#include "Header.h"

namespace Foundation::Udp {
    // The bound socket transfers to the network thread with Open. Its address
    // and the Windows receive storage stay fixed until UdpIoClosed.
    struct EndpointIo {
        static constexpr int MaxDatagram = 65507;
        Tcp::SocketHandle Socket = Tcp::InvalidSocket;
        bool Closing = false;
        bool PacketInfo = false;
#if defined(_WIN32)
        LPFN_WSARECVMSG ReceiveMessage = nullptr;
        WSAMSG Message{};
        alignas(WSACMSGHDR) char Control[WSA_CMSG_SPACE(sizeof(IN_PKTINFO))]{};
        OVERLAPPED Read{};
        WSABUF Buffer{};
        sockaddr_in Source{};
        int SourceSize = 0;
        DWORD Flags = 0;
        bool Receiving = false;
        char Bytes[MaxDatagram];
#endif

        EndpointIo() = default;
        EndpointIo(const EndpointIo&) = delete;
        EndpointIo& operator=(const EndpointIo&) = delete;
    };
}
