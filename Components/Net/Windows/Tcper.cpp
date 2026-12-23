#include "../Net.h"

namespace Foundation {
    using namespace Tcp;

    bool Net::PostRecv(Transport& t) {
        char* tail = BeginRead(t);
        if (!tail) return true;
        auto& op = t.Input;
        op.Overlapped = {};
        op.Type = Operation::Receive;
        op.Buffer = {ReadSize, tail};
        DWORD flags = 0;
        if (WSARecv(t.Socket, &op.Buffer, 1, nullptr, &flags, &op.Overlapped, nullptr) == SOCKET_ERROR
            && WSAGetLastError() != WSA_IO_PENDING) {
            EndRead(t, 0);
            return false;
        }
        ++t.Pending;
        return true;
    }

    bool Net::PostSend(Transport& t) {
        auto& op = t.Output;
        auto& bytes = t.Head->Bytes;
        op.Overlapped = {};
        op.Buffer = {static_cast<ULONG>(bytes.GetDataSize()), const_cast<char*>(bytes.GetData())};
        if (WSASend(t.Socket, &op.Buffer, 1, nullptr, 0, &op.Overlapped, nullptr) == SOCKET_ERROR
            && WSAGetLastError() != WSA_IO_PENDING) return false;
        ++t.Pending;
        return true;
    }

    void Net::Connected(Transport& t) {
        const int enabled = 1;
        if (setsockopt(t.Socket, IPPROTO_TCP, TCP_NODELAY,
                       reinterpret_cast<const char*>(&enabled), sizeof(enabled)) || !PostRecv(t)) {
            CloseTransport(t);
            return;
        }
        Publish({EventKind::Ready, t.Key, 0, &t});
    }

    void Net::Complete(Transport& t, Operation op, DWORD error, DWORD bytes) {
        --t.Pending;
        if (t.Closing) {
            if (op == Operation::Receive) EndRead(t, 0);
            return;
        }
        switch (op) {
        case Operation::Accept:
            Accepted(t, error);
            break;
        case Operation::Connect:
            if (error || setsockopt(t.Socket, SOL_SOCKET, SO_UPDATE_CONNECT_CONTEXT, nullptr, 0)) {
                CloseTransport(t);
            } else {
                Connected(t);
            }
            break;
        case Operation::Receive:
            EndRead(t, error ? 0 : static_cast<int>(bytes));
            if (error || !bytes || (!t.Closing && !PostRecv(t))) CloseTransport(t);
            break;
        case Operation::Send: {
            if (error || !bytes || bytes > t.Output.Buffer.len) {
                CloseTransport(t);
                break;
            }
            t.SendBytes -= static_cast<int>(bytes);
            t.Head->Bytes.ReadOut(static_cast<int>(bytes));
            if (!t.Head->Bytes.GetDataSize()) {
                auto* done = t.Head;
                t.Head = done->Next;
                if (!t.Head) t.Tail = nullptr;
                FreeSend(done);
            }
            if (t.Head && !PostSend(t)) CloseTransport(t);
            break;
        }
        }
    }

    void Net::CloseTransport(Transport& t) {
        if (t.Closing) return;
        t.Closing = true;
        if (t.ReadDeferred) --_DeferredReads;
        // No flush or peer acknowledgement. Only buffers referenced by
        // outstanding OVERLAPPEDs must survive cancellation.
        CloseSocket(t.Socket);
        CloseSocket(t.Incoming);
        if (t.Head) {
            auto* block = t.Head->Next;
            t.Head->Next = nullptr;
            t.Tail = t.Head;
            while (block) {
                auto* next = block->Next;
                FreeSend(block);
                block = next;
            }
        }
    }

    void Net::Reap(Transport& t) {
        if (!t.Closing || t.Pending) return;
        while (t.Head) {
            SendBlock* next = t.Head->Next;
            FreeSend(t.Head);
            t.Head = next;
        }
        _Transports.erase(t.Key);
        Publish({EventKind::Closed, t.Key, 0, &t});
    }
}
