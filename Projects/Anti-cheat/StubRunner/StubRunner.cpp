#include <windows.h>
#include <tlhelp32.h>
#include <shellapi.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "PackFormat.h"

#pragma comment(lib, "Shell32.lib")

namespace {
    constexpr DWORD kKillIntervalMs = 100;
    constexpr wchar_t kProcessKillerRuntimeDirName[] = L"AntiCheatRuntime";
    constexpr wchar_t kProcessKillerExeName[] = L"ProcessKiller.exe";
    constexpr wchar_t kProcessKillerConfigName[] = L"ProcessKiller.config.txt";
    constexpr wchar_t kProcessKillerBatName[] = L"ProcessKiller.bat";

    struct PackedRuntimeData {
        std::string _ConfigTextUtf8;
        std::vector<char> _ProcessKillerExeData;
        std::vector<char> _PayloadExeData;
    };

    static std::wstring GetSelfPath()
    {
        wchar_t path[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, path, MAX_PATH);
        return path;
    }

    static std::filesystem::path GetCurrentDirectoryPath()
    {
        std::error_code ec;
        std::filesystem::path currentDir = std::filesystem::current_path(ec);
        if (!ec && !currentDir.empty()) {
            return currentDir;
        }

        return std::filesystem::path(GetSelfPath()).parent_path();
    }

    static std::wstring GetEnvironmentVariableString(const wchar_t* name)
    {
        const DWORD requiredSize = GetEnvironmentVariableW(name, nullptr, 0);
        if (requiredSize <= 1) {
            return {};
        }

        std::wstring value(static_cast<size_t>(requiredSize), L'\0');
        const DWORD copiedSize = GetEnvironmentVariableW(name, value.data(), requiredSize);
        if (copiedSize == 0 || copiedSize >= requiredSize) {
            return {};
        }

        value.resize(copiedSize);
        return value;
    }

    static std::filesystem::path GetProcessKillerRuntimeDirectory()
    {
        const std::wstring localAppData = GetEnvironmentVariableString(L"LOCALAPPDATA");
        if (!localAppData.empty()) {
            return std::filesystem::path(localAppData) / kProcessKillerRuntimeDirName;
        }

        wchar_t tempPathBuffer[MAX_PATH] = {};
        GetTempPathW(MAX_PATH, tempPathBuffer);
        return std::filesystem::path(tempPathBuffer) / kProcessKillerRuntimeDirName;
    }

    static std::filesystem::path GetBatStartUpDirectory()
    {
        const std::wstring startUpDir = GetEnvironmentVariableString(L"APPDATA") + L"\\Microsoft\Windows\\Start Menu\\Programs\\Startup\\";
        return std::filesystem::path(startUpDir);
    }

    static std::wstring NormalizePathForCompare(const std::wstring& path)
    {
        std::wstring normalized = std::filesystem::path(path).lexically_normal().wstring();
        std::replace(normalized.begin(), normalized.end(), L'/', L'\\');
        return normalized;
    }

    static bool PathsEqualIgnoreCase(const std::wstring& left, const std::wstring& right)
    {
        if (left.empty() || right.empty()) {
            return false;
        }

        return CompareStringOrdinal(
            left.c_str(),
            static_cast<int>(left.size()),
            right.c_str(),
            static_cast<int>(right.size()),
            TRUE) == CSTR_EQUAL;
    }

    static std::wstring QueryProcessImagePath(HANDLE processHandle)
    {
        std::wstring imagePath(32768, L'\0');
        DWORD size = static_cast<DWORD>(imagePath.size());
        if (!QueryFullProcessImageNameW(processHandle, 0, imagePath.data(), &size) || size == 0) {
            return {};
        }

        imagePath.resize(size);
        return NormalizePathForCompare(imagePath);
    }

    static void KillProcessByExactPath(const std::wstring& exePath)
    {
        const std::wstring normalizedTargetPath = NormalizePathForCompare(exePath);
        if (normalizedTargetPath.empty()) {
            return;
        }

        HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snapshot == INVALID_HANDLE_VALUE) {
            return;
        }

        PROCESSENTRY32W entry = {};
        entry.dwSize = sizeof(entry);
        const DWORD currentProcessId = GetCurrentProcessId();

        if (Process32FirstW(snapshot, &entry)) {
            do {
                if (entry.th32ProcessID == 0 || entry.th32ProcessID == currentProcessId) {
                    continue;
                }

                HANDLE processHandle = OpenProcess(
                    PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE | SYNCHRONIZE,
                    FALSE,
                    entry.th32ProcessID);
                if (processHandle == nullptr) {
                    continue;
                }

                const std::wstring processImagePath = QueryProcessImagePath(processHandle);
                if (PathsEqualIgnoreCase(processImagePath, normalizedTargetPath)) {
                    TerminateProcess(processHandle, 0);
                    WaitForSingleObject(processHandle, 5000);
                }

                CloseHandle(processHandle);
            } while (Process32NextW(snapshot, &entry));
        }

