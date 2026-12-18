// Optional for the Linux TransportBench executable only. Add this source and
// -Wl,--wrap=main,--wrap=sendto,--wrap=recvfrom,--wrap=accept,--wrap=connect,--wrap=close
// to its link. Each process records only its own benchmark sockets.
// No payload inspection, packet capture, system settings or extra privileges.
#if defined(__linux__)
#include <arpa/inet.h>
#include <linux/tcp.h>
#include <sys/socket.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <charconv>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <mutex>

extern "C" {
int __real_main(int, char**);
ssize_t __real_sendto(int, const void*, size_t, int, const sockaddr*, socklen_t);
ssize_t __real_recvfrom(int, void*, size_t, int, sockaddr*, socklen_t*);
int __real_accept(int, sockaddr*, socklen_t*);
int __real_connect(int, const sockaddr*, socklen_t);
int __real_close(int);
}

namespace {
using Count = unsigned long long;
struct DatagramFlow {
    unsigned Local = 0, Remote = 0;
    Count Sent = 0, Received = 0, Out = 0, In = 0;
};
struct Connection {
    int Fd = -1;
    unsigned Remote = 0;
};
struct DatagramTotals {
    Count In = 0, Out = 0, OtherAddress = 0, SendErrors = 0;
    int FirstError = 0;
};

// Written before the benchmark starts any workers, cleared only after Net
// has joined them. The mutex protects flow tables across socket callbacks.
unsigned basePort = 0;
bool client = false;
in_addr allowed{};
std::mutex guard;
std::array<DatagramFlow, 256> flows;
std::array<Connection, 32> sockets;
std::array<DatagramTotals, 2> totals;
Count skippedDatagrams = 0, skippedConnections = 0;

void Configure(int argc, char** argv) {
    if (argc < 6) return;
    client = !std::strcmp(argv[1], "client");
    if (!client && ((argc != 6 && argc != 7) || std::strcmp(argv[1], "server"))) return;
    const auto* end = argv[3] + std::strlen(argv[3]);
    unsigned port = 0;
    const auto parsed = std::from_chars(argv[3], end, port);
    if (parsed.ec == std::errc{} && parsed.ptr == end && port > 0 && port < 65535
        && inet_pton(AF_INET, client ? argv[2] : argc == 7 ? argv[6] : "127.0.0.1", &allowed) == 1)
        basePort = port;
}

unsigned RemotePort(const sockaddr* source, socklen_t length) {
    sockaddr_in peer{};
    if (!source || length < sizeof(peer)) return 0;
    std::memcpy(&peer, source, sizeof(peer));
    return peer.sin_family == AF_INET && peer.sin_addr.s_addr == allowed.s_addr
        ? ntohs(peer.sin_port) : 0;
}

unsigned LocalPort(int fd) {
    sockaddr_in local{};
    socklen_t size = sizeof(local);
    if (getsockname(fd, reinterpret_cast<sockaddr*>(&local), &size)
        || size != sizeof(local) || local.sin_family != AF_INET) return 0;
    return ntohs(local.sin_port);
}

void Datagram(int fd, const sockaddr* peer, socklen_t length, ssize_t bytes, bool sent, int error) {
    const auto remote = RemotePort(peer, length);
    const auto local = LocalPort(fd);
    const auto port = client ? remote : local;
    if (port != basePort && port != basePort + 1) return;
    std::lock_guard lock(guard);
    // Observe the server socket before the source allowlist or message
    // decoder. Do not store or echo traffic from unrelated addresses.
    auto& t = totals[port - basePort];
    if (bytes < 0) {
        ++t.SendErrors;
        if (!t.FirstError) t.FirstError = error;
        return;
    }
    if (sent) ++t.Out;
    else ++t.In;
    if (!remote) { ++t.OtherAddress; return; }
    for (auto& flow : flows) {
        if (!flow.Local) { flow.Local = local; flow.Remote = remote; }
        if (flow.Local != local || flow.Remote != remote) continue;
        if (sent) { ++flow.Out; flow.Sent += static_cast<Count>(bytes); }
        else { ++flow.In; flow.Received += static_cast<Count>(bytes); }
        return;
    }
    ++skippedDatagrams;
}

void Track(int fd, const sockaddr* peer, socklen_t length) {
    const auto remote = RemotePort(peer, length);
    if (!remote || (client ? remote : LocalPort(fd)) != basePort) return;
    // Capture on accept. getpeername may fail after a peer reset.
    std::lock_guard lock(guard);
    for (auto& connection : sockets) {
        if (connection.Fd != -1) continue;
        connection = {fd, remote};
        return;
    }
    ++skippedConnections;
}

unsigned Remove(int fd) {
    if (fd < 0) return 0;
    std::lock_guard lock(guard);
    for (auto& connection : sockets) {
        if (connection.Fd != fd) continue;
        connection.Fd = -1;
        return connection.Remote;
    }
    return 0;
}

void Tcp(int fd, unsigned remote) {
    const auto local = LocalPort(fd);
    tcp_info info{};
    socklen_t size = sizeof(info);
    // A kernel may expose only the older prefix. Do not report absent
    // counters as zeros or add retransmitted bytes a second time.
    if (getsockopt(fd, IPPROTO_TCP, TCP_INFO, &info, &size)
        || size < offsetof(tcp_info, tcpi_bytes_retrans) + sizeof(info.tcpi_bytes_retrans)) {
        std::printf("traffic mode=tcp local_port=%u remote_port=%u tcp_info=unavailable\n",
                    local, remote);
        return;
    }
    const Count tx = info.tcpi_bytes_sent, rx = info.tcpi_bytes_received;
    const Count txIp = tx + 40ULL * info.tcpi_segs_out;
    const Count rxIp = rx + 40ULL * info.tcpi_segs_in;
    std::printf("traffic mode=tcp local_port=%u remote_port=%u tcpi_bytes_sent=%llu "
                "tcpi_bytes_received=%llu tcpi_bytes_retrans=%llu tcpi_total_retrans=%u "
                "tcpi_segs_out=%u tcpi_segs_in=%u ipv4_tx_est=%llu ipv4_rx_est=%llu "
                "ipv4_total_est=%llu\n", local, remote, tx, rx,
                static_cast<Count>(info.tcpi_bytes_retrans), info.tcpi_total_retrans,
                info.tcpi_segs_out, info.tcpi_segs_in, txIp, rxIp, txIp + rxIp);
}

void Report() {
    if (!client) {
        for (unsigned i = 0; i < totals.size(); ++i) {
            const auto& t = totals[i];
            std::printf("udp_socket local_port=%u recvfrom_ok=%llu other_address=%llu "
                        "sendto_ok=%llu sendto_failed=%llu first_errno=%d\n",
                        basePort + i, t.In, t.OtherAddress, t.Out, t.SendErrors, t.FirstError);
        }
    }
    // Only after worker shutdown. UDP listeners are shared, so a reused
    // (local port, remote port) tuple is one row for the entire experiment.
    for (const auto& flow : flows) {
        if (!flow.Local) break;
        const Count txIp = flow.Sent + 28 * flow.Out;
        const Count rxIp = flow.Received + 28 * flow.In;
        std::printf("traffic mode=%s local_port=%u remote_port=%u datagrams_out=%llu "
                    "datagrams_in=%llu udp_bytes_sent=%llu udp_bytes_received=%llu "
                    "ipv4_tx_est=%llu ipv4_rx_est=%llu ipv4_total_est=%llu\n",
                    (client ? flow.Remote : flow.Local) == basePort ? "reliable" : "udp", flow.Local, flow.Remote,
                    flow.Out, flow.In, flow.Sent, flow.Received, txIp, rxIp, txIp + rxIp);
    }
    for (const auto& connection : sockets)
        if (connection.Fd >= 0) ++skippedConnections;
    std::printf("traffic skipped_datagrams=%llu skipped_tcp_connections=%llu\n",
                skippedDatagrams, skippedConnections);
    std::puts("traffic estimates: endpoint perspective, IPv4 20 + UDP 8 or TCP 20 per packet. "
              "No options, fragmentation, tunnels or link headers. UDP counts successful "
              "socket calls including protocol overhead and retries, grouped by port pair. "
              "TCP_INFO is sampled before close. Later teardown, duplicate RX bytes and "
              "offload effects may differ from wire traffic.");
    std::fflush(stdout);
}
}

