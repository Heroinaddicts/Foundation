#pragma once
#include "Header.h"

namespace Foundation {
    class Accepter final : public IAccepter {
    public:
        Accepter(Net& owner, Tcp::Id key, ITcpServer* server)
            : _Owner(owner), _Key(key), _Server(server) {}
        Accepter(const Accepter&) = delete;
        Accepter& operator=(const Accepter&) = delete;
        void Release() override;

    private:
        friend class Net;
        void Bind() { _Server->SetAccepter(this); }
        ITcpServer* Unbind();

        Net& _Owner;
        const Tcp::Id _Key;
        ITcpServer* _Server;
    };
}
