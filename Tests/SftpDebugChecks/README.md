# Windows 编辑器向 Windows 或 Linux 临时发布的测试

在 Foundation 根目录执行，`$sdk` 为已安装的 ARM64 Windows vcpkg triplet 路径。使用独立目录，验收后核对路径、归属和占用，再移除本次构建产物。

```powershell
$b = Join-Path $PWD (".verify-sftp-" + [guid]::NewGuid())
cmake -S Tests/SftpDebugChecks -B $b -G "Visual Studio 18 2026" -A ARM64 "-DSDK_ROOT=$sdk"
cmake --build $b --config Release --parallel 3
ctest --test-dir $b -C Release --output-on-failure
```

`SshDebugPolicyChecks` 检查两种目标路径、固定启动指令、平台解析、名称限制和隧道写队列。单连接尚未写入 SSH 的数据上限是 8 MiB。超过上限时断开并通知使用方。发送完整的 4 MiB 帧及其 4 字节长度前缀在此范围内。

`SftpDebugChecks` 编译会话、发布、调试与隧道实现。只有该测试目标使用内存文件树、替代路由和模拟的 libssh2 调用。测试不会监听端口、连接主机或启动远程程序。覆盖普通发布与临时发布隔离、非阻塞读写重试、UTF-8 行、回调中取消、发布改名和关闭并发、符号链接、内容被替换、目录有额外条目，以及断开只通知一次。测试样本是目录下的三个字节，退出时由用例删除。

## 临时发布的阶段进度

在驱动 `Foundation::Update` 的线程上，从 `ISftpSession*` 用 `dynamic_cast<ISftpDebugProgressSession*>` 借用扩展。注册 `SetDebugProgress` 后再发起操作，首次回调可能在发起函数返回前发生。调用 `SetDebugProgress({})` 可注销，必须在释放回调捕获的状态前完成。回调允许替换自身、取消启动或关闭会话。关闭和断开会清除观察者，取消后不再报告该启动的进度。

| 阶段 | 触发条件 |
| --- | --- |
| `CacheCheck` | Linux 检查目标父级、启动器缓存目录、槽位和摘要有进展。Windows 跳过此阶段。 |
| `Upload` | 暂存目录创建、缓存借用、本地文件校验或上传向前推进。全命中也进入此阶段，实际传输量以原字节回调为准。 |
| `Verify` | 启动前检查路径、文件属性和内容摘要。 |
| `Launch` | 首次实际请求启动程序的 exec 正在等待响应或已获接受。至多一次，不能据此判定远端程序就绪。立即拒绝则走错误回调。 |
| `Cleanup` | 显式清理或临时发布失败回滚时，检查、归还缓存或删除本局条目有进展。 |

每个阶段第一次进展立即报告，同一阶段的后续报告至少相隔 250 毫秒。等待响应、零字节写、重复轮询、运行中的标准输入输出、平台查询及普通发布均不会产生阶段进度。阶段回调不提供终态。请使用原有操作完成回调处理成功、失败或取消。离线测试在缓存扫描、启动前文件检查、摘要响应、首次 exec、写入及归还缓存等处暂停超过节流间隔，检查停滞、恢复和回调内重入。

## Linux x64 目标

1. 用 `ISftpVerifiedApi::ConnectSftpVerified` 建立连接，每一级跳板和最终目标都要求 Strict。通过 `dynamic_cast<ISftpDebugPlatformSession*>(session)` 借用平台扩展，在 Update 线程调用 `QueryDebugPlatform`。查询期间不接受其他传输、启动或 stdin 输入。返回 false 表示未受理，已受理时回调一次。
2. 在最终目标建立无终端的 SSH 通道，仅请求 `/usr/bin/uname -sm`。标准输出必须为 `Linux x86_64\n` 或 `Linux aarch64\n`，对应 `LinuxAmd64` 和 `LinuxArm64`。其他输出、多余行、非零返回码、超时和断开等失败均报告 `Unknown` 及具体错误。重新查询会清空旧结果。Linux 临时发布仅接受 x64。预检连接和实际上传连接必须各自完成查询。
3. 通过同一 `ISftpSession*` 借用 `ISftpDebugSession`，向新的 `/a/有 空格/gs-play-12345678-1234-1234-1234-123456789abc` 调用 `PublishTemporary`。Linux 的清单只有根目录下的非空 `GameSproutDebugHost`，目录和程序模式为 `0700`。多出的文件、缺少启动器或错误的名称会使请求直接返回 false。创建后逐级 LSTAT 检查，模式不符时回滚并报告 `PermissionDenied`。工作目录所在文件系统须允许执行。
4. 成功后调用 `StartLauncher`，固定无参数请求为 `'/a/有 空格/gs-play-12345678-1234-1234-1234-123456789abc/GameSproutDebugHost'`。由 Hosting 在目标机本地核对游戏包清单、收取缺失内容、装配本局资源并在退出前回收。Foundation 只负责启动器、连接与字节传输，不解析游戏包协议。按下面的停局顺序清理。若包目录仍存在，删除非空目录会失败，Foundation 保留现场并报告清理未确认。

## Linux 启动器输入流

在同一条连接上从 `ISftpSession*` 借用 `ISftpDebugStreamSession*`。该接口只在 Linux 的启动请求被受理后使用。

```cpp
virtual bool WriteLauncher(std::string bytes, std::function<void(bool)> complete) = 0;
```