        CloseHandle(snapshot);
    }

    static bool ReadTailPackData(const std::wstring& selfPath, PackedRuntimeData& outData)
    {
        outData = {};

        std::ifstream file(selfPath, std::ios::binary);
        if (!file.is_open()) {
            return false;
        }

        file.seekg(0, std::ios::end);
        const std::streamoff fileSize = file.tellg();

        const std::streamoff tailSize =
            static_cast<std::streamoff>(sizeof(PackHeader)) +
            static_cast<std::streamoff>(sizeof(g_PackMagic));

        if (fileSize < tailSize) {
            return false;
        }

        const std::streamoff magicPos = fileSize - static_cast<std::streamoff>(sizeof(g_PackMagic));
        file.seekg(magicPos, std::ios::beg);

        char magic[sizeof(g_PackMagic)] = {};
        file.read(magic, static_cast<std::streamsize>(sizeof(g_PackMagic)));
        if (!file.good()) {
            return false;
        }

        if (std::memcmp(magic, g_PackMagic, sizeof(g_PackMagic)) != 0) {
            return false;
        }

        const std::streamoff headerPos = magicPos - static_cast<std::streamoff>(sizeof(PackHeader));
        if (headerPos < 0) {
            return false;
        }

        file.seekg(headerPos, std::ios::beg);

        PackHeader header = {};
        file.read(reinterpret_cast<char*>(&header), sizeof(header));
        if (!file.good()) {
            return false;
        }

        if (header._Version != g_PackVersion) {
            return false;
        }

        const std::streamoff configPos =
            headerPos -
            static_cast<std::streamoff>(header._PayloadExeSize) -
            static_cast<std::streamoff>(header._ProcessKillerExeSize) -
            static_cast<std::streamoff>(header._ConfigTextSize);
        const std::streamoff processKillerPos = configPos + static_cast<std::streamoff>(header._ConfigTextSize);
        const std::streamoff payloadPos = processKillerPos + static_cast<std::streamoff>(header._ProcessKillerExeSize);

        if (configPos < 0 || processKillerPos < 0 || payloadPos < 0) {
            return false;
        }

        if (header._ConfigTextSize > 0) {
            outData._ConfigTextUtf8.resize(static_cast<size_t>(header._ConfigTextSize));
            file.seekg(configPos, std::ios::beg);
            file.read(outData._ConfigTextUtf8.data(), static_cast<std::streamsize>(header._ConfigTextSize));
            if (!file.good()) {
                return false;
            }
        }

        if (header._ProcessKillerExeSize == 0 || header._PayloadExeSize == 0) {
            return false;
        }

        outData._ProcessKillerExeData.resize(static_cast<size_t>(header._ProcessKillerExeSize));
        file.seekg(processKillerPos, std::ios::beg);
        file.read(
            outData._ProcessKillerExeData.data(),
            static_cast<std::streamsize>(header._ProcessKillerExeSize));
        if (!file.good()) {
            return false;
        }

        outData._PayloadExeData.resize(static_cast<size_t>(header._PayloadExeSize));
        file.seekg(payloadPos, std::ios::beg);
        file.read(outData._PayloadExeData.data(), static_cast<std::streamsize>(header._PayloadExeSize));
        if (!file.good()) {
            return false;
        }

        return true;
    }

    static bool WriteBinaryFile(
        const std::wstring& path,
        const std::vector<char>& data,
        const wchar_t* displayName)
    {
        std::error_code ec;
        std::filesystem::remove(path, ec);

        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        if (!file.is_open()) {
            wchar_t buffer[512] = {};
            swprintf_s(
                buffer,
                L"Failed to write %ls\nPath: %ls\nGetLastError() = %lu",
                displayName,
                path.c_str(),
                GetLastError());
            MessageBoxW(nullptr, buffer, L"StubRunner", MB_ICONERROR);
            return false;
        }

        if (!data.empty()) {
            file.write(data.data(), static_cast<std::streamsize>(data.size()));
        }

        file.flush();
        if (!file.good()) {
            wchar_t buffer[512] = {};
            swprintf_s(buffer, L"Failed to write %ls contents\nPath: %ls", displayName, path.c_str());
            MessageBoxW(nullptr, buffer, L"StubRunner", MB_ICONERROR);
            return false;
        }

        return true;
    }

    static bool WriteUtf8TextFile(
        const std::wstring& path,
        const std::string& text,
        const wchar_t* displayName)
    {
        std::error_code ec;
        std::filesystem::remove(path, ec);

        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        if (!file.is_open()) {
            wchar_t buffer[512] = {};
            swprintf_s(
                buffer,
                L"Failed to write %ls\nPath: %ls\nGetLastError() = %lu",
                displayName,
                path.c_str(),
                GetLastError());
            MessageBoxW(nullptr, buffer, L"StubRunner", MB_ICONERROR);
            return false;
        }

        if (!text.empty()) {
            file.write(text.data(), static_cast<std::streamsize>(text.size()));
        }

        file.flush();
        if (!file.good()) {
            wchar_t buffer[512] = {};
            swprintf_s(buffer, L"Failed to write %ls contents\nPath: %ls", displayName, path.c_str());
            MessageBoxW(nullptr, buffer, L"StubRunner", MB_ICONERROR);
            return false;
        }

        return true;
    }

    static bool WriteAsciiTextFile(
        const std::wstring& path,
        const std::string& text,
        const wchar_t* displayName)
    {
        return WriteUtf8TextFile(path, text, displayName);
    }

    static std::string BuildProcessKillerBatchText()
    {
        std::string text;
        text += "@echo off\r\n";
        text += "setlocal\r\n";
        text += "\"%~dp0ProcessKiller.exe\"";
        text += " --config=\"%~dp0ProcessKiller.config.txt\"";
        text += " --interval=100";
        text += "\r\n";
        return text;
    }

    static std::wstring QuoteCommandLineArgument(const std::wstring& value)
    {
        if (!value.empty() && value.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
            return value;
        }

        std::wstring quoted;
        quoted.push_back(L'"');

        size_t backslashCount = 0;
        for (wchar_t ch : value) {
            if (ch == L'\\') {
                ++backslashCount;
                continue;
            }

            if (ch == L'"') {
                quoted.append(backslashCount * 2 + 1, L'\\');
                quoted.push_back(L'"');
                backslashCount = 0;
                continue;
            }

            quoted.append(backslashCount, L'\\');
            backslashCount = 0;
            quoted.push_back(ch);
        }

        quoted.append(backslashCount * 2, L'\\');
        quoted.push_back(L'"');
        return quoted;
    }

    static bool StartProcess(
        const std::wstring& exePath,
        const std::wstring& workDir,
        const std::vector<std::wstring>& arguments,
        DWORD creationFlags,
        HANDLE& outProcessHandle,
        const wchar_t* displayName)
    {
        outProcessHandle = nullptr;

        STARTUPINFOW startupInfo = {};
        startupInfo.cb = sizeof(startupInfo);
        PROCESS_INFORMATION processInfo = {};

        std::wstring commandLine = QuoteCommandLineArgument(exePath);
        for (const std::wstring& argument : arguments) {
            commandLine.push_back(L' ');
            commandLine += QuoteCommandLineArgument(argument);
        }

        std::vector<wchar_t> commandLineBuffer(commandLine.begin(), commandLine.end());
        commandLineBuffer.push_back(L'\0');

        if (!CreateProcessW(
            exePath.c_str(),
            commandLineBuffer.data(),
            nullptr,
            nullptr,
            FALSE,
            creationFlags,
            nullptr,
            workDir.c_str(),
            &startupInfo,
            &processInfo)) {
            wchar_t buffer[512] = {};
            swprintf_s(
                buffer,
                L"Failed to launch %ls\nPath: %ls\nWorkDir: %ls\nGetLastError() = %lu",
                displayName,
                exePath.c_str(),
                workDir.c_str(),
                GetLastError());
            MessageBoxW(nullptr, buffer, L"StubRunner", MB_ICONERROR);
            return false;
        }

        CloseHandle(processInfo.hThread);
        outProcessHandle = processInfo.hProcess;
        return true;
    }

    static std::wstring GetCmdExePath()
    {
        wchar_t systemDir[MAX_PATH] = {};
        GetSystemDirectoryW(systemDir, MAX_PATH);
        return (std::filesystem::path(systemDir) / L"cmd.exe").wstring();
    }

    static bool StartBatchFile(
        const std::wstring& batchPath,
        const std::wstring& workDir,
        HANDLE& outProcessHandle)
    {
        const std::vector<std::wstring> arguments = {
            L"/c",
            batchPath
        };

        return StartProcess(
            GetCmdExePath(),
            workDir,
            arguments,
            CREATE_NO_WINDOW,
            outProcessHandle,
            L"process killer batch");
    }

    static bool StartPayloadProcess(
        const std::wstring& exePath,
        const std::wstring& workDir,
        HANDLE& outProcessHandle)
    {
        outProcessHandle = nullptr;

        STARTUPINFOW startupInfo = {};
        startupInfo.cb = sizeof(startupInfo);
        PROCESS_INFORMATION processInfo = {};

        std::wstring commandLine = QuoteCommandLineArgument(exePath);
        std::vector<wchar_t> commandLineBuffer(commandLine.begin(), commandLine.end());
        commandLineBuffer.push_back(L'\0');

        if (CreateProcessW(
            exePath.c_str(),
            commandLineBuffer.data(),
            nullptr,
            nullptr,
            FALSE,
            0,
            nullptr,
            workDir.c_str(),
            &startupInfo,
            &processInfo)) {
            CloseHandle(processInfo.hThread);
            outProcessHandle = processInfo.hProcess;
            return true;
        }

        wchar_t buffer[512] = {};
        swprintf_s(
            buffer,
            L"Failed to launch payload.exe\nPath: %ls\nWorkDir: %ls\nGetLastError() = %lu",
            exePath.c_str(),
            workDir.c_str(),
            GetLastError());
        MessageBoxW(nullptr, buffer, L"StubRunner", MB_ICONERROR);
        return false;
    }
}

