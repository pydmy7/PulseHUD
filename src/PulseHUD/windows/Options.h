#pragma once

#include <windows.h>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>

inline constexpr wchar_t instanceMutex[] = L"Local\\PulseHUD.528B4210-61F6-4BC1-B1C7-95173E00741B";

struct Options {
    bool local = false;
    bool gdi = false;
    bool retry = false;
    DWORD pinnedPid = 0;

    std::wstring elevationArguments() const {
        std::wstring args = L"--elevated";
        if (pinnedPid) args += L" --pid " + std::to_wstring(pinnedPid);
        if (gdi) args += L" --gdi";
        return args;
    }
};

// PID 0 is reserved internally for automatic foreground tracking.
inline std::optional<DWORD> parsePid(std::wstring_view value) {
    DWORD pid = 0;
    for (const wchar_t ch : value) {
        if (ch < L'0' || ch > L'9') return std::nullopt;
        const auto digit = static_cast<DWORD>(ch - L'0');
        if (pid > ((std::numeric_limits<DWORD>::max)() - digit) / 10) return std::nullopt;
        pid = pid * 10 + digit;
    }
    if (!pid) return std::nullopt;
    return pid;
}

inline std::optional<Options> parseOptions(std::span<const wchar_t* const> args) {
    Options options;
    for (size_t i = 0; i < args.size(); ++i) {
        const std::wstring_view arg = args[i];
        if (arg == L"--elevated") {
            options.retry = true;
        } else if (arg == L"--local") {
            options.local = true;
        } else if (arg == L"--gdi") {
            options.gdi = true;
        } else if (arg == L"--pid" && !options.pinnedPid && i + 1 < args.size()) {
            const auto pid = parsePid(args[++i]);
            if (!pid) return std::nullopt;
            options.pinnedPid = *pid;
        } else {
            return std::nullopt;
        }
    }
    return options;
}
