# SFTP 临时文件、进程与流式传输测试

在 Foundation 根目录运行下面的命令。`$sdk` 指向已安装的 ARM64 Windows vcpkg triplet，包含 libssh2 头文件和 OpenSSL。测试使用独立目录，验收后核对路径、归属和占用，再删除本次构建产物。

```powershell
$b = Join-Path $PWD (".verify-transfer-" + [guid]::NewGuid())
cmake -S Tests/SftpTemporaryChecks -B $b -G "Visual Studio 18 2026" -A ARM64 "-DSDK_ROOT=$sdk"
cmake --build $b --config Release --parallel 3
ctest --test-dir $b -C Release --output-on-failure
```

`SftpPathPolicyChecks` 检查路径、根级可执行文件名、平台响应及隧道背压。隧道尚未写入 SSH 的数据上限为 8 MiB，能容纳 4 MiB 载荷和 4 字节长度字段。超过上限时断开并通知使用方。

`SftpTemporaryChecks` 编译实际会话、发布、进程和隧道实现。测试专用的内存文件树、替代路由及 libssh2 模拟调用只链接到这个测试目标。测试不会监听端口、连接主机或启动远程程序。样本文件由用例创建并在退出前删除。

## 会话与临时文件

1. 用 [ISftpVerifiedApi::ConnectSftpVerified](../../FoundationApi/ISshApi.h) 建立严格验证的连接。所有扩展都通过 `dynamic_cast` 从同一个 `ISftpSession*` 借用，先判断扩展是否存在。会话由 Foundation 持有，断开后不再使用。在驱动 `Foundation::Update` 的线程发起操作、处理回调，回调可能在发起函数返回前触发。
2. Linux 目标先通过 `ISftpPlatformSession::QueryPlatform` 查询本连接的平台。固定只读查询识别 Linux x86_64 和 aarch64，分别返回 `LinuxAmd64` 和 `LinuxArm64`。每次重新查询都会清除旧结果。失败返回 `Unknown`，重新连接须重新查询。Windows 使用带盘符的绝对路径。
3. 从 `ISftpTemporarySession` 调用 `PublishTemporary(destination, files, options, complete, progress)`。目标为父目录已存在的新目录，例如 `/a/有 空格/scratch-17` 或 `/C:/Users/xxx/有 空格/scratch-17`。允许末尾一个斜杠。清单包含本地绝对路径、相对目标路径、文件大小和小写 SHA-256。指定 `SftpTemporaryOptions::_Executable` 为清单根目录中的单个非空文件名，例如 `archive-reader` 或 `InspectFiles.exe`。Windows 要求 .exe 后缀。拒绝目录穿越、保留设备名和可执行路径中的命令元字符。Linux 目录和该程序权限为 0700，其余文件为 0600。
4. 独占暂存目录与目标同父级，确认改名成功才授予本连接一次执行和按清单清理的权限。普通 `Publish`、未完成或失败的临时传输以及其他连接均无此权限。调用返回 false 时没有回调，已受理的操作只完成一次。关闭时若改名结果尚未确认，等待结果并尝试回滚。无法确认时报告 `CleanupFailed`，详情含 `destination=`、`staging=`、`entry=` 或 `cache=` 等可用路径。
5. 调用 `StartProcess` 启动已登记的程序。该接口不接收命令、路径、参数或终端设置。Windows 回读并核对程序大小和摘要，Linux 逐项检查清单、分批核对文件摘要并复查指定程序。进程退出回调报告通道结果和退出码。正常关闭时非零退出码也会原样返回，传输失败时退出码为 -1。
6. 正常停止先等待进程退出回调，再调用 `CleanupTemporary`。取消使用 `CancelProcess`，关闭通道本身不能证明远端进程已经退出。清理只处理当前连接持有的条目，按逆序归还缓存或删除普通文件和空目录。发现链接、变更或额外内容时保留未确认的条目并报告失败。需要明确结果时应先显式清理再关闭。直接 `Close` 会尝试回滚。

## 可选缓存与校验

`_CachePath` 默认为空，无缓存时允许 Linux 多文件清单。仅 Linux 单文件传输可指定非空缓存路径。路径相对于目标的父目录，不能与目标或暂存目录重叠。示例为 `.scratch/assets/primary.bin`，也可直接指定父目录下的文件名。调用方应提供专用且受控的目录。缓存子目录须为 0700。程序仅借用类型、权限、大小和摘要均匹配的文件，暂存时以不覆盖的改名取得所有权。其他会话已借走该文件时改为上传。清理时只归还到空缺位置，保留已占用的缓存项。

Linux 目标须支持 GNU sha256sum、LSTAT 和同盘无覆盖改名，且 SSH 与 SFTP 看到同一文件系统。摘要核对每批最多 64 条、65536 字节，路径通过标准输入提交，检查有序响应及退出码。启动和清理前分批校验完整清单，无需把文件内容下载回来。SFTP v3 的检查和改名分步完成，应避免其他程序并发修改相关目录。明确的空间或配额错误会在详情中说明。

上传回调报告实际写入字节和最新预计传输总量。缓存命中时总量可下降，发生竞争时也可上升。成功前末次进度为 `(N,N)`，全命中允许 `(0,0)`。提交结果以完成回调为准。

## 输入输出与进度

- `SendProcessLine` 接受无换行的 UTF-8 行，每行至多 32 KiB，自动追加 LF。队列最多 256 行，含换行共 64 KiB。标准输出同样按有界 UTF-8 行交付，回调期间借用。
- Linux 进程可借用 `ISftpProcessStreamSession::WriteProcess` 写入 1 至 262144 字节，可含 NUL，不追加换行。二进制块与行按顺序共用标准输入，同时只允许一个块在途。写入完成只证明整个块已交给 libssh2。未完成的块在失败、取消、断开或关闭时先回调 false，再通知进程退出。
- 调用方须先登记在途状态。完成回调可继续提交、取消或关闭。传输按时间、操作次数和字节预算驱动，写入受阻时保留原缓冲区和偏移，穿插读取标准输出。调用方通过 TaskApi 异步准备大块数据，避免阻塞 Update 线程。
- 发起操作前通过 `ISftpProgressSession::SetTransferProgress` 注册阶段观察者。每阶段第一次实际进展立即报告，同阶段至少间隔 250 毫秒。可在回调内替换自身、取消或关闭，释放所捕获的状态前用 `SetTransferProgress({})` 注销。关闭和断开也会清除观察者。

| 阶段 | 触发条件 |
| --- | --- |
| `CacheCheck` | 指定缓存时，目标、缓存目录、文件属性及摘要核对向前推进。 |
| `Upload` | 建立暂存目录、借用文件、本地校验或上传有实际进展。 |
| `Verify` | 启动前检查路径、权限、大小及摘要。 |
| `Launch` | 首次实际启动请求等待响应或已接受。至多一次，进程是否就绪由调用方确认。 |
| `Cleanup` | 显式清理或发布失败回滚中的检查、归还和删除。 |

等待、重复轮询、零字节写入、平台查询和运行中进程的输入输出不刷新阶段进度。离线测试覆盖无缓存的 69 文件传输、非末尾可执行文件、同大小内容变更、缓存竞争、非阻塞重试、阶段停滞、回调内重入和取消、迟到的改名结果、异常退出及断开只通知一次。