extern "C" int __wrap_main(int argc, char** argv) {
    Configure(argc, argv);
    const int result = __real_main(argc, argv);
    if (basePort) Report();
    basePort = 0;
    return result;
}

extern "C" ssize_t __wrap_sendto(int fd, const void* data, size_t size, int flags,
                                  const sockaddr* peer, socklen_t length) {
    const auto result = __real_sendto(fd, data, size, flags, peer, length);
    if (basePort) {
        const int saved = errno;
        Datagram(fd, peer, length, result, true, saved);
        errno = saved;
    }
    return result;
}

extern "C" ssize_t __wrap_recvfrom(int fd, void* data, size_t size, int flags,
                                    sockaddr* peer, socklen_t* length) {
    const auto result = __real_recvfrom(fd, data, size, flags, peer, length);
    if (basePort && result >= 0 && length && !(flags & MSG_PEEK)) {
        const int saved = errno;
        Datagram(fd, peer, *length, result, false, 0);
        errno = saved;
    }
    return result;
}

extern "C" int __wrap_accept(int fd, sockaddr* peer, socklen_t* length) {
    const int result = __real_accept(fd, peer, length);
    if (basePort && result >= 0 && length) {
        const int saved = errno;
        Track(result, peer, *length);
        errno = saved;
    }
    return result;
}

extern "C" int __wrap_connect(int fd, const sockaddr* peer, socklen_t length) {
    const int result = __real_connect(fd, peer, length);
    if (client && basePort && (!result || errno == EINPROGRESS || errno == EINTR)) {
        const int saved = errno;
        Track(fd, peer, length);
        errno = saved;
    }
    return result;
}

extern "C" int __wrap_close(int fd) {
    if (basePort) {
        const int saved = errno;
        if (const unsigned remote = Remove(fd)) {
            Tcp(fd, remote);
            std::fflush(stdout);
        }
        errno = saved;
    }
    return __real_close(fd);
}
#endif
