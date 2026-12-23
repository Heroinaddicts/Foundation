#pragma once

#include <ITaskApi.h>

namespace Foundation {
    // One owner thread drives this instance and its borrowed API. Task bodies
    // run on workers. Only Update delivers item and group callbacks.
    class StandaloneTask final {
    public:
        StandaloneTask() = default;
        ~StandaloneTask();
        StandaloneTask(const StandaloneTask&) = delete;
        StandaloneTask& operator=(const StandaloneTask&) = delete;

        // Idempotent on the owner thread. A failed startup may be retried.
        bool Start();
        // Null before Start and after Close. Never delete or retain across Close.
        ITaskApi* Api() const;
        // Nested updates and updates from another thread are ignored.
        void Update();
        // Stop accepting work, request cancellation and suppress later callbacks.
        // Joins workers before return, or as the outer Update unwinds if called
        // from a callback. Running tasks must cooperate with cancellation.
        void Close();

    private:
        struct State;
        State* _State = nullptr;
    };
}
