#include <Foundation/StandaloneTask.h>
#include "Task/TaskManager.h"

#include <thread>

namespace Foundation {
    struct StandaloneTask::State final {
        TaskManager Tasks;
        const std::thread::id Owner = std::this_thread::get_id();
        bool Dispatching = false;

        bool OnOwner() const { return Owner == std::this_thread::get_id(); }
    };

    StandaloneTask::~StandaloneTask() {
        Close();
    }

    bool StandaloneTask::Start() {
        if (_State) return _State->OnOwner();
        State* state = nullptr;
        try {
            state = new State;
            if (state->Tasks.Prepare(nullptr) && state->Tasks.StartWorkers()) {
                _State = state;
                return true;
            }
        } catch (...) {
            // Construction and worker startup failures leave no published API.
        }
        if (state) {
            state->Tasks.BeginShutdown(true);
            state->Tasks.FinishShutdown();
            delete state;
        }
        return false;
    }

    ITaskApi* StandaloneTask::Api() const {
        return _State ? &_State->Tasks : nullptr;
    }

    void StandaloneTask::Update() {
        State* const state = _State;
        if (!state || !state->OnOwner() || state->Dispatching) return;
        state->Dispatching = true;
        state->Tasks.DispatchCompletions();
        // Close can detach, destroy or restart the public object in a callback.
        // Only the original state survives on this stack until dispatch returns.
        state->Dispatching = false;
        if (state->Tasks._SilentShutdown) {
            state->Tasks.FinishShutdown();
            delete state;
        }
    }

    void StandaloneTask::Close() {
        State* const state = _State;
        if (!state) return;
        FoundationAssert(state->OnOwner(), "StandaloneTask must close on its owner thread");
        if (!state->OnOwner()) return;
        _State = nullptr;
        state->Tasks.BeginShutdown(true);
        if (!state->Dispatching) {
            state->Tasks.FinishShutdown();
            delete state;
        }
    }
}
