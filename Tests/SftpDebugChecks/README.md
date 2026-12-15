# Windows 临时调试发布测试

在 Foundation 根目录执行，`$sdk` 为已安装的 ARM64 Windows vcpkg triplet 路径。使用独立目录，验收后核对路径、归属和占用，再移除本次构建产物。

```powershell
$b = Join-Path $PWD (".verify-sftp-" + [guid]::NewGuid())
cmake -S Tests/SftpDebugChecks -B $b -G "Visual Studio 18 2026" -A ARM64 "-DSDK_ROOT=$sdk"
cmake --build $b --config Release --parallel 3
ctest --test-dir $b -C Release --output-on-failure
```

`SshDebugPolicyChecks` 检查固定程序的 Windows 路径、引用形式、名称限制和隧道写队列。单连接尚未写入 SSH 的数据上限是 8 MiB。超过上限时断开并通知使用方。发送完整的 4 MiB 帧及其 4 字节长度前缀在此范围内。

`SftpDebugChecks` 编译会话、发布、调试与隧道实现。只有该测试目标使用内存文件树、替代路由和模拟的 libssh2 调用。测试不会监听端口、连接主机或启动远程程序。覆盖普通发布与临时发布隔离、非阻塞读写重试、UTF-8 行、回调中取消、发布改名和关闭并发、符号链接、内容被替换、目录有额外条目，以及断开只通知一次。测试样本是目录下的三个字节，退出时由用例删除。

## 联调约定

1. 用 `ISftpVerifiedApi::ConnectSftpVerified` 取得已验证连接，保持目标和每级跳板都为 Strict。在 Update 线程用 `dynamic_cast<ISftpDebugSession*>` 借用该会话的扩展。架构匹配由组包方确认。
2. 用 `PublishTemporary` 发布到新的 `/C:/Users/xxx/有 空格/gs-play-12345678-1234-1234-1234-123456789abc`。末尾允许一个斜杠。包根必须有非空的 `GameSproutDebugHost.exe`，文件内容按清单的 SHA-256 校验。普通 `Publish` 永远不会授予启动或临时清理权限。
3. 在成功回调后调用一次 `StartLauncher`。同一 SSH 会话的独立通道只发送一个无参数、无终端的 exec 请求。请求内容是双引号包围的 Windows 绝对路径。Host 应以自身位置解析资源。调用 `SendLauncherLine` 传入不含换行的 UTF-8 文本。接收端支持 LF 和 CRLF，拒绝残缺、超长和无效的行。
4. 正常停止先按 Host 协议结束进程。若需要取消，可调用 `CancelLauncher`。SSH 通道关闭无法证明远端进程已经退出。等待退出回调后调用 `CleanupTemporary`，再关闭会话。清理前逐级 LSTAT，回读并校验普通文件的大小及 SHA-256，然后按清单逆序删除文件与空目录。目标端必须支持读取和报告文件类型。SFTP v3 无法把路径检查和删除合并成一个原子操作，应为本次发布保留独占的工作目录，避免并发修改。
5. `Close` 会尝试回滚尚未清理的临时发布。需要明确清理结果时应在关闭前使用显式清理回调。清理遇到变动文件、链接或未知内容时停止并报告 `CleanupFailed`。显示错误时保留详情中的 LF 分隔字段 `destination=`、`staging=`、`entry=`。出现改名结果未知时两个位置都需要人工核对，不能推定任一路径由本会话拥有。
