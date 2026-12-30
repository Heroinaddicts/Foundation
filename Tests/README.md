# Foundation regression checks

Run these commands from the Foundation root. Use a fresh directory for each run and remove only the files created by that run after reviewing the results.

## vcpkg target and prefix selection

[VcpkgTargetChecks](VcpkgTargetChecks/CMakeLists.txt) uses CMake alone. Configure
with `cmake -S Tests/VcpkgTargetChecks -B <dir> -G Ninja`, then run
`ctest --test-dir <dir> --no-tests=error --output-on-failure`. No compiler,
vcpkg installation or download is required.

The checks supply VS platform names and SDK qualifiers, compiler architecture
IDs, target triples, macOS architectures and explicit triplets. Two consecutive
configures in the same build directory exercise the package resolver with
local config files. Automatically discovered Boost components must follow the
new prefix while caller-provided and unrelated directories stay intact.

## Windows vcpkg host tool

Run [VcpkgHostChecks](VcpkgHostChecks/CMakeLists.txt) in a native Windows
developer shell with a fresh private build directory. The executable stands
in for Git and vcpkg. Each case uses its own checkout, bootstrap script and
cache markers. The fixture never fetches packages or runs a real installation.

```powershell
cmake -S Tests/VcpkgHostChecks -B $build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build $build -j1
ctest --test-dir $build -C Release -j1 --no-tests=error --output-on-failure
```

The initial target triplet is `arm64-windows` regardless of the host. On x86
and x64 hosts a copy of the fixture with an ARM64 PE machine field exercises the
failed launch, rebuild, reprobe and rollback paths. Other cases cover reuse,
initial bootstrap, ordinary version errors, truncated files, disabled installs
and preservation of nonempty directories with missing Git metadata.

With a working vcpkg, a foreign executable in `downloads/tools/*/*.exe` selects
`downloads-host-<host>` in the same checkout for the install command alone.
The fixture switches the target to `x64-windows` on the second configure and
checks the same directory is reused. Native tools, nested target files and
explicit `VCPKG_DOWNLOADS` environment or CMake settings keep their paths.

## Crash artifact settings

Configure the [two dump settings checks](DumpSettings/CMakeLists.txt) in a private directory. The following commands use a POSIX shell.

```sh
build="$(mktemp -d "$PWD/.dumps.XXXXXXXX")"
cmake -S Tests/DumpSettings -B "$build" -DCMAKE_BUILD_TYPE=Release
cmake --build "$build" --config Release
ctest --test-dir "$build" -C Release --no-tests=error --output-on-failure
```

Call `FoundationUtils::XDumper::GetInstance({"dumps", "session-12", "1"})`
once before starting worker threads. The first call selects the artifact
root, run identifier and generation. The strings only need to live through
that call. Without arguments the defaults remain `Dump`, `unmanaged`
and `unknown`. Both checks verify directory creation without raising a crash.

## Scheduler and network checks

Configure `Tests/SafeThreadChecks` and `Tests/NetChecks` in separate private build
directories. Build each with `cmake --build <dir> --config Release -j1` and run
`ctest --test-dir <dir> -C Release --no-tests=error --output-on-failure`.

- `TaskCompletionBudget` queues serial results and empty groups together, exhausts
  the budget on each callback and checks both queues advance across Updates.
  Owner revocation must suppress pending notifications.
- `UdpChecks` fills an isolated reliable pipe with 256 maximum-size messages.
  It measures buffer relocations and copied bytes, checks credit and ordered
  delivery, then exercises real loopback connections under shared backpressure.

## macOS ownership and task checks

Use the same shell for both ownership checks. Keep the executable until the optional dynamic-library run finishes. A private directory also keeps compiler-generated debug symbols out of `Tests/`.

