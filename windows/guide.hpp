#pragma once
#include "editor.hpp"
#include "settings.hpp"
#include "resources.h"

namespace ladno {
// A real Edit control: the samples use the same keyboard path as another app.
struct Guide {
    HWND window{};
    HFONT heading{}, previewFont{};
    HKL previous{};
    std::wstring expected;
    Mode mode = Mode::paused;
    std::wstring shortcut, undoShortcut;
    bool available{}, highContrast{};

    void update() const {
        if (!window) return;
        auto label = !available ? L"Ввод отключён" : mode == Mode::automatic ? L"Автозамена" :
                     mode == Mode::manual ? L"Только вручную" : L"Пауза";
        SetDlgItemTextW(window, ID_MODE, label);
        const auto layout = language(GetKeyboardLayout(0));
        SetDlgItemTextW(window, ID_CURRENT, layout == us ? L"EN   США" : layout == ru ? L"RU   Русская" : L"Другая");
        wchar_t value[32]{};
        GetDlgItemTextW(window, ID_PREVIEW, value, int(std::size(value)));
        std::wstring hint;
        if (!available || mode == Mode::paused) hint = L"Включите «Ладно» в меню значка «Л».";
        else if (!expected.empty() && (expected == value || expected + L" " == value))
            hint = L"Готово. Теперь можно продолжать печатать.";
        else if (mode == Mode::manual) hint = L"Нажмите сочетание для исправления.";
        else hint = expected.empty() ? L"Можно также напечатать своё слово." : L"После пробела получится «" + expected + L"».";
        SetDlgItemTextW(window, ID_EXAMPLE, hint.c_str());
        std::wstring keys = shortcut.empty() ? L"недоступно" : shortcut;
        keys += L"\r\n";
        keys += undoShortcut.empty() ? L"недоступно" : undoShortcut;
        SetDlgItemTextW(window, ID_HOTKEYS, keys.c_str());
    }

    void example(bool english) {
        const auto layout = installed(english ? us : ru);
        if (!layout || !ActivateKeyboardLayout(layout, 0) || layout != GetKeyboardLayout(0)) {
            SetDlgItemTextW(window, ID_EXAMPLE, L"Добавьте эту раскладку в параметрах Windows.");
            return;
        }
        expected = english ? L"привет" : L"hello";
        HWND edit = GetDlgItem(window, ID_PREVIEW);
        SetWindowTextW(edit, english ? L"ghbdtn" : L"руддщ");
        SetFocus(edit);
        const int end = GetWindowTextLengthW(edit);
        SendMessageW(edit, EM_SETSEL, end, end);
        update();
    }

    static INT_PTR CALLBACK procedure(HWND dialog, UINT msg, WPARAM w, LPARAM l) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(dialog, DWLP_USER, l);
            auto& view = *reinterpret_cast<Guide*>(l);
            view.window = dialog;
            view.previous = GetKeyboardLayout(0);
            HIGHCONTRASTW contrast{sizeof(contrast)};
            view.highContrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0)
                                && (contrast.dwFlags & HCF_HIGHCONTRASTON);
            LOGFONTW font{};
            GetObjectW(HFONT(SendMessageW(dialog, WM_GETFONT, 0, 0)), sizeof(font), &font);
            font.lfWeight = FW_SEMIBOLD;
            font.lfHeight = MulDiv(font.lfHeight, 14, 9);
            view.heading = CreateFontIndirectW(&font);
            SendDlgItemMessageW(dialog, ID_HEADING, WM_SETFONT, WPARAM(view.heading), TRUE);
            font.lfWeight = FW_NORMAL;
            font.lfHeight = MulDiv(font.lfHeight, 12, 14);
            view.previewFont = CreateFontIndirectW(&font);
            SendDlgItemMessageW(dialog, ID_PREVIEW, WM_SETFONT, WPARAM(view.previewFont), TRUE);
            int margin = MulDiv(8, GetDpiForWindow(dialog), 96);
            SendDlgItemMessageW(dialog, ID_PREVIEW, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                                MAKELPARAM(margin, margin));
            SendMessageW(dialog, WM_SETICON, ICON_SMALL,
                         LPARAM(LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1))));
            SendDlgItemMessageW(dialog, ID_PREVIEW, EM_SETLIMITTEXT, 256, 0);
            view.update();
            return TRUE;
        }
        auto* view = reinterpret_cast<Guide*>(GetWindowLongPtrW(dialog, DWLP_USER));
        if (!view) return FALSE;
        switch (msg) {
        case WM_CTLCOLORDLG:
        case WM_CTLCOLORSTATIC:
            if (view->highContrast) break;
            if (msg == WM_CTLCOLORSTATIC) {
                int id = GetDlgCtrlID(HWND(l));
                SetBkMode(HDC(w), TRANSPARENT);
                SetTextColor(HDC(w), id == ID_MODE || id == ID_CURRENT ? RGB(0, 105, 91) :
                             id == ID_HEADING || id == ID_HOTKEYS ? RGB(24, 35, 50) : RGB(67, 82, 98));
            }
            return INT_PTR(GetSysColorBrush(COLOR_WINDOW));
        case WM_COMMAND:
            switch (LOWORD(w)) {
            case ID_ENGLISH:
            case ID_RUSSIAN:
                if (HIWORD(w) == BN_CLICKED) view->example(LOWORD(w) == ID_ENGLISH);
                return TRUE;
            case ID_PREVIEW:
                if (HIWORD(w) == EN_CHANGE) view->update();
                return TRUE;
            case IDOK:
            case IDCANCEL: DestroyWindow(dialog); return TRUE;
            }
            break;
        case WM_INPUTLANGCHANGE:
            PostMessageW(dialog, WM_LADNO_LAYOUT, 0, 0);
            break;
        case WM_LADNO_LAYOUT: view->update(); return TRUE;
        case WM_CLOSE: DestroyWindow(dialog); return TRUE;
        case WM_DESTROY:
            view->window = nullptr;
            view->expected.clear();
            if (view->heading) DeleteObject(view->heading);
            if (view->previewFont) DeleteObject(view->previewFont);
            if (view->previous) ActivateKeyboardLayout(view->previous, 0);
            break;
        }
        return FALSE;
    }

    void show() {
        if (!window) CreateDialogParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(ID_GUIDE), nullptr,
                                        procedure, LPARAM(this));
        if (window) {
            ShowWindow(window, SW_SHOWNORMAL);
            if (!IsWindowVisible(window)) ShowWindow(window, SW_SHOWNORMAL);
            SetForegroundWindow(window);
        }
    }
};
} // namespace ladno
