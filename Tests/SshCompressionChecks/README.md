# SSH 上行压缩协商

`SshConnectOptions::_PreferUploadCompression` 默认关闭。需要上传可压缩数据时，由调用方在建立连接前显式设为 `true`。该选项影响最终 SSH 连接上的全部上行通道。跳板及下行仍使用 `none`。公开结构新增成员，调用方应与 Foundation 使用同版头文件重新编译。

客户端仅提议 `zlib@openssh.com,none`，压缩在成功认证后开始。库缺少延迟压缩或设置失败时，握手前丢弃尚未使用的会话，以默认配置重新初始化。只支持 `none` 的对端仍可协商。不会提议认证前启用的 `zlib`，也不会因握手、主机密钥验证或认证失败重试连接。对端必须至少支持一种双方共同允许的方法。

进度与回调沿用未压缩的业务字节计数。压缩会消耗 CPU，已压缩内容可能没有收益。若同一连接上混合传输敏感信息和不可信输入，应保留默认设置。

## 独立验收

在匹配架构的开发者终端中，从 Foundation 根目录运行。令 `$sdk` 指向安装 libssh2 的 vcpkg triplet，`$b` 为独立测试目录。

```powershell
$b = Join-Path $PWD (".verify-ssh-compression-" + [guid]::NewGuid())
cmake -S Tests/SshCompressionChecks -B $b -G Ninja -DCMAKE_BUILD_TYPE=Release "-DSDK_ROOT=$sdk"
cmake --build $b -j1
ctest --test-dir $b --no-tests=error --output-on-failure -V
```

夹具编译实际 `SshRoute.cpp`，通过内存 TCP 管道读取真实 libssh2 生成的 `SSH_MSG_KEXINIT`，逐项检查压缩算法的方向、顺序及回退。用另一份只提供 `none` 的提议验证协商可进入下一步。覆盖默认连接、显式启用、跳板、库缺少延迟压缩、压缩开关失败及两个方向分别配置失败。测试不连接主机，不执行认证，不调用用户凭据。完成后核对并清理本次独立目录。
