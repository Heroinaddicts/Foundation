#pragma once

#include <INetApi.h>

namespace Foundation {
    // One owner thread drives this instance, all targets and destruction.
    // No global Foundation instance or other services are required.
    class StandaloneNet final {
    public:
        StandaloneNet() = default;
        ~StandaloneNet();
        StandaloneNet(const StandaloneNet&) = delete;
        StandaloneNet& operator=(const StandaloneNet&) = delete;

        // Idempotent on the owner thread. Failure leaves Api() null.
        bool Start();
        // Borrowed until Close() or destruction. Never delete this pointer.
        INetApi* Api() const;
        // Dispatch asynchronous events on the caller. Nested updates are ignored.
        void Update();
        // Silent shutdown. Inside a callback, reclamation waits for the
        // outer Update or UDP Resume dispatch to unwind.
        void Close();

    private:
        Net* _Net = nullptr;
    };
}
