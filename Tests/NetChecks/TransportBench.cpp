#include "Net.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <exception>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

// Standalone owner, like NetChecks. All application state and callbacks stay
// on this thread. Net::Release joins the worker before any target is destroyed.
namespace Foundation {
class Foundation {
public:
    static Net* Create() { return new Net; }
};
}

namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using Time = Clock::time_point;
using Foundation::Net;

struct Host final : Foundation::FoundationApi {
    bool Initialize(int, char**) override { return true; }
    bool Launch() override { return true; }
    void Release() override {}
    const char* GetLaunchArg(const std::string&) const override { return nullptr; }
    Foundation::INetApi* NetApi() const override { return nullptr; }
    Foundation::ISshApi* SshApi() const override { return nullptr; }
    Foundation::ISystemApi* SystemApi() const override { return nullptr; }
    Foundation::ITimerApi* TimerApi() const override { return nullptr; }
    Foundation::IHttpApi* HttpApi() const override { return nullptr; }
    Foundation::IMemoryApi* MemoryApi() const override { return nullptr; }
    Foundation::IMysqlApi* MysqlApi() const override { return nullptr; }
    Foundation::IRedisApi* RedisApi() const override { return nullptr; }
    Foundation::ITaskApi* TaskApi() const override { return nullptr; }
    Foundation::IWebSocketsApi* WebSocketsApi() const override { return nullptr; }
    void Update() override {}
    void RegisterLogEvent(fLogEvent) override {}
    void SetLogTagFunction(fGetLogTagByLevel) override {}
    bool SetLogInfo(const std::string&, const std::string&) override { return true; }
    void LogAsync(int, const char*, bool, const char*, int) override {}
    void LogSync(int, const char*, bool, const char*, int) override {}

#if defined(_WIN32)
    // A regular Sleep(1) can add a full Windows timer tick to every RTT.
    HANDLE Timer = CreateWaitableTimerExW(nullptr, nullptr, 0x2 /* high resolution */,
                                         TIMER_MODIFY_STATE | SYNCHRONIZE);
    ~Host() override { if (Timer) CloseHandle(Timer); }
    Host() = default;
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;
#endif
    void Idle() {
#if defined(_WIN32)
        LARGE_INTEGER due{};
        due.QuadPart = -5000; // 500 us, relative
        if (Timer && SetWaitableTimer(Timer, &due, 0, nullptr, nullptr, FALSE)) {
            WaitForSingleObject(Timer, 10);
            return;
        }
#endif
        std::this_thread::sleep_for(500us);
    }
};

// A complete message is 32..1200 bytes, including this big-endian header.
// Magic, byte count, 128-bit experiment tag, client run ID, sequence, zero fill.
constexpr int Header = 32;
constexpr int MaxSize = 1200;
constexpr int MaxRate = 500;
constexpr int MaxSeconds = 600;
using Packet = std::array<unsigned char, MaxSize>;
using Tag = std::array<unsigned char, 16>;

struct Options {
    bool Server = false;
    std::string Ip, Allowed = "127.0.0.1", Local = "0.0.0.0", Mode;
    UInt16 Port = 0;
    Tag Token{};
    int Seconds = 0, Rate = 50, BusyMs = 0, Bytes = 128;
};

bool Number(std::string_view text, int low, int high, int& out, int base = 10) {
    if (text.empty() || text.front() == '-') return false;
    const auto end = text.data() + text.size();
    const auto parsed = std::from_chars(text.data(), end, out, base);
    return parsed.ec == std::errc{} && parsed.ptr == end && out >= low && out <= high;
}

bool IPv4(const std::string& text, bool bind) {
    in_addr addr{};
    if (inet_pton(AF_INET, text.c_str(), &addr) != 1) return false;
    const auto ip = ntohl(addr.s_addr);
    return (bind && ip == 0) || (ip >= 0x01000000u && ip < 0xe0000000u);
}

