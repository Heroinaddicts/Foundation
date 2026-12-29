#pragma once
#include "Net.h"
#include <array>
#include <chrono>
#include <random>

namespace Foundation::Udp {
    using Id = Tcp::Id;
    template<typename T, int Size>
    using Queue = FoundationUtils::SafeQueue::SpscQueue<T, Size, 0>;

    constexpr int MaxMessage = 65536;
    constexpr int ReceiveSlots = 256;
    constexpr unsigned MaxEndpoints = 128;
    constexpr unsigned MaxFixedSessions = 512;
    constexpr unsigned MaxBytes = 32 * 1024 * 1024;
    constexpr unsigned Window = 128;
    constexpr unsigned DispatchBatch = 16;

    struct Endpoint;
    struct Peer;
    struct State;

    enum class Mode { Datagram, Client, Server };

    struct Message {
        sockaddr_in Address;
        int Size;
        char* Data() { return reinterpret_cast<char*>(this + 1); }
        static unsigned Charge(int size) { return unsigned(sizeof(Message)) + size; }
        static bool Reserve(std::atomic<unsigned>& budget, int size, unsigned limit);
        static Message* Allocate(std::atomic<unsigned>& budget, int size, const sockaddr_in& address,
                                 unsigned limit = MaxBytes);
        static void Free(std::atomic<unsigned>& budget, Message* message);
    };

    // The endpoint mode selects the member. Only raw datagrams carry their
    // own address and payload. A reliable event gives the next length in Recv.
    union Received {
        Message* Datagram;
        int Size;
    };

    // The update thread exclusively owns the callback pointers below. The
    // worker uses only immutable routing fields, atomics and opposite SPSC ends.
    // Finished is the worker's *last* access. A pipe outlives its worker peer.
    struct Pipe final : IUdpPipe, IReliableUdpPipe {
        Endpoint& Port;
        const sockaddr_in Remote;
        const Id ListenerId;
        IUdper* Raw = nullptr;
        IReliableUdper* Session = nullptr;
        Pipe* Next = nullptr;
        bool Connected = false;
        const bool UsesFixedSlot;
        bool Paused = false; // Owner only, gates OnReceive and nothing else.

        std::atomic<bool> Closing{false}, Ready{false}, Finished{false};
        Queue<Message*, 256> Out;
        FoundationUtils::XBuffer Recv{0, 4096};
        Queue<Received, ReceiveSlots> In;
        std::atomic<unsigned> InCount{0};

        Pipe(Endpoint& ep, const sockaddr_in& addr, Id listener,
             eReliableUdpSessionPolicy policy = eReliableUdpSessionPolicy::Fixed);
        ~Pipe() override;
        void Bind(IUdper* raw, IReliableUdper* session);
        void DetachUdper(IUdper* user) override;
        void DetachUdper(IReliableUdper* user) override;
        void Close() override;
        void Pause() override;
        void Resume() override;
        bool Send(const std::string& ip, UInt16 port, const void* data, int size) override;
        bool Send(const void* data, int size) override;
        bool Enqueue(const sockaddr_in& to, const void* data, int size);
        unsigned ReceiveLimit() const;
        bool Offer(const sockaddr_in& from, const void* data, int size);
        // Worker only. Pair a successful reservation with the actual KCP result.
        char* ReserveMessage(int size);
        bool FinishMessage(int size, int received);
        UInt16 LocalPort() const override;
        std::string RemoteIp() const override;
        int RemotePort() const override { return ntohs(Remote.sin_port); }
        bool IsActiveConnect() const override;
        bool IsConnected() const override { return Connected && !Closing.load(); }
    };

    struct Listener final : IAccepter {
        explicit Listener(Endpoint& ep) : Port(ep) {}
        Endpoint& Port;
        IReliableUdpServer* Server = nullptr;
        void Bind(IReliableUdpServer* target, Id key, eReliableUdpSessionPolicy policy);
        void Release() override;
    };

    struct Challenge {
        sockaddr_in Address{};
        UInt64 Client = 0, Token = 0, Expires = 0;
        Id ListenerId = 0;
        in_addr Local{};
    };

    struct Endpoint {
        State& Owner;
        const Id Key;
        const Mode Type;
        const sockaddr_in Address;

        // Main thread. An active listener can be replaced independently of the
        // per-connection pipes. Removing the last reference requests retirement.
        Listener Accepter{*this};
        Endpoint* Next = nullptr;
        Pipe* Pipes = nullptr;
        Pipe* Tail = nullptr;
        void Append(Pipe* pipe);
        Pipe* Pop();

        // Cross-thread control cannot be blocked by full data queues. The
        // endpoint belongs to the update thread again after Retired is set.
        std::atomic<Id> ListenerId{0};
        std::atomic<eReliableUdpSessionPolicy> Policy{eReliableUdpSessionPolicy::Fixed};
        std::atomic<bool> Stop{false}, Retired{false};
        Queue<Pipe*, 128> Pending;

        // Worker thread after Open, including all OS completion storage.
        EndpointIo Io;
        Endpoint* WorkerNext = nullptr;
        Pipe* Initial = nullptr;
        Peer* Peers = nullptr;
        bool Failed = false, IoClosed = false;
        std::array<Challenge, 64> Handshakes{};

        Endpoint(State& owner, Id key, Mode type, const sockaddr_in& address)
            : Owner(owner), Key(key), Type(type), Address(address) {}
        ~Endpoint();
    };

    struct State {
        explicit State(Net& net) : Owner(net) {}
        ~State();
        Net& Owner;
        Endpoint* Head = nullptr;
        Endpoint* Tail = nullptr;
        unsigned Count = 0;
        std::atomic<unsigned> FixedSessions{0}, Sending{0}, Receiving{0};
        Queue<Endpoint*, MaxEndpoints> Open;
        Endpoint* Worker = nullptr;
        std::random_device Random;
        UInt64 Now = 0;

        Id NewId();
        bool Launch(Mode mode, const sockaddr_in& local, const sockaddr_in& remote,
                    IUdper* raw, IReliableUdper* active, IReliableUdpServer* server,
                    eReliableUdpSessionPolicy policy = eReliableUdpSessionPolicy::Fixed);
        void Dispatch(UInt64 deadline);
        void DispatchPipe(Endpoint& ep, Pipe& pipe, UInt64 deadline);
        void DeliverMessages(Pipe& pipe, UInt64 deadline);
        void Accept(Endpoint& ep, Pipe& pipe);
        void Append(Endpoint* ep);

        // Worker only
        Endpoint* Find(Id key) const;
        int Tick(bool stopping);
        bool Write(Endpoint& ep, const sockaddr_in& address, const void* bytes, int size, in_addr local = {});
        void Receive(Endpoint& ep, const sockaddr_in& address, const void* bytes, int size, in_addr local);
        UInt64 Nonce();
    };
}
