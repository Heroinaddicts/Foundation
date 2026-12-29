#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

// Stand in for both Git and vcpkg. No network, checkout or package operations.
int main(int argc, char** argv) {
    if (std::string(argv[0]).find("helper.exe") != std::string::npos) {
        std::ofstream(std::string(argv[0]) + ".ran") << "unexpected";
        return 6;
    }
    if (argc < 2) return 1;
    const std::string command = argv[1];
    if (command == "--version") {
        std::cout << "git version 2.40.0\n";
    } else if (argc == 5 && command == "-C" && std::string(argv[3]) == "rev-parse") {
        std::cout << "fixture-revision\n";
    } else if (command == "make-foreign") {
        // Change only the COFF machine field in a private copy of this fixture.
        std::ifstream source(argv[0], std::ios::binary);
        std::string image(std::istreambuf_iterator<char>(source), {});
        if (image.size() < 64) return 2;
        std::uint32_t pe;
        std::memcpy(&pe, image.data() + 60, sizeof(pe));
        if (pe > image.size() - 6 || image.compare(pe, 4, "PE\0\0", 4)) return 3;
        const std::uint16_t arm64 = 0xaa64;
        std::memcpy(image.data() + pe + 4, &arm64, sizeof(arm64));
        std::ofstream out("foreign.exe", std::ios::binary);
        out.write(image.data(), image.size());
        if (!out) return 4;
    } else if (command == "version") {
        std::ofstream("probes", std::ios::app) << "v";
        if (std::ifstream("reject-version")) {
            std::cerr << "fixture version rejected\n";
            return 23;
        }
    } else if (command == "install") {
        const char* downloads = std::getenv("VCPKG_DOWNLOADS");
        std::ofstream("observed-downloads") << (downloads ? downloads : "");
        std::ofstream args("install");
        for (int i = 2; i < argc; ++i) args << argv[i] << " ";
    } else {
        return 5;
    }
}