```sh
checks="$(mktemp -d "$PWD/.ownership.XXXXXXXX")"
c++ -std=c++20 -g -fsanitize=address,undefined -DFOUNDATION_MACOS \
  -I FoundationApi -I Utils Tests/ManualOwnership.cpp \
  Utils/JsonCpp/LunokiJsonReader.cpp Utils/JsonCpp/LunokiJsonValue.cpp \
  Utils/JsonCpp/LunokiJsonWriter.cpp -o "$checks/ManualOwnership.check"
"$checks/ManualOwnership.check"
```

Covers expired network event handles, callback self-destruction and exceptions,
receive self-destruction, dispatch serialization for a live Session, JSON comment
copy/move ownership, JSON round trips, and reader/writer exception cleanup. Also
compiles the Excel headers. It does not validate SSH or a complete library build.
Session destruction occurs after producer threads have joined; concurrent derived
destruction is not supported by this check or guaranteed by the dispatch registry.

The task check below assumes the same `checks` directory and a matching
`Bin/libFoundationUtils.a` from the Foundation build. Adjust the library path
if you configured a different `FOUNDATION_BIN_DIR`. It runs TaskManager with isolated workers,
without starting network or database services. It verifies default and expanded
budgets, invalid-budget rejection, Update-thread callbacks and TaskGroup dispatch:

```sh
c++ -std=c++20 -DFOUNDATION_MACOS -I FoundationApi -I Utils -I Components/Interface \
  Tests/TaskCompletionBudget.cpp Components/Task/TaskManager.cpp \
  Components/Task/TaskGroup.cpp Bin/libFoundationUtils.a -lpthread -liconv \
  -o "$checks/TaskCompletionBudget.check"
"$checks/TaskCompletionBudget.check"
```

To also verify dispatch across a hidden-symbol macOS dynamic library, build the
fixture before running the executable (keep the library loaded until Sessions
and dispatches are gone):

```sh
c++ -std=c++20 -g -fsanitize=address,undefined -fvisibility=hidden -dynamiclib \
  -DFOUNDATION_MACOS -I FoundationApi -I Utils Tests/SessionModule.cpp \
  -o "$checks/SessionModule.check.dylib"
"$checks/ManualOwnership.check" "$checks/SessionModule.check.dylib"
```

## macOS process and platform checks

Run the detached process check from the Foundation directory:

```sh
(
  set -e
  TMPDIR="$(mktemp -d "$PWD/.detached.XXXXXXXX")"
  export TMPDIR
  trap 'rm -f "$TMPDIR/check"; rmdir "$TMPDIR"' EXIT
  clang++ -std=c++20 -DFOUNDATION_MACOS -I Utils Tests/MacDetachedProcess.cpp \
    Utils/FoundationUtils.cpp -liconv -o "$TMPDIR/check"
  "$TMPDIR/check"
)
```

The child verifies its session, working directory and literal UTF-8 arguments.
The parent checks PID reporting, reaping and launch errors. macOS ignores the
Windows console option and routes standard streams to `/dev/null`.

### Standalone macOS checks

Configure from the Foundation directory with a fresh, private build directory
and the dependency root containing the installed vcpkg prefix. The tests are
opt-in and do not change parent project builds.

```sh
build="$(mktemp -d "$PWD/.platform.XXXXXXXX")"
cmake -S . -B "$build" -DCMAKE_BUILD_TYPE=Release \
  -DFOUNDATION_BIN_DIR="$build/bin" -DFOUNDATION_DEPS_DIR="$deps" \
  -DFOUNDATION_AUTO_INSTALL_THIRD_PARTY=OFF -DFOUNDATION_BUILD_MAC_CHECKS=ON
cmake --build "$build" --parallel 3
ctest --test-dir "$build" --no-tests=error --output-on-failure
```

`FoundationMacPlatform` loads the actual dylib. Exit codes identify the failing
stage. Code 1 covers host counters, executable path and encoding, 2 covers
temporary storage, 3 covers loading and startup, 4 covers managed processes and
IPC, 5 covers file events and mapping, 6 covers TCP data at EOF, 7 covers timers,
8 covers the release symbol and 9 covers abrupt owner exit. The owner test uses
a short-lived child and deliberately bypasses normal cleanup in its parent.
The macOS owner monitor uses a private pipe and a fixed system shell command
with a numeric process group ID. Descendants that leave the group are outside
this lifetime boundary.

