#ifndef TASK_API_H
#define TASK_API_H

#include "MultiSys.hpp"

#include <cstddef>
#include <functional>
#include <vector>

namespace Foundation {
    inline constexpr UInt64 InvalidTaskId = 0;
    inline constexpr UInt64 FoundationTaskOwnerId = 0;
    inline constexpr UInt64 InvalidTaskOwnerId = static_cast<UInt64>(-1);

    enum class eTaskExecutionType : int {
        Concurrent,
        Serialized
    };

    enum class eTaskSubmitStatus : int {
        Accepted,
        InvalidRequest,
        OwnerUnavailable,
        TaskSystemUnavailable
    };

    struct TaskSubmitOptions final {
        UInt64 _OwnerId = InvalidTaskOwnerId;
        eTaskExecutionType _ExecutionType = eTaskExecutionType::Concurrent;
        // Serialized 要求非零键。在同一任务系统的一次 Launch 到 Release 期间，
        // 相同键的任务体固定在同一工作线程，按入队顺序串行执行。此规则跨
        // Owner、SubmitTask 和 TaskGroup，队列清空再提交也有效。组内按添加
        // 顺序入队。不同键可能共用工作线程，工作线程不提供常驻事件循环。
        // 线程归属只适用于实际执行的任务体。取消可跳过未开始的任务，常规
        // 完成回调由 Update 线程派发。Concurrent 忽略该键。
        UInt64 _SerialKey = 0;
    };

    struct TaskSubmitResult final {
        eTaskSubmitStatus _Status = eTaskSubmitStatus::InvalidRequest;
        UInt64 _TaskId = InvalidTaskId;

        bool Accepted() const {
            return _Status == eTaskSubmitStatus::Accepted && _TaskId != InvalidTaskId;
        }
    };

    struct TaskCompletion final {
        UInt64 _TaskId = InvalidTaskId;
        Int64 _Code = -1;
    };

    using fTaskOwnedContextRelease = std::function<void(void*)>;

    class ITaskContext {
    public:
        virtual ~ITaskContext() {}

        template<typename T>
        T* Get() const {
            return static_cast<T*>(GetContext());
        }

        template<typename T>
        bool SetOwned(T* const context) {
            return SetOwnedContext(context, [](void* const value) {
                delete static_cast<T*>(value);
            });
        }

        virtual UInt64 GetTaskId() const = 0;
        virtual bool IsCancellationRequested() const = 0;
        virtual void* GetContext() const = 0;
        virtual bool SetOwnedContext(void* context, fTaskOwnedContextRelease release) = 0;
    };

    // The returned bool is the only success value. Code carries details and
    // is initialized to -1 by the Task runtime before the worker is invoked.
    using fTask = std::function<bool(OUT Int64& code, ITaskContext&)>;
    using fTaskCompleted = std::function<void(
        const TaskCompletion&,
        bool succeed,
        const ITaskContext&
    )>;
    using fTasksAllCompleted = std::function<void(
        bool succeed,
        int succeedCount,
        int failedCount
    )>;

    enum class eTaskGroupStartStatus : int {
        Accepted,
        AlreadyStarted,
        InvalidRequest,
        OwnerUnavailable,
        TaskSystemUnavailable
    };

    struct TaskGroupStartResult final {
        eTaskGroupStartStatus _Status = eTaskGroupStartStatus::InvalidRequest;
        std::vector<UInt64> _TaskIds;

        bool Accepted() const {
            return _Status == eTaskGroupStartStatus::Accepted;
        }

        std::size_t TaskCount() const {
            return _TaskIds.size();
        }
    };

    class ITaskGroup {
    public:
        virtual ~ITaskGroup() {}

        // A TaskGroup is a one-shot builder. Tasks and the final callback may
        // only be changed before a successful Start().
        virtual bool AddTask(fTask task, fTaskCompleted callback) = 0;
        virtual bool SetTasksAllCompletedCallback(fTasksAllCompleted callback) = 0;

        // The whole group is accepted or rejected atomically. Concurrent runs
        // the tasks in parallel; Serialized preserves their insertion order
        // under options._SerialKey. Individual callbacks run first, followed
        // by the all-completed callback, through the owning FoundationApi
        // or StandaloneTask instance's Update().
        //
        // After a successful Start(), this group is runtime-owned and is
        // automatically destroyed after its all-completed phase. The caller
        // must not access the pointer again.
        virtual TaskGroupStartResult Start(const TaskSubmitOptions& options) = 0;
    };

    class ITaskApi {
    public:
        virtual ~ITaskApi() {}

        // Owner 只代表完成回调的有效期，不拥有调用方对象。调用方在 Release 或 Close 前注销。
        virtual UInt64 RegisterTaskOwner() = 0;
        // 非阻塞：拒绝该 Owner 的新任务，请求取消已有任务，并抑制后续完成回调。
        virtual void UnregisterTaskOwner(UInt64 ownerId) = 0;

        virtual TaskSubmitResult SubmitTask(
            const TaskSubmitOptions& options,
            fTask task,
            fTaskCompleted callback
        ) = 0;
        virtual bool CancelTask(UInt64 taskId) = 0;

        // Returns a one-shot group owned by the Task runtime. An unstarted
        // group is reclaimed automatically when the task runtime is closed.
        // This default keeps source compatibility with lightweight test
        // implementations that only provide single-Task behavior.
        virtual ITaskGroup* CreateTaskGroup() {
            return nullptr;
        }

        // 与所属实例的 Update() 在同一线程调用。预算只限制一轮完成回调
        // 派发，不中断正在执行的单个回调，也不改变后台任务的并发规则。
        virtual UInt64 GetCompletionBudgetMicroseconds() const {
            return 1000;
        }
        // 0 无效，失败时保留原预算。默认实现供不支持预算调整的测试替身使用。
        virtual bool SetCompletionBudgetMicroseconds(UInt64 budget) {
            (void)budget;
            return false;
        }
    };
}

#endif // TASK_API_H