bool Parse(int argc, char** argv, Options& o) {
    if (argc < 6) return false;
    o.Server = std::string_view(argv[1]) == "server";
    o.Ip = argv[2];
    int port = 0;
    const std::string_view tag(argv[4]);
    if (!IPv4(o.Ip, o.Server) || !Number(argv[3], 1, 65534, port) || tag.size() != 32
        || !Number(argv[5], 1, o.Server ? 3600 : MaxSeconds, o.Seconds)) return false;
    o.Port = static_cast<UInt16>(port);
    for (size_t i = 0; i < o.Token.size(); ++i) {
        int byte = 0;
        if (!Number(tag.substr(2 * i, 2), 0, 255, byte, 16)) return false;
        o.Token[i] = static_cast<unsigned char>(byte);
    }
    if (o.Server) {
        if (argc == 7) o.Allowed = argv[6];
        return argc <= 7 && IPv4(o.Allowed, false);
    }
    if (std::string_view(argv[1]) != "client" || argc < 7 || argc > 11) return false;
    o.Mode = argv[6];
    if (argc == 11) o.Local = argv[10];
    return (o.Mode == "udp" || o.Mode == "reliable" || o.Mode == "tcp")
        && (argc < 8 || Number(argv[7], 1, MaxRate, o.Rate))
        && (argc < 9 || Number(argv[8], 0, 240, o.BusyMs))
        && (argc < 10 || Number(argv[9], Header, MaxSize, o.Bytes))
        && (argc < 11 || (o.Mode == "udp" && IPv4(o.Local, true)));
}

void Put(unsigned char* p, std::uint32_t n) {
    n = htonl(n);
    std::memcpy(p, &n, sizeof(n));
}

std::uint32_t Get(const unsigned char* p) {
    std::uint32_t n;
    std::memcpy(&n, p, sizeof(n));
    return ntohl(n);
}

double Ms(Clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); }

void Distribution(const char* name, std::vector<double>& values) {
    if (values.empty()) {
        std::printf("%s_ms samples=0\n", name);
        return;
    }
    std::sort(values.begin(), values.end());
    const auto percentile = [&](size_t n) { return values[(n * values.size() - 1) / 100]; };
    std::printf("%s_ms samples=%zu p50=%.3f p95=%.3f p99=%.3f max=%.3f\n", name,
                values.size(), percentile(50), percentile(95), percentile(99), values.back());
}

struct Sample {
    Time Sent{};
    bool Accepted = false, Received = false;
};

struct Trial {
    const Options& O;
    const std::uint32_t Run = static_cast<std::uint32_t>(Clock::now().time_since_epoch().count());
    bool Ready = false, Stopped = false;
    int Sent = 0, Retries = 0, Duplicates = 0, Reordered = 0, Rejected = 0;
    int Echoed = 0, EchoFailed = 0, Limited = 0, Errors = 0;
    std::uint32_t Highest = 0;
    std::vector<Sample> Samples;
    std::vector<double> Rtt, Latency, Lag, Gaps;
    Time Start{}, Deadline{}, LastRefill{};
    double Credits = 250;

    explicit Trial(const Options& o) : O(o) {}

    // Shared across every transport and connection, with room for one
    // 250ms catch-up burst. There is no queue or retry for server replies.
    bool Permit(Time now) {
        if (now >= Deadline) return false;
        Credits = (std::min)(250.0, Credits + Ms(now - LastRefill)); // 1000/s
        LastRefill = now;
        if (Credits < 1) { ++Limited; return false; }
        --Credits;
        return true;
    }

    Time Due(std::uint32_t seq) const {
        return Start + std::chrono::nanoseconds(1000000000LL * seq / O.Rate);
    }

