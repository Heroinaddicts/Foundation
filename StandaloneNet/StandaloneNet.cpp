#include <Foundation/StandaloneNet.h>
#include "Net/Net.h"

namespace Foundation {
    StandaloneNet::~StandaloneNet() {
        Close();
    }

    bool StandaloneNet::Start() {
        if (_Net) return _Net->OnOwner();
        Net* net = nullptr;
        try {
            net = new Net;
            if (net->StartNetwork()) {
                _Net = net;
                return true;
            }
        } catch (...) {
            delete net;
            return false;
        }
        delete net;
        return false;
    }

    INetApi* StandaloneNet::Api() const {
        return _Net;
    }

    void StandaloneNet::Update() {
        if (_Net) _Net->UpdateNetwork();
    }

    void StandaloneNet::Close() {
        Net* const net = _Net;
        if (!net) return;
        FoundationAssert(net->OnOwner(), "StandaloneNet must close on its owner thread");
        _Net = nullptr;
        net->Destroy();
    }
}
