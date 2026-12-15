#include "../Components/Ssh/SshDebugPolicy.h"
#include "../Components/Ssh/TunnelWriteQueue.h"

#include <iostream>
#include <stdexcept>

using namespace Foundation;
namespace {
    void Check(bool ok, const char* reason) {
        if (!ok) throw std::runtime_error(reason);
    }
}

int main() {
    try {
        using namespace SshDebugPolicy;
        const std::string leaf = "gs-play-12345678-1234-1234-1234-123456789abc";
        const std::string root = "/C:/Users/xxx/有 空格/" + leaf;
        Check(AllowedDirectory(root), "valid Windows path");
        Check(AllowedDirectory("/D:/gs-play-0123456789abcdef0123456789ABCDEF"), "compact UUID");
        Check(Command(root) == "\"C:\\Users\\xxx\\有 空格\\" + leaf +
            "\\GameSproutDebugHost.exe\"", "quoted fixed executable");
        const auto posix = "/a/有 空格/" + leaf;
        Check(AllowedDirectory(posix) && !WindowsDrive(posix), "valid Linux path");
        Check(Command(posix) == "'" + posix + "/GameSproutDebugHost'", "fixed Linux executable");
        Check(WindowsDrive(root) && !AllowedDirectory("//server/" + leaf), "path kind");
        Check(Platform("Linux x86_64\n") == eSftpDebugPlatform::LinuxAmd64 &&
            Platform("Linux aarch64\n") == eSftpDebugPlatform::LinuxArm64, "Linux architectures");
        for (const auto* output : {"", "Linux armv7l\n", "Darwin arm64\n", "Linux x86_64\nextra\n",
            "Linux x86_64 \n", " Linux aarch64\n", "Linux x86_64\n\n"}) {
            Check(Platform(output) == eSftpDebugPlatform::Unknown, "unexpected platform response");
        }
        for (const auto* path : {"/C:/", "/C:/bad/gs-play-42", "C:/test", "relative", "/not-windows",
            "/C:/gs-play-12345678-1234-1234-1234-123456789abz"}) {
            Check(!AllowedDirectory(path), "invalid path accepted");
        }
        for (const auto* part : {".", "..", "", "A.", "a ", "con.txt", "Lpt1", "aux", "abc/..", "a\\b",
            "A:stream", "a&b", "%HOME%", "a|b", "a!b", "a^b", "a>b", "a<b", "a;b", "a\x60", "a$b",
            "a\"b", "a'b", "(abc)", "a\tb", "a\nb", "a\rb", "a?b", "a*b"}) {
            Check(!AllowedDirectory(std::string("/C:/") + part + "/" + leaf), "invalid component accepted");
            Check(Command(std::string("/tmp/") + part + "/" + leaf).empty(), "unsafe Linux path accepted");
        }
        Check(!AllowedDirectory(std::string("/C:/a\0b/", 8) + leaf), "NUL accepted");
        Check(!AllowedRelative("a/../b") && !AllowedRelative("COM1/x") &&
            !AllowedRelative("/root") && !AllowedRelative("a//b") && !AllowedRelative("x:stream") &&
            AllowedRelative("data/资源/asset.bin"), "manifest components");

        std::vector<char> frame(4 * 1024 * 1024 + 4, 'X');
        TunnelWriteQueue queue;
        Check(queue.Append(frame.data(), frame.size()), "complete replication frame");
        auto first = queue.Front();
        Check(first.size() == frame.size() && first[0] == 'X', "front");
        Check(queue.Append(frame.data(), TunnelWriteQueue::Limit - frame.size()), "limit");
        Check(!queue.Append(frame.data(), 1), "limit + 1");
        Check(queue.Front().data() == first.data() && queue.Front().size() == first.size(),
            "retry data must remain stable");
        queue.Consume(1024);
        Check(queue.Append(frame.data(), 1024) && !queue.Append(frame.data(), 1), "partial accounting");
        std::size_t drained = 0;
        while (!queue.Front().empty()) {
            const auto n = queue.Front().size();
            drained += n;
            queue.Consume(n);
        }
        Check(drained == TunnelWriteQueue::Limit, "truncated queued data");
        Check(!queue.Append(frame.data(), TunnelWriteQueue::Limit + 1), "oversized chunk");
        std::cout << "Debug path, launcher command and tunnel pressure checks passed\n";
        return 0;
    }
    catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
