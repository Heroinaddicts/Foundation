#include "../Header.h"

#include <cerrno>
#include <sys/epoll.h>
#include <sys/eventfd.h>

namespace Foundation::Tcp {
    bool Poller::Open() {
        _Port = epoll_create1(EPOLL_CLOEXEC);
        if (_Port == -1) return false;
        _Signal = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
        epoll_event wake{};
        wake.events = EPOLLIN; // Key zero is reserved for the command queue.
        if (_Signal == -1 || epoll_ctl(_Port, EPOLL_CTL_ADD, _Signal, &wake)) {
            Close();
            return false;
        }
        return true;
    }

    void Poller::Close() {
        CloseSocket(_Signal);
        CloseSocket(_Port);
    }

    bool Poller::Wake() const {
        const std::uint64_t value = 1;
        ssize_t n;
        do {
            n = write(_Signal, &value, sizeof(value));
        } while (n == -1 && errno == EINTR);
        return n == sizeof(value) || (n == -1 && errno == EAGAIN);
    }

    bool Poller::Watch(int fd, Id key, unsigned before, unsigned after) {
        epoll_event event{};
        event.data.u64 = key;
        if (after & Readable) event.events |= EPOLLIN | EPOLLRDHUP;
        if (after & Writable) event.events |= EPOLLOUT;
        const int op = !after ? EPOLL_CTL_DEL : before ? EPOLL_CTL_MOD : EPOLL_CTL_ADD;
        return epoll_ctl(_Port, op, fd, &event) == 0;
    }

    int Poller::Wait(Notification* events, bool block) {
        epoll_event ready[Batch];
        const int count = epoll_wait(_Port, ready, Batch, block ? 1000 : 0);
        if (count < 0) return errno == EINTR ? 0 : -1;
        int used = 0;
        for (int i = 0; i < count; ++i) {
            const Id key = static_cast<Id>(ready[i].data.u64);
            if (!key) {
                std::uint64_t value;
                while (read(_Signal, &value, sizeof(value)) == -1 && errno == EINTR) {}
                continue;
            }
            const auto mask = ready[i].events;
            unsigned flags = 0;
            if (mask & EPOLLIN) flags |= Readable;
            if (mask & EPOLLOUT) flags |= Writable;
            if (mask & (EPOLLERR | EPOLLRDHUP | EPOLLHUP)) flags |= Hangup;
            events[used++] = {key, flags};
        }
        return used;
    }
}
