#include <Foundation/StandaloneTask.h>

#include <cstdio>
#include <cstdlib>
#include <new>

// Isolate allocation failure injection from the integration tests. Only the
// next allocation on the thread starting the instance is affected.
namespace {
    thread_local bool failNext = false;
}

void* operator new(std::size_t size) {
    if (failNext) {
        failNext = false;
        throw std::bad_alloc();
    }
    if (void* memory = std::malloc(size ? size : 1)) return memory;
    throw std::bad_alloc();
}

void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }

int main() {
    Foundation::StandaloneTask tasks;
    tasks.Update();
    tasks.Close();
    if (tasks.Api()) return 1;
    failNext = true;
    if (tasks.Start() || failNext || tasks.Api()) return 2;
    if (!tasks.Start() || !tasks.Api()) return 3;
    auto* const api = tasks.Api();
    if (!tasks.Start() || tasks.Api() != api) return 4;
    tasks.Close();
    tasks.Close();
    if (tasks.Api() || !tasks.Start()) return 5;
    std::puts("Startup failure, retry, idempotence and restart passed");
}
