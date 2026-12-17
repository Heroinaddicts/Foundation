#include <Foundation/LocalTcp.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <windows.h>
#else
#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

using namespace Foundation;
using namespace std::chrono_literals;
using Bytes = std::vector<std::uint8_t>;
using Kind = LocalTcpEventType;

namespace {
void Check(bool ok, const char* where) {
    if (!ok) throw std::runtime_error(where);
}

template<class F> void Until(F step, const char* what) {
    const auto deadline = std::chrono::steady_clock::now() + 6s;
    unsigned retries = 0;
    do {
        if (step()) return;
        if (++retries % 16 == 0) std::this_thread::sleep_for(1ms);
        else std::this_thread::yield();
    } while (std::chrono::steady_clock::now() < deadline);
    throw std::runtime_error(what);
}

LocalTcpEvent Next(LocalTcp& host, Kind kind, LocalTcp* other = nullptr) {
    LocalTcpEvent event;
    Until([&] {
        if (other) other->Pump();
        host.Pump();
        return host.Poll(event);
    }, "missing event");
    Check(event.Peer && event.Type == kind, "unexpected event type or zero peer");
    return event;
}

void Pair(LocalTcp& server, LocalTcp& client, std::uint32_t& a, std::uint32_t& b) {
    Check(client.Connect(server.Port()), "Connect");
    b = Next(client, Kind::Connected, &server).Peer;
    a = Next(server, Kind::Connected, &client).Peer;
}

void TestLifecycle() {
    LocalTcp server, client;
    Check(!server.Listen(0, 33) && !server.Listen(0, 0) && !client.Connect(0), "invalid limits");
    Check(server.Listen(0) && server.Port() != 0, "ephemeral port");
    Check(!client.Listen(server.Port()) && !client.LastError().empty(), "duplicate bind");
    std::uint32_t a, b;
    Pair(server, client, a, b);
    Check(!client.Connect(server.Port()) && !server.Listen(0), "active endpoint replaced");
    Check(!server.Send(0, {}) && !server.Send(a, Bytes(LocalTcp::MaxFrameBytes + 1)), "invalid send");
    Bytes original{1, 0, 255};
    Check(client.Send(b, original), "send frame");
    original[0] = 9;
    Check(client.Send(b, {}) && client.Send(b, original), "send empty and nonempty");
    Check(Next(server, Kind::Frame, &client).Data == Bytes{1, 0, 255}, "payload copy");
    Check(Next(server, Kind::Frame, &client).Data.empty(), "empty frame");
    Check(Next(server, Kind::Frame, &client).Data == original, "ordered frames");
    client.Disconnect(b);
    client.Disconnect(b);
    Check(Next(client, Kind::Disconnected).Peer == b && client.Port() == 0, "local disconnect");
    Check(Next(server, Kind::Disconnected).Peer == a, "remote disconnect");
    auto oldA = a, oldB = b;
    Pair(server, client, a, b);
    Check(a != oldA && b != oldB && !server.Send(oldA, {}) && !client.Send(oldB, {}), "stale peer");
    const auto port = server.Port();
    server.Close();
    Next(client, Kind::Disconnected);
    LocalTcpEvent untouched;
    untouched.Peer = 37;
    Check(!server.Poll(untouched) && untouched.Peer == 37 && server.Port() == 0, "Close/Poll");
    if (client.Connect(port)) {
        Check(!Next(client, Kind::Disconnected).Error.empty(), "asynchronous refusal");
    } else {
        Check(!client.LastError().empty(), "synchronous refusal");
    }
    Check(server.Listen(0), "listen after close");
    Pair(server, client, a, b);
    client.Close();
    server.Close();
    Check(!client.Poll(untouched) && !server.Poll(untouched), "Close left events");
}

void TestWildcardListener() {
    LocalTcp server, client;
    constexpr std::string_view any = "0.0.0.0";
    // TEST-NET-1 is not assigned on the isolated test host. A fallback
    // to INADDR_ANY would erroneously succeed on an ephemeral port.
    Check(!server.ListenDirect("192.0.2.1", 0, 1) && !server.Port() &&
          server.LastError().starts_with("bind failed"), "unavailable bind must not fall back");
    Check(!server.ListenDirect(any, 0, 0) && !server.ListenDirect(any, 0, LocalTcp::MaxPeers + 1),
          "wildcard limits");
    Check(server.ListenDirect(any, 0, 1) && server.Port(), "explicit IPv4 wildcard");
    const auto port = server.Port();
    LocalTcp other;
    Check(!other.ListenDirect(any, port, 1) && !other.Listen(port) &&
          !other.ListenDirect("127.0.0.1", port, 1) && !other.Port(), "active listener must stay exclusive");
    Check(!client.ConnectDirect(any, server.Port()) && !client.Port() &&
          client.LastError() == "invalid destination IPv4 unicast address", "wildcard destination");
    Check(client.ConnectDirect("127.0.0.1", server.Port()), "loopback to wildcard");
    const auto outbound = Next(client, Kind::Connected, &server).Peer;
    const auto inbound = Next(server, Kind::Connected, &client).Peer;
    Check(client.Send(outbound, Bytes{7, 0, 9}), "send to wildcard");
    const auto frame = Next(server, Kind::Frame, &client);
    Check(frame.Peer == inbound && frame.Data == Bytes{7, 0, 9}, "wildcard receive");
    Check(server.Send(inbound, frame.Data), "wildcard echo");
    const auto echo = Next(client, Kind::Frame, &server);
    Check(echo.Peer == outbound && echo.Data == frame.Data, "wildcard response");
    server.Close();
    Check(Next(client, Kind::Disconnected).Error.empty(), "server initiates orderly close");
    client.Close();
    Check(server.Listen(0), "loopback after wildcard");
    std::uint32_t local, remote;
    Pair(server, client, local, remote);
}

#if defined(__linux__)
void TestDirectRestart() {
    constexpr std::string_view addresses[] = {"0.0.0.0", "127.0.0.1"};
    for (const auto from : addresses) {
        for (const auto to : addresses) {
            LocalTcp server, client, next;
            Check(server.ListenDirect(from, 0, 1), "initial direct listener");
            const auto port = server.Port();
            Check(!next.ListenDirect(to, port, 1), "direct restart must not share active port");
            std::uint32_t local, remote;
            Pair(server, client, local, remote);
            server.Close();
            Check(Next(client, Kind::Disconnected).Error.empty(), "orderly server close");
            // The old server socket is in TIME_WAIT. Do not sleep or change the port.
            Check(next.ListenDirect(to, port, 1) && next.Port() == port, "same-port direct restart");
            Check(!server.ListenDirect(from, port, 1), "restarted listener must stay exclusive");
            Pair(next, client, local, remote);
            Check(client.Send(remote, Bytes{42}), "send after direct restart");
            const auto frame = Next(next, Kind::Frame, &client);
            Check(frame.Peer == local && frame.Data == Bytes{42}, "frame after direct restart");
        }
    }
}
#endif

void TestDirect() {
    LocalTcp server, one, two, extra;
    constexpr std::string_view loop = "127.0.0.1";
    constexpr std::string_view invalid[] = {
        "", "0.0.0.1", "224.0.0.1", "239.1.2.3", "240.0.0.1",
        "0", "0.0.0.00", "0.0.0.0 ", " 0.0.0.0", std::string_view("0.0.0.0\0", 8),
        "255.255.255.255", "192.168.0.255", "127.0.0.256", "127.0.0.1.",
        "localhost", "::1", "+127.0.0.1", "127.0.0.01", "127.1", "127.0.0.1 ",
        std::string_view("127.0.0.1\0x", 11)
    };
    for (auto text : invalid) {
        Check(!server.ListenDirect(text, 0, 1) && server.Port() == 0 && !server.LastError().empty(),
              "invalid listen address");
        Check(!one.ConnectDirect(text, 1234) && one.Port() == 0 && !one.LastError().empty(),
              "invalid connect address");
    }
    Check(!server.ListenDirect(loop, 0, 0) && !server.ListenDirect(loop, 0, LocalTcp::MaxPeers + 1) &&
          !one.ConnectDirect(loop, 0), "direct limits");
    Check(server.ListenDirect(loop, 0, 2) && server.Port(), "direct listen");
    const auto port = server.Port();
    const auto connect = [&](LocalTcp& client) {
        Check(client.ConnectDirect(loop, port), "direct connect");
        const auto outbound = Next(client, Kind::Connected, &server).Peer;
        const auto inbound = Next(server, Kind::Connected, &client).Peer;
        return std::pair{outbound, inbound};
    };
    const auto [a, first] = connect(one);
    const auto [b, second] = connect(two);
    Check(first != second && !server.Listen(0) && server.Port() == port, "direct peer identity");
    Check(extra.ConnectDirect(loop, port), "direct extra connect");
    Until([&] {
        server.Pump();
        extra.Pump();
        LocalTcpEvent event;
        while (extra.Poll(event)) if (event.Type == Kind::Disconnected) return true;
        return false;
    }, "third direct client not rejected");
    Check(one.Send(a, Bytes{0, 1}) && two.Send(b, Bytes{2, 0}), "direct requests");
    const auto req1 = Next(server, Kind::Frame, &one);
    const auto req2 = Next(server, Kind::Frame, &two);
    Check(req1.Peer == first && req1.Data == Bytes{0, 1} && req2.Peer == second &&
          req2.Data == Bytes{2, 0}, "direct routing");
    Check(server.Send(first, req2.Data) && server.Send(second, req1.Data), "direct responses");
    Check(Next(one, Kind::Frame, &server).Data == req2.Data &&
          Next(two, Kind::Frame, &server).Data == req1.Data, "direct responses swapped");
    one.Close();
    two.Close();
    server.Close();
    Check(server.Listen(0), "return to loopback listen");
    std::uint32_t local, remote;
    Pair(server, one, local, remote);
    Check(local != first && local != second && remote != a, "old direct peer reused");
}

void TestSplitAndTruncatedFrames() {
    LocalTcp server;
    Check(server.Listen(0), "raw listener");
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(server.Port());
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    for (int mode = 0; mode < 4; ++mode) {
        const auto raw = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        auto closeRaw = [&] {
#ifdef _WIN32
            closesocket(raw);
#else
            close(raw);
#endif
        };
        try {
            Check(::connect(raw, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0, "raw connect");
            auto peer = Next(server, Kind::Connected).Peer;
            auto put = [&](const Bytes& bytes) {
                const int count = static_cast<int>(bytes.size());
                Check(::send(raw, reinterpret_cast<const char*>(bytes.data()), count, 0) == count, "raw send");
            };
            auto noFrame = [&] {
                for (int i = 0; i < 5; ++i) {
                    server.Pump();
                    LocalTcpEvent event;
                    Check(!server.Poll(event), "partial frame escaped");
                    std::this_thread::sleep_for(1ms);
                }
            };
            if (mode == 0) {
                put({0, 0}); noFrame();
                put({0, 3, 9}); noFrame();
                put({0, 7, 0, 0, 0, 1, 42});
                Check(Next(server, Kind::Frame).Data == Bytes{9, 0, 7}, "split payload");
                Check(Next(server, Kind::Frame).Data == Bytes{42}, "coalesced frame");
            } else if (mode == 1) {
                put({0, 64, 0, 1});
                auto event = Next(server, Kind::Disconnected);
                Check(event.Peer == peer && !event.Error.empty(), "oversize wire length");
            } else {
                if (mode == 2) put({0, 0, 0});
                else put({0, 0, 0, 10, 1});
                noFrame();
            }
        } catch (...) {
            closeRaw();
            throw;
        }
        closeRaw();
        if (mode != 1) {
            auto event = Next(server, Kind::Disconnected);
            Check((mode == 0) == event.Error.empty(), "truncation detail");
        }
    }
}

void TestBackpressure() {
    LocalTcp server, client;
    Check(server.Listen(0), "backpressure listen");
    std::uint32_t a, b;
    Pair(server, client, a, b);
    for (std::size_t i = 0; i < LocalTcp::MaxQueuedFrames; ++i)
        Check(client.Send(b, {}), "frame count before limit");
    Check(!client.Send(b, {}) && client.LastError() == "send queue full", "frame count limit");
    for (std::size_t i = 0; i < LocalTcp::MaxQueuedFrames; ++i)
        Check(Next(server, Kind::Frame, &client).Data.empty(), "queued empty frame");

    Bytes large(LocalTcp::MaxFrameBytes);
    for (int i = 0; i < 2; ++i) {
        large.front() = large.back() = static_cast<std::uint8_t>(i);
        Check(client.Send(b, large), "byte count before limit");
    }
    Check(!client.Send(b, large) && client.LastError() == "send queue full", "byte count limit");
    int sent = 2;
    for (int i = 0; i < 300; ++i) {
        client.Pump(); server.Pump();
        if (sent < 16) {
            large.front() = large.back() = static_cast<std::uint8_t>(sent);
            if (client.Send(b, large)) ++sent;
        }
        if (i % 16 == 0) std::this_thread::sleep_for(1ms);
    }
    int received = 0;
    LocalTcpEvent event;
    auto consume = [&] {
        Check(event.Type == Kind::Frame && event.Peer == a && event.Data.size() == large.size() &&
              event.Data.front() == received && event.Data.back() == received, "large frame order");
        ++received;
    };
    while (server.Poll(event)) consume();
    Check(received == int(LocalTcp::MaxPendingBytes / large.size()), "receive byte limit");
    Until([&] {
        if (sent < 16) {
            large.front() = large.back() = static_cast<std::uint8_t>(sent);
            if (client.Send(b, large)) ++sent;
        }
        client.Pump(); server.Pump();
        while (server.Poll(event)) consume();
        return received == 16;
    }, "receive did not resume");

    for (bool disconnect : {false, true}) {
        for (int batch = 0; batch < 3; ++batch) {
            for (unsigned i = 0; i < 200; ++i) Check(client.Send(b, {}), "small frame");
            for (int i = 0; i < 25; ++i) {
                client.Pump(); server.Pump();
                if (i % 10 == 0) std::this_thread::sleep_for(1ms);
            }
        }
        if (disconnect) server.Disconnect(a);
        for (std::size_t i = 1; i < LocalTcp::MaxPendingEvents; ++i)
            Check(server.Poll(event) && event.Type == Kind::Frame && event.Data.empty(), "event limit");
        if (disconnect) {
            Check(server.Poll(event) && event.Type == Kind::Disconnected && event.Peer == a,
                  "missing reserved terminal event");
        } else {
            Check(!server.Poll(event), "no disconnect reserve");
            for (auto i = LocalTcp::MaxPendingEvents - 1; i < 600; ++i)
                Check(Next(server, Kind::Frame, &client).Data.empty(), "event resume");
        }
    }
}

void TestPeerLimit() {
    LocalTcp server;
    Check(server.Listen(0), "peer listen");
    std::array<LocalTcp, LocalTcp::MaxPeers + 1> clients;
    std::array<std::uint32_t, LocalTcp::MaxPeers> peers{};
    std::array<std::uint32_t, LocalTcp::MaxPeers> outbound{};
    for (std::size_t i = 0; i < peers.size(); ++i) {
        Pair(server, clients[i], peers[i], outbound[i]);
        Check(clients[i].Send(outbound[i], Bytes{static_cast<std::uint8_t>(i)}), "multi send");
    }
    auto& extra = clients.back();
    Check(extra.Connect(server.Port()), "extra connect attempt");
    Until([&] {
        server.Pump(); extra.Pump();
        LocalTcpEvent event;
        while (extra.Poll(event)) if (event.Type == Kind::Disconnected) return true;
        return false;
    }, "33rd connection was not rejected");
    for (auto& client : clients) client.Pump();
    std::array<bool, LocalTcp::MaxPeers> seen{};
    for (unsigned i = 0; i < peers.size(); ++i) {
        const auto event = Next(server, Kind::Frame);
        Check(event.Data.size() == 1 && event.Data[0] < peers.size(), "peer data");
        const auto index = event.Data[0];
        Check(!seen[index] && peers[index] == event.Peer, "peer routing");
        seen[index] = true;
    }
    // Keep all streams busy. One event budget cannot serve every stream.
    for (std::size_t i = 0; i < peers.size(); ++i) {
        for (int j = 0; j < 128; ++j)
            Check(clients[i].Send(outbound[i], Bytes{static_cast<std::uint8_t>(i)}), "busy send");
        clients[i].Pump(); clients[i].Pump();
    }
    std::this_thread::sleep_for(10ms);
    seen.fill(false);
    int frames = 0;
    LocalTcpEvent event;
    auto drain = [&] {
        server.Pump();
        while (server.Poll(event)) {
            Check(event.Type == Kind::Frame && event.Data.size() == 1 && event.Data[0] < peers.size(),
                  "busy stream event");
            seen[event.Data[0]] = true;
            ++frames;
        }
    };
    for (int i = 0; i < 3; ++i) drain();
    for (bool serviced : seen) Check(serviced, "busy stream starved behind other peers");
    Until([&] {
        for (auto& client : clients) client.Pump();
        drain();
        return frames == 128 * LocalTcp::MaxPeers;
    }, "busy streams did not drain");
    server.Disconnect(peers[0]);
    Next(server, Kind::Disconnected);
    std::uint32_t a, b;
    Pair(server, extra, a, b);
    Check(a != peers[0], "reused peer id");
}

#ifdef _WIN32
void TestProcess() {
    LocalTcp server;
    Check(server.Listen(0), "process listen");
    std::wstring exe(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size()));
    Check(length && length < exe.size(), "test executable path");
    exe.resize(length);
    auto command = L"\"" + exe + L"\" " + std::to_wstring(server.Port());
    STARTUPINFOW start{};
    start.cb = sizeof(start);
    PROCESS_INFORMATION child{};
    Check(CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                         nullptr, nullptr, &start, &child) != 0, "start hidden client");
    CloseHandle(child.hThread);
    try {
        const auto id = Next(server, Kind::Connected).Peer;
        Check(Next(server, Kind::Frame).Data == Bytes{5, 0, 7}, "child request");
        Check(server.Send(id, Bytes{8, 0, 9}), "parent reply");
        Next(server, Kind::Disconnected);
        DWORD code = 1;
        Check(WaitForSingleObject(child.hProcess, 5000) == WAIT_OBJECT_0 &&
              GetExitCodeProcess(child.hProcess, &code) && !code, "child exit");
    } catch (...) {
        if (WaitForSingleObject(child.hProcess, 0) == WAIT_TIMEOUT) {
            TerminateProcess(child.hProcess, 1);
            WaitForSingleObject(child.hProcess, 5000);
        }
        CloseHandle(child.hProcess);
        throw;
    }
    CloseHandle(child.hProcess);
}
#endif
}

int main(int argc, char** argv) {
    try {
        if (argc == 2) {
            LocalTcp client;
            Check(client.Connect(static_cast<std::uint16_t>(std::atoi(argv[1]))), "child connect");
            const auto id = Next(client, Kind::Connected).Peer;
            Check(client.Send(id, Bytes{5, 0, 7}), "child send");
            Check(Next(client, Kind::Frame).Data == Bytes{8, 0, 9}, "child reply");
            return 0;
        }
        TestLifecycle();
        TestDirect();
        TestWildcardListener();
#if defined(__linux__)
        TestDirectRestart();
#endif
        TestSplitAndTruncatedFrames();
        TestBackpressure();
        TestPeerLimit();
#ifdef _WIN32
        TestProcess();
        std::puts("hidden child TCP round trip passed");
#endif
        std::puts("lifecycle, framing, backpressure and peer limits passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "LocalTcp: %s\n", error.what());
        return 1;
    }
}
