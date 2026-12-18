# 普通 UDP 和可靠 UDP

[INetApi](../../FoundationApi/INetApi.h) 提供三个 IPv4 入口，与 [TCP](README.md) 共用同一个网络线程。Windows 使用 IOCP，Linux 使用 epoll，macOS 使用 kqueue。使用方可通过完整 Foundation 或 [独立网络静态库](../../StandaloneNet/README.md) 取得接口。实现 `INetApi` 的替身也要实现新增的三个方法。

| 需求 | 启动方式 | 交付单位 |
| --- | --- | --- |
| 与多个地址直接收发 | `LaunchUdper(&socket, localIp, localPort)` | `IUdper::OnReceive(ip, port, data, size)` 一次一个普通数据报，0 至 65507 字节 |
| 主动连接指定服务 | `LaunchReliableUdper(&peer, host, port)` | `IReliableUdper::OnReceive(data, size)` 一次一条有序消息，1 至 65536 字节 |
| 接受连接 | `LaunchReliableUdpServer(&listener, localIp, localPort)` | 每个连接单独分配 `IReliableUdper`，与主动端使用相同收发接口 |

普通 UDP 用 `Send(ip, port, data, size)`，本地地址默认为 `0.0.0.0`。本地端口 0 让系统分配端口，可从 `LocalPort()` 读取。绑定和普通 UDP 发往的地址均为数字 IPv4。可靠主动端支持主机名，解析在启动线程同步执行。普通 UDP 绑定通配地址时，系统路由决定发送源地址。

在 Windows 和 Linux 上，可靠 UDP 服务端监听 `0.0.0.0` 时，按每个握手收到的本地目的 IPv4 地址选择回包源地址。来自不同本地地址的连接可共用一个监听端口，握手、消息、重传、保活与关闭均沿用该连接的地址。收包缺少必需的地址信息时丢弃该包，不放宽客户端对远端地址和端口的检查。macOS 的通配监听仍由系统选源，多地址场景需要固定源地址时请绑定具体 IPv4。

## 每个连接一个对象

下面的池由业务层持有，寿命覆盖旧监听和新监听。连接建立后，回包只调用当前对象的 `Send`。

```cpp
#include "INetApi.h"
#include <array>

struct EchoPeer final : Foundation::IReliableUdper {
    void OnReceive(const void* data, int size) override {
        if (!Send(data, size)) Close();
    }
};

using Pool = std::array<EchoPeer, 64>;
struct Listener final : Foundation::IReliableUdpServer {
    explicit Listener(Pool& pool) : peers(pool) {}
    Pool& peers;
    bool failed = false;

    EchoPeer* OnMallocReliableUdper(const std::string&, UInt16) override {
        for (auto& peer : peers)
            if (!peer._Pipe) return &peer;
        return nullptr;
    }
    void OnError(Foundation::IReliableUdper*) override { failed = true; }
    void OnRelease() override { failed = true; }
};

struct Service {
    Pool peers;
    Listener first{peers}, next{peers};
    bool Start(Foundation::INetApi& net) {
        return net.LaunchReliableUdpServer(&first, "127.0.0.1", 0);
    }
    bool Replace(Foundation::INetApi& net) {
        const auto port = first.LocalPort();
        if (!port) return false;
        first.Release();
        return net.LaunchReliableUdpServer(&next, "127.0.0.1", port);
    }
};
```

