#pragma once
#include <windows.h>
#include <array>
#include <string>

namespace ladno {
enum ShortcutId : size_t { correctWord, undoWord, changeLayout, togglePause, shortcutCount };

struct Chord {
    UINT mods{}, key{};
    bool operator==(const Chord&) const = default;
    UINT packed() const { return (mods << 8) | key; }
    static Chord unpack(UINT value) { return {value >> 8, value & 0xff}; }

    bool allowed() const {
        if (mods & ~(MOD_CONTROL | MOD_ALT | MOD_SHIFT)) return false;
        if (!key) return !mods;
        if (key == VK_PAUSE || key == VK_SCROLL || (key >= VK_F1 && key <= VK_F11)) {
            return !(key == VK_F4 && (mods & MOD_ALT));
        }
        if (!(mods & (MOD_CONTROL | MOD_ALT))) return false;
        return (key >= '0' && key <= '9') || (key >= 'A' && key <= 'Z') ||
               (key >= VK_NUMPAD0 && key <= VK_DIVIDE) || key == VK_SPACE ||
               key == VK_INSERT || key == VK_HOME || key == VK_END || key == VK_BACK ||
               key == VK_PRIOR || key == VK_NEXT || (key >= VK_LEFT && key <= VK_DOWN) ||
               (key >= VK_OEM_1 && key <= VK_OEM_3) || (key >= VK_OEM_4 && key <= VK_OEM_7);
    }

    std::wstring name() const {
        if (!key) return L"Назначить";
        std::wstring result;
        if (mods & MOD_CONTROL) result += L"Ctrl + ";
        if (mods & MOD_ALT) result += L"Alt + ";
        if (mods & MOD_SHIFT) result += L"Shift + ";
        if ((key >= '0' && key <= '9') || (key >= 'A' && key <= 'Z')) result += wchar_t(key);
        else if (key >= VK_F1 && key <= VK_F11) result += L"F" + std::to_wstring(key - VK_F1 + 1);
        else if (key == VK_PAUSE) result += L"Pause";
        else if (key == VK_SCROLL) result += L"Scroll Lock";
        else if (key == VK_SPACE) result += L"Пробел";
        else if (key == VK_BACK) result += L"Backspace";
        else {
            wchar_t label[64]{};
            UINT scan = MapVirtualKeyW(key, MAPVK_VK_TO_VSC_EX);
            LONG bits = LONG((scan & 0xff) << 16);
            if (scan & 0xff00) bits |= 1 << 24;
            if (GetKeyNameTextW(bits, label, int(std::size(label))) > 0) result += label;
            else result += L"VK " + std::to_wstring(key);
        }
        return result;
    }
};

using Shortcuts = std::array<Chord, shortcutCount>;
inline constexpr Shortcuts defaults{{{MOD_CONTROL | MOD_ALT, 'L'}, {MOD_CONTROL | MOD_ALT, 'X'}, {}, {}}};

inline bool duplicate(const Shortcuts& set, size_t index, Chord chord) {
    for (size_t i = 0; i < set.size(); ++i)
        if (i != index && chord.key && set[i] == chord) return true;
    return false;
}

struct Bindings {
    std::array<bool, shortcutCount> active{};

    void release(HWND owner) {
        for (size_t i = 0; i < active.size(); ++i) {
            if (active[i]) UnregisterHotKey(owner, int(i + 1));
            active[i] = false;
        }
    }

    bool bind(HWND owner, const Shortcuts& keys, bool enabled) {
        bool ok = true;
        for (size_t i = 0; i < keys.size(); ++i) {
            if (!keys[i].key || (!enabled && i != togglePause)) continue;
            active[i] = !!RegisterHotKey(owner, int(i + 1), keys[i].mods | MOD_NOREPEAT, keys[i].key);
            if (!active[i]) ok = false;
        }
        return ok;
    }

    // Only called while our own hotkeys are released for capture.
    static bool available(HWND owner, Chord chord) {
        if (!chord.key) return true;
        if (!RegisterHotKey(owner, 99, chord.mods | MOD_NOREPEAT, chord.key)) return false;
        UnregisterHotKey(owner, 99);
        return true;
    }
};
} // namespace ladno
