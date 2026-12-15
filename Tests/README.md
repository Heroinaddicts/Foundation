Run the focused manual ownership regression check from the Foundation directory:

```sh
c++ -std=c++20 -g -fsanitize=address,undefined -DFOUNDATION_MACOS \
  -I FoundationApi -I Utils Tests/ManualOwnership.cpp \
  Utils/JsonCpp/LunokiJsonReader.cpp Utils/JsonCpp/LunokiJsonValue.cpp \
  Utils/JsonCpp/LunokiJsonWriter.cpp -o Tests/ManualOwnership.check
./Tests/ManualOwnership.check
rm Tests/ManualOwnership.check
```

Covers expired network event handles, callback self-destruction and exceptions,
receive self-destruction, dispatch serialization for a live Session, JSON comment
copy/move ownership, JSON round trips, and reader/writer exception cleanup. Also
compiles the Excel headers. It does not validate SSH or a complete library build.
Session destruction occurs after producer threads have joined; concurrent derived
destruction is not supported by this check or guaranteed by the dispatch registry.

The Task completion budget check uses the real TaskManager with isolated workers,
without starting network or database services. It verifies default and expanded
budgets, invalid-budget rejection, Update-thread callbacks and TaskGroup dispatch:

```sh
c++ -std=c++20 -DFOUNDATION_MACOS -I FoundationApi -I Utils -I Components/Interface \
  Tests/TaskCompletionBudget.cpp Components/Task/TaskManager.cpp \
  Components/Task/TaskGroup.cpp Bin/libFoundationUtils.a -lpthread -liconv \
  -o build/TaskCompletionBudget.check
./build/TaskCompletionBudget.check
```

To also verify dispatch across a hidden-symbol macOS dynamic library, build the
fixture before running the executable (keep the library loaded until Sessions
and dispatches are gone):

```sh
c++ -std=c++20 -g -fsanitize=address,undefined -fvisibility=hidden -dynamiclib \
  -DFOUNDATION_MACOS -I FoundationApi -I Utils Tests/SessionModule.cpp \
  -o Tests/SessionModule.check.dylib
./Tests/ManualOwnership.check ./Tests/SessionModule.check.dylib
rm Tests/SessionModule.check.dylib
```

On macOS, run the detached process check from the Foundation directory:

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
cmake -S . -B "$build" -DCMAKE_BUILD_TYPE=Release \
  -DFOUNDATION_BIN_DIR="$build/bin" -DFOUNDATION_DEPS_DIR="$deps" \
  -DFOUNDATION_AUTO_INSTALL_THIRD_PARTY=OFF -DFOUNDATION_BUILD_MAC_CHECKS=ON
cmake --build "$build" --parallel 3
ctest --test-dir "$build" --output-on-failure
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
