#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Foundation {

enum class LocalTcpEventType { Connected, Frame, Disconnected };

struct LocalTcpEvent {
    LocalTcpEventType Type{};
    std::uint32_t Peer = 0;
    std::vector<std::uint8_t> Data;
    std::string Error;
};

// One owner thread per instance, including Pump, Poll, Close and destruction.
// No callbacks, background workers or borrowed payloads. Peer is a nonzero
// connection ID local to this instance. A new connection gets a fresh ID.
class LocalTcp final {
public:
    static constexpr std::uint32_t MaxPeers = 32;
    static constexpr std::size_t MaxFrameBytes = 4 * 1024 * 1024;
    static constexpr std::size_t MaxQueuedBytes = 8 * 1024 * 1024; // per peer, payloads only
    static constexpr std::size_t MaxQueuedFrames = 256;           // per peer
    static constexpr std::size_t MaxPendingBytes = 8 * 1024 * 1024; // completed receive payloads
    static constexpr std::size_t MaxPendingEvents = 512;           // including control events

    LocalTcp();
    ~LocalTcp();
    LocalTcp(const LocalTcp&) = delete;
    LocalTcp& operator=(const LocalTcp&) = delete;

    // IPv4 loopback only. Listen(0) selects an available port. Connect starts
    // a nonblocking attempt. Wait for Connected before sending. After a
    // Disconnected event the client can call Connect again without Close.
    bool Listen(std::uint16_t port, std::uint32_t maxPeers = MaxPeers);
    bool Connect(std::uint16_t port);
    // Explicit plaintext TCP for trusted test networks. ListenDirect binds
    // the given numeric IPv4 address, or all local IPv4 interfaces only for
    // the exact literal "0.0.0.0". A failed bind never retries on a wildcard.
    // On Linux all ListenDirect addresses set SO_REUSEADDR before bind for
    // restart across TIME_WAIT. Listen keeps its original loopback policy.
    bool ListenDirect(std::string_view numericIpv4, std::uint16_t port, std::uint32_t maxPeers);
    // Use a numeric IPv4 unicast destination and a nonzero port. Never "0.0.0.0".
    bool ConnectDirect(std::string_view numericIpv4, std::uint16_t port);
    std::uint16_t Port() const; // bound server port or current client destination, otherwise 0

    // Call once per host tick, then drain Poll. Full receive queues pause
    // socket reads. Poll moves one whole event out, leaving event intact on false.
    void Pump();
    bool Poll(LocalTcpEvent& event);

    // Wire format: big-endian uint32 payload length, then that many bytes.
    // Empty frames are allowed. Success copies the frame into the send queue,
    // not a delivery acknowledgement. On "send queue full" retry after Pump.
    bool Send(std::uint32_t peer, std::span<const std::uint8_t> data);
    // Discard unsent bytes and enqueue Disconnected. Unknown IDs are ignored.
    void Disconnect(std::uint32_t peer);
    // Drop all sockets, queued events and partial frames without further events.
    void Close();
    // Synchronous failure detail. Asynchronous per-peer failures use event.Error.
    const std::string& LastError() const;

private:
    bool StartListener(std::string_view numericIpv4, std::uint16_t port,
                       std::uint32_t maxPeers, bool loopbackOnly);
    struct State;
    State* _State;
};

} // namespace Foundation