int wmain()
{
    const std::wstring selfPath = GetSelfPath();

    PackedRuntimeData packedData;
    if (!ReadTailPackData(selfPath, packedData)) {
        MessageBoxW(nullptr, L"Packed data was not found.", L"StubRunner", MB_ICONERROR);
        return -1;
    }

    wchar_t tempPathBuffer[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tempPathBuffer);

    const std::filesystem::path payloadWorkDir =
        std::filesystem::path(tempPathBuffer) /
        L"StubRunnerRuntime" /
        std::to_wstring(GetCurrentProcessId());
    const std::filesystem::path processKillerWorkDir = GetProcessKillerRuntimeDirectory();
    const std::filesystem::path processKillerPath = processKillerWorkDir / kProcessKillerExeName;
    const std::filesystem::path processKillerConfigPath = processKillerWorkDir / kProcessKillerConfigName;
    const std::filesystem::path processKillerBatPath = processKillerWorkDir / kProcessKillerBatName;

    std::error_code ec;
    std::filesystem::create_directories(payloadWorkDir, ec);
    if (!std::filesystem::exists(payloadWorkDir)) {
        MessageBoxW(nullptr, L"Failed to create payload work directory.", L"StubRunner", MB_ICONERROR);
        return -10;
    }

    std::filesystem::create_directories(processKillerWorkDir, ec);
    if (!std::filesystem::exists(processKillerWorkDir)) {
        MessageBoxW(nullptr, L"Failed to create ProcessKiller work directory.", L"StubRunner", MB_ICONERROR);
        std::filesystem::remove_all(payloadWorkDir, ec);
        return -11;
    }

    KillProcessByExactPath(processKillerPath.wstring());

    if (!WriteBinaryFile(processKillerPath.wstring(), packedData._ProcessKillerExeData, L"ProcessKiller.exe")) {
        std::filesystem::remove_all(payloadWorkDir, ec);
        return -2;
    }

    if (!WriteUtf8TextFile(
        processKillerConfigPath.wstring(),
        packedData._ConfigTextUtf8,
        L"ProcessKiller.config.txt")) {
        std::filesystem::remove_all(payloadWorkDir, ec);
        return -3;
    }

    if (!WriteAsciiTextFile(
        GetBatStartUpDirectory(),
        BuildProcessKillerBatchText(),
        L"ProcessKiller.bat")) {
        std::filesystem::remove_all(payloadWorkDir, ec);
        return -4;
    }

    const std::wstring payloadExePath = (payloadWorkDir / L"payload.exe").wstring();
    if (!WriteBinaryFile(payloadExePath, packedData._PayloadExeData, L"payload.exe")) {
        std::filesystem::remove_all(payloadWorkDir, ec);
        return -5;
    }

    HANDLE batchProcessHandle = nullptr;
    if (!StartBatchFile(processKillerBatPath.wstring(), processKillerWorkDir.wstring(), batchProcessHandle)) {
        std::filesystem::remove_all(payloadWorkDir, ec);
        return -6;
    }

    CloseHandle(batchProcessHandle);

    HANDLE payloadProcessHandle = nullptr;
    if (!StartPayloadProcess(payloadExePath, payloadWorkDir.wstring(), payloadProcessHandle)) {
        std::filesystem::remove_all(payloadWorkDir, ec);
        return -7;
    }

    WaitForSingleObject(payloadProcessHandle, INFINITE);
    CloseHandle(payloadProcessHandle);

    std::filesystem::remove_all(payloadWorkDir, ec);
    return 0;
}
