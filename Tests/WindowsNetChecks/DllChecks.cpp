#include <WinSock2.h>
#include "FoundationExport.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>

namespace {
const auto owner = GetCurrentThreadId();

void Check(bool ok, const char* label) {
    if (!ok || owner != GetCurrentThreadId()) {
        std::fprintf(stderr, "FAIL: %s\n", label);
        std::exit(1);
    }
}

struct Endpoint final : Foundation::ITcpSession {
    bool Active;
    int Opens = 0, Closes = 0;
    std::string Data;
    explicit Endpoint(bool active) : Active(active) {}

    void OnConnected() override {
        Check(IsActiveConnect() == Active && RemoteIp() == "127.0.0.1" && RemotePort() > 0, "metadata");
        ++Opens;
        if (Active) Send("ab", 2);
    }

    int OnReceive(const void* bytes, int size) override {
        Check(Opens == 1 && !Closes, "event order");
        if (size < 4) return 0;
        Data.append(static_cast<const char*>(bytes), size);
        if (Active) {
            Close();
            Send("ignored", 7);
        } else Send(bytes, size);
        return size;
    }

    void OnConnectFailed() override { Check(false, "connection failed"); }
    void OnDisconnected() override {
        Check(!_Pipe && !Closes && Opens == 1, "unique disconnect");
        ++Closes;
    }
};

struct Listener final : Foundation::ITcpServer {
    Endpoint Peer{false};
    Foundation::ITcpSession* OnMallocTcpSession(const std::string& ip, UInt16 port) override {
        Check(ip == "127.0.0.1" && port, "incoming endpoint");
        return &Peer;
    }
    void OnError(Foundation::ITcpSession*) override { Check(false, "listen error"); }
    void OnRelease() override { Check(false, "accept error"); }
};
}

int main(int argc, char** argv) {
    Check(argc == 2, "expected isolated runtime directory");
    auto* api = Foundation::GetFoundationApi(argv[1]);
    Check(api && api->Initialize(argc, argv) && api->Launch(), "launch Foundation");
    auto release = reinterpret_cast<Foundation::fReleaseFoundation>(
        GetProcAddress(GetModuleHandleW(L"Foundation.dll"), "ReleaseFoundation"));
    Check(release != nullptr, "ReleaseFoundation export");

    SOCKET probe = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in addr{};
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_family = AF_INET;
    int length = sizeof(addr);
    Check(!bind(probe, reinterpret_cast<sockaddr*>(&addr), length)
          && !getsockname(probe, reinterpret_cast<sockaddr*>(&addr), &length), "port");
    closesocket(probe);
    const UInt16 port = ntohs(addr.sin_port);
    Listener server;
    Endpoint client(true);
    auto* net = api->NetApi();
    Check(net->LaunchTcpServer(&server, "127.0.0.1", port, 64), "server launch");
    Check(net->LaunchTcpSession(&client, "127.0.0.1", port, 64), "client launch");
    const auto begin = std::chrono::steady_clock::now();
    bool tail = false;
    while (!server.Peer.Closes || !client.Closes) {
        api->Update();
        const auto elapsed = std::chrono::steady_clock::now() - begin;
        if (!tail && client.Opens && elapsed > std::chrono::milliseconds(100)) {
            client.Send("cd", 2);
            tail = true;
        }
        Check(elapsed < std::chrono::seconds(8), "round trip timeout");
        Sleep(1);
    }
    Check(client.Data == "abcd" && server.Peer.Data == client.Data, "stream reassembly");
    server.Release();
    release(api);
    std::puts("PASS DLL TCP server/client callbacks, split input, echo and shutdown");
}
