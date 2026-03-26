#pragma once

#include <string>

bool BuildPackedExe(
    const std::wstring& stubPath,
    const std::wstring& processKillerPath,
    const std::wstring& targetExePath,
    const std::wstring& outputExePath,
    const std::string& configTextUtf8);
