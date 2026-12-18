# TCP 网络线程与回调时序

适用范围为 [INetApi](../../FoundationApi/INetApi.h) 的 TCP 连接和监听。三个后端共用连接状态、请求队列、事件队列和主线程派发逻辑。上层负责消息边界、业务确认和重试。共用网络线程的 [普通 UDP 和可靠 UDP](UDP.md) 另有消息边界、监听切换和回环复核说明。

需要单独使用网络时可链接 [Foundation::StandaloneNet](../../StandaloneNet/README.md)，用 `Start()` 和 `Update()` 驱动同一套网络后端。

## 线程与所有权

- 主线程指初始化 Foundation 或启动独立网络实例并驱动 `Update()` 的线程。调用方在该线程创建、使用、释放 `ITcpSession` 和 `ITcpServer`。启动校验、地址解析、绑定等可同步失败，调用方必须检查返回值。异步事件只在主线程更新时派发。
- 一个独立网络线程同时处理收、发、连接和关闭。Windows 使用 IOCP，Linux 使用 epoll，macOS 使用 kqueue。网络线程不调用用户对象，不等待主线程执行回调。
- 每个方向各有一条单生产者单消费者队列。主线程写请求、网络线程读请求，网络线程写事件、主线程读事件。每条队列的读写角色固定。主线程需要跨帧续读时，在本线程记下进度，禁止向网络事件队列回填。
- 连接、监听及其派生事件必须能区分不同生命周期。用连接标识关联未绑定的被动连接，派发时验证目标仍有效。关闭后迟到的命令和事件不得作用于复用同一地址、句柄或 Session 的新连接。
- 消息块由发送方明确移交给接收方。入队失败由发送方回收，已提交给系统的内存保留至操作完成或取消完成。禁止智能指针及等价的自动持有包装。
- 执行回调时不持有网络传输锁或注册表锁。Session 自身的[递归派发锁](../../FoundationApi/INetApi.h#L166) 只保护当前派发。返回后不能假设目标仍存活，销毁派生对象前先停止可能访问它的其他生产者。

[主线程派发](Net.cpp#L298) 使用 [Session 派发句柄](../../FoundationApi/TcpSessionDispatch.h) 验证目标。回调中再次驱动更新不会递归派发网络事件。[Windows 网络循环](Windows/Net.cpp#L84) 处理异步 I/O 完成通知。[Linux 和 macOS 网络循环](Posix/Net.cpp#L239) 独占读写事件的注册、更新和注销，分别通过 [eventfd](Linux/Net.cpp#L26) 和 [EVFILT_USER](MacOS/Net.cpp#L37) 由主线程唤醒。

## 收发与关闭

1. 同一连接按提交顺序发送。部分写入只推进实际发送的字节数，剩余部分排在后续数据前。`Send(..., false)` 暂存到下一次立即发送。即使立即发送，返回也不代表对端已收到。
2. 同一连接按顺序交付收到的字节。一次 `OnReceive` 可能包含半条或多条消息。数据指针只在当前回调内有效。返回值为已消费的字节数，返回 0 保留未消费部分并等待新数据，越界返回按错误关闭。跨帧续读不能让断开越过尚可消费的数据。
3. **本地 `Close()` 立即生效。** 返回前标记逻辑关闭，之后的 `Send` 无效，重复关闭无效，尚未开始的接收回调停止。允许在 `OnConnected` 或 `OnReceive` 中关闭，当前回调正常返回，终态不在 `Close()` 内重入。
4. 网络线程处理关闭时立即关闭套接字，可丢弃未发送完的数据。无需排空发送队列、等待对端回复或保证最后一包送达。等待系统归还异步 I/O 引用的内存只为安全回收。
5. **对端 EOF 与本地主动关闭分开处理。** 仅对端结束发送时，先派发已读到的有效字节，再派发断开。收到 EOF 不能撤销排在它前面的连接事件，也不能把未收齐的数据当作完整消息。
6. 队列和缓冲要有上限，控制事件要有预留容量。收端可暂停投递并在有空间时恢复。发送溢出且接口无法向上层返回失败时，关闭该连接，禁止静默跳过一段字节后继续发送。

[有界 SpscQueue](../../Utils/SafeQueue.hpp#L139) 的 `TryPush` 可为控制消息留位。默认可扩容版本不能当作同一实现使用。[XBuffer](../../Utils/XBuffer.hpp) 的读写职责必须固定。使用裸数据地址或推进读指针时由当前持有方独占，回调或异步写仍引用数据时禁止清空、扩容搬移或回收该块。参见 [Send 与 Close](Tcper.cpp#L45)、[Windows 异步回收](Windows/Tcper.cpp#L93) 和 [POSIX 回收](Posix/Net.cpp#L192)。

Linux 和 macOS 的[读取循环](Posix/Net.cpp#L127) 在挂断时先尝试读取，包括写侧先报 EOF 的情况。每轮限量处理，接收空间耗尽时暂停读事件，主线程归还空间后唤醒网络线程继续读取。暂停读期间仍须处理关闭命令。发送队列从空变为非空时开启写事件，排空后关闭写事件。

## 每条连接的可见顺序

以下顺序适用于已受理的连接，且目标存活、主线程继续更新、Foundation 尚未退出。是否已向调用方派发连接成功事件决定终态。启动直接返回 `false` 时可能已同步报错，不要等待后续异步回调。

| 场景 | 调用方观察到的顺序 |
| --- | --- |
| 主动连接未通知成功就失败，或主线程在通知成功前关闭 | 仅一次 `OnConnectFailed` |
| 已通知成功后正常收发，对端断开 | `OnConnected → OnReceive（零或多次）→ OnDisconnected` |
| 被动连接已就绪，主线程尚未处理 Accept，对端就断开 | `OnMallocTcpSession → OnConnected → OnDisconnected`。若已收到字节，在连接与断开之间交付 |
| 断开已入队，主线程又调用一次或多次 `Close` | 立即抑制后续收发，已连接的 Session 只收到一次 `OnDisconnected` |
| 派发 Accept 前监听已释放，或未取得可绑定的 Session | 回收该连接。监听失效时不调用分配接口，未绑定时无 Session 回调 |
| Session 已销毁，或 Foundation 开始退出 | 解除关联并回收，不再向已失效的目标回调 |

被动连接的事件可先于 Session 创建。网络线程依次记录就绪、数据和断开。主线程在就绪事件中查验监听、分配并绑定 Session，后续事件按同一连接标识派发。即使此时对端已离开，也不能因事件入队时没有 Session 而漏发断开。已关闭连接的发送请求由网络线程丢弃并回收。

同一连接只能进入一次终态。派发前清除旧关联和 `_Pipe`，回调可释放对象或发起新连接。关闭监听时使排队中的旧监听事件失效。退出时停止接收新请求，停止生产并等待网络线程退出，再回收队列和相关资源。参见 [Ready 与 Terminal](Net.cpp#L188) 和 [退出顺序](Net.cpp#L62)。

## 回环复核

从 Foundation 目录运行[独立测试工程](../../Tests/NetChecks/CMakeLists.txt)。它只依赖 C++20、系统套接字和 Foundation 基础工具。每个平台会从[运行时源码清单](Sources.cmake)选择实际后端。使用独立构建目录，结束后仅清理此次创建的目录。

```sh
cmake -S Tests/NetChecks -B build/net-checks -DCMAKE_BUILD_TYPE=Release
cmake --build build/net-checks --config Release
ctest --test-dir build/net-checks -C Release --output-on-failure
```

所有连接只使用 `127.0.0.1` 和临时端口。对端结束发送用 `shutdown(SHUT_WR)` 或 Windows 的 `shutdown(SD_SEND)`。测试接收顺序时先检查实际字节，不以本地关闭推断对端已收到全部数据。

- [提前断开](../../Tests/NetChecks/Checks.cpp#L402) 等待网络线程按序产出就绪、可选首包和断开，随后才让主线程绑定 Session。覆盖无数据、带首包、连接回调内关闭或销毁、释放监听和拒绝分配。
- [关闭与取消](../../Tests/NetChecks/Checks.cpp#L337) 覆盖断开已排队、回调中关闭后再发送、通知成功前取消和回调销毁。[跨帧续读](../../Tests/NetChecks/Checks.cpp#L446) 强制分片并在回调中嵌套更新，验证断开不会越过可消费的数据。
- [接收和发送背压](../../Tests/NetChecks/Checks.cpp#L508) 将接收空间限制到一个数据块，验证暂停时仍可发送、恢复或关闭。另用慢读端验证本地关闭不等待发送排空。
- [重连](../../Tests/NetChecks/Checks.cpp#L489) 和 [退出](../../Tests/NetChecks/Checks.cpp#L592) 核对旧事件隔离、解绑和资源归还。动态库集成检查另见 [Windows](../../Tests/WindowsNetChecks/DllChecks.cpp#L59) 和 [macOS](../../Tests/MacPlatform.cpp#L62)。
