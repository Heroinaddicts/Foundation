# 独立任务实例

[StandaloneTask](include/Foundation/StandaloneTask.h) 提供与完整 Foundation 共用的
[ITaskApi](../FoundationApi/ITaskApi.h)。每个实例独立持有工作线程、任务队列和
Owner，可单独链接，也可与 [StandaloneNet](../StandaloneNet/README.md) 同时使用。
只需 C++20 和目标平台的线程支持。

## 接入

下例假设使用方目录与 Foundation 同级。

```cmake
include("../Foundation/StandaloneTask/StandaloneTask.cmake")
target_link_libraries(MyTool PRIVATE Foundation::StandaloneTask)
```

```cpp
#include <Foundation/StandaloneTask.h>

struct Worker {
    Foundation::StandaloneTask tasks;
    UInt64 owner = Foundation::InvalidTaskOwnerId;

    bool Start() {
        if (!tasks.Start()) return false;
        if (owner == Foundation::InvalidTaskOwnerId)
            owner = tasks.Api()->RegisterTaskOwner();
        if (owner != Foundation::InvalidTaskOwnerId) return true;
        tasks.Close();
        return false;
    }

    bool Submit(Foundation::fTask work, Foundation::fTaskCompleted completed) {
        auto* api = tasks.Api();
        return api && api->SubmitTask({owner}, work, completed).Accepted();
    }

    void Update() { tasks.Update(); }

    void Stop() {
        if (auto* api = tasks.Api()) api->UnregisterTaskOwner(owner);
        owner = Foundation::InvalidTaskOwnerId;
        tasks.Close();
    }
};
```

调用方提供 `work` 和 `completed`，在事件循环中定期调用 `Update()`，退出时调用
`Stop()`。完整的批量文件读取、失败处理和
回调示例见 [CheckFiles](Tests/Checks.cpp)。

## 所有权与取消

- 启动线程负责实例、借用接口、组装任务组、更新和销毁。重复启动保留当前实例。
  启动失败返回 `false`，没有残留工作线程，可重试。启动前和关闭后 `Api()`
  为空。不要删除接口或跨关闭保存接口、任务编号和 Owner 编号。
- 工作线程只执行任务体。按值捕获输入，在耗时操作之间检查
  `ITaskContext::IsCancellationRequested()`。任务返回的布尔值决定成功与否，
  错误码由调用方定义。任务体抛出异常按失败处理，错误码为 `-1`。
- `SetOwned()` 成功后由任务系统回收上下文，失败时仍由调用方负责。
  单项回调可移出结果，不能把上下文指针留到回调之后。
  Owner 仅控制回调有效期，不能保护工作线程捕获的外部对象。
- 每批调用 `CreateTaskGroup()`，逐项检查 `AddTask()` 和
  `SetTasksAllCompletedCallback()`，最后调用 `Start({owner})`。
  创建失败返回空指针。整组提交失败时没有任务入队，可修正后重试。
  启动成功后不再访问组指针，未启动的组在实例关闭时回收。
- `Update()` 按完成预算派发单项回调，非空组的汇总紧随其最后一项。普通完成项和
  空组汇总都在等待时，按各自队列顺序交替取出。即使一个回调用完整轮预算，
  下一轮也会优先处理另一队列。只有一类待处理时连续派发该类。
  嵌套更新会被忽略。预算默认 1000 微秒，单次回调不会被抢占。
  汇总统计任务体的结果，调用方需自行检查结果移交或后续处理是否成功。
- `CancelTask()` 请求协作取消，已完成的任务仍可能报告成功。
  `UnregisterTaskOwner()` 非阻塞地拒绝该 Owner 的新任务、请求取消并抑制后续回调。
  在最后一项回调内注销也会抑制汇总回调。仍在使用实例时继续更新以回收结果。
- `Close()` 立即使借用接口失效，取消剩余工作并静默回收，重复关闭安全。
  回调内关闭时，当前回调可正常返回，外层更新负责等待工作线程退出并回收。
  其他情况下关闭会等到工作线程退出，不能强制中断阻塞中的系统调用。
  工作线程不得等待所属线程派发回调。实例析构会调用 `Close()`。

## 独立验证

在 Foundation 目录执行。下面的构建目录仅用于本次验证，使用完后清理。

```sh
cmake -S StandaloneTask -B build/standalone-task -DBUILD_TESTING=ON
cmake --build build/standalone-task --config Release --parallel 2
ctest --test-dir build/standalone-task -C Release --output-on-failure
```

[启动测试](Tests/Startup.cpp) 独立注入分配失败。
[集成测试](Tests/Checks.cpp) 覆盖网络与任务实例并存、多文件读回、取消、回调和关闭。
共享调度器另有 [线程启动与回调预算测试](../Tests/SafeThreadChecks/CMakeLists.txt)。
