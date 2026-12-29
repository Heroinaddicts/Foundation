#include "../Components/Task/TaskManager.h"

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace {
void Check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

// TaskManager only needs this object's identity. No other service is started.
class TestFoundation final : public Foundation::FoundationApi {
public:
    bool Initialize(int, char**) override { return true; }
    bool Launch() override { return true; }
    void Release() override {}
    const char* GetLaunchArg(const std::string&) const override { return nullptr; }
    Foundation::INetApi* NetApi() const override { return nullptr; }
    Foundation::ISshApi* SshApi() const override { return nullptr; }
    Foundation::ISystemApi* SystemApi() const override { return nullptr; }
    Foundation::ITimerApi* TimerApi() const override { return nullptr; }
    Foundation::IHttpApi* HttpApi() const override { return nullptr; }
    Foundation::IMemoryApi* MemoryApi() const override { return nullptr; }
    Foundation::IMysqlApi* MysqlApi() const override { return nullptr; }
    Foundation::IRedisApi* RedisApi() const override { return nullptr; }
    Foundation::ITaskApi* TaskApi() const override { return nullptr; }
    Foundation::IWebSocketsApi* WebSocketsApi() const override { return nullptr; }
    void Update() override {}
    void RegisterLogEvent(fLogEvent) override {}
    void SetLogTagFunction(fGetLogTagByLevel) override {}
    bool SetLogInfo(const std::string&, const std::string&) override { return true; }
    void LogAsync(int, const char*, bool, const char*, int) override {}
    void LogSync(int, const char*, bool, const char*, int) override {}
};

// Keep the observations alive through Release even if a submission fails.
// TaskManager catches exceptions from callbacks, so assert on the test thread.
struct SerialTrace {
    static constexpr int Rounds = 4;
    static constexpr int PerRound = 10;
    std::array<std::thread::id, Rounds * PerRound> Threads{};
    std::atomic<int> Started{0}, Finished{0}, Delivered{0};
    std::atomic<bool> Invalid{false};
};

void CheckSerialAffinity(Foundation::TaskManager& tasks, TestFoundation& foundation, SerialTrace& trace) {
    const auto updateThread = std::this_thread::get_id();
    const auto singleOwner = tasks.RegisterTaskOwner();
    const auto groupOwner = tasks.RegisterTaskOwner();
    Check(singleOwner != Foundation::InvalidTaskOwnerId && groupOwner != Foundation::InvalidTaskOwnerId,
        "Serial owner registration failed");
    constexpr UInt64 key = 73;
    const Foundation::TaskSubmitOptions single{singleOwner, Foundation::eTaskExecutionType::Serialized, key};
    const Foundation::TaskSubmitOptions grouped{groupOwner, Foundation::eTaskExecutionType::Serialized, key};
    const auto work = [&trace](int index) {
        return [&trace, index](Int64& code, Foundation::ITaskContext&) {
            if (trace.Started.fetch_add(1) != index || trace.Finished.load() != index) trace.Invalid = true;
            trace.Threads[index] = std::this_thread::get_id();
            std::this_thread::yield();
            code = index;
            if (trace.Finished.fetch_add(1) != index) trace.Invalid = true;
            return true;
        };
    };
    const auto complete = [&trace, updateThread](const Foundation::TaskCompletion& task, bool ok,
                                                const Foundation::ITaskContext&) {
        const int next = trace.Delivered.fetch_add(1);
        if (!ok || task._Code != next || std::this_thread::get_id() != updateThread) trace.Invalid = true;
    };
    Check(!tasks.SubmitTask({singleOwner, Foundation::eTaskExecutionType::Serialized, 0},
                            work(0), complete).Accepted(), "Zero serial key accepted");
    for (int round = 0; round < SerialTrace::Rounds; ++round) {
        const int first = round * SerialTrace::PerRound;
        const int end = first + SerialTrace::PerRound;
        Check(tasks.SubmitTask(single, work(first), complete).Accepted(), "Serial head rejected");
        auto* group = tasks.CreateTaskGroup();
        Check(group != nullptr, "Serial group creation failed");
        for (int index = first + 1; index < end - 1; ++index)
            Check(group->AddTask(work(index), complete), "Serial group entry rejected");
        Check(group->Start(grouped).Accepted(), "Serial group rejected");
        Check(tasks.SubmitTask(single, work(end - 1), complete).Accepted(), "Serial tail rejected");

        // Drain a whole round before refilling the same key. Affinity must
        // survive an empty queue as well as consecutive submissions.
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (trace.Delivered.load() < end && std::chrono::steady_clock::now() < deadline) {
            tasks.Update(&foundation);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        Check(trace.Delivered.load() == end && trace.Finished.load() == end, "Serial dispatch timed out");
        Check(!trace.Invalid.load(), "Serial tasks overlapped, changed order or dispatched off Update");
        for (int index = first; index < end; ++index)
            Check(trace.Threads[index] != updateThread && trace.Threads[index] == trace.Threads.front(),
                "Same serial key changed worker thread");
    }
    tasks.UnregisterTaskOwner(singleOwner);
    tasks.UnregisterTaskOwner(groupOwner);
}

void CheckGroupOwner(Foundation::TaskManager& tasks, TestFoundation& foundation) {
    const auto thread = std::this_thread::get_id();
    for (int round = 0; round < 10; ++round) {
        for (const bool revoke : {false, true}) {
            const auto owner = tasks.RegisterTaskOwner();
            auto* group = tasks.CreateTaskGroup();
            Check(owner != Foundation::InvalidTaskOwnerId && group, "Group setup failed");
            int items = 0, notifications = 0;
            bool invalid = false;
            for (int index = 0; index < 2; ++index) {
                Check(group->AddTask([](Int64& code, Foundation::ITaskContext&) { code = 0; return true; },
                    [&](const Foundation::TaskCompletion&, bool ok, const Foundation::ITaskContext&) {
                        invalid |= !ok || std::this_thread::get_id() != thread;
                        if (++items == 2 && revoke) tasks.UnregisterTaskOwner(owner);
                    }), "Group entry rejected");
            }
            Check(group->SetTasksAllCompletedCallback([&](bool ok, int succeeded, int failed) {
                ++notifications;
                invalid |= !ok || items != 2 || succeeded != 2 || failed != 0 || std::this_thread::get_id() != thread;
                tasks.UnregisterTaskOwner(owner); // Must be dispatched outside the manager lock.
            }), "Group callback rejected");
            Check(group->Start({owner}).Accepted(), "Group start failed");
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (items < 2 && std::chrono::steady_clock::now() < deadline) {
                tasks.Update(&foundation);
                std::this_thread::yield();
            }
            tasks.Update(&foundation);
            Check(items == 2 && !invalid, "Group items or callback order incorrect");
            Check(notifications == (revoke ? 0 : 1), "Group callback ignored owner lifetime");
        }
    }
}

// Keep the barrier and capture count alive through Release on test failure.
struct DispatchTrace {
    std::atomic<bool> Ready{false};
    int Pending = 0;
    bool Called = false;
};

struct RevokedSummary {
    DispatchTrace& Trace;
    explicit RevokedSummary(DispatchTrace& trace) : Trace(trace) { ++Trace.Pending; }
    RevokedSummary(const RevokedSummary& other) : RevokedSummary(other.Trace) {}
    ~RevokedSummary() { --Trace.Pending; }
    void operator()(bool, int, int) const { Trace.Called = true; }
};

void CheckFairDispatch(Foundation::TaskManager& tasks, TestFoundation& foundation,
                       DispatchTrace& trace) {
    constexpr int pairs = 6;
    const auto owner = tasks.RegisterTaskOwner();
    const auto revoked = tasks.RegisterTaskOwner();
    const auto thread = std::this_thread::get_id();
    const Foundation::TaskSubmitOptions serial{owner, Foundation::eTaskExecutionType::Serialized, 31};
    int items = 0, groups = 0;
    bool invalid = false;
    for (int i = 0; i < pairs; ++i) {
        Check(tasks.SubmitTask(serial, [](Int64&, auto&) { return true; },
            [&, i](const auto&, bool ok, const auto&) {
                invalid |= !ok || i != items || std::this_thread::get_id() != thread;
                ++items;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }).Accepted(), "Fairness task rejected");
        auto* empty = tasks.CreateTaskGroup();
        Check(empty && empty->SetTasksAllCompletedCallback([&, i](bool ok, int passed, int failed) {
            invalid |= !ok || passed || failed || i != groups || std::this_thread::get_id() != thread;
            ++groups;
            if (!i) tasks.UnregisterTaskOwner(revoked);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }) && empty->Start({owner}).Accepted(), "Fairness empty group rejected");
    }
    auto* suppressed = tasks.CreateTaskGroup();
    Check(suppressed && suppressed->SetTasksAllCompletedCallback(RevokedSummary(trace))
          && suppressed->Start({revoked}).Accepted(), "Revocable empty group rejected");
    Check(trace.Pending == 1, "Missing queued summary");
    // The same-key barrier runs after every preceding result has been queued.
    Check(tasks.SubmitTask(serial, [&trace](Int64&, auto&) { trace.Ready = true; return true; }, {}).Accepted(),
          "Fairness barrier rejected");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!trace.Ready && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
    Check(trace.Ready, "Fairness barrier timed out");
    // Each callback exhausts the budget. Choosing the same queue first on
    // every Update starves the other, even with an alternating inner loop.
    Check(tasks.SetCompletionBudgetMicroseconds(1), "Fairness budget rejected");
    for (int i = 1; i <= pairs; ++i) {
        tasks.Update(&foundation);
        Check(items + groups == 2 * i - 1, "Dispatch exceeded the one-callback budget");
        tasks.Update(&foundation);
        Check(items == i && groups == i, "One completion queue starved across Updates");
    }
    Check(tasks.SetCompletionBudgetMicroseconds(1000), "Fairness budget restoration failed");
    tasks.Update(&foundation);
    tasks.Update(&foundation);
    Check(!invalid, "Completion order or thread changed");
    Check(!trace.Called && !trace.Pending, "Revoked summary delivered or retained until shutdown");
    tasks.UnregisterTaskOwner(owner);
}

void CheckShutdown(Foundation::TaskManager& tasks, TestFoundation& foundation) {
    for (int round = 0; round < 64; ++round) {
        Check(tasks.Initialize(&foundation) && tasks.Launch(&foundation), "Worker restart failed");
        // Race Release with initial idle waits and with workers returning
        // to their condition variable after a submission wakes the pool.
        if (round % 2) {
            const auto owner = tasks.RegisterTaskOwner();
            const auto result = tasks.SubmitTask({owner},
                [](Int64& code, Foundation::ITaskContext&) { code = 0; return true; }, {});
            Check(result.Accepted(), "Shutdown probe rejected");
        }
        tasks.Release(&foundation);
    }
}

// Complete Foundation services use the reserved owner to finish cleanup on
// Release. StandaloneTask's silent Close must not change that contract.
void CheckInternalRelease(Foundation::TaskManager& tasks, TestFoundation& foundation) {
    const auto thread = std::this_thread::get_id();
    int items = 0, groups = 0, external = 0;
    bool invalid = false;
    const auto owner = tasks.RegisterTaskOwner();
    const auto work = [](Int64&, Foundation::ITaskContext&) { return true; };
    auto* group = tasks.CreateTaskGroup();
    Check(owner != Foundation::InvalidTaskOwnerId && group, "Release setup failed");
    Check(tasks.SubmitTask({owner}, work, [&](const auto&, bool, const auto&) {
        ++external;
    }).Accepted(), "Release task rejected");
    Check(group->AddTask(work, [&](const auto&, bool, const auto&) {
        ++items;
        invalid |= std::this_thread::get_id() != thread;
    }), "Internal release task rejected");
    Check(group->SetTasksAllCompletedCallback([&](bool, int succeeded, int failed) {
        ++groups;
        invalid |= std::this_thread::get_id() != thread || items != 1 || succeeded + failed != 1;
    }), "Internal release callback rejected");
    Check(group->Start({Foundation::FoundationTaskOwnerId}).Accepted(), "Internal group rejected");
    tasks.Release(&foundation);
    Check(!invalid && items == 1 && groups == 1 && external == 0, "Release callback policy changed");
}

int RunChecks() {
    TestFoundation foundation;
    Foundation::TaskManager tasks;
    SerialTrace serialTrace;
    DispatchTrace dispatchTrace;
    try {
        Check(tasks.Initialize(&foundation), "Initialize failed");
        Check(tasks.Launch(&foundation), "Launch failed");
        Check(tasks.GetCompletionBudgetMicroseconds() == 1000, "Default budget changed");
        Check(!tasks.SetCompletionBudgetMicroseconds(0), "Zero budget must fail");
        Check(tasks.GetCompletionBudgetMicroseconds() == 1000, "Invalid budget changed state");

        constexpr int taskCount = 12;
        std::atomic<int> worked = 0;
        int completed = 0;
        const std::thread::id mainThread = std::this_thread::get_id();
        Foundation::TaskSubmitOptions options;
        options._OwnerId = tasks.RegisterTaskOwner();
        for (int index = 0; index < taskCount; ++index) {
            const auto submitted = tasks.SubmitTask(options,
                [&worked](Int64& code, Foundation::ITaskContext&) {
                    ++worked;
                    code = 0;
                    return true;
                },
                [&](const Foundation::TaskCompletion&, bool success, const Foundation::ITaskContext&) {
                    Check(success, "Worker failed");
                    Check(std::this_thread::get_id() == mainThread, "Completion moved off Update thread");
                    ++completed;
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                });
            Check(submitted.Accepted(), "Submission failed");
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (worked != taskCount && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        Check(worked == taskCount, "Workers did not finish");
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        Check(completed == 0, "Callback ran before Update");

        tasks.Update(&foundation);
        Check(completed == 1, "Default budget did not stop after a slow callback");
        Check(tasks.SetCompletionBudgetMicroseconds(1000000), "Custom budget rejected");
        tasks.Update(&foundation);
        Check(completed == taskCount, "Expanded budget did not drain ready completions");

        Check(tasks.SetCompletionBudgetMicroseconds(1000), "Budget restoration failed");
        const auto group = tasks.CreateTaskGroup();
        Check(group != nullptr, "TaskGroup creation failed");
        int groupCompleted = 0;
        for (int index = 0; index < 2; ++index) {
            Check(group->AddTask([](Int64& code, Foundation::ITaskContext&) { code = 0; return true; },
                [&](const Foundation::TaskCompletion&, bool success, const Foundation::ITaskContext&) {
                    Check(success && std::this_thread::get_id() == mainThread, "Group completion thread changed");
                    ++groupCompleted;
                }), "Group task rejected");
        }
        Check(group->Start(options).Accepted(), "TaskGroup start failed");
        while (groupCompleted != 2 && std::chrono::steady_clock::now() < deadline) {
            tasks.Update(&foundation);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        Check(groupCompleted == 2, "Group completion did not drain after restoring budget");
        tasks.UnregisterTaskOwner(options._OwnerId);
        CheckGroupOwner(tasks, foundation);
        CheckSerialAffinity(tasks, foundation, serialTrace);
        CheckFairDispatch(tasks, foundation, dispatchTrace);
        CheckInternalRelease(tasks, foundation);
        CheckShutdown(tasks, foundation);
        std::cout << "Task budgets, fair dispatch, owner revocation, same-key affinity/order and 64 shutdown cycles passed\n";
        return 0;
    } catch (const std::exception& error) {
        tasks.Release(&foundation);
        std::cerr << error.what() << '\n';
        return 1;
    }
}
}

int main() {
    // A lost wakeup blocks join(), so the test deadline must not depend on
    // either Update or a worker in the pool under test.
    std::mutex mutex;
    std::condition_variable done;
    bool finished = false;
    std::thread watchdog([&] {
        std::unique_lock lock(mutex);
        if (!done.wait_for(lock, std::chrono::seconds(60), [&] { return finished; })) {
            std::cerr << "Task regression timed out while running or releasing the worker pool\n";
            std::_Exit(EXIT_FAILURE);
        }
    });
    const int status = RunChecks();
    {
        std::lock_guard lock(mutex);
        finished = true;
    }
    done.notify_one();
    watchdog.join();
    return status;
}
