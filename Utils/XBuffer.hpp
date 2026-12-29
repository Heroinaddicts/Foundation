#ifndef __XBuffer_h__
#define __XBuffer_h__

#include "SafeMemory.hpp"
#include "XLock.hpp"
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <exception>
#include <functional>
#include <limits>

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

    // One producer appends, one consumer reads. Stop both before destruction.
    class XBuffer : public IBuffer {
    public:
        XBuffer(int size, int capacity)
            : _Buff(size > 0 ? static_cast<char*>(txmalloc(size)) : nullptr),
              _Size(_Buff ? size : 0), _Capacity((std::max)(1, capacity)) {}

        ~XBuffer() override { txfree(_Buff); }

        XBuffer(const XBuffer&) = delete;
        XBuffer& operator=(const XBuffer&) = delete;

        // Borrow the unread bytes for one callback. Return zero to keep a partial
        // frame. Do not retain the pointer or reenter this buffer to read or mutate it.
        bool Read(const fXBuffReadCallback& callback) override {
            if (_ReadIndex.load(std::memory_order_relaxed) == _WriteIndex.load(std::memory_order_acquire)) return false;
            AUTO_LOCK(_ReadLock);
            const auto read = _ReadIndex.load(std::memory_order_relaxed);
            const int available = static_cast<int>(_WriteIndex.load(std::memory_order_acquire) - read);
            if (!available) return false;
            const int used = callback(_Buff + (read - _Base), available);
            FoundationAssert(used >= 0 && used <= available, "XBuffer invalid read length");
            const bool consumed = used > 0 && used <= available;
            if (consumed) _ReadIndex.store(read + used, std::memory_order_release);
            return consumed;
        }

        // Write publishes the entire append. Invalid input, size overflow and
        // allocation failure are fatal even when assertions are disabled.
        void Write(const void* data, int len, const char* file, int line) override {
            if (len == 0) return;
            if (!data || len < 0 || _Reserved) {
                FoundationAssert(false, "Invalid XBuffer write at %s:%d", file, line);
                std::terminate();
            }
            const auto write = _WriteIndex.load(std::memory_order_relaxed);
            if (len > _Size - static_cast<int>(write - _Base)) {
                AUTO_LOCK(_ReadLock);
                MakeRoom(len);
            }
            // Only the producer touches the tail. Publish after the copy so a
            // concurrent callback sees either all or none of this append.
            std::memcpy(_Buff + (write - _Base), data, len);
            _WriteIndex.store(write + len, std::memory_order_release);
        }

        // Producer only. Let an I/O operation fill the tail in place. A live
        // read can defer relocation (nullptr) without blocking the I/O thread.
        // No other write or destruction until the operation has completed.
        char* ReserveWrite(int len) {
            return ReserveWriteGrowing(len, 0);
        }

        // Same reservation and pinning contract. Only when growth is needed,
        // try doubling the allocation up to growthLimit. This hint never
        // increases the writable span or restricts a larger required append.
        char* ReserveWriteGrowing(int len, int growthLimit) {
            if (len <= 0 || _Reserved) std::terminate();
            const auto write = _WriteIndex.load(std::memory_order_relaxed);
            if (len > _Size - static_cast<int>(write - _Base)) {
                if (!_ReadLock.TryLock()) return nullptr;
                MakeRoom(len, growthLimit);
                _ReadLock.Unlock();
            }
            _Reserved = len;
            return _Buff + (write - _Base);
        }

        // Publish only completed bytes. Zero cancels an unused reservation.
        void CommitWrite(int len) {
            if (!_Reserved || len < 0 || len > _Reserved) std::terminate();
            _Reserved = 0;
            const auto write = _WriteIndex.load(std::memory_order_relaxed);
            _WriteIndex.store(write + len, std::memory_order_release);
        }

        // Producer only. Release burst storage without moving a live callback
        // or a pending I/O span. Keep headroom to avoid repeated resizing.
        void Trim(int keep) {
            if (_Reserved || _Size <= keep || GetDataSize() > _Size / 4) return;
            if (!_ReadLock.TryLock()) return;
            const auto read = _ReadIndex.load(std::memory_order_relaxed);
            const int left = static_cast<int>(_WriteIndex.load(std::memory_order_relaxed) - read);
            Resize(left ? (std::max)(keep, left * 2) : 0, read, left);
            _ReadLock.Unlock();
        }

        // Discard exactly the bytes already published. An in-flight append can
        // still finish behind them. The producer reclaims the prefix on demand.
        void Clear() override {
            AUTO_LOCK(_ReadLock);
            _ReadIndex.store(_WriteIndex.load(std::memory_order_acquire), std::memory_order_release);
        }

        int GetDataSize() const override {
            // A concurrent read or Clear may have advanced while we sampled the tail.
            for (;;) {
                const auto read = _ReadIndex.load(std::memory_order_acquire);
                const auto write = _WriteIndex.load(std::memory_order_acquire);
                if (read == _ReadIndex.load(std::memory_order_acquire)) return static_cast<int>(write - read);
            }
        }

        // Direct access and ReadOut require exclusive ownership, including
        // the entire lifetime of any asynchronous I/O using the pointer.
        const char* GetData() const override {
            const auto read = _ReadIndex.load(std::memory_order_relaxed);
            return read == _WriteIndex.load(std::memory_order_acquire) ? _Buff : _Buff + (read - _Base);
        }

        void ReadOut(int len) {
            const auto read = _ReadIndex.load(std::memory_order_relaxed);
            const int available = static_cast<int>(_WriteIndex.load(std::memory_order_acquire) - read);
            FoundationAssert(len >= 0 && len <= available, "XBuffer invalid consumption");
            if (len > 0 && len <= available) _ReadIndex.store(read + len, std::memory_order_release);
        }

    private:
        // Called only with the reader excluded. Copy just the unread suffix.
        void MakeRoom(int len, int growthLimit = 0) {
            const auto read = _ReadIndex.load(std::memory_order_relaxed);
            const int left = static_cast<int>(_WriteIndex.load(std::memory_order_relaxed) - read);
            const auto maximum = (std::numeric_limits<int>::max)();
            if (len > maximum - left) std::terminate();
            const int needed = left + len;
            if (needed > _Size) {
                const std::int64_t step = _Capacity;
                const auto steps = (needed - _Size + step - 1) / step;
                const int next = static_cast<int>((std::min<std::int64_t>)(maximum, _Size + steps * step));
                if (growthLimit > next) {
                    const int target = static_cast<int>((std::min<std::int64_t>)(growthLimit, 2LL * _Size));
                    if (target > next && Resize(target, read, left)) return;
                    // A failed speculative allocation leaves the old bytes intact.
                }
                if (!Resize(next, read, left)) std::terminate();
                return;
            }
            if (left) std::memmove(_Buff, _Buff + (read - _Base), left);
            _Base = read;
        }

        bool Resize(int size, std::uint64_t read, int left) {
            char* buffer = size ? static_cast<char*>(txmalloc(size)) : nullptr;
            if (size && !buffer) return false;
            if (left) std::memcpy(buffer, _Buff + (read - _Base), left);
            txfree(_Buff);
            _Buff = buffer;
            _Size = size;
            _Base = read;
            return true;
        }

        char* _Buff;
        int _Size;
        const int _Capacity;
        int _Reserved = 0;
        // Stream positions stay unchanged during relocation. Only the position
        // corresponding to _Buff[0] changes, while the reader is excluded.
        std::uint64_t _Base = 0;
        std::atomic<std::uint64_t> _ReadIndex{0};
        std::atomic<std::uint64_t> _WriteIndex{0};
        SpinLock _ReadLock;
    };
}

#endif //__XBuffer_h__
