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
        Net* const net = _Net;
        if (!net || !net->OnOwner() || net->_Dispatching) return;
        // Close from a callback detaches the owner immediately. This outer
        // stack frame keeps the dispatcher alive until FinishRelease returns.
        // The callback may even have destroyed or restarted the owner.
        try {
            net->UpdateNetwork();
        } catch (...) {
            if (!net->_Running) delete net;
            throw;
        }
        if (!net->_Running) delete net;
    }

    void StandaloneNet::Close() {
        Net* const net = _Net;
        if (!net) return;
        FoundationAssert(net->OnOwner(), "StandaloneNet must close on its owner thread");
        _Net = nullptr;
        const bool inCallback = net->_Dispatching;
        net->StopNetwork();
        if (!inCallback) delete net;
    }
}