    // 0 means wait for more TCP bytes. Reject malformed streams and never
    // echo a prefix of an oversized datagram.
    int Receive(const void* data, int size, bool stream) {
        if (size < Header) return stream ? 0 : -1;
        const auto* p = static_cast<const unsigned char*>(data);
        const auto length = Get(p + 4);
        const auto seq = Get(p + 28);
        if (std::memcmp(p, "GSB1", 4) || std::memcmp(p + 8, O.Token.data(), 16)
            || length < Header || length > MaxSize || seq >= MaxRate * MaxSeconds) return -1;
        const int count = static_cast<int>(length);
        if (stream && count > size) return 0;
        if ((!stream && count != size) || std::any_of(p + Header, p + count,
            [](unsigned char b) { return b != 0; })) return -1;
        const auto now = Clock::now();
        if (O.Server) return Permit(now) ? count : -1;
        if (count != O.Bytes || Get(p + 24) != Run || seq >= Samples.size()
            || !Samples[seq].Accepted) return -1;
        auto& s = Samples[seq];
        if (s.Received) { ++Duplicates; return count; }
        s.Received = true;
        if (seq < Highest) ++Reordered;
        Highest = (std::max)(Highest, seq);
        Rtt.push_back(Ms(now - s.Sent));
        Latency.push_back(Ms(now - Due(seq)));
        return count;
    }

    void Echo(bool ok) { if (ok) ++Echoed; else ++EchoFailed; }
};

template<class Base>
struct Link : Base {
    Trial* Owner = nullptr;
    void OnConnected() override { if (!Owner->O.Server) Owner->Ready = true; }
    void OnConnectFailed() override { OnDisconnected(); }
    void OnDisconnected() override { if (!Owner->O.Server) Owner->Stopped = true; }
};

struct TcpLink final : Link<Foundation::ITcpSession> {
    int OnReceive(const void* data, int size) override {
        const int count = Owner->Receive(data, size, true);
        if (count < 0) { ++Owner->Rejected; Close(); return 0; }
        if (count && Owner->O.Server) {
            Send(data, count); // TCP Send is void. Count submissions only.
            Owner->Echo(true);
        }
        return count;
    }
};

struct ReliableLink final : Link<Foundation::IReliableUdper> {
    void OnReceive(const void* data, int size) override {
        if (Owner->Receive(data, size, false) < 0) { ++Owner->Rejected; return; }
        if (Owner->O.Server) Owner->Echo(Send(data, size));
    }
};

struct Datagram final : Foundation::IUdper {
    Trial* Owner = nullptr;
    void OnClosed() override { Owner->Stopped = true; }
    void OnReceive(const std::string& ip, UInt16 port, const void* data, int size) override {
        const auto& o = Owner->O;
        if ((o.Server ? ip != o.Allowed : ip != o.Ip || port != o.Port + 1)
            || Owner->Receive(data, size, false) < 0) { ++Owner->Rejected; return; }
        if (o.Server) Owner->Echo(Send(ip, port, data, size));
    }
};

struct Listeners final : Foundation::ITcpServer, Foundation::IReliableUdpServer {
    Trial* Owner = nullptr;
    std::array<TcpLink, 8> Tcp;
    std::array<ReliableLink, 8> Reliable;

    template<class T>
    T* Accept(std::array<T, 8>& slots, const std::string& ip) {
        if (ip == Owner->O.Allowed && Clock::now() < Owner->Deadline) {
            for (auto& link : slots) {
                if (link._Pipe) continue;
                link.Owner = Owner;
                return &link;
            }
        }
        ++Owner->Rejected;
        return nullptr;
    }
    Foundation::ITcpSession* OnMallocTcpSession(const std::string& ip, UInt16) override {
        return Accept(Tcp, ip);
    }
    Foundation::IReliableUdper* OnMallocReliableUdper(const std::string& ip, UInt16) override {
        return Accept(Reliable, ip);
    }
    void OnError(Foundation::ITcpSession*) override { ++Owner->Errors; }
    void OnError(Foundation::IReliableUdper*) override { ++Owner->Errors; }
    void OnRelease() override { Owner->Stopped = true; }
};

