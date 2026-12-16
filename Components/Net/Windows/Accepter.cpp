#include "../Net.h"

namespace Foundation {
    using namespace Tcp;

    bool Net::PostAccept(Transport& t) {
        t.Incoming = WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, nullptr, 0, WSA_FLAG_OVERLAPPED);
        if (t.Incoming == INVALID_SOCKET) return false;
        t.Input.Overlapped = {};
        DWORD received = 0;
        constexpr DWORD addressLength = sizeof(sockaddr_in) + 16;
        if (!_Accept(t.Socket, t.Incoming, t.Addresses, 0, addressLength, addressLength,
                     &received, &t.Input.Overlapped) && WSAGetLastError() != WSA_IO_PENDING) {
            CloseSocket(t.Incoming);
            return false;
        }
        ++t.Pending;
        return true;
    }

    void Net::Accepted(Transport& listener, DWORD error) {
        SOCKET socket = listener.Incoming;
        listener.Incoming = INVALID_SOCKET;
        sockaddr_in endpoint{};
        int length = sizeof(endpoint);
        if (!error && !setsockopt(socket, SOL_SOCKET, SO_UPDATE_ACCEPT_CONTEXT,
                reinterpret_cast<const char*>(&listener.Socket), sizeof(SOCKET))
            && !getpeername(socket, reinterpret_cast<sockaddr*>(&endpoint), &length)) {
            const auto key = Admit();
            if (key) {
                auto* peer = new (std::nothrow) Transport(key, socket, listener.InitialSize, Operation::Receive);
                if (peer) {
                    peer->Address = endpoint;
                    peer->Listener = listener.Key;
                    socket = INVALID_SOCKET;
                    Open(peer);
                } else {
                    _Admitted.fetch_sub(1);
                }
            }
        }
        CloseSocket(socket);
        if (!PostAccept(listener)) CloseTransport(listener);
    }
}
