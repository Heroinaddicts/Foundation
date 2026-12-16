#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <unordered_map>

namespace Foundation {
    class ITcpSession;
    namespace Detail {
        struct TcpSessionDispatchRegistry;
    }

    // Non-owning identity. The registry belongs to the module creating the
    // session, including when callbacks originate in another DLL.
    struct TcpSessionDispatchHandle {
        Detail::TcpSessionDispatchRegistry* Registry = nullptr;
        std::uint64_t Id = 0;
        explicit operator bool() const { return Registry && Id; }
        bool operator==(const TcpSessionDispatchHandle&) const = default;
    };

    namespace Detail {
        struct TcpSessionDispatchState {
            std::recursive_mutex Mutex;
            ITcpSession* Session = nullptr;
            std::size_t References = 1;
            TcpSessionDispatchRegistry* Registry = nullptr;
        };

        struct TcpSessionDispatchRegistry {
            std::mutex Mutex;
            std::unordered_map<std::uint64_t, TcpSessionDispatchState*> Sessions;
            std::uint64_t NextId = 0;
        };
    }
}
