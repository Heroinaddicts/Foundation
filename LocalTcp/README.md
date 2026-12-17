# 有序 TCP 帧通道

默认的 `Listen` 和 `Connect` 只绑定和连接 `127.0.0.1`。跨机器联调须由宿主明确调用 IPv4 直连接口。独立静态目标只依赖 C++20 和系统套接字。无需启动 Foundation 的模块更新循环，通道也不会创建线程或调用业务回调。

## 接入

在宿主的 CMake 中让 `FOUNDATION_ROOT` 指向 Foundation 目录，把下例的 `Host` 替换成已创建的目标。Windows 系统库由静态目标传递。

```cmake
include("${FOUNDATION_ROOT}/LocalTcp/LocalTcp.cmake")
target_link_libraries(Host PRIVATE Foundation::LocalTcp)
```

包含 [Foundation/LocalTcp.h](include/Foundation/LocalTcp.h)。每个 `Foundation::LocalTcp` 实例从创建到销毁都由同一个线程操作。每轮先调用 `Pump()`，再用 `while (channel.Poll(event))` 取出已有事件。单独调用 `Poll` 不推进网络收发。

1. 服务端调用 `Listen(port, maxPeers)`，最大连接数允许 1 到 32，默认 32。传端口 0 可由系统分配，用 `Port()` 读取实际端口。超过容量的连接会被关闭。
2. 客户端调用 `Connect(port)`。返回 false 时读取 `LastError()`。返回 true 后等待 `Connected`，异步连接失败会直接收到带错误的 `Disconnected`。
3. 使用本端事件给出的非零 `Peer` 调用 `Send(peer, bytes)`。它只在当前实例中标识一次连接，两端的编号互不关联。入队成功后可释放输入。发送需要继续调用 `Pump()`，成功入队不承诺对端已收到。
4. 每个 `Frame` 事件拥有一个完整的 `std::vector<std::uint8_t>`，同一连接的帧按发送顺序到达。下一次成功的 `Poll` 会覆盖传入的事件对象。要延后处理请先移走 `Data`。
5. `Disconnected` 使该连接编号失效。正常关闭时 `Error` 为空，截断或套接字错误时含原因。客户端可重新 `Connect`，成功后使用新编号。通道不自动重试或重放旧消息。主动 `Disconnect(peer)` 也产生断开事件。调用 `Close()` 则丢弃所有待发数据和事件，释放连接和监听端口。

## 指定 IPv4 直连

服务端可以指定本机网卡的 IPv4 地址，也可以显式传入 `"0.0.0.0"` 监听所有本地 IPv4 接口。后者可能允许其他机器连接。只需本机通信时使用 `Listen`。客户端必须指定可达的服务端单播地址。下例监听所有 IPv4 接口，并通过回环地址连接。

    Foundation::LocalTcp server;
    Foundation::LocalTcp client;
    if (!server.ListenDirect("0.0.0.0", 0, 2)) return false;
    if (!client.ConnectDirect("127.0.0.1", server.Port())) return false;

- ListenDirect(numericIpv4, port, maxPeers) 只绑定指定地址。绑定失败直接报告错误，不切换到全网卡监听。端口 0 让系统分配，最大连接数为 1 到 32。ConnectDirect(numericIpv4, port) 要求非零端口。
- 只有 `ListenDirect` 接受完整字面量 `"0.0.0.0"`，`ConnectDirect` 始终拒绝它。其余地址须为四段点分十进制数字，不解析域名，不接受空白、前导零、嵌入的空字符、IPv6、首段为 0、组播或保留地址。有限广播和末段为 255 的常用广播地址均拒绝。通道不推测网络掩码，宿主须选择实际单播地址。
- Linux 的 `ListenDirect` 对指定单播地址和通配地址都在绑定前设置 `SO_REUSEADDR`，包括显式指定的 `127.0.0.1`。前后两次监听都启用了此选项时，服务端主动关闭后可在旧连接处于 `TIME_WAIT` 期间重绑原端口。仍在监听的相同端点不能共享，不启用 `SO_REUSEPORT`。旧进程未启用该选项、设置失败或端口仍被占用时，应检查返回值和 `LastError()`。普通 `Listen` 和其他平台的端口复用策略保持原样。
- 两端使用非阻塞 TCP 并启用 TCP_NODELAY。收发预算、帧大小、错误、连接编号及断开语义与回环通道一致。监听成功后由宿主继续 Pump 和 Poll，未收到 Connected 前不能提交数据。
- 直连传输为明文，通道不做身份认证、密钥交换或防火墙修改。仅用于受信任的测试网络。宿主负责准入与业务校验。旧的 Listen 仍拒绝来源不是 127.0.0.1 的连接。

## 帧边界与背压

- 应用直接交付 0 到 4 MiB 的有效载荷。通道在线路上添加一个大端 32 位无符号长度字段，接收时剥离。长度不含字段自身。超过上限的来帧在分配载荷前触发断开。
- 每连接待发队列同时限制为 256 帧和 8 MiB 载荷，部分发出的帧在彻底发完前仍占用整帧额度。返回 false 且 `LastError()` 为 `send queue full` 时，保留当前帧，先推进收发再按原顺序重试。避免在调用处立即循环重发。
- 每实例最多保留 512 个待取事件和 8 MiB 已完成的接收载荷。每个活动连接都为断开事件保留一个槽位，另可暂存一个未收完的帧。接收达到限额时暂停读取，宿主取出事件后再通过 `Pump()` 继续读取。
- 每轮每个连接在各方向最多处理 256 KiB，循环最多 64 次。单个大帧会分多轮完成。忙连接耗尽事件额度后，下一轮优先服务后续连接。

## Windows ARM64 独立复测

从 Foundation 目录执行。使用空的隔离构建目录，复测后核对路径和占用情况并清理该目录。

```powershell
$build = Join-Path $PWD ("LocalTcp/.verify-" + [guid]::NewGuid())
cmake -S LocalTcp -B $build -G "Visual Studio 18 2026" -A ARM64 -DBUILD_TESTING=ON
cmake --build $build --config Release --parallel 3
ctest --test-dir $build -C Release --output-on-failure
```

[独立检查](Tests/LocalTcpChecks.cpp)覆盖显式通配监听与回环往返、拒绝通配目的地址、指定不可用地址时不回退、双客户端直连、连接限额、回到本机模式、隐藏子进程往返、半包与粘包、截断和超长帧、发送和接收队列饱和、断线重连、32 路并发与超限连接。不可用地址用例要求测试主机未分配 `192.0.2.1` 且禁止绑定非本机地址。

Linux 额外覆盖 `0.0.0.0` 与 `127.0.0.1` 两种直连地址的四种重启组合。服务端主动关闭，客户端收到正常断开后，下一实例立即绑定原端口并收帧。重启前后均验证活跃监听不可共享。
