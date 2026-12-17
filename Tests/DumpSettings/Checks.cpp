#define FOUNDATION_UTILS_XDUMPER_BUILD
#include "XDumper.hpp"

int main(int argc, char** argv) {
    if (argc != 2) return 1;
    const bool configured = std::string(argv[1]) == "explicit";
    using namespace FoundationUtils;
    const DumpSettings settings{"local dumps", "run/id", "42"};
    auto& dumper = configured ? XDumper::GetInstance(settings) : XDumper::GetInstance();
    if (&dumper != &XDumper::GetInstance({"other", "other", "other"})) return 2;
#if defined(_WIN32)
    const std::filesystem::path directory(s_RunArtifactDirectoryWindows);
    if (std::wstring(s_RunIdWindows) != (configured ? L"run/id" : L"unmanaged")) return 3;
#else
    const std::filesystem::path directory(s_ArtifactDirectoryName);
    std::ifstream summary(directory / "core-context.txt");
    const std::string content(std::istreambuf_iterator<char>{summary}, {});
    if (content.find(configured ? "run_id=run/id\n" : "run_id=unmanaged\n") == std::string::npos) return 3;
#endif
    if (!std::filesystem::is_directory(directory) || std::filesystem::exists("ignored")) return 4;
    if (directory.parent_path().parent_path() != (configured ? "local dumps" : "Dump")) return 5;
    if (!directory.parent_path().filename().string().starts_with(configured ? "run_id_" : "unmanaged")) return 6;
    if (!directory.filename().string().starts_with(configured ? "generation-42_" : "generation-unknown")) return 7;
    return 0;
}
