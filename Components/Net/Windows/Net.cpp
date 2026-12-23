#include "../Net.h"

namespace Foundation {
    using namespace Tcp;

    SOCKET Tcp::NewSocket(bool) {
        return WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, nullptr, 0, WSA_FLAG_OVERLAPPED);
    }

    void Tcp::CloseSocket(SOCKET& socket) {
        if (socket != INVALID_SOCKET) {
            closesocket(socket);
            socket = INVALID_SOCKET;
        }
    }

    namespace {
        template<typename T>
        bool ResolveExtension(SOCKET socket, GUID guid, T& function) {
            DWORD bytes = 0;
            return !WSAIoctl(socket, SIO_GET_EXTENSION_FUNCTION_POINTER, &guid, sizeof(guid),
                             &function, sizeof(function), &bytes, nullptr, nullptr) && function;
        }
    }

    bool Net::StartIo() {
        WSADATA wsa{};
        if (WSAStartup(MAKEWORD(2, 2), &wsa)) return false;
        SOCKET probe = NewSocket(false);
        const bool resolved = probe != INVALID_SOCKET
            && ResolveExtension(probe, WSAID_CONNECTEX, _Connect)
            && ResolveExtension(probe, WSAID_ACCEPTEX, _Accept);
        CloseSocket(probe);
        if (resolved) _Port = CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 1);
        if (!_Port) WSACleanup();
        return _Port != nullptr;
    }

    void Net::StopIo() {
        CloseHandle(_Port);
        _Port = nullptr;
        WSACleanup();
    }

    void Net::Wake() {
        if (!_WakePending.exchange(true) && !PostQueuedCompletionStatus(_Port, 0, 0, nullptr)) {
            _WakePending = false; // Timed wait also checks requests on notification failure.
        }
    }

    bool Net::Associate(SOCKET socket, Id key) {
        return CreateIoCompletionPort(reinterpret_cast<HANDLE>(socket), _Port,
                                      static_cast<ULONG_PTR>(key), 0) == _Port;
    }

    void Net::Open(Transport* transport) {
        auto& t = *transport;
        try {
            _Transports.emplace(t.Key, transport);
        } catch (...) {
            CloseSocket(t.Socket);
            Publish({EventKind::Closed, t.Key});
            delete transport;
            return;
        }
        if (IsStopRequested() || !Associate(t.Socket, t.Key)) {
            CloseTransport(t);
        } else if (t.Input.Type == Operation::Accept) {
            if (!PostAccept(t)) CloseTransport(t);
        } else if (t.Input.Type == Operation::Connect) {
            DWORD sent = 0;
            if (_Connect(t.Socket, reinterpret_cast<const sockaddr*>(&t.Address), sizeof(t.Address),
                         nullptr, 0, &sent, &t.Input.Overlapped) || WSAGetLastError() == WSA_IO_PENDING) {
                ++t.Pending;
            } else {
                CloseTransport(t);
            }
        } else {
            Connected(t);
        }
        Reap(t);
    }

    void Net::Run(int, void*) {
        bool stopping = false;
        for (;;) {
            if (!stopping && IsStopRequested()) {
                stopping = true;
                Request request{};
                while (_Requests.Pull(request)) Handle(request);
                for (auto it = _Transports.begin(); it != _Transports.end();) {
                    auto& t = *it++->second;
                    CloseTransport(t);
                    Reap(t);
                }
            }
            if (_DeferredReads && _ReadCredits.load()) ResumeReads();
            auto timeoutMs = static_cast<DWORD>(PumpUdp(stopping));
            if (_DeferredReads && _ReadCredits.load() && timeoutMs > 1) timeoutMs = 1;
            if (stopping && _Transports.empty() && UdpStopped()) return;

            // Only the first dequeue waits. Revisit UDP timers even if the
            // port has an uninterrupted stream of completions.
            for (unsigned i = 0; i < 32 && (stopping || !IsStopRequested()); ++i) {
                DWORD bytes = 0;
                ULONG_PTR key = 0;
                OVERLAPPED* overlapped = nullptr;
                const BOOL ok = GetQueuedCompletionStatus(_Port, &bytes, &key, &overlapped, i ? 0 : timeoutMs);
                const DWORD error = ok ? ERROR_SUCCESS : GetLastError();
                if (overlapped) {
                    // Failed and cancelled operations also own completions.
                    const auto found = _Transports.find(key);
                    if (found == _Transports.end()) {
                        CompleteUdpIo(key, overlapped, error, bytes);
                    } else {
                        auto& t = *found->second;
                        Complete(t, reinterpret_cast<Io*>(overlapped)->Type, error, bytes);
                        Reap(t);
                    }
                    continue;
                }
                if (!stopping && (ok || !i)) {
                    // Clear before draining either queue. A concurrent
                    // producer is visible now or posts a fresh wake.
                    _WakePending.exchange(false);
                    Request request{};
                    unsigned batch = 0;
                    while (batch < 256 && _Requests.Pull(request)) {
                        Handle(request);
                        ++batch;
                    }
                    if (batch == 256) Wake();
                }
                break; // A wake covers both TCP and the next PumpUdp.
            }
        }
    }
}
