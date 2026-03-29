#include "BuilderPack.h"
#include "PackFormat.h"

#include <windows.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

static std::string WideToUtf8(const std::wstring& text)
{
    if (text.empty()) {
        return {};
    }

    const int requiredSize = WideCharToMultiByte(
        CP_UTF8,
        0,
        text.data(),
        static_cast<int>(text.size()),
        nullptr,
        0,
        nullptr,
        nullptr);
    if (requiredSize <= 0) {
        return {};
    }

    std::string utf8(static_cast<size_t>(requiredSize), '\0');
    const int written = WideCharToMultiByte(
        CP_UTF8,
        0,
        text.data(),
        static_cast<int>(text.size()),
        utf8.data(),
        requiredSize,
        nullptr,
        nullptr);
    if (written <= 0) {
        return {};
    }

    return utf8;
}

static std::wstring BuildPayloadRuntimeFileName(const std::wstring& targetExePath)
{
    const std::filesystem::path targetPath(targetExePath);
    const std::wstring stem = targetPath.stem().wstring();
    if (stem.empty()) {
        return {};
    }

    std::wstring extension = targetPath.extension().wstring();
    if (extension.empty()) {
        extension = L".exe";
    }

    SYSTEMTIME localTime = {};
    GetLocalTime(&localTime);

    wchar_t dateSuffix[32] = {};
    swprintf_s(
        dateSuffix,
        L"_%04u_%02u_%02u",
        static_cast<unsigned>(localTime.wYear),
        static_cast<unsigned>(localTime.wMonth),
        static_cast<unsigned>(localTime.wDay));

    return stem + dateSuffix + extension;
}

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

namespace {
struct ResourceName {
    bool _IsInteger = false;
    WORD _IntegerId = 0;
    std::wstring _StringName;

    static ResourceName FromRaw(LPCWSTR rawName)
    {
        ResourceName name;
        if (IS_INTRESOURCE(rawName)) {
            name._IsInteger = true;
            name._IntegerId = static_cast<WORD>(reinterpret_cast<ULONG_PTR>(rawName));
        } else if (rawName != nullptr) {
            name._StringName = rawName;
        }

        return name;
    }

    LPCWSTR AsRaw() const
    {
        return _IsInteger ? MAKEINTRESOURCEW(_IntegerId) : _StringName.c_str();
    }

    LPWSTR AsMutableRaw() const
    {
        return const_cast<LPWSTR>(_IsInteger ? MAKEINTRESOURCEW(_IntegerId) : _StringName.c_str());
    }
};

struct ResourceEntry {
    ResourceName _Name;
    WORD _LanguageId = 0;
};

struct EnumLanguageContext {
    std::vector<ResourceEntry>* _Entries = nullptr;
    ResourceName _Name;
};

static BOOL CALLBACK EnumResourceLanguagesCallback(
    HMODULE,
    LPCWSTR,
    LPCWSTR,
    WORD languageId,
    LONG_PTR lParam)
{
    auto* context = reinterpret_cast<EnumLanguageContext*>(lParam);
    context->_Entries->push_back(ResourceEntry{ context->_Name, languageId });
    return TRUE;
}

struct EnumNameContext {
    HMODULE _Module = nullptr;
    LPCWSTR _Type = nullptr;
    std::vector<ResourceEntry>* _Entries = nullptr;
};

static BOOL CALLBACK EnumResourceNamesCallback(
    HMODULE,
    LPCWSTR,
    LPWSTR name,
    LONG_PTR lParam)
{
    auto* context = reinterpret_cast<EnumNameContext*>(lParam);
    EnumLanguageContext languageContext;
    languageContext._Entries = context->_Entries;
    languageContext._Name = ResourceName::FromRaw(name);

    if (!EnumResourceLanguagesW(
            context->_Module,
            context->_Type,
            languageContext._Name.AsRaw(),
            EnumResourceLanguagesCallback,
            reinterpret_cast<LONG_PTR>(&languageContext))) {
        return FALSE;
    }

    return TRUE;
}

static bool EnumerateResourceEntries(
    HMODULE module,
    LPCWSTR type,
    std::vector<ResourceEntry>& outEntries)
{
    outEntries.clear();

    EnumNameContext nameContext;
    nameContext._Module = module;
    nameContext._Type = type;
    nameContext._Entries = &outEntries;

    return EnumResourceNamesW(module, type, EnumResourceNamesCallback, reinterpret_cast<LONG_PTR>(&nameContext)) ==
           TRUE;
}

static bool CopyResourceType(HMODULE sourceModule, HANDLE updateHandle, LPCWSTR type)
{
    std::vector<ResourceEntry> entries;
    if (!EnumerateResourceEntries(sourceModule, type, entries)) {
        const DWORD error = GetLastError();
        return error == ERROR_RESOURCE_TYPE_NOT_FOUND;
    }

    for (const ResourceEntry& entry : entries) {
        HRSRC resourceHandle =
            FindResourceExW(sourceModule, type, entry._Name.AsRaw(), entry._LanguageId);
        if (resourceHandle == nullptr) {
            return false;
        }

        HGLOBAL loadedResource = LoadResource(sourceModule, resourceHandle);
        if (loadedResource == nullptr) {
            return false;
        }

        DWORD resourceSize = SizeofResource(sourceModule, resourceHandle);
        LPVOID resourceData = LockResource(loadedResource);
        if (resourceData == nullptr || resourceSize == 0) {
            return false;
        }

        if (!UpdateResourceW(
                updateHandle,
                const_cast<LPWSTR>(type),
                entry._Name.AsMutableRaw(),
                entry._LanguageId,
                resourceData,
                resourceSize)) {
            return false;
        }
    }

    return true;
}

static bool CopyIconResources(const std::wstring& sourceExePath, const std::wstring& outputExePath)
{
    HMODULE sourceModule = LoadLibraryExW(
        sourceExePath.c_str(),
        nullptr,
        LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (sourceModule == nullptr) {
        return false;
    }

    HANDLE updateHandle = BeginUpdateResourceW(outputExePath.c_str(), FALSE);
    if (updateHandle == nullptr) {
        FreeLibrary(sourceModule);
        return false;
    }

    bool ok = CopyResourceType(sourceModule, updateHandle, RT_ICON);
    if (ok) {
        ok = CopyResourceType(sourceModule, updateHandle, RT_GROUP_ICON);
    }

    const BOOL endOk = EndUpdateResourceW(updateHandle, ok ? FALSE : TRUE);
    FreeLibrary(sourceModule);
    return ok && endOk == TRUE;
}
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

    const std::string payloadExeNameUtf8 =
        WideToUtf8(BuildPayloadRuntimeFileName(targetExePath));
    if (payloadExeNameUtf8.empty()) {
        return false;
    }

    std::error_code ec;
    const std::filesystem::path outputFilePath(outputExePath);
    const std::filesystem::path outputDir = outputFilePath.parent_path();

    if (!outputDir.empty()) {
        std::filesystem::create_directories(outputDir, ec);
    }

    {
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

        outFile.flush();
        if (!outFile.good()) {
            return false;
        }
    }

    if (!CopyIconResources(targetExePath, outputExePath)) {
        return false;
    }

    std::ofstream outFile(outputExePath, std::ios::binary | std::ios::app);
    if (!outFile.is_open()) {
        return false;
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

    outFile.write(payloadExeNameUtf8.data(), static_cast<std::streamsize>(payloadExeNameUtf8.size()));
    if (!outFile.good()) {
        return false;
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
    header._PayloadExeNameSize = static_cast<uint64_t>(payloadExeNameUtf8.size());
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