`FoundationMacDetachedProcess` runs the independent launch check described above.

## Verified SSH shells

`Tests/SshVerifiedChecks` links a matching, separately built Foundation runtime.
Set `$runtime` to its private output directory and `$build` to a disposable test
build directory. Run from the Foundation checkout. With the default options
`SshVerified.Options` exercises extension discovery and immediate rejection
of invalid routes without a socket.

```powershell
cmake -S Tests/SshVerifiedChecks -B $build "-DFOUNDATION_BIN_DIR=$runtime"
cmake --build $build --config Release
ctest --test-dir $build -C Release --no-tests=error --output-on-failure
```

To add `SshVerified.Loopback`, configure with `-DSSH_TEST_LOOPBACK=ON` and
select a Python interpreter with AsyncSSH installed via `-DPython3_EXECUTABLE=...`.
The fixture runs two ephemeral loopback endpoints with fresh keys, a temporary
known-hosts file and a byte echo session. It accepts no commands. It checks
per-hop challenges, changed keys, indexed authentication errors, concurrent
ordinary and verified shells, PTY resize, binary I/O, the verified shell's
8 MiB pending send limit, close during receive, EOF and cancellation on release.
`SftpPathPolicyChecks` separately exercises short writes and buffer stability.

## SFTP checks

### SFTP directory check

`Tests/SftpDirectoryChecks.cpp` uses the public API and an isolated loopback
SFTP fixture. Build it as a C++20 executable with the Foundation headers
and link to the matching Foundation runtime. On Windows, run from a VS
developer prompt in a private build directory alongside the matching DLLs.
Set `$src` to the Foundation checkout and `$lib` to its import library.

```powershell
cl /nologo /EHsc /MD /utf-8 /std:c++20 "/I$src/FoundationApi" "/I$src/Utils" "$src/Tests/SftpDirectoryChecks.cpp" $lib
./SftpDirectoryChecks.exe $port $user $fixtureKey $fixtureKnownHosts $fixtureRoot
```

Use an ephemeral port on 127.0.0.1, a fixture-only key, and a known-hosts
file preloaded with the expected key for that port. The fixture maps its
writable virtual root to `$fixtureRoot`, containing one ordinary file named
`regular`. Delay the successful exclusive open reply by 50 ms after creating
the file so the test can cancel during the probe. Stop the fixture and remove
its private directory after the run.

Exit 0 covers invalid argument rejection, one active operation including
uploads, a follow-up operation inside a callback, absent and non-directory
paths, probe cleanup on success and cancellation, and a single disconnect.
Exit 8 means the test could not observe the pending probe.

### SFTP publish check

Use the same loopback setup with a fresh writable fixture root. The server
must support LSTAT, exclusive creation, file writes, close, directory
creation, ordinary rename, unlink and rmdir. No artificial delay is needed.

```powershell
cl /nologo /EHsc /MD /utf-8 /std:c++20 "/I$src/FoundationApi" "/I$src/Utils" "$src/Tests/SftpPublishChecks.cpp" $lib
./SftpPublishChecks.exe $port $user $fixtureKey $fixtureKnownHosts $fixtureRoot
```

Exit 0 verifies rejection of malformed paths and busy sessions, SHA-256
failure after a partial upload, ordered publication of nested UTF-8 paths
and an empty file, byte progress and final contents, preservation of an
existing destination and of a directory created during transfer, cancellation
from a progress callback and cleanup of staging entries. The test creates
local inputs, a published directory and an empty directory in the fixture.
Stop the fixture and delete its disposable root after the run.

### Offline SFTP temporary transfer checks

[SftpTemporaryChecks](SftpTemporaryChecks/README.md) exercises manifest ownership,
platform queries, optional caching, process I/O and cleanup without opening a socket.
