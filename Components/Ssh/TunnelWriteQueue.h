#pragma once
#include <span>
#include <vector>

namespace Foundation {
    // A write that returned EAGAIN must be retried with the original span.
    // Append only to the second batch until the first has been consumed.
    class TunnelWriteQueue {
    public:
        static constexpr std::size_t Limit = 8 * 1024 * 1024;
        bool Append(const char* bytes, std::size_t size, std::size_t limit = Limit) {
            const auto pending = _Sending.size() - _Offset + _Queued.size();
            if (pending > limit || size > limit - pending) return false;
            _Queued.insert(_Queued.end(), bytes, bytes + size);
            return true;
        }
        std::span<const char> Front() {
            if (_Offset == _Sending.size()) {
                _Sending.clear();
                _Sending.swap(_Queued);
                _Offset = 0;
            }
            return std::span<const char>(_Sending).subspan(_Offset);
        }
        void Consume(std::size_t n) { _Offset += n; }

    private:
        std::vector<char> _Sending;
        std::vector<char> _Queued;
        std::size_t _Offset = 0;
    };
}
