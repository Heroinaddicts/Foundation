#include "SafeThread.hpp"

#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <new>

namespace {
    using FoundationUtils::SafeThread;

    // Start reserves its vector first, then counts each worker immediately
    // before constructing std::thread. Fail only the launching thread's first
    // allocation at that point. A missed injection is a test failure.
    thread_local SafeThread* Launching = nullptr;
    thread_local int FailAt = 0;

    void Check(bool condition, const char* reason) {
        if (!condition) {
            std::fprintf(stderr, "%s\n", reason);
            std::_Exit(EXIT_FAILURE);
        }
    }
}

void* operator new(std::size_t bytes) {
    if (Launching && Launching->RunningThreadCount() == FailAt) {
        Launching = nullptr;
        std::fprintf(stderr, "Injecting construction failure at worker %d\n", FailAt);
        throw std::bad_alloc();
    }
    if (void* result = std::malloc(bytes ? bytes : 1)) return result;
    throw std::bad_alloc();
}

void operator delete(void* address) noexcept { std::free(address); }
void operator delete(void* address, std::size_t) noexcept { std::free(address); }

namespace {
    class Pool final : public SafeThread {
    public:
        void CheckRollback(int failAt) {
            _Entered = 0;
            _Released = false;
            FailAt = failAt;
            Launching = this;
            const bool started = Start(3, this);
            const bool injected = !Launching;
            Launching = nullptr;
            Check(injected && !started, "Partial creation must report failure");
            Check(IsStopRequested() && RunningThreadCount() == 0, "Rollback left live workers");
            Check(_Entered == 0, "An uncommitted worker entered derived Run");
            // The next launch must work without an extra Wait to finish rollback.
        }

        void CheckLaunch(int count) {
            _Released = false;
            _Entered = 0;
            _Indices = 0;
            Check(Start(count, this), "Could not start a fresh batch");
            {
                std::unique_lock lock(_Mutex);
                _Changed.wait(lock, [&] { return _Entered == count; });
                Check(_Indices == (1u << count) - 1 && RunningThreadCount() == count,
                      "Worker indexing or concurrency changed");
                Check(!Start(1, this), "Second launch admitted while running");
                RequestStop();
                _Released = true;
            }
            _Changed.notify_all();
            Wait();
            Check(IsStopRequested() && RunningThreadCount() == 0, "Normal shutdown did not drain");
        }

    private:
        void Run(int index, void* context) override {
            Check(context == this && index >= 0 && index < 3, "Bad worker context");
            std::unique_lock lock(_Mutex);
            ++_Entered;
            _Indices |= 1u << index;
            _Changed.notify_all();
            // Only the component's normal shutdown owns this condition. The
            // base class cannot release a worker that entered it during startup.
            _Changed.wait(lock, [&] { return _Released; });
            Check(IsStopRequested(), "Worker left before stop");
        }

        std::mutex _Mutex;
        std::condition_variable _Changed;
        int _Entered = 0;
        unsigned _Indices = 0;
        bool _Released = false;
    };
}

int main() {
    Pool pool;
    Check(!pool.Start(0), "Zero-sized pool accepted");
    pool.CheckRollback(2);
    pool.CheckLaunch(3);
    pool.CheckRollback(3);
    pool.CheckRollback(1);
    pool.CheckLaunch(1);
    pool.CheckLaunch(3);
    std::puts("SafeThread partial startup, rollback, parallel launch, shutdown and reuse passed");
}
