#pragma once

#include "Header.h"

namespace Foundation::Udp {
    // The bound socket transfers to the network thread with Open. Its address
    // and the Windows receive storage stay fixed until UdpIoClosed.
    struct EndpointIo {
        static constexpr int MaxDatagram = 65507;
        Tcp::SocketHandle Socket = Tcp::InvalidSocket;
        bool Closing = false;
#if defined(_WIN32)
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