int Serve(Net& net, Host& host, Trial& t, Listeners& listeners, Datagram& udp) {
    const auto& o = t.O;
    listeners.Owner = &t;
    t.Start = t.LastRefill = Clock::now();
    t.Deadline = t.Start + std::chrono::seconds(o.Seconds);
    if (!net.LaunchTcpServer(&listeners, o.Ip, o.Port, 16384)
        || !net.LaunchReliableUdpServer(&listeners, o.Ip, o.Port)
        || !net.LaunchUdper(&udp, o.Ip, static_cast<UInt16>(o.Port + 1))) {
        std::fprintf(stderr, "Cannot bind TCP/reliable %d or UDP %d\n", o.Port, o.Port + 1);
        return 1;
    }
    std::printf("READY bind_ip=%s tcp_listen=%d reliable_udp_bind=%d udp_bind=%d allowed=%s seconds=%d\n",
                o.Ip.c_str(), o.Port, listeners.LocalPort(),
                udp.LocalPort(), o.Allowed.c_str(), o.Seconds);
    std::fflush(stdout);
    while (!t.Stopped && Clock::now() < t.Deadline) {
        net.EarlyUpdate(&host);
        host.Idle();
    }
    std::printf("server echoed=%d echo_failed=%d rejected=%d rate_limited=%d errors=%d stopped=%d\n",
                t.Echoed, t.EchoFailed, t.Rejected, t.Limited, t.Errors, t.Stopped);
    return t.Stopped ? 1 : 0;
}

int Measure(Net& net, Host& host, Trial& t, TcpLink& tcp, ReliableLink& reliable, Datagram& udp) {
    const auto& o = t.O;
    const bool raw = o.Mode == "udp", stream = o.Mode == "tcp";
    const auto port = static_cast<UInt16>(o.Port + (raw ? 1 : 0));
    const auto total = static_cast<std::uint32_t>(o.Seconds * o.Rate);
    t.Samples.resize(total);
    t.Rtt.reserve(total);
    t.Latency.reserve(total);
    t.Lag.reserve(total);
    t.Gaps.reserve(static_cast<size_t>(o.Seconds) * 2000);
    tcp.Owner = reliable.Owner = &t;
    const auto dial = Clock::now();
    const bool launched = raw ? net.LaunchUdper(&udp, o.Local, 0)
        : stream ? net.LaunchTcpSession(&tcp, o.Ip, port, 16384)
                 : net.LaunchReliableUdper(&reliable, o.Ip, port);
    t.Ready = raw || t.Ready;
    while (launched && !t.Ready && !t.Stopped && Clock::now() < dial + 5s) {
        net.EarlyUpdate(&host);
        if (!t.Ready) host.Idle();
    }
    if (!launched || !t.Ready || t.Stopped) {
        std::fprintf(stderr, "Cannot launch/connect %s to %s:%d\n", o.Mode.c_str(), o.Ip.c_str(), port);
        return 1;
    }
    Packet packet{};
    std::memcpy(packet.data(), "GSB1", 4);
    Put(packet.data() + 4, static_cast<std::uint32_t>(o.Bytes));
    std::memcpy(packet.data() + 8, o.Token.data(), o.Token.size());
    Put(packet.data() + 24, t.Run);
    const auto send = [&] {
        if (raw) return udp.Send(o.Ip, port, packet.data(), o.Bytes);
        if (!stream) return reliable.Send(packet.data(), o.Bytes);
        tcp.Send(packet.data(), o.Bytes);
        return true;
    };

    std::uint32_t next = 0;
    bool retry = false;
    int stalls = 0, spins = 0;
    t.Start = Clock::now();
    t.Deadline = t.Start + std::chrono::seconds(o.Seconds);
    Time last = t.Start, busy = t.Start;
    // Keep the offered schedule independent of pump stalls. Only retry a
    // rejected local submission once. Never retransmit a missing echo here.
    while (!t.Stopped && Clock::now() < t.Deadline + 2s) {
        const auto now = Clock::now();
        if (now < t.Deadline) {
            t.Gaps.push_back(Ms(now - last));
            if (now - last >= 10ms) ++stalls;
        }
        last = now;
        net.EarlyUpdate(&host);
        while (!t.Stopped && next < total && t.Due(next) <= now && now < t.Deadline) {
            Put(packet.data() + 28, next);
            auto& sample = t.Samples[next];
            sample.Sent = Clock::now();
            if (retry) ++t.Retries;
            sample.Accepted = send();
            if (!sample.Accepted && !retry) { retry = true; break; }
            if (sample.Accepted) {
                ++t.Sent;
                t.Lag.push_back(Ms(sample.Sent - t.Due(next)));
            }
            retry = false;
            ++next;
        }
        if (now >= t.Deadline + 100ms && t.Rtt.size() == static_cast<size_t>(t.Sent)) break;
        if (o.BusyMs && now >= busy && now < t.Deadline) {
            ++spins;
            const auto until = (std::min)(Clock::now() + std::chrono::milliseconds(o.BusyMs), t.Deadline);
            while (Clock::now() < until) {}
            do { busy += 250ms; } while (busy <= now);
        } else host.Idle();
    }
    const int unique = static_cast<int>(t.Rtt.size());
    std::printf("client mode=%s port=%d seconds=%d pps=%d payload_bytes=%d busy_ms=%d "
                "busy_period_ms=250 spins=%d connect_ms=%.3f elapsed_ms=%.3f\n",
                o.Mode.c_str(), port, o.Seconds, o.Rate, o.Bytes, o.BusyMs, spins,
                Ms(t.Start - dial), Ms(Clock::now() - t.Start));
    std::printf("planned=%u sent=%d unsent=%d unique=%d lost=%d loss_pct=%.4f reordered=%d "
                "duplicates=%d send_retries=%d rejected=%d stopped=%d tx_payload_bytes=%d "
                "rx_unique_bytes=%d pump_stalls_10ms=%d\n", total, t.Sent,
                static_cast<int>(total) - t.Sent, unique, t.Sent - unique,
                t.Sent ? 100.0 * (t.Sent - unique) / t.Sent : 0.0, t.Reordered,
                t.Duplicates, t.Retries, t.Rejected, t.Stopped, t.Sent * o.Bytes,
                unique * o.Bytes, stalls);
    Distribution("rtt", t.Rtt);
    Distribution("scheduled_to_echo", t.Latency);
    Distribution("send_lag", t.Lag);
    Distribution("pump_gap", t.Gaps);
    // Missing echoes are a measurement for plain UDP. A partial reliable
    // run must fail even if the peer stopped without sending a close packet.
    if (t.Stopped || !unique || t.Sent != static_cast<int>(total)) return 1;
    if (!raw && (unique != t.Sent || t.Duplicates || t.Reordered)) {
        std::fprintf(stderr, "Incomplete or out-of-order reliable trial. Check the server lifetime.\n");
        return 1;
    }
    return 0;
}
}

