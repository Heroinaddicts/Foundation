#pragma once
#include "Header.h"

namespace Foundation {
    // Update-thread proxy. The worker knows only Key.
    class Tcper final : public ITcpPipe {
    public:
        Tcper(Net& owner, Tcp::Id key, bool active);
        ~Tcper() override;
        Tcper(const Tcper&) = delete;
        Tcper& operator=(const Tcper&) = delete;

        void Pause() override;
        void Resume() override;
        void Close() override;
        void Send(const void* data, int size, bool immediately) override;
        std::string RemoteIp() const override { return _RemoteIP; }
        int RemotePort() const override { return _RemotePort; }
        bool IsActiveConnect() const override { return _Active; }
        void DetachSession(ITcpSession* session) override;

    private:
        friend class Net;
        void Bind(ITcpSession* session);
        void Unbind();
        void Flush();
        void QueueRead();
        Net& _Owner;
        const Tcp::Id _Key;
        const bool _Active;
        bool _Connected = false;
        bool _Closing = false;
        bool _Paused = false;
        bool _Readable = false; // False during OnReceive and after a zero-byte result.
        Tcp::Transport* _Eof = nullptr; // Owns the transport once Closed arrives.
        bool _ReadQueued = false;
        ITcpSession* _Session = nullptr;
        TcpSessionDispatchHandle _Dispatch{};
        std::string _RemoteIP;
        int _RemotePort = -1;
        Tcp::XBuffer* _Recv = nullptr;
        int _Available = 0; // Bytes covered by Received notifications dispatched so far.
        Tcp::SendBlock* _Batch = nullptr;
    };
}
