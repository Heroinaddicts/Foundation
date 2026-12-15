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

## Linux x64 目标

1. 用 `ISftpVerifiedApi::ConnectSftpVerified` 建立连接，每一级跳板和最终目标都要求 Strict。通过 `dynamic_cast<ISftpDebugPlatformSession*>(session)` 借用平台扩展，在 Update 线程调用 `QueryDebugPlatform`。查询期间不接受其他传输、启动或 stdin 输入。返回 false 表示未受理，已受理时回调一次。
2. 在最终目标建立无终端的 SSH 通道，仅请求 `/usr/bin/uname -sm`。标准输出必须为 `Linux x86_64\n` 或 `Linux aarch64\n`，对应 `LinuxAmd64` 和 `LinuxArm64`。其他输出、多余行、非零返回码、超时和断开等失败均报告 `Unknown` 及具体错误。重新查询会清空旧结果。Linux 临时发布仅接受 x64。预检连接和实际上传连接必须各自完成查询。
3. 通过同一 `ISftpSession*` 借用 `ISftpDebugSession`，向新的 `/a/有 空格/gs-play-12345678-1234-1234-1234-123456789abc` 调用 `PublishTemporary`。清单中必须包含非空的 `GameSproutDebugHost` 和 `Package/GameSproutServer`。两个程序和所有新目录用 `0700`，其余文件用 `0600`。创建后按路径逐级 LSTAT 复核类型和权限，模式不符时回滚并报告 `PermissionDenied`。目标目录所在文件系统须允许执行。
4. 成功后调用 `StartLauncher`，请求文本为 `'/a/有 空格/gs-play-12345678-1234-1234-1234-123456789abc/GameSproutDebugHost'`，包含单引号。不会设置工作目录或传递参数，Host 应从自身所在目录找到 Package。按下文第 4、5 步停止和清理。

## Linux 单局缓存

工作目录下的 `.gamesprout-cache/sha256/` 长期保留两级 `0700` 目录。缓存项命名为 `<64 位小写 SHA-256>.<0700 或 0600>.<同内容同权限从 0 起的序号>`。相同内容的多个文件各自独占槽位，不建立硬链接。普通 `Publish` 和 Windows 路径不使用缓存。

1. 逐级 LSTAT 确认目录、文件类型与权限，检查大小。通过同一连接在远端执行固定的 `/usr/bin/env LC_ALL=C /usr/bin/sha256sum --check --strict -`。每条标准输入为摘要、两个 ASCII 空格、绝对路径和 LF。每批最多 64 条、65,536 字节。只有标准输出按顺序精确匹配每条 `<路径>: OK\n`，且退出码为零才认可。路径始终通过 stdin 传递。失败的多项批次独立重验，避免重传同批的其他有效内容。
2. 命中时用禁止覆盖的 SFTP 改名将缓存项借到本局的暂存目录，未命中或已被另一局借走时上传。本地仍计算清单文件的 SHA-256。进度和完成回调只统计真正上传的文件字节，全命中时可为零，借用冲突时预计上传量可能增加。收到明确的 SFTP 错误码 14 或 15 时，详情分别指出磁盘空间或配额问题。通用错误码 4 不能确定磁盘已满。
3. 启动和清理前，重新校验本局文件的类型、权限、大小和远端摘要。检查失败时拒绝启动或清理。归还时只向空缺槽位改名。若槽位已有同模式同大小的文件，仅移除本局验证过的副本。既有异常文件不会被覆盖。改名结果未知时核对详情中的 `cache=`、`entry=`、`staging=` 或 `destination=`。缓存不会自动淘汰旧版本。
4. 目标须支持 GNU sha256sum、普通无覆盖的 SFTP 改名、LSTAT 和同盘移动。应保证工作目录私有，且 SFTP 与 SSH exec 看到同一文件系统。SFTP v3 无法把路径检查、摘要校验和移动变成单个原子操作。应避免由其他程序并发修改临时目录或缓存。

Linux 缓存扫描、批量校验完成、借用成功及本地校验实际推进时，复用上传进度回调，按 250 毫秒间隔节流。字节数可能不变，全命中时允许多次报告 `(0,0)`。等待远端响应或本地读取时不发回调。成功前最后一组进度为 `(N,N)`，完成回调报告相同的 N。进度达到 100% 时仍须等待提交结果。

离线验证用四个 3 字节文件检查三次发布，首轮上传 12 字节，复用时上传 0 字节，变更一个文件后上传 3 字节。三轮均不通过 SFTP 回读 Linux 包内容。另有 69 文件分批、重复摘要、同大小篡改、权限丢失、缓存竞争、取消和空间错误用例。进度测试会在扫描、摘要响应和借用改名处暂停超过节流间隔，检查等待期间没有进度回调，恢复后能报告实际进展，并检查 Windows 的末次进度去重。

## Windows 同架构目标及通用清理

1. 用 `ISftpVerifiedApi::ConnectSftpVerified` 取得已验证连接，保持目标和每级跳板都为 Strict。在 Update 线程用 `dynamic_cast<ISftpDebugSession*>` 借用该会话的扩展。架构匹配由组包方确认。
2. 用 `PublishTemporary` 发布到新的 `/C:/Users/xxx/有 空格/gs-play-12345678-1234-1234-1234-123456789abc`。末尾允许一个斜杠。包根必须有非空的 `GameSproutDebugHost.exe`，文件内容按清单的 SHA-256 校验。普通 `Publish` 永远不会授予启动或临时清理权限。
3. 在成功回调后调用一次 `StartLauncher`。同一 SSH 会话的独立通道只发送一个无参数、无终端的 exec 请求。请求内容是双引号包围的 Windows 绝对路径。Host 应以自身位置解析资源。调用 `SendLauncherLine` 传入不含换行的 UTF-8 文本。接收端支持 LF 和 CRLF，拒绝残缺、超长和无效的行。
4. 正常停止先按 Host 协议结束进程。若需要取消，可调用 `CancelLauncher`。SSH 通道关闭无法证明远端进程已经退出。等待退出回调后调用 `CleanupTemporary`，再关闭会话。清理前逐级 LSTAT，Windows 回读并校验普通文件的大小及 SHA-256，Linux 使用上文的远端批量校验。之后按清单逆序归还或移除文件与空目录。
5. `Close` 会尝试回滚尚未清理的临时发布。需要明确清理结果时应在关闭前使用显式清理回调。清理遇到变动文件、链接或未知内容时停止并报告 `CleanupFailed`。显示错误时保留详情中的 LF 分隔字段 `destination=`、`staging=`、`entry=`。出现改名结果未知时两个位置都需要人工核对，不能推定任一路径由本会话拥有。
