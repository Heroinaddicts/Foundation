#pragma once

#include "INet.h"
#if defined(_WIN32)
#include <WinSock2.h>
#include <WS2tcpip.h>
#include <MSWSock.h>
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netinet/tcp.h>
#include <netdb.h>
#include <unistd.h>
#endif
#include "SafeQueue.hpp"
#include "SafeThread.hpp"
#include "XBuffer.hpp"

#include <atomic>
#include <cstdint>
#include <new>

namespace Foundation {
    class Net;
    class Tcper;
    class Accepter;

    namespace Tcp {
        using Id = std::uintptr_t;
#if defined(_WIN32)
        using SocketHandle = SOCKET;
        constexpr SocketHandle InvalidSocket = INVALID_SOCKET;
#else
        using SocketHandle = int;
        constexpr SocketHandle InvalidSocket = -1;
#endif
        SocketHandle NewSocket(bool listener);
        void CloseSocket(SocketHandle& socket);

        using FoundationUtils::XBuffer;

        // Admission lasts through consumption of Retire. A live slot can have
        // at most Open, Close, Retire requests and Ready, Closed events.
        // Only after Ready is consumed can one continuation use its slot.
        constexpr unsigned MaxSockets = 4096;
        constexpr unsigned QueueSize = 16384;
        constexpr unsigned ReceiveSlots = QueueSize - 2 * MaxSockets;
        constexpr int ReadSize = 16384;
        constexpr int MaxBuffered = 32 * 1024 * 1024;
        constexpr int TotalSendBytes = 128 * 1024 * 1024;
        constexpr unsigned MaxBlocks = 32768;
        static_assert(QueueSize > 3 * MaxSockets);

        // After publication only the consumer may touch the block. In
        // particular, no writer may relocate storage still used by the OS.
        struct SendBlock {
            XBuffer Bytes;
            SendBlock* Next = nullptr;
            int Charge = 0;
            explicit SendBlock(int size) : Bytes(size, 4096) {}
        };

        enum class Operation { Connect, Accept, Receive, Send };
#if defined(_WIN32)
        struct Io {
            OVERLAPPED Overlapped{};
            Operation Type;
            WSABUF Buffer{};
            explicit Io(Operation type) : Type(type) {}
        };
        static_assert(offsetof(Io, Overlapped) == 0);
#else
        // Only the worker updates interest. Zero removes both filters.
        enum Interest : unsigned { Readable = 1, Writable = 2, Hangup = 4 };
        struct Notification {
            Id Key;
            unsigned Flags;
        };
        class Poller final {
        public:
            Poller() = default;
            Poller(const Poller&) = delete;
            Poller& operator=(const Poller&) = delete;
            bool Open();
            void Close();
            bool Wake() const;
            bool Watch(int fd, Id key, unsigned before, unsigned after);
            static constexpr int Batch = 128;
            int Wait(Notification* events, int timeoutMs);
        private:
            int _Port = -1;
#if defined(__linux__)
            int _Signal = -1;
#endif
        };
#endif

        // The worker owns the transport until Closed transfers it to the owner.
        // Ready lends immutable address information and the consumer end of Recv.
        struct Transport {
            const Id Key;
            SocketHandle Socket;
            sockaddr_in Address{};
            Id Listener = 0;
            const int InitialSize;
            XBuffer Recv;
#if defined(_WIN32)
            Io Input;
            Io Output{Operation::Send};
            SOCKET Incoming = INVALID_SOCKET;
            char Addresses[2 * (sizeof(sockaddr_in) + 16)]{};
            unsigned Pending = 0;
#else
            Operation Mode;
            unsigned Watching = 0;
            bool PeerEnded = false;
#endif
            SendBlock* Head = nullptr;
            SendBlock* Tail = nullptr;
            int SendBytes = 0;
            bool Closing = false;
            bool ReadDeferred = false;

            Transport(Id id, SocketHandle socket, int size, Operation op)
                : Key(id), Socket(socket), InitialSize(size),
                  Recv(op == Operation::Accept ? 0 : (std::max)(size, ReadSize), ReadSize),
#if defined(_WIN32)
                  Input(op) {}
#else
                  Mode(op) {}
#endif
            Transport(const Transport&) = delete;
            Transport& operator=(const Transport&) = delete;
        };

        enum class RequestKind { Open, Send, Close, Retire };
        struct Request {
            RequestKind Kind;
            Id Key;
            Transport* Open = nullptr;
            SendBlock* Block = nullptr;
        };

        enum class EventKind { Ready, Received, Closed };
        struct Event {
            EventKind Kind;
            Id Key;
            int Size = 0; // Received publishes a byte count. Zero continues an earlier read.
            Transport* Peer = nullptr; // Ready borrows, Closed transfers ownership.
        };
    }
}
