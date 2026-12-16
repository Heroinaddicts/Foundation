#pragma once
#include "ISshApi.h"
#include <algorithm>
#include <string_view>

namespace Foundation::SftpPathPolicy {
    inline bool Letter(char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    }

    inline bool Reserved(std::string_view component) {
        auto stem = component.substr(0, component.find('.'));
        while (stem.ends_with(' ')) stem.remove_suffix(1);
        if (stem.size() < 3 || stem.size() > 5) return false;
        std::string upper(stem);
        for (char& c : upper) if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
        if (upper == "CON" || upper == "PRN" || upper == "AUX" || upper == "NUL") return true;
        if (!upper.starts_with("COM") && !upper.starts_with("LPT")) return false;
        stem = std::string_view(upper).substr(3);
        return (stem.size() == 1 && stem[0] >= '0' && stem[0] <= '9') ||
            stem == "\xc2\xb9" || stem == "\xc2\xb2" || stem == "\xc2\xb3";
    }

    // SFTP-only file names never enter the command. Validate UTF-8 separately.
    inline bool AllowedRelative(std::string_view path) {
        for (;;) {
            const auto end = path.find('/');
            const auto name = path.substr(0, end);
            if (name.empty() || name.ends_with('.') || name.ends_with(' ') || Reserved(name)
                || name.find_first_of("\\:\"<>|*?") != std::string_view::npos) return false;
            for (unsigned char c : name) if (c < 32 || c == 127) return false;
            if (end == std::string_view::npos) return true;
            path.remove_prefix(end + 1);
        }
    }

    inline bool WindowsDrive(std::string_view path) {
        return path.size() >= 4 && path.front() == '/' && Letter(path[1]) && path.substr(2, 2) == ":/";
    }

    inline constexpr char QueryCommand[] = "/usr/bin/uname -sm";

    inline eSftpPlatform Platform(std::string_view output) {
        if (output == "Linux x86_64\n") return eSftpPlatform::LinuxAmd64;
        if (output == "Linux aarch64\n") return eSftpPlatform::LinuxArm64;
        return eSftpPlatform::Unknown;
    }

    inline bool SafeProcessPath(std::string_view path) {
        if (!AllowedRelative(path)) return false;
        // The only variable text entering exec is a quoted path. Admit ASCII
        // letters/digits, four separators and Han ideographs, never shell syntax.
        for (std::size_t i = 0; i < path.size();) {
            const unsigned char c = path[i++];
            if (c < 128) {
                if (Letter(static_cast<char>(c)) || (c >= '0' && c <= '9') ||
                    c == '/' || c == '-' || c == '_' || c == '.' || c == ' ') continue;
                return false;
            }
            if (c < 0xe3 || c > 0xe9 || path.size() - i < 2) return false;
            const unsigned char a = path[i++], b = path[i++];
            if ((a & 0xc0) != 0x80 || (b & 0xc0) != 0x80) return false;
            const int code = ((c & 15) << 12) | ((a & 63) << 6) | (b & 63);
            if (!(code >= 0x3400 && code <= 0x4dbf) && !(code >= 0x4e00 && code <= 0x9fff))
                return false;
        }
        return true;
    }

    inline bool AllowedDirectory(std::string_view path) {
        return path.starts_with('/') && SafeProcessPath(path.substr(WindowsDrive(path) ? 4 : 1));
    }

    inline bool AllowedExecutable(std::string_view name, bool windows) {
        if (name.find('/') != std::string_view::npos || !SafeProcessPath(name)) return false;
        if (!windows) return true;
        if (name.size() <= 4) return false;
        const auto suffix = name.substr(name.size() - 4);
        return suffix[0] == '.' && (suffix[1] == 'e' || suffix[1] == 'E') &&
            (suffix[2] == 'x' || suffix[2] == 'X') && (suffix[3] == 'e' || suffix[3] == 'E');
    }

    inline std::string Command(std::string_view path, std::string_view executable) {
        const bool windows = WindowsDrive(path);
        if (!AllowedDirectory(path) || !AllowedExecutable(executable, windows)) return {};
        if (!windows)
            return "'" + std::string(path) + '/' + std::string(executable) + "'";
        std::string command = "\"" + std::string(path.substr(1));
        std::replace(command.begin(), command.end(), '/', '\\');
        command += '\\';
        command += executable;
        return command + '"';
    }
}
