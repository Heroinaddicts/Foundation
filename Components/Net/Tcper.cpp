#include "Tcper.h"
#include "Net.h"

namespace Foundation {
    using namespace Tcp;

    Tcper::Tcper(Net& owner, Id key, int size, bool active)
        : _Owner(owner), _Key(key), _Active(active), _Recv(size, (std::max)(size, ReadSize)) {}

    Tcper::~Tcper() {
        Unbind();
        delete _Batch;
    }

    void Tcper::Bind(ITcpSession* session) {
        _Session = session;
        _Dispatch = session->CaptureDispatchHandle();
        session->SetPipe(this);
    }

    void Tcper::Unbind() {
        if (_Session && _Session->_Pipe == this) _Session->SetPipe(nullptr);
        _Session = nullptr;
        _Dispatch = {};
    }

    void Tcper::DetachSession(ITcpSession* session) {
        if (_Session == session) {
            Unbind();
            Close();
        }
    }

    void Tcper::Flush() {
        SendBlock* block = _Batch;
        _Batch = nullptr;
        if (block && !_Owner.QueueSend(_Key, block)) {
            delete block;
            // ITcpPipe::Send has no failure return. Never skip bytes in a
            // stream and continue with later sends after an overflow.
            Close();
        }
    }

    void Tcper::Send(const void* data, int size, bool immediately) {
        if (!_Owner.OnOwner() || !_Owner._Running || _Closing || !_Connected || size < 0 || (!data && size)) return;
        if (size > MaxBuffered || (_Batch && _Batch->Bytes.GetDataSize() > MaxBuffered - size)) {
            Close();
            return;
        }
        if (size) {
            if (!_Batch && (size > ReadSize || !_Owner._SpareSends.Pull(_Batch))) {
                _Batch = new (std::nothrow) SendBlock((std::max)(size, 1024));
            }
            if (!_Batch || !_Batch->Bytes.TryWrite(data, size, __FILE__, __LINE__)) {
                Close();
                return;
            }
        }
        if (immediately) Flush();
    }

    void Tcper::Pause() {
        if (_Owner.OnOwner()) _Paused = true;
    }

    void Tcper::Resume() {
        if (!_Owner.OnOwner() || !_Paused || !_Owner._Running || _Closing) return;
        _Paused = false;
        if (_Readable) _Owner.QueueRead(*this);
    }

    void Tcper::Close() {
        if (!_Owner.OnOwner() || _Closing) return;
        _Closing = true; // Before returning to any user code, including OnReceive.
        delete _Batch;
        _Batch = nullptr;
        _Owner.Control({RequestKind::Close, _Key});
    }

    bool Net::QueueSend(Id key, SendBlock* block) {
        const int size = block->Bytes.GetDataSize();
        if (_SendBytes.load() > TotalSendBytes - size || _SendBlocks.load() >= MaxBlocks) return false;
        block->Charge = size;
        _SendBytes.fetch_add(size);
        _SendBlocks.fetch_add(1);
        if (!_Requests.TryPush({RequestKind::Send, key, nullptr, block}, 3 * MaxSockets)) {
            _SendBytes.fetch_sub(size);
            _SendBlocks.fetch_sub(1);
            return false;
        }
        Wake();
        return true;
    }

    void Net::FreeSend(SendBlock* block) {
        _SendBytes.fetch_sub(block->Charge);
        _SendBlocks.fetch_sub(1);
        if (block->Charge <= ReadSize) {
            block->Next = nullptr;
            block->Bytes.Clear();
            if (_SpareSends.TryPush(block)) return;
        }
        delete block;
    }

    void Net::FreeRead(ReceiveBlock* block) {
        const bool owner = OnOwner();
        if (!owner || !_SpareReads.TryPush(block)) delete block;
        if (_ReadCredits.fetch_add(1) == 0 && owner) Wake();
    }
}
