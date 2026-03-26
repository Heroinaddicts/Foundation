#include "BuilderPack.h"
#include "PackFormat.h"

#include <filesystem>
#include <fstream>
#include <vector>

static bool ReadAllBytes(const std::wstring& filePath, std::vector<char>& outData) {
    outData.clear();

    std::ifstream file(filePath, std::ios::binary);
    if (!file.is_open()) {
        return false;
    }

    file.seekg(0, std::ios::end);
    const std::streamoff fileSize = file.tellg();
    if (fileSize < 0) {
        return false;
    }

    file.seekg(0, std::ios::beg);

    if (fileSize == 0) {
        return true;
    }

    outData.resize(static_cast<size_t>(fileSize));
    file.read(outData.data(), static_cast<std::streamsize>(fileSize));

    return file.good() || file.eof();
}

bool BuildPackedExe(
    const std::wstring& stubPath,
    const std::wstring& processKillerPath,
    const std::wstring& targetExePath,
    const std::wstring& outputExePath,
    const std::string& configTextUtf8)
{
    std::vector<char> stubData;
    std::vector<char> processKillerData;
    std::vector<char> targetExeData;

    if (!std::filesystem::exists(stubPath)) {
        return false;
    }

    if (!std::filesystem::exists(processKillerPath)) {
        return false;
    }

    if (!std::filesystem::exists(targetExePath)) {
        return false;
    }

    if (!ReadAllBytes(stubPath, stubData)) {
        return false;
    }

    if (!ReadAllBytes(processKillerPath, processKillerData)) {
        return false;
    }

    if (!ReadAllBytes(targetExePath, targetExeData)) {
        return false;
    }

    std::error_code ec;
    const std::filesystem::path outputFilePath(outputExePath);
    const std::filesystem::path outputDir = outputFilePath.parent_path();

    if (!outputDir.empty()) {
        std::filesystem::create_directories(outputDir, ec);
    }

    std::ofstream outFile(outputExePath, std::ios::binary | std::ios::trunc);
    if (!outFile.is_open()) {
        return false;
    }

    if (!stubData.empty()) {
        outFile.write(stubData.data(), static_cast<std::streamsize>(stubData.size()));
        if (!outFile.good()) {
            return false;
        }
    }

    if (!configTextUtf8.empty()) {
        outFile.write(configTextUtf8.data(), static_cast<std::streamsize>(configTextUtf8.size()));
        if (!outFile.good()) {
            return false;
        }
    }

    if (!processKillerData.empty()) {
        outFile.write(processKillerData.data(), static_cast<std::streamsize>(processKillerData.size()));
        if (!outFile.good()) {
            return false;
        }
    }

    if (!targetExeData.empty()) {
        outFile.write(targetExeData.data(), static_cast<std::streamsize>(targetExeData.size()));
        if (!outFile.good()) {
            return false;
        }
    }

    PackHeader header = {};
    header._ConfigTextSize = static_cast<uint64_t>(configTextUtf8.size());
    header._ProcessKillerExeSize = static_cast<uint64_t>(processKillerData.size());
    header._PayloadExeSize = static_cast<uint64_t>(targetExeData.size());
    header._Version = g_PackVersion;

    outFile.write(reinterpret_cast<const char*>(&header), sizeof(PackHeader));
    if (!outFile.good()) {
        return false;
    }

    outFile.write(g_PackMagic, sizeof(g_PackMagic));
    if (!outFile.good()) {
        return false;
    }

    outFile.flush();
    return outFile.good();
}
