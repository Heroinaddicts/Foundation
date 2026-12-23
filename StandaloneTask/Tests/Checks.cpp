#include <Foundation/StandaloneTask.h>
#include <Foundation/StandaloneNet.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

namespace {
    using namespace Foundation;

    void Check(bool condition, const char* reason) {
        if (!condition) throw std::runtime_error(reason);
    }

    template<class Ready>
    void WaitFor(Ready ready, const char* reason, StandaloneTask* tasks = nullptr) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(8);
        while (!ready()) {
            Check(std::chrono::steady_clock::now() < end, reason);
            if (tasks) tasks->Update();
            std::this_thread::yield();
        }
    }

    void CheckInstances() {
        StandaloneNet network;
        StandaloneTask tasks, other;
        Check(network.Start() && tasks.Start() && other.Start(), "Instance startup failed");
        Check(tasks.Api() && other.Api() && tasks.Api() != other.Api(), "Shared task manager");
        tasks.Close();
        Check(network.Api() && other.Api(), "Close affected another instance");
        network.Update();
        network.Close();
        const auto owner = other.Api()->RegisterTaskOwner();
        Check(owner != InvalidTaskOwnerId, "Network close stopped tasks");
        other.Api()->UnregisterTaskOwner(owner);
    }

    struct Result {
        std::atomic<int>& Released;
        std::string Bytes;
        ~Result() { ++Released; }
    };

    Result* Attach(ITaskContext& context, std::atomic<int>& released) {
        auto* result = new Result{released, {}};
        if (context.SetOwned(result)) return result;
        delete result;
        throw std::runtime_error("Could not attach task result");
    }

    void CheckFiles(bool includeFailures) {
        const std::thread::id ownerThread = std::this_thread::get_id();
        const char* names[] = {"first.bin", "second.bin", "missing.bin", "first.bin"};
        const int sizes[] = {5, 4, 1, 6};
        const int count = includeFailures ? 4 : 2;
        std::array<std::string, 4> received;
        std::atomic<int> released = 0;
        int items = 0, summaries = 0;
        bool invalid = false;
        StandaloneNet network;
        StandaloneTask tasks;
        Check(network.Start() && tasks.Start(), "File test startup failed");
        auto& api = *tasks.Api();
        const auto owner = api.RegisterTaskOwner();
        auto* group = api.CreateTaskGroup();
        Check(owner != InvalidTaskOwnerId && group, "File group unavailable");
        for (int i = 0; i < count; ++i) {
            Check(group->AddTask([&, i](Int64& code, ITaskContext& context) {
                if (std::this_thread::get_id() == ownerThread) return false;
                auto* result = Attach(context, released);
                std::ifstream file(names[i], std::ios::binary);
                if (!file) { code = 1; return false; }
                result->Bytes.resize(sizes[i]);
                if (!file.read(result->Bytes.data(), sizes[i])) { code = 2; return false; }
                code = 0;
                return true;
            }, [&, i](const TaskCompletion& done, bool ok, const ITaskContext& context) {
                ++items;
                invalid |= std::this_thread::get_id() != ownerThread || ok != (i < 2)
                    || done._Code != (i < 2 ? 0 : i - 1) || done._TaskId != context.GetTaskId();
                if (auto* result = context.Get<Result>(); ok && result)
                    received[i] = std::move(result->Bytes);
            }), "File task rejected");
        }
        Check(group->SetTasksAllCompletedCallback([&](bool ok, int passed, int failed) {
            ++summaries;
            invalid |= std::this_thread::get_id() != ownerThread || ok == includeFailures
                || items != count || passed != 2 || failed != count - 2;
        }), "No summary callback");
        Check(!group->Start({InvalidTaskOwnerId}).Accepted(), "Invalid owner accepted");
        const auto start = group->Start({owner});
        Check(start.Accepted() && start.TaskCount() == count && !items, "Atomic retry failed");
        WaitFor([&] { network.Update(); return summaries != 0; }, "File group timed out", &tasks);
        tasks.Update();
        Check(!invalid && summaries == 1 && items == count && released == count,
              "File delivery, status or release mismatch");
        Check(received[0] == "first" && received[1] == "\x01\r\n\x1a"
              && received[2].empty() && received[3].empty(), "Binary result mismatch");
        api.UnregisterTaskOwner(owner);
        tasks.Close();
        Check(network.Api(), "Network was closed during task shutdown");
    }

    void CheckCancellation(bool revoke) {
        std::atomic<bool> running = false, observed = false, secondRan = false;
        std::atomic<int> released = 0;
        int items = 0, summaries = 0;
        bool invalid = false;
        StandaloneTask tasks;
        Check(tasks.Start(), "Cancellation startup failed");
        auto& api = *tasks.Api();
        const auto owner = api.RegisterTaskOwner();
        auto* group = api.CreateTaskGroup();
        Check(group && owner != InvalidTaskOwnerId, "Cancellation setup failed");
        const auto complete = [&](const TaskCompletion&, bool ok, const ITaskContext& context) {
            ++items;
            invalid |= ok || !context.IsCancellationRequested();
        };
        Check(group->AddTask([&](Int64&, ITaskContext& context) {
            Attach(context, released);
            running = true;
            WaitFor([&] { return context.IsCancellationRequested(); }, "Missing cancellation");
            observed = true;
            return true;
        }, complete), "Blocked task rejected");
        Check(group->AddTask([&](Int64&, ITaskContext&) {
            secondRan = true;
            return true;
        }, complete), "Queued task rejected");
        Check(group->SetTasksAllCompletedCallback([&](bool ok, int passed, int failed) {
            ++summaries;
            invalid |= ok || passed != 0 || failed != 2 || items != 2;
        }), "Cancellation summary rejected");
        const auto start = group->Start({owner, eTaskExecutionType::Serialized, 7});
        Check(start.Accepted() && start.TaskCount() == 2, "Cancellation group rejected");
        WaitFor([&] { return running.load(); }, "Task not running");
        if (revoke) {
            api.UnregisterTaskOwner(owner);
            Check(api.SubmitTask({owner}, [](Int64&, ITaskContext&) { return true; }, {})._Status
                  == eTaskSubmitStatus::OwnerUnavailable, "Revoked owner accepted work");
        } else {
            Check(api.CancelTask(start._TaskIds[1]) && api.CancelTask(start._TaskIds[0]),
                  "Cancellation rejected");
        }
        WaitFor([&] { return revoke ? released == 1 : summaries == 1; }, "Cancellation timeout", &tasks);
        if (!revoke) api.UnregisterTaskOwner(owner);
        tasks.Close();
        Check(observed && !secondRan && !invalid && released == 1
              && items == (revoke ? 0 : 2) && summaries == (revoke ? 0 : 1),
              "Cancellation, callback suppression or cleanup mismatch");
    }

    void CheckDispatch() {
        bool inCallback = false, invalid = false;
        int items = 0, summaries = 0, empty = 0;
        std::atomic<bool> workerUpdated = false, queued = false;
        StandaloneTask tasks;
        Check(tasks.Start(), "Dispatch startup failed");
        auto& api = *tasks.Api();
        const auto owner = api.RegisterTaskOwner();
        const auto other = api.RegisterTaskOwner();
        auto* group = api.CreateTaskGroup();
        auto* marker = api.CreateTaskGroup();
        Check(group && marker && owner != InvalidTaskOwnerId && other != InvalidTaskOwnerId,
              "Dispatch setup failed");
        Check(marker->SetTasksAllCompletedCallback([&](bool ok, int passed, int failed) {
            invalid |= inCallback || !ok || passed || failed;
            ++empty;
        }) && marker->Start({other}).Accepted(), "Empty group rejected");
        Check(group->AddTask([&](Int64&, ITaskContext&) -> bool {
            tasks.Update(); // A worker must not dispatch the pending empty group.
            workerUpdated = true;
            throw std::runtime_error("Worker failure");
        }, [&](const TaskCompletion& done, bool ok, const ITaskContext&) {
            ++items;
            invalid |= ok || done._Code != -1;
            inCallback = true;
            tasks.Update(); // Nested updates must not deliver the empty group.
            inCallback = false;
            api.UnregisterTaskOwner(owner);
        }), "Throwing task rejected");
        Check(group->SetTasksAllCompletedCallback([&](bool, int, int) { ++summaries; }),
              "Revocation callback rejected");
        const TaskSubmitOptions serial{owner, eTaskExecutionType::Serialized, 9};
        Check(group->Start(serial).Accepted(), "Revocation group rejected");
        // The next same-key task cannot start until the first result is queued.
        Check(api.SubmitTask({other, eTaskExecutionType::Serialized, 9},
            [&](Int64&, ITaskContext&) { queued = true; return true; }, {}).Accepted(),
            "Dispatch barrier rejected");
        WaitFor([&] { return queued.load(); }, "Dispatch barrier timeout");
        Check(workerUpdated && !items && !empty, "Completion escaped owner Update");
        WaitFor([&] { return empty == 1 && items == 1; }, "Dispatch timeout", &tasks);
        Check(!invalid && !summaries, "Nested dispatch or callback after owner revocation");
        api.UnregisterTaskOwner(other);
    }

    void CheckRevokedResults() {
        std::atomic<int> released = 0;
        std::atomic<bool> queued = false;
        int calls = 0;
        bool drained = false;
        StandaloneTask tasks;
        Check(tasks.Start(), "Ready result startup failed");
        auto& api = *tasks.Api();
        const auto owner = api.RegisterTaskOwner();
        const auto other = api.RegisterTaskOwner();
        auto* empty = api.CreateTaskGroup();
        Check(empty && empty->SetTasksAllCompletedCallback([&](bool, int, int) { ++calls; })
              && empty->Start({owner}).Accepted(), "Empty group submission failed");
        Check(api.SubmitTask({owner, eTaskExecutionType::Serialized, 2},
            [&](Int64&, ITaskContext& context) {
                Attach(context, released);
                return true;
            }, [&](const TaskCompletion&, bool, const ITaskContext&) { ++calls; }).Accepted(),
            "Pending result rejected");
        Check(api.SubmitTask({other, eTaskExecutionType::Serialized, 2},
            [&](Int64&, ITaskContext&) { queued = true; return true; },
            [&](const TaskCompletion&, bool, const ITaskContext&) { drained = true; }).Accepted(),
            "Pending result barrier rejected");
        WaitFor([&] { return queued.load(); }, "Pending result barrier timeout");
        api.UnregisterTaskOwner(owner);
        WaitFor([&] { return drained; }, "Unrelated owner timed out", &tasks);
        tasks.Update();
        Check(!calls && released == 1, "Ready result escaped revocation or leaked");
        api.UnregisterTaskOwner(other);
    }

    void CheckClose(bool fromCallback) {
        std::atomic<bool> running = false, stopped = false;
        std::atomic<int> released = 0;
        int callbacks = 0, summaries = 0;
        bool detached = false, restarted = false;
        StandaloneTask tasks;
        Check(tasks.Start(), "Close startup failed");
        auto& api = *tasks.Api();
        // Even the reserved owner must be silent during standalone shutdown.
        const TaskSubmitOptions serial{FoundationTaskOwnerId, eTaskExecutionType::Serialized, 1};
        auto* group = api.CreateTaskGroup();
        Check(group && group->AddTask([&](Int64&, ITaskContext& context) {
            Attach(context, released);
            return true;
        }, [&](const TaskCompletion&, bool, const ITaskContext& context) {
            ++callbacks;
            tasks.Close();
            detached = !tasks.Api() && context.Get<Result>() && released == 0;
            restarted = tasks.Start();
        }), "Close group setup failed");
        Check(group->SetTasksAllCompletedCallback([&](bool, int, int) { ++summaries; })
              && group->Start(serial).Accepted(), "Close group rejected");
        Check(api.SubmitTask(serial, [&](Int64&, ITaskContext& context) {
            Attach(context, released);
            running = true;
            WaitFor([&] { return context.IsCancellationRequested(); }, "Worker not stopped");
            stopped = true;
            return false;
        }, [&](const TaskCompletion&, bool, const ITaskContext&) { ++callbacks; }).Accepted(),
              "Close worker rejected");
        auto* abandoned = api.CreateTaskGroup();
        Check(abandoned && abandoned->AddTask([](Int64&, ITaskContext&) { return true; }, {}),
              "Unstarted group setup failed");
        WaitFor([&] { return running.load(); }, "Close worker timeout");
        if (fromCallback) {
            tasks.Update();
            Check(detached && restarted && tasks.Api(), "Close invalidated callback or restart");
            tasks.Update();
        } else {
            tasks.Close();
            Check(!tasks.Api(), "Close retained API");
        }
        Check(stopped && released == 2 && !summaries && callbacks == (fromCallback ? 1 : 0),
              "Shutdown leaked a callback, task context or worker");
    }
}

int main() {
    try {
        CheckInstances();
        CheckFiles(false);
        CheckFiles(true);
        CheckCancellation(false);
        CheckCancellation(true);
        CheckDispatch();
        CheckRevokedResults();
        CheckClose(false);
        CheckClose(true);
        std::puts("StandaloneTask checks passed");
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