- 传入 1 至 262144 字节，可含 NUL 和任意二进制值，不追加换行。仅允许一个二进制块在途，按入队顺序与 `SendLauncherLine` 共用启动器 stdin。使用方通过 TaskApi 异步读取文件，回调驱动后续提交，禁止在 Update 线程等待或遍历整个包。
- 未启动、已取消、已退出、Windows 目标、空回调、空块、超限或重复在途会返回 false，不产生回调。返回 true 后始终回调一次。成功只表示整块已写入 SSH 通道，内容确认由 Hosting 回执决定。未完成的块在失败、取消、断开或关闭时回调 false，随后通知启动器退出。
- 操作和回调都属于 Update 线程，回调可能在函数返回前触发。提交方须先登记在途状态。已完成的块在通知前从队列移除，回调可以继续投递、取消或关闭。标准输出沿用有界 UTF-8 行接口。
- 每次向 SSH 通道写入后，在下次写入前给标准输出一次读取机会。写入暂时受阻时保留缓冲区和偏移并尝试读取。读取可能只处理 SSH 的窗口更新，应用层没有字节可读时由路由重试定时器继续驱动待写块。无待写块时只等待正常的网络事件。连续提交仍使用原会话每次驱动的时间、操作次数和字节预算。
- 正常停止先完成应用协议并等待进程退出，再调用 `CleanupTemporary`。不得把取消或通道断开当作游戏包已回收的证明。

## Linux 启动器缓存

工作目录下的 `.gamesprout-cache/sha256/` 两级目录模式为 `0700`。启动器槽位为 `<64 位小写 SHA-256>.0700.0`，内容变化后使用新的摘要。普通 `Publish` 和 Windows 路径不使用缓存。

1. 逐级 LSTAT 确认目录、文件类型与权限，检查大小。通过同一连接在远端执行固定的 `/usr/bin/env LC_ALL=C /usr/bin/sha256sum --check --strict -`。标准输入为摘要、两个 ASCII 空格、绝对路径和 LF。只有标准输出精确匹配 `<路径>: OK\n`，且退出码为零才认可。路径始终通过 stdin 传递。
2. 命中时用禁止覆盖的 SFTP 改名将缓存项借到本局的暂存目录，未命中或已被另一局借走时上传。本地仍计算清单文件的 SHA-256。进度和完成回调只统计真正上传的文件字节，全命中时可为零，借用冲突时预计上传量可能增加。收到明确的 SFTP 错误码 14 或 15 时，详情分别指出磁盘空间或配额问题。通用错误码 4 不能确定磁盘已满。
3. 启动和清理前，重新校验本局文件的类型、权限、大小和远端摘要。检查失败时拒绝启动或清理。归还时只向空缺槽位改名。若槽位已有同模式同大小的文件，仅移除本局验证过的副本。既有异常文件不会被覆盖。改名结果未知时核对详情中的 `cache=`、`entry=`、`staging=` 或 `destination=`。缓存不会自动淘汰旧版本。
4. 目标须支持 GNU sha256sum、普通无覆盖的 SFTP 改名、LSTAT 和同盘移动。应保证工作目录私有，且 SFTP 与 SSH exec 看到同一文件系统。SFTP v3 无法把路径检查、摘要校验和移动变成单个原子操作。应避免由其他程序并发修改临时目录或缓存。

Linux 启动器缓存检查、摘要校验完成、借用成功及本地校验实际推进时，复用上传进度回调，按 250 毫秒间隔节流。字节数可能不变，全命中时允许多次报告 `(0,0)`。等待远端响应或本地读取时不发回调。成功前最后一组进度为 `(N,N)`，完成回调报告相同的 N。进度达到 100% 时仍须等待提交结果。

离线测试覆盖启动器的首次传输、同版本命中、内容变化、缓存竞争和摘要检查，另验证短写、反压、分块二进制与行顺序、连续 500 块写入期间的输出回执、取消、断开和退出时的回调次数。发布进度只统计启动器，实际游戏包的统计由编辑器根据 Hosting 回执计算。

## Windows 同架构目标及通用清理

1. 用 `ISftpVerifiedApi::ConnectSftpVerified` 取得已验证连接，保持目标和每级跳板都为 Strict。在 Update 线程用 `dynamic_cast<ISftpDebugSession*>` 借用该会话的扩展。架构匹配由组包方确认。
2. 用 `PublishTemporary` 发布到新的 `/C:/Users/xxx/有 空格/gs-play-12345678-1234-1234-1234-123456789abc`。末尾允许一个斜杠。包根必须有非空的 `GameSproutDebugHost.exe`，文件内容按清单的 SHA-256 校验。普通 `Publish` 永远不会授予启动或临时清理权限。
3. 在成功回调后调用一次 `StartLauncher`。同一 SSH 会话的独立通道只发送一个无参数、无终端的 exec 请求。请求内容是双引号包围的 Windows 绝对路径。Host 应以自身位置解析资源。调用 `SendLauncherLine` 传入不含换行的 UTF-8 文本。接收端支持 LF 和 CRLF，拒绝残缺、超长和无效的行。
4. 正常停止先按 Host 协议结束进程。若需要取消，可调用 `CancelLauncher`。SSH 通道关闭无法证明远端进程已经退出。等待退出回调后调用 `CleanupTemporary`，再关闭会话。清理前逐级 LSTAT，Windows 回读并校验普通文件的大小及 SHA-256，Linux 使用上文的启动器远端校验。之后按清单逆序归还或移除文件与空目录。
5. `Close` 会尝试回滚尚未清理的临时发布。需要明确清理结果时应在关闭前使用显式清理回调。清理遇到变动文件、链接或未知内容时停止并报告 `CleanupFailed`。显示错误时保留详情中的 LF 分隔字段 `destination=`、`staging=`、`entry=`。出现改名结果未知时两个位置都需要人工核对，不能推定任一路径由本会话拥有。
