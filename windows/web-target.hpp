#pragma once
#include "settings.hpp"
#include <appmodel.h>

namespace ladno {
enum class WebTarget { none, codex, browser };

inline bool isCodexPackage(DWORD pid) {
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return false;
    wchar_t family[PACKAGE_FAMILY_NAME_MAX_LENGTH + 1]{};
    UINT32 length = UINT32(std::size(family));
    auto result = GetPackageFamilyName(process, &length, family);
    CloseHandle(process);
    return result == ERROR_SUCCESS && !_wcsicmp(family, L"OpenAI.Codex_2p2nqsd0c76g0");
}

// Do not opt another Chromium program into text editing by its window class alone.
inline WebTarget webTarget(HWND window, const std::wstring& name, bool codex, bool browsers) {
    if (browsers && (!_wcsicmp(name.c_str(), L"chrome.exe") ||
                     !_wcsicmp(name.c_str(), L"msedge.exe"))) return WebTarget::browser;
    if (codex && (!_wcsicmp(name.c_str(), L"ChatGPT.exe") || !_wcsicmp(name.c_str(), L"Codex.exe"))) {
        DWORD pid{};
        if (GetWindowThreadProcessId(window, &pid) && isCodexPackage(pid)) return WebTarget::codex;
    }
    return WebTarget::none;
}

inline bool chromiumWindow(HWND window) {
    wchar_t name[64]{};
    return GetClassNameW(window, name, int(std::size(name))) && !wcscmp(name, L"Chrome_WidgetWin_1");
}
} // namespace ladno
