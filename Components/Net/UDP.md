# 普通 UDP 和可靠 UDP

[INetApi](../../FoundationApi/INetApi.h) 提供三个 IPv4 入口，与 [TCP](README.md) 共用同一个网络线程。Windows 使用 IOCP，Linux 使用 epoll，macOS 使用 kqueue。使用方可通过完整 Foundation 或 [独立网络静态库](../../StandaloneNet/README.md) 取得接口。实现 `INetApi` 的替身也要实现新增的三个方法。

| 需求 | 启动方式 | 交付单位 |
| --- | --- | --- |
| 与多个地址直接收发 | `LaunchUdper(&socket, localIp, localPort)` | `IUdper::OnReceive(ip, port, data, size)` 一次一个普通数据报，0 至 65507 字节 |
| 主动连接指定服务 | `LaunchReliableUdper(&peer, host, port)` | `IReliableUdper::OnReceive(data, size)` 一次一条有序消息，1 至 65536 字节 |
| 接受连接 | `LaunchReliableUdpServer(&listener, localIp, localPort)` | 每个连接单独分配 `IReliableUdper`，与主动端使用相同收发接口 |
| 按需增加被动会话 | `LaunchReliableUdpServer(&listener, localIp, localPort, Foundation::eReliableUdpSessionPolicy::Dynamic)` | 每次监听单独选择策略，沿用相同的会话工厂和回调 |

普通 UDP 用 `Send(ip, port, data, size)`，本地地址默认为 `0.0.0.0`。本地端口 0 让系统分配端口，可从 `LocalPort()` 读取。绑定和普通 UDP 发往的地址均为数字 IPv4。可靠主动端支持主机名，解析在启动线程同步执行。普通 UDP 绑定通配地址时，系统路由决定发送源地址。

在 Windows 和 Linux 上，可靠 UDP 服务端监听 `0.0.0.0` 时，按每个握手收到的本地目的 IPv4 地址选择回包源地址。来自不同本地地址的连接可共用一个监听端口，握手、消息、重传、保活与关闭均沿用该连接的地址。收包缺少必需的地址信息时丢弃该包，不放宽客户端对远端地址和端口的检查。macOS 的通配监听仍由系统选源，多地址场景需要固定源地址时请绑定具体 IPv4。

## 被动会话策略

通过 `Foundation::INetApi` 选择监听策略。原三参调用和显式 `Fixed` 共享同一个网络实例的 512 个被动会话名额。主动连接不占用这些名额。

```cpp
bool Listen(Foundation::INetApi& net, Foundation::IReliableUdpServer& listener,
            const std::string& address, UInt16 port) {
    return net.LaunchReliableUdpServer(&listener, address, port,
        Foundation::eReliableUdpSessionPolicy::Dynamic);
}
```

- `Dynamic` 在握手确认后按需创建管道和协议状态，不设置被动会话数量上限，也不占用固定名额。每条连接仍需要内存和网络线程处理时间，监听者必须能为它返回独立且地址稳定的回调对象。下方固定池示例由调用方自行限制接收数量。
- 策略随本次监听生效。同一端口重新监听可换用另一种策略。仍存活的会话保留原策略，固定名额在对应管道回收时归还。注销前排队的会话不会交给新工厂。在工厂内注销监听会终止本次尚未绑定的接收。
- 握手名额、待接收队列、每轮派发和消息内存预算对两种策略均有效。确认时固定名额耗尽、建立会话所需资源不足或待接收队列满，本次确认无法建立新会话，已分配的临时管道和协议状态会释放。主动端未能完成握手时由超时触发 `OnConnectFailed`。已建立连接继续工作。
- 四参重载是非虚函数，通过 RTTI 查询可选扩展 `IDynamicReliableUdpServerApi`。现有 `INetApi` 虚函数和监听对象布局保持不变。未知策略或实现不支持动态监听时同步返回 `false`，不绑定、不触发回调、不回退到固定策略。自定义实现只提供原三参接口也可继续使用。直接通过派生类调用时，若同名方法隐藏了重载，可改用 `INetApi&`。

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

## 暂停与恢复