- 在初始化 Foundation 或启动独立网络实例并调用 `Update()` 的线程上创建、操作和销毁业务对象。用户持有监听和连接对象，Foundation 持有 `_Accepter` 和 `_Pipe`。请勿缓存代理指针。业务对象析构会解绑，网络线程不调用业务对象。
- 服务端工厂只在更新线程运行。返回空指针或已绑定对象会关闭该次新连接。客户端的 `OnConnected` 表示传输握手完成，可能早于对端业务工厂运行。需要业务准入时，由上层另行确认。
- 同一监听地址和端口共用一个服务端 UDP 套接字。关闭一个连接只终止对应会话。监听的 `Release()` 立即解除接收新连接的职责，已绑定会话仍可双向收发，前一轮排队但尚未派发的连接不能移交给新工厂。切换监听后，正在握手的客户端可能需要重连。
- 同一网络实例可在同地址、同端口立即重新监听。仍有活跃会话时复用原套接字。关闭最后一条连接且没有监听时，在后续更新中回收端口。若回收已经开始但系统尚未释放端口，重新绑定可能失败，待更新后重试。
- 启动返回 `false` 时不要等待异步结果。监听绑定失败会同步调用 `OnError(nullptr)`。显式释放监听不触发 `OnRelease`，监听意外终止时才通知。主动连接受理后，握手超时或在连接通知前取消，会触发一次 `OnConnectFailed`。已通知连接成功的对象以 `OnDisconnected` 结束。普通 UDP 以 `OnClosed` 结束。终态回调前先清空 `_Pipe`。对象析构或整个网络实例退出时本端静默解绑。
- 可靠消息只在 `OnConnected` 后发送。`Send` 返回 `true` 表示已复制入队，仍可能因关闭而丢弃。`false` 表示未受理，可按业务需求限量重试。回调的字节地址只在回调内有效。`Close()` 立即禁止后续发送和接收派发，不等待在途消息。关闭会话或停止整个实例时，网络线程在释放套接字前对已建立的会话尽力发送一次关闭通知。对端继续更新才能派发断开回调。关闭通知可能丢失，最终靠超时清理。
- `Pause()` 暂停本连接的接收派发，`Resume()` 恢复。普通 UDP 暂停或队满时可丢包。可靠连接仍进行确认、重传和保活，接收端信用耗尽后限制发送。长时间不更新会推迟回调，最终可能使发送入队失败。

## 实现与限制

[主线程](Udp.cpp) 负责绑定、回调和对象回收。[网络线程](UdpWorker.cpp) 负责握手、消息分片重组、重传和保活。[系统 I/O](UdpIo.cpp) 的收包与发送都在网络线程执行。主线程忙时，已提交的消息和协议仍能推进，尚未调用的 `Send` 和等待派发的 `OnReceive` 会受到影响。

每个网络实例最多 128 个 UDP 套接字、512 个被动会话。每个监听最多 64 条待确认握手。每个管道的收发队列各 256 条，实例的收发消息块预算各 32 MiB，协议窗口和系统缓冲另计。可靠数据报最长 1200 字节，握手限时 5 秒，保活间隔 1 秒，连续 10 秒未收到有效对端数据会断开。当前低延时策略在有丢包时会增加重发流量，业务仍需限制发送速率。

会话用来源地址、端口和双方随机值隔离旧包。握手只验证回程，未提供身份认证、加密或地址迁移。底层协议为内部实现，见 [第三方许可](Kcp/LICENSE)。业务不要直接访问内部协议或依赖其线格式。

## 验证与对照

按 [独立测试工程](README.md#回环复核) 构建和执行 `NetChecks`、`UdpChecks`。[独立实例回归](../../StandaloneNet/Tests/Checks.cpp) 另测双地址通配监听、整实例关闭和对端断开。[UDP 回归](../../Tests/NetChecks/UdpChecks.cpp) 包含普通套接字互通、取消、独立关闭、同端口换监听、背压恢复、回调中销毁、重复握手、重传和旧包回放。

[TransportBench](../../Tests/NetChecks/TransportBench.cpp) 需单独构建。示例在两个终端运行，启动服务后依次执行三次客户端。示例令牌仅用于本机，跨机请另选随机 32 位十六进制值并在服务端时长后附加允许的客户端出口 IPv4。监听基准端口同时用于 TCP 和可靠 UDP，下一端口用于普通 UDP。

```sh
cmake --build build/net-checks --config Release --target TransportBench
cd build/net-checks
./TransportBench server 127.0.0.1 50470 0123456789abcdef0123456789abcdef 90
```

```sh
cd build/net-checks
for mode in udp reliable tcp; do
  ./TransportBench client 127.0.0.1 50470 0123456789abcdef0123456789abcdef 22 "$mode" 60 0 128
done
```

客户端最后三项依次为每秒消息数、每 250 毫秒内逻辑线程忙等的毫秒数、单条消息总字节数。设为 `60 100 128` 可模拟逻辑线程周期性繁忙。单独统计未提交、唯一回显、重复、乱序、实际发送到回调延时、计划发送到回调延时及提交滞后。发送结束后最多再等 2 秒。普通 UDP 缺失率统计完整往返，无法据此确定单向的丢包率。连接失败没有可比较的可靠消息样本。

Linux 测试程序用[本进程套接字计数](../../Tests/NetChecks/LinuxBenchTraffic.cpp)估算双向流量，将客户端和服务端的 `ipv4_tx_est` 相加。UDP 计成功发送的协议数据报并每包加 28 字节，TCP 读取关闭前的 `TCP_INFO` 并每段加 40 字节。该估算不含 TCP 选项、链路头、隧道开销及统计后的关闭包，分段卸载也可能改变实际线上字节数。
