#include <windows.h>
#include <tlhelp32.h>

#include <fcntl.h>
#include <io.h>

#include <algorithm>
#include <cstdio>
#include <cwchar>
#include <cwctype>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace {
    struct Config {
        std::vector<std::wstring> _NamePatterns;
        DWORD _IntervalMs = 100;
    };

    static void PrepareConsole()
    {
        _setmode(_fileno(stdout), _O_U16TEXT);
        _setmode(_fileno(stderr), _O_U16TEXT);
    }

    static std::wstring Trim(const std::wstring& value)
    {
        const size_t first = value.find_first_not_of(L" \t\r\n");
        if (first == std::wstring::npos) {
            return std::wstring();
        }

        const size_t last = value.find_last_not_of(L" \t\r\n");
        return value.substr(first, last - first + 1);
    }

    static std::wstring ToLower(std::wstring value)
    {
        std::transform(
            value.begin(),
            value.end(),
            value.begin(),
            [](wchar_t ch) {
                return static_cast<wchar_t>(std::towlower(ch));
            });
        return value;
    }

    static std::vector<std::wstring> SplitPatterns(const std::wstring& value)
    {
        std::vector<std::wstring> patterns;

        size_t start = 0;
        while (start <= value.size()) {
            const size_t separator = value.find(L';', start);
            const size_t length =
                (separator == std::wstring::npos) ? (value.size() - start) : (separator - start);

            std::wstring item = Trim(value.substr(start, length));
            if (!item.empty()) {
                patterns.push_back(ToLower(item));
            }

            if (separator == std::wstring::npos) {
                break;
            }

            start = separator + 1;
        }

        return patterns;
    }

    static bool TryParsePositiveDword(const std::wstring& value, DWORD& outValue)
    {
        std::wstring trimmed = Trim(value);
        if (trimmed.empty()) {
            return false;
        }

        wchar_t* end = nullptr;
        const unsigned long parsedValue = wcstoul(trimmed.c_str(), &end, 10);
        if (end == nullptr || *end != L'\0' || parsedValue == 0 || parsedValue > MAXDWORD) {
            return false;
        }

        outValue = static_cast<DWORD>(parsedValue);
        return true;
    }

    static bool TryReadOptionValue(
        const std::wstring& argument,
        const wchar_t* optionName,
        int argc,
        wchar_t* argv[],
        int& index,
        std::wstring& outValue)
    {
        const std::wstring prefix = std::wstring(optionName) + L"=";
        if (argument.rfind(prefix, 0) == 0) {
            outValue = argument.substr(prefix.size());
            return true;
        }

        if (argument == optionName) {
            if (index + 1 >= argc) {
                return false;
            }

            ++index;
            outValue = argv[index];
            return true;
        }

        return false;
    }

    static void PrintUsage()
    {
        std::wcout
            << L"Usage:\n"
            << L"  ProcessKiller.exe --name=keyword1;keyword2 --interval=100\n\n"
            << L"Options:\n"
            << L"  --name       Required. Separate multiple keywords with ';'.\n"
            << L"  --interval   Optional scan interval in milliseconds. Default is 100.\n";
    }

    static bool ParseArguments(int argc, wchar_t* argv[], Config& outConfig)
    {
        std::vector<std::wstring> patterns;
        DWORD intervalMs = 100;

        for (int index = 1; index < argc; ++index) {
            const std::wstring argument = argv[index];

            if (argument == L"--help" || argument == L"-h" || argument == L"/?") {
                PrintUsage();
                return false;
            }

            std::wstring optionValue;
            if (TryReadOptionValue(argument, L"--name", argc, argv, index, optionValue)) {
                const std::vector<std::wstring> splitPatterns = SplitPatterns(optionValue);
                patterns.insert(patterns.end(), splitPatterns.begin(), splitPatterns.end());
                continue;
            }

            if (TryReadOptionValue(argument, L"--interval", argc, argv, index, optionValue)) {
                if (!TryParsePositiveDword(optionValue, intervalMs)) {
                    std::wcerr << L"Error: --interval must be a positive integer.\n";
                    return false;
                }
                continue;
            }

            std::wcerr << L"Error: unknown argument " << argument << L"\n";
            PrintUsage();
            return false;
        }

        patterns.erase(
            std::remove_if(
                patterns.begin(),
                patterns.end(),
                [](const std::wstring& pattern) {
                    return pattern.empty();
                }),
            patterns.end());

        std::sort(patterns.begin(), patterns.end());
        patterns.erase(std::unique(patterns.begin(), patterns.end()), patterns.end());

        if (patterns.empty()) {
            std::wcerr << L"Error: at least one --name keyword is required.\n";
            PrintUsage();
            return false;
        }

        outConfig._NamePatterns = std::move(patterns);
        outConfig._IntervalMs = intervalMs;
        return true;
    }

    static bool ContainsAnyPattern(
        const std::wstring& processName,
        const std::vector<std::wstring>& patterns,
        std::wstring& outMatchedPattern)
    {
        const std::wstring loweredProcessName = ToLower(processName);
        for (const std::wstring& pattern : patterns) {
            if (loweredProcessName.find(pattern) != std::wstring::npos) {
                outMatchedPattern = pattern;
                return true;
            }
        }

        outMatchedPattern.clear();
        return false;
    }

    static bool TryTerminateProcessById(DWORD processId)
    {
        HANDLE processHandle = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, processId);
        if (processHandle == nullptr) {
            return false;
        }

        const BOOL terminated = TerminateProcess(processHandle, 1);
        if (terminated) {
            WaitForSingleObject(processHandle, 2000);
        }

        CloseHandle(processHandle);
        return terminated == TRUE;
    }

    static void KillMatchingProcesses(const Config& config)
    {
        const DWORD currentProcessId = GetCurrentProcessId();
        HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snapshot == INVALID_HANDLE_VALUE) {
            std::wcerr << L"Error: failed to create process snapshot, GetLastError=" << GetLastError() << L"\n";
            return;
        }

        PROCESSENTRY32W entry = {};
        entry.dwSize = sizeof(entry);

        if (!Process32FirstW(snapshot, &entry)) {
            std::wcerr << L"Error: failed to read process list, GetLastError=" << GetLastError() << L"\n";
            CloseHandle(snapshot);
            return;
        }

        do {
            if (entry.th32ProcessID == 0 || entry.th32ProcessID == currentProcessId) {
                continue;
            }

            std::wstring matchedPattern;
            if (!ContainsAnyPattern(entry.szExeFile, config._NamePatterns, matchedPattern)) {
                continue;
            }

            if (TryTerminateProcessById(entry.th32ProcessID)) {
                std::wcout
                    << L"[killed] PID=" << entry.th32ProcessID
                    << L" Name=" << entry.szExeFile
                    << L" Match=" << matchedPattern << L"\n";
            }
        } while (Process32NextW(snapshot, &entry));

        CloseHandle(snapshot);
    }

    static void PrintStartupBanner(const Config& config)
    {
        std::wcout << L"ProcessKiller started\n";
        std::wcout << L"Interval: " << config._IntervalMs << L" ms\n";
        std::wcout << L"Patterns:";

        for (size_t index = 0; index < config._NamePatterns.size(); ++index) {
            std::wcout << (index == 0 ? L" " : L"; ") << config._NamePatterns[index];
        }

        std::wcout << L"\n";
    }
}

int wmain(int argc, wchar_t* argv[])
{
    PrepareConsole();

    Config config;
    if (!ParseArguments(argc, argv, config)) {
        return 1;
    }

    PrintStartupBanner(config);

    while (true) {
        KillMatchingProcesses(config);
        Sleep(config._IntervalMs);
    }
}
