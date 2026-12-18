#include "../Header.h"

#include <cerrno>
#include <fcntl.h>
#include <sys/event.h>
#include <sys/time.h>

namespace Foundation::Tcp {
    namespace {
        bool Change(int port, Id ident, short filter, unsigned short flags, unsigned fflags, Id key) {
            struct kevent change{};
            // udata is an opaque generation, never an address into a live object.
            EV_SET(&change, ident, filter, flags, fflags, 0, reinterpret_cast<void*>(key));
            int result;
            do {
                result = kevent(port, &change, 1, nullptr, 0, nullptr);
            } while (result < 0 && errno == EINTR);
            return result == 0 || (flags == EV_DELETE && errno == ENOENT);
        }
    }

    bool Poller::Open() {
        _Port = kqueue();
        if (_Port == -1) return false;
        if (fcntl(_Port, F_SETFD, FD_CLOEXEC) == -1
            || !Change(_Port, 1, EVFILT_USER, EV_ADD | EV_CLEAR, 0, 0)) {
            Close();
            return false;
        }
        return true;
    }

    void Poller::Close() {
        CloseSocket(_Port);
    }

    bool Poller::Wake() const {
        return Change(_Port, 1, EVFILT_USER, 0, NOTE_TRIGGER, 0);
    }

    bool Poller::Watch(int fd, Id key, unsigned before, unsigned after) {
        const unsigned changed = before ^ after;
        if ((changed & Readable) && !Change(_Port, fd, EVFILT_READ,
                (after & Readable) ? EV_ADD : EV_DELETE, 0, key)) return false;
        if ((changed & Writable) && !Change(_Port, fd, EVFILT_WRITE,
                (after & Writable) ? EV_ADD : EV_DELETE, 0, key)) return false;
        return true;
    }

    int Poller::Wait(Notification* events, int timeoutMs) {
        struct kevent ready[Batch];
        const timespec timeout{timeoutMs / 1000, (timeoutMs % 1000) * 1000000L};
        const int count = kevent(_Port, nullptr, 0, ready, Batch, &timeout);
        if (count < 0) return errno == EINTR ? 0 : -1;
        int used = 0;
        for (int i = 0; i < count; ++i) {
            const auto& event = ready[i];
            if (event.filter == EVFILT_USER) continue;
            unsigned flags = event.filter == EVFILT_READ ? Readable : Writable;
            if (event.flags & (EV_ERROR | EV_EOF)) flags |= Hangup;
            events[used++] = {reinterpret_cast<Id>(event.udata), flags};
        }
        return used;
    }
}
