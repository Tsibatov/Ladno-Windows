#pragma once
#include "settings.hpp"

namespace ladno {
enum class KeyAction { ignore, cancel, check };

inline bool isModifier(UINT key) {
    return key == VK_CONTROL || key == VK_LCONTROL || key == VK_RCONTROL ||
           key == VK_MENU || key == VK_LMENU || key == VK_RMENU ||
           key == VK_SHIFT || key == VK_LSHIFT || key == VK_RSHIFT;
}

// Include punctuation (US "[" produces RU "х") and digits. They can
// continue typing across an asynchronous selection. Retain no key values.
inline bool printableKey(UINT vk) {
    return (vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9') ||
           (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) ||
           vk == VK_OEM_1 || vk == VK_OEM_2 || vk == VK_OEM_3 ||
           vk == VK_OEM_4 || vk == VK_OEM_5 || vk == VK_OEM_6 || vk == VK_OEM_7 ||
           vk == VK_OEM_COMMA || vk == VK_OEM_PERIOD || vk == VK_OEM_MINUS || vk == VK_OEM_PLUS;
}

// WM_INPUT never suppresses a key. Keep just a space-repeat bit, never typed characters.
struct KeyFilter {
    bool spaceDown = false;
    KeyAction key(UINT vk, bool released, UINT modifiers, const Shortcuts& shortcuts, Mode mode) {
        const bool repeat = spaceDown;
        if (vk == VK_SPACE) spaceDown = !released;
        if (released || mode == Mode::paused || isModifier(vk)) return KeyAction::ignore;
        for (auto chord : shortcuts)
            if (chord.key && chord.key == vk && chord.mods == modifiers) return KeyAction::ignore;
        if (vk == VK_SPACE && !repeat && !modifiers && mode == Mode::automatic)
            return KeyAction::check;
        return KeyAction::cancel;
    }
};

inline UINT modifiersDown() {
    auto down = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
    return (down(VK_CONTROL) ? MOD_CONTROL : 0) | (down(VK_MENU) ? MOD_ALT : 0) |
           (down(VK_SHIFT) ? MOD_SHIFT : 0) | (down(VK_LWIN) || down(VK_RWIN) ? MOD_WIN : 0);
}

inline bool listen(HWND window) {
    RAWINPUTDEVICE raw{1, 6, DWORD(window ? RIDEV_INPUTSINK : RIDEV_REMOVE), window};
    return RegisterRawInputDevices(&raw, 1, sizeof(raw)) != FALSE;
}
} // namespace ladno