int main(int argc, char** argv) {
    Options options;
    if (!Parse(argc, argv, options)) {
        std::fprintf(stderr,
            "server <bindIPv4> <port> <32hex> <seconds 1..3600> [allowedIPv4=127.0.0.1]\n"
            "client <IPv4> <port> <32hex> <seconds 1..600> <udp|reliable|tcp> "
            "[pps=50 (1..500)] [busyMs=0 (0..240)] [payloadBytes=128 (32..1200)] [udpLocalIPv4]\n");
        return 2;
    }
    Host host;
    Trial trial(options);
    Listeners listeners;
    TcpLink tcp;
    ReliableLink reliable;
    Datagram udp;
    udp.Owner = &trial;
    Net* net = nullptr;
    int result = 1;
    try {
        net = Foundation::Foundation::Create();
        if (!net->Initialize(&host) || !net->Launch(&host)) {
            std::fprintf(stderr, "Network worker startup failed\n");
        } else {
            result = options.Server ? Serve(*net, host, trial, listeners, udp)
                                    : Measure(*net, host, trial, tcp, reliable, udp);
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Benchmark failed: %s\n", error.what());
    } catch (...) {
        std::fprintf(stderr, "Benchmark failed\n");
    }
    if (net) net->Release(&host);
    delete net;
    return result;
}
