#ifndef __XBuffer_h__
#define __XBuffer_h__

#include "SafeMemory.hpp"
#include "XLock.hpp"
#include <functional>
#include <atomic>
#include <thread>
#include <cassert>
#include <limits>
#include <algorithm>

namespace FoundationUtils {

    typedef std::function<int(const void* const data, const int size)> fXBuffReadCallback;

    class IBuffer {
    public:
        virtual ~IBuffer() {}

        virtual bool Read(const fXBuffReadCallback& callback) = 0;
        virtual void Write(const void* const data, const int len, const char* file, const int line) = 0;
        virtual void Clear() = 0;

        virtual const char* GetData() const = 0;
        virtual int GetDataSize() const = 0;
    };

    class XBuffer : public IBuffer {
    public:
        virtual ~XBuffer() {
            txfree(_Buff);
        }

        XBuffer(const int size, const int capacity)
            : _Buff(size > 0 ? static_cast<char*>(txmalloc(size)) : nullptr),
              _Size(_Buff.load() ? size : 0), _Capacity((std::max)(1, capacity)) {}

        XBuffer(const XBuffer&) = delete;
        XBuffer& operator=(const XBuffer&) = delete;

        // Single consumer. Never mutate or clear this buffer inside the callback.
        // Admission and relocation share one atomic so that checking for zero
        // readers and excluding new ones are indivisible.
        bool Read(const fXBuffReadCallback& callback) override {
            int expected = 0;
            while (!_Access.compare_exchange_weak(expected, Reading, std::memory_order_acquire)) {
                expected = 0;
                std::this_thread::yield();
            }
            const int read = _ReadIndex.load(std::memory_order_relaxed);
            const int avail = _WriteIndex.load(std::memory_order_acquire) - read;
            int used = 0;
            try {
                if (avail > 0) used = callback(_Buff.load() + read, avail);
            } catch (...) {
                _Access.store(0, std::memory_order_release);
                throw;
            }
            FoundationAssert(used >= 0 && used <= avail, "XBuffer invalid read length");
            if (used > 0 && used <= avail)
                _ReadIndex.store(read + used, std::memory_order_release);
            _Access.store(0, std::memory_order_release);
            return used > 0 && used <= avail;
        }

        void Write(const void* data, int len, const char* file, int line) override {
            const bool ok = TryWrite(data, len, file, line);
            FoundationAssert(ok, "XBuffer write failed");
        }

        bool TryWrite(const void* data, int len, const char*, int) {
            if (len == 0) return true;
            if (!data || len < 0) return false;
            BeginWrite();
            int write = _WriteIndex.load(std::memory_order_relaxed);
            if (len > _Size - write) {
                BeginMove();
                const int read = _ReadIndex.load(std::memory_order_relaxed);
                const int buffered = write - read;
                const auto needed = static_cast<std::int64_t>(buffered) + len;
                if (needed > _Size) {
                    const auto maximum = (std::numeric_limits<int>::max)();
                    const auto steps = (needed - _Size + _Capacity - 1) / _Capacity;
                    const auto next = (std::min<std::int64_t>)(maximum, _Size + steps * _Capacity);
                    char* buffer = needed <= next ? static_cast<char*>(txmalloc(static_cast<int>(next))) : nullptr;
                    if (!buffer) {
                        EndMove();
                        EndWrite();
                        return false;
                    }
                    if (buffered) std::memcpy(buffer, _Buff.load() + read, buffered);
                    txfree(_Buff.exchange(buffer));
                    _Size = static_cast<int>(next);
                } else if (buffered) {
                    std::memmove(_Buff.load(), _Buff.load() + read, buffered);
                }
                write = buffered;
                _ReadIndex.store(0, std::memory_order_relaxed);
                _WriteIndex.store(write, std::memory_order_relaxed);
                EndMove();
            }
            std::memcpy(_Buff.load() + write, data, len);
            _WriteIndex.store(write + len, std::memory_order_release);
            EndWrite();
            return true;
        }

        // Direct access and ReadOut require exclusive ownership. In particular,
        // do not write or clear while an asynchronous I/O holds this address.
        void ReadOut(int len) {
            const int read = _ReadIndex.load(std::memory_order_relaxed);
            const int available = _WriteIndex.load(std::memory_order_acquire) - read;
            FoundationAssert(len >= 0 && len <= available, "XBuffer invalid consumption");
            if (len >= 0 && len <= available) _ReadIndex.store(read + len, std::memory_order_release);
        }

        void Clear() override {
            BeginWrite();
            BeginMove();
            _ReadIndex.store(0, std::memory_order_relaxed);
            _WriteIndex.store(0, std::memory_order_relaxed);
            EndMove();
            EndWrite();
        }

        const char* GetData() const override {
            const char* data = _Buff.load();
            return data ? data + _ReadIndex.load() : nullptr;
        }

        int GetDataSize() const override {
            for (;;) {
                const auto v = _Version.load();
                if (v & 1) continue;
                const int read = _ReadIndex.load();
                const int write = _WriteIndex.load();
                if (v == _Version.load()) return write - read;
            }
        }

    private:
        void BeginWrite() {
            while (_Writing.test_and_set(std::memory_order_acquire)) std::this_thread::yield();
        }
        void EndWrite() { _Writing.clear(std::memory_order_release); }
        void BeginMove() {
            int expected = 0;
            while (!_Access.compare_exchange_weak(expected, Moving, std::memory_order_acquire)) {
                expected = 0;
                std::this_thread::yield();
            }
            ++_Version;
        }
        void EndMove() {
            ++_Version;
            _Access.store(0, std::memory_order_release);
        }

        static constexpr int Reading = 1, Moving = 2;
        std::atomic<char*> _Buff;
        int _Size;
        const int _Capacity;
        std::atomic<int> _ReadIndex{0};
        std::atomic<int> _WriteIndex{0};
        std::atomic<int> _Access{0};
        std::atomic<unsigned> _Version{0};
        std::atomic_flag _Writing = ATOMIC_FLAG_INIT;
    };
}

#endif //__XBuffer_h__
