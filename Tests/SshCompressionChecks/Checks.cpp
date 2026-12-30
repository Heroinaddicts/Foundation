#include "SshRoute.h"

#include <iostream>
#include <stdexcept>
#include <string_view>

namespace Foundation {
    // This target links SshRoute directly, without the TCP worker. Feed only
    // a peer identification string and stop before any host key or credential.
    class Net final : public INetApi, public ITcpPipe, public ITimerApi {
    public:
        std::string wire;
        bool LaunchTcpSession(ITcpSession* session, const std::string&, UInt16, int) override {
            session->SetPipe(this);
            session->OnTcpSessionEvent(eTcpSessionEvent::Connected);
            return true;
        }
        bool LaunchTcpServer(ITcpServer*, const std::string&, UInt16, int) override { return false; }
        bool LaunchUdper(IUdper*, const std::string&, UInt16) override { return false; }
        bool LaunchReliableUdper(IReliableUdper*, const std::string&, UInt16) override { return false; }
        bool LaunchReliableUdpServer(IReliableUdpServer*, const std::string&, UInt16) override { return false; }
        void Send(const void* data, int size, bool) override { wire.append(static_cast<const char*>(data), size); }
        void DetachSession(ITcpSession* session) override { session->SetPipe(nullptr); }
        std::string RemoteIp() const override { return {}; }
        int RemotePort() const override { return 0; }
        bool IsActiveConnect() const override { return true; }
        void Pause() override {}
        void Resume() override {}
        void Close() override {}
        void StartTimer(ITimer*, int, int, int, int, UInt64, const char*, int) override {}
        void KillTimer(ITimer*, int, UInt64, const char*, int) override {}
        void PauseTimer(ITimer*, int, UInt64) override {}
        void ResumeTimer(ITimer*, int, UInt64) override {}
        bool IsExistsTimer(ITimer*, int, UInt64) override { return false; }
    };
}

namespace {
    using namespace Foundation;
    using probe::Failure;

    void Check(bool ok, const char* reason) {
        if (!ok) throw std::runtime_error(reason);
    }

    std::uint32_t Length(std::string_view& input) {
        Check(input.size() >= 4, "truncated SSH length");
        std::uint32_t value = 0;
        for (unsigned char ch : input.substr(0, 4)) value = value * 256 + ch;
        input.remove_prefix(4);
        return value;
    }

    bool HasDelayedCompression() {
        auto* session = libssh2_session_init();
        Check(session != nullptr, "libssh2 session unavailable");
        bool supported = false;
        if (libssh2_session_flag(session, LIBSSH2_FLAG_COMPRESS, 1) == 0) {
            const char** methods = nullptr;
            const int count = libssh2_session_supported_algs(session, LIBSSH2_METHOD_COMP_CS, &methods);
            for (int i = 0; i < count; ++i)
                supported |= std::string_view(methods[i]) == "zlib@openssh.com";
            if (methods) libssh2_free(session, methods);
        }
        libssh2_session_free(session);
        return supported;
    }

    std::string CheckOffer(SshConnectOptions options, Failure failure, std::string_view expected,
                           std::string_view peer = {}) {
        probe::failure = failure;
        probe::attempts = 0;
        const bool target = options._JumpHosts.empty();
        Net net;
        bool finished = false;
        SshRoute route(options, [&](auto...) { finished = true; }, {}, {}, {});
        Check(route.Start(&net, &net), "route rejected");
        constexpr char banner[] = "SSH-2.0-OfflineFixture\r\n";
        route.OnReceive(banner, sizeof(banner) - 1);
        Check(!finished, "handshake terminated before peer key exchange");
        Check(probe::attempts == int(target && options._PreferUploadCompression), "wrong hop enabled compression");

        std::string_view packet(net.wire);
        const auto line = packet.find('\n');
        Check(packet.starts_with("SSH-2.0-") && line != packet.npos, "missing SSH banner");
        packet.remove_prefix(line + 1);
        std::string offer(packet);
        const auto size = Length(packet);
        Check(size == packet.size() && size >= 18 && packet[1] == 20, "missing SSH_MSG_KEXINIT");
        packet.remove_prefix(18); // padding length, message type and 16-byte cookie
        for (int i = 0; i < 8; ++i) {
            const auto length = Length(packet);
            Check(length <= packet.size(), "truncated SSH name-list");
            const auto methods = packet.substr(0, length);
            if (i == 6 || i == 7) {
                std::cout << (target ? "target" : "jump") << (i == 6 ? " upload " : " download ")
                          << methods << '\n';
                Check(methods == (i == 6 ? expected : "none"), "unexpected compression offer");
            }
            packet.remove_prefix(length);
        }
        if (!peer.empty()) {
            // Use a second real KEXINIT as a peer offering only "none".
            // A common method must be selected before libssh2 starts KEX.
            const auto before = net.wire.size();
            route.OnReceive(peer.data(), static_cast<int>(peer.size()));
            const auto next = std::string_view(net.wire).substr(before);
            Check(!finished && next.size() >= 6 && next[5] >= 30 && next[5] <= 49,
                  "could not negotiate with an uncompressed peer");
            std::cout << "none-only peer reached key exchange\n";
        }
        return offer;
    }
}

int main() {
    if (libssh2_init(0)) return 2;
    int result = 0;
    try {
        SshConnectOptions options;
        Check(!options._PreferUploadCompression, "compression must be opt in");
        const bool supported = HasDelayedCompression();
        const auto plain = CheckOffer(options, Failure::None, "none");
        options._PreferUploadCompression = true;
        CheckOffer(options, Failure::None, supported ? "zlib@openssh.com,none" : "none", plain);
        CheckOffer(options, Failure::Flag, "none");
        CheckOffer(options, Failure::MissingDelayed, "none");
        CheckOffer(options, Failure::Downstream, "none");
        CheckOffer(options, Failure::Upstream, "none");
        options._JumpHosts.emplace_back();
        CheckOffer(options, Failure::None, "none");
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    libssh2_exit();
    return result;
}