- `Pause()` 和 `Resume()` 只由所属主线程调用，重复调用幂等。暂停仅抑制当前连接的 `OnReceive`。两类 UDP 继续接收、入队和发送，可靠连接继续重组、确认、重传与保活。需要暂停业务发送时，由调用方停止提交 `Send`。继续驱动 `Update()`，连接建立、断开和关闭通知仍会派发。暂停时处理终态会丢弃未交付数据。
- `Resume()` 只解除暂停，不调用用户代码。常规更新轮询时按入队顺序交付已缓存的完整消息，无需新包唤醒。每条连接每轮最多 16 条，UDP 派发共用 1 毫秒时间预算，超出部分留到后续更新。普通 UDP 保留每条数据报的原始来源，网络本身不保证顺序。
- 每次派发前检查暂停状态。在回调内暂停后又恢复，当前回调先返回，剩余消息可在同一轮更新内继续派发。嵌套 `Update()` 不递归派发。保持暂停、关闭连接、销毁目标或停止网络都会中断相应派发。抛出异常时当前消息已消费，归还接收额度后由外层更新传出异常，后续更新可继续处理其余消息。
- 每连接接收队列上限 256 条。实例的 32 MiB 接收预算中，最后一批 16 条最大消息及块头的空间供空队列接收首条消息。已有积压的队列只能在这部分以外继续申请，排空后又可申请首条。分配按积压判断，网络线程无需读取暂停状态。多个空队列同时收到首包时仍共享有限的余量。
- 队列满或预算不足时，普通 UDP 可丢弃新数据报，可靠 UDP 暂缓从协议层取出完整消息，由接收窗口提供背压。已入队消息不会被驱逐，交付或关闭后归还空间。

## 实现与限制

- 普通 UDP 每个数据报单独保存来源地址和内容，零长度数据报也有自己的接收记录。
- 可靠 UDP 每条连接使用一个 [XBuffer](../../Utils/XBuffer.hpp)。网络线程用 `ikcp_peeksize` 确认完整消息和长度，在接收额度充足时预留可写尾部。`ikcp_recv` 直接将分片合并到这段内存，提交后向该连接的接收队列放一条只含长度的 `Received`。主线程通过 `Read` 对每条通知调用一次 `OnReceive`，按该条长度消费，消息边界不变。
- 可靠消息的接收缓冲初始不分配载荷内存。回收前缀仍装不下新消息时，写端尝试将容量翻倍，预留上限为 256 条最大消息共 16 MiB。预留失败时按本次所需容量重试。仅实际消息和固定块头占用接收额度，预留空间不参与交付。
- 读回调占用内存且尾部不足时，完整消息先留在 KCP，网络线程继续服务其他连接。积压消退后，写端在安全时缩减超过 64 KiB 的闲置容量。

[主线程](Udp.cpp) 负责绑定、回调和对象回收。[网络线程](UdpWorker.cpp) 负责握手、消息分片重组、重传和保活。[系统 I/O](UdpIo.cpp) 的收包与发送都在网络线程执行。主线程忙时，已提交的消息和协议仍能推进，尚未调用的 `Send` 和等待派发的 `OnReceive` 会受到影响。

Windows 通配监听向回环地址回包时，Winsock 对尚未建立本地路由的回环别名可能拒绝指定源地址。遇到对应选源错误时，网络线程通过临时 UDP 套接字绑定该本地地址并关联回环对端，关闭临时套接字后仍由原监听套接字指定源地址发包。临时套接字不发送数据，也不改变系统配置。

每个网络实例最多 128 个 UDP 端点。每个监听端点最多 64 条待确认握手和 128 条等待主线程接收的会话，每轮最多取出 16 条待接收会话。每个管道的收发队列各 256 条，实例的收发队列预算各 32 MiB。接收按每条待交付消息的长度加固定块头额度计费，可靠消息沿用相同计费规则。`XBuffer` 的空闲容量、协议窗口、管道和系统缓冲另计。可靠数据报最长 1200 字节，握手限时 5 秒，保活间隔 1 秒，连续 10 秒未收到有效对端数据会断开。当前低延时策略在有丢包时会增加重发流量，业务仍需限制发送速率。

会话用来源地址、端口和双方随机值隔离旧包。握手只验证回程，未提供身份认证、加密或地址迁移。底层协议为内部实现，见 [第三方许可](Kcp/LICENSE)。业务不要直接访问内部协议或依赖其线格式。

## 验证与对照

按 [独立测试工程](README.md#回环复核) 构建和执行 `NetChecks`、`UdpChecks`。[独立实例回归](../../StandaloneNet/Tests/Checks.cpp) 另测双地址通配监听、整实例关闭和对端断开。[UDP 回归](../../Tests/NetChecks/UdpChecks.cpp) 包含普通套接字互通、无新包恢复、分批与时间预算、取消、独立关闭、同端口换监听、共享额度与背压恢复、回调异常和销毁、重复握手、重传和旧包回放。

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
