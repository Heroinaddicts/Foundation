# 独立网络实例

工具和测试程序可以只创建 [StandaloneNet](include/Foundation/StandaloneNet.h)，取得与完整 Foundation 相同的 [INetApi](../FoundationApi/INetApi.h)。每个成功启动的对象拥有自己的网络线程、队列、套接字和连接。启动或关闭一个实例不改变其他实例，也不注册全局 Foundation。

## 接入

在使用方 CMake 目标旁引入 [StandaloneNet.cmake](StandaloneNet.cmake)。下例假设使用方目录与 Foundation 同级。

```cmake
include("../Foundation/StandaloneNet/StandaloneNet.cmake")
target_link_libraries(MyTool PRIVATE Foundation::StandaloneNet)
```

静态目标要求 C++20，可与完整 Foundation 在同一构建树中使用。它编译 [Net 的公共源清单](../Components/Net/Sources.cmake) 和[线程、系统基础实现](../Utils/ThreadRuntime.cpp)。Windows 使用 Winsock 与 IOCP，Linux 使用 epoll，macOS 使用 kqueue。独立构建只需要编译工具链和目标平台系统库，无需运行完整服务、安装协议库或配置第三方依赖目录。

下面的回显端把会话保存在固定容器里。调用方在同一线程创建对象，检查 `Start()`，定期调用 `Update()`，退出时先停网络再销毁回调对象。

```cpp
#include <Foundation/StandaloneNet.h>
#include <array>

struct Echo final : Foundation::IReliableUdper {
    void OnReceive(const void* data, int size) override {
        if (!Send(data, size)) Close();
    }
};

struct Listener final : Foundation::IReliableUdpServer {
    std::array<Echo, 8> peers;
    bool failed = false;
    Echo* OnMallocReliableUdper(const std::string&, UInt16) override {
        for (Echo& peer : peers)
            if (!peer._Pipe) return &peer;
        return nullptr;
    }
    void OnError(Foundation::IReliableUdper*) override { failed = true; }
    void OnRelease() override { failed = true; }
};

struct Endpoint {
    Listener listener;
    Foundation::StandaloneNet network;

    bool Start() {
        if (!network.Start()) return false;
        listener.failed = false;
        if (network.Api()->LaunchReliableUdpServer(&listener, "127.0.0.1", 0)) return true;
        network.Close();
        return false;
    }
    UInt16 Port() const { return listener.LocalPort(); }
    bool Update() {
        network.Update();
        return network.Api() && !listener.failed;
    }
    void Stop() { network.Close(); }
};
```

另一个实例用 `Api()->LaunchReliableUdper(&peer, "127.0.0.1", endpoint.Port())` 连接。两个实例都要驱动更新。主动端在 `OnConnected` 后才可发送，每条可靠消息为 1 到 65536 字节。发送返回成功表示已经复制入队，队列满时整条拒绝。示例在背压时选择断开，调用方也可以自行限量重试。

三参监听默认使用实例共享的 512 个固定名额。需要按需增加会话时，调用
`network.Api()->LaunchReliableUdpServer(&listener, ip, port, Foundation::eReliableUdpSessionPolicy::Dynamic)`。
该监听不占用固定名额。调用方也应按需分配地址稳定的回调对象，示例中的固定数组只能同时接收 8 个。详见 [被动会话策略](../Components/Net/UDP.md#被动会话策略)。

## 所有权与停止

- `Start()` 成功后重复调用保留当前实例。未启动、启动失败或已关闭时 `Api()` 为空，`Update()` 和 `Close()` 可安全重复调用。失败后可重新启动。返回的接口由实例持有，调用方不能删除或跨关闭保存。
- 成功启动的线程负责所有接口调用、回调对象和实例的销毁。地址解析和绑定可能同步失败，检查 `Launch*` 的返回值，监听绑定失败可当场回调 `OnError(nullptr)`。异步事件由所属线程的 `Update()` 派发。派发中的嵌套更新会被忽略。TCP 和可靠 UDP 的 `OnReceive` 直接借用连接的 `XBuffer`，可靠 UDP 每次交付一条完整消息。普通 UDP 独立保留每个数据报及其来源。三类接收地址都只在当前回调期间有效。
- 原生 TCP、普通 UDP 和可靠 UDP 都只在所属线程调用 `Pause()` 和 `Resume()`，重复调用幂等。`Pause()` 仅暂停当前连接的 `OnReceive`，继续驱动更新以处理收发和终态。`Resume()` 不调用用户代码。可交付的积压由常规更新按预算处理，无需新包。暂停时处理终态会丢弃积压。详见 [TCP 暂停与恢复](../Components/Net/README.md#暂停与恢复) 和 [UDP 暂停与恢复](../Components/Net/UDP.md#暂停与恢复)。
- 只停监听用 `Release()`，已接收的会话继续工作。只停某条连接用会话的 `Close()`，继续更新以接收本端终态。整个实例停止时可直接调用 `network.Close()` 或在所属线程析构，无需先排空队列。实例立即拒绝后续发送并静默解绑，本端不会补发终态回调。
- 回调内关闭实例立即使 `Api()` 为空，当前回调返回后由最外层 `Update()` 等待网络线程退出并释放资源。等这次派发返回后再复用原回调对象和端口。回调之外的关闭会在返回前完成停机和回收。
- 可靠 UDP 正常关闭时对已建立连接尽力发送一次关闭通知，不等待确认，不保证排队数据送达。对端仍要调用 `Update()`，通知丢失时由超时清理。需要确保对端处理了最后一条消息时，调用方应在发起关闭前完成确认。

详见 [TCP 回调时序](../Components/Net/README.md) 和 [UDP 契约](../Components/Net/UDP.md)。

## 独立验证

在 Foundation 根目录执行以下命令。Visual Studio 生成器可在配置行指定 `-A ARM64`。Linux x64 交叉构建可传入对应的 CMake 工具链文件，在目标系统运行测试。

```sh
cmake -S StandaloneNet -B build/standalone-net -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build/standalone-net --config Release
ctest --test-dir build/standalone-net -C Release --output-on-failure
```

[公共入口测试](Tests/Checks.cpp) 覆盖多实例、端口占用、失败后重开、析构解绑、TCP 和普通 UDP 回环、可靠消息边界和顺序、回调中关闭及对端断开。Windows 和 Linux 另测通配监听下两个本地目的地址同时收发，Linux 还在测试进程内限制可用文件描述符来验证系统启动失败和恢复。

[被动会话测试](Tests/SessionChecks.cpp) 使用一个服务端实例和十个客户端实例，分批完成握手并保持连接，验证单监听 513 条会话、多监听动态与固定名额隔离、替换监听、断开重入、背压和失败回收。测试需要足够的本地 UDP 端口和文件描述符。可用 `ctest --test-dir build/standalone-net -C Release -R "^ReliableUdpSessionChecks$" -V` 单独复测。
