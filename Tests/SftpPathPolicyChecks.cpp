#include "../Components/Ssh/SftpPathPolicy.h"
#include "../Components/Ssh/TunnelWriteQueue.h"

#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace Foundation;
namespace {
    void Check(bool ok, const char* reason) {
        if (!ok) throw std::runtime_error(reason);
    }
}

int main() {
    try {
        using namespace SftpPathPolicy;
        const std::string leaf = "tool-set_2.1";
        const std::string root = "/C:/Users/xxx/有 空格/" + leaf;
        Check(WindowsDrive(root) && AllowedDirectory(root) && AllowedDirectory("/D:/work"), "valid Windows path");
        Check(AllowedExecutable("工具 A.ExE", true) && AllowedExecutable("helper.exe", true),
            "Windows executable suffix");
        Check(Command(root, "工具 A.ExE") == "\"C:\\Users\\xxx\\有 空格\\" + leaf + "\\工具 A.ExE\"",
            "quoted Windows executable");
        const auto posix = "/a/有 空格/" + leaf;
        Check(!WindowsDrive(posix) && AllowedDirectory(posix) && AllowedDirectory("/work"), "valid Linux path");
        Check(AllowedExecutable("工具 B", false) && Command(posix, "工具 B") == "'" + posix + "/工具 B'",
            "quoted Linux executable");
        Check(Command(posix, "worker-2") == "'" + posix + "/worker-2'", "caller-selected file name");
        Check(std::string_view(QueryCommand) == "/usr/bin/uname -sm", "platform query");
        Check(Platform("Linux x86_64\n") == eSftpPlatform::LinuxAmd64 &&
            Platform("Linux aarch64\n") == eSftpPlatform::LinuxArm64, "Linux architectures");
        for (const auto* output : {"", "Linux armv7l\n", "Darwin arm64\n", "Linux x86_64\nextra\n",
            "Linux x86_64 \n", " Linux aarch64\n", "Linux x86_64\n\n"}) {
            Check(Platform(output) == eSftpPlatform::Unknown, "unexpected platform response");
        }
        for (const auto* path : {"", "/", "/C:/", "C:/test", "relative", "//server/work", "/tmp/..", "/1:/test"}) {
            Check(!AllowedDirectory(path) && Command(path, "helper.exe").empty(), "invalid path accepted");
        }
        for (const auto* part : {".", "..", "", "A.", "a ", "con.txt", "Lpt1", "aux", "abc/..", "a\\b",
            "A:stream", "a&b", "%HOME%", "a|b", "a!b", "a^b", "a>b", "a<b", "a;b", "a\x60", "a$b",
            "a\"b", "a'b", "(abc)", "a\tb", "a\nb", "a\rb", "a?b", "a*b"}) {
            Check(!AllowedDirectory(std::string("/C:/") + part + "/" + leaf), "invalid component accepted");
            Check(Command(std::string("/tmp/") + part + "/" + leaf, "worker").empty(), "unsafe Linux path accepted");
            Check(!AllowedExecutable(part, false) && Command(posix, part).empty(), "unsafe executable accepted");
        }
        for (const auto* name : {"tool", "tool.com", "tool.exe.bak", "tool.exe ", "NUL.exe", "COM2.exe",
            "dir/tool.exe", "../tool.exe", "/tool.exe", "C:\\tool.exe", "a&b.exe", "a\"b.exe", "%a%.exe"}) {
            Check(!AllowedExecutable(name, true) && Command(root, name).empty(), "invalid Windows executable");
        }
        Check(!AllowedExecutable("dir/tool", false) && !AllowedExecutable("/tool", false),
            "executable must be a root file");
        const std::string_view nulName("a\0b.exe", 7);
        Check(!AllowedDirectory(std::string("/C:/a\0b/", 8) + leaf) && Command(root, nulName).empty() &&
            Command(posix, nulName).empty(), "NUL accepted");
        Check(!AllowedRelative("a/../b") && !AllowedRelative("COM1/x") &&
            !AllowedRelative("/root") && !AllowedRelative("a//b") && !AllowedRelative("x:stream") &&
            AllowedRelative("data/资源/asset.bin"), "manifest components");

        std::vector<char> frame(4 * 1024 * 1024 + 4, 'X');
        TunnelWriteQueue queue;
        Check(queue.Append(frame.data(), frame.size()), "complete length-prefixed frame");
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

        // A shell can queue new input while a short channel write is being
        // retried. The next write must finish the unmodified original span.
        Check(queue.Append("abcdef", 6, 6), "shell queue fill");
        const auto original = queue.Front();
        queue.Consume(2);
        Check(queue.Append("gh", 2, 6) && !queue.Append("ij", 2, 6), "short write capacity");
        const auto retry = queue.Front();
        Check(retry.data() == original.data() + 2 &&
            std::string_view(retry.data(), retry.size()) == "cdef", "short write retry");
        queue.Consume(retry.size());
        const auto next = queue.Front();
        Check(std::string_view(next.data(), next.size()) == "gh", "queued shell input intact");
        std::cout << "SFTP path, process and tunnel pressure checks passed\n";
        return 0;
    }
    catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
