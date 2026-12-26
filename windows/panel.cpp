#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "panel.hpp"
#include "input.hpp"
#include <commctrl.h>
#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <utility>
#pragma comment(lib, "comctl32.lib")

namespace ladno {
namespace {
using namespace Gdiplus;
constexpr int width = 498, height = 637;
constexpr auto runKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr auto className = L"LadnoPreferences";
constexpr COLORREF canvas = RGB(246, 248, 249), white = RGB(255, 255, 255),
    ink = RGB(25, 38, 48), muted = RGB(86, 102, 113), teal = RGB(0, 112, 99),
    mint = RGB(224, 245, 240), subtle = RGB(233, 239, 241), line = RGB(224, 231, 234),
    warning = RGB(172, 65, 20);

struct Placement { UINT id; int x, y, w, h; const wchar_t* name; };
constexpr Placement controls[] = {
    {tryExample, 345, 20, 129, 35, L"Проверить"},
    {modeAuto, 27, 77, 148, 34, L"Автозамена"},
    {modeManual, 175, 77, 148, 34, L"Вручную"},
    {modePaused, 323, 77, 148, 34, L"Пауза"},
    {resetKeys, 366, 128, 108, 27, L"Сбросить"},
    {keyFirst, 291, 171, 169, 32, L"Исправить слово или выделение"},
    {keyUndo, 291, 218, 169, 32, L"Отменить исправление"},
    {keyChange, 291, 265, 169, 32, L"Сменить раскладку"},
    {keyPause, 291, 312, 169, 32, L"Пауза и продолжение"},
    {useCommon, 30, 397, 438, 43, L"Расширенный словарь"},
    {useCodex, 30, 440, 438, 43, L"Поле ввода Codex"},
    {useBrowsers, 30, 483, 438, 43, L"Поля Chrome и Edge"},
    {runOnLogin, 30, 526, 438, 43, L"Запускать при входе в Windows"},
    {myWords, 24, 587, 209, 34, L"Личный словарь"},
    {appList, 265, 587, 209, 34, L"Исключения"}
};
constexpr const wchar_t* actions[]{
    L"Исправить слово или выделение", L"Отменить исправление",
    L"Сменить раскладку", L"Пауза и продолжение"
};

// A small, double-buffered drawing surface. Only exists while the window paints.
struct Surface {
    HDC target, dc;
    HBITMAP image, old;
    int w, h;
    float scale;
    Surface(HDC to, int cx, int cy, float dpi) : target(to), dc(CreateCompatibleDC(to)),
        image(CreateCompatibleBitmap(to, cx, cy)), old(HBITMAP(SelectObject(dc, image))),
        w(cx), h(cy), scale(dpi) { SetBkMode(dc, TRANSPARENT); }
    ~Surface() {
        BitBlt(target, 0, 0, w, h, dc, 0, 0, SRCCOPY);
        SelectObject(dc, old);
        DeleteObject(image);
        DeleteDC(dc);
    }
    int px(float x) const { return int(std::lround(x * scale)); }
    void fill(COLORREF color) {
        RECT all{0, 0, w, h};
        SetDCBrushColor(dc, color);
        FillRect(dc, &all, HBRUSH(GetStockObject(DC_BRUSH)));
    }
    void box(float x, float y, float cx, float cy, float radius, COLORREF color) {
        Graphics g(dc);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.ScaleTransform(scale, scale);
        SolidBrush brush(Color(GetRValue(color), GetGValue(color), GetBValue(color)));
        if (!radius) { g.FillRectangle(&brush, x, y, cx, cy); return; }
        GraphicsPath path;
        float d = radius * 2;
        path.AddArc(x, y, d, d, 180, 90);
        path.AddArc(x + cx - d, y, d, d, 270, 90);
        path.AddArc(x + cx - d, y + cy - d, d, d, 0, 90);
        path.AddArc(x, y + cy - d, d, d, 90, 90);
        path.CloseFigure();
        g.FillPath(&brush, &path);
    }
    void label(const std::wstring& text, float x, float y, float cx, float cy, int size,
               COLORREF color, int weight = FW_NORMAL, UINT align = DT_LEFT,
               const wchar_t* face = L"Segoe UI") {
        HFONT font = CreateFontW(-px(float(size)), 0, 0, 0, weight, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
        auto previous = SelectObject(dc, font);
        RECT bounds{px(x), px(y), px(x + cx), px(y + cy)};
        SetTextColor(dc, color);
        DrawTextW(dc, text.c_str(), int(text.size()), &bounds,
                  DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS | align);
        SelectObject(dc, previous);
        DeleteObject(font);
    }
    void symbol(const wchar_t* text, float x, float y, float cy, COLORREF color, int size = 16) {
        label(text, x, y, 22, cy, size, color, FW_NORMAL, DT_CENTER, L"Segoe MDL2 Assets");
    }
};

std::wstring loginCommand() {
    return L"\"" + (applicationDirectory() / L"Ladno.exe").wstring() + L"\" --background";
}

std::wstring currentLogin() {
    wchar_t result[1024]{};
    DWORD bytes = sizeof(result);
    auto status = RegGetValueW(HKEY_CURRENT_USER, runKey, L"Ladno", RRF_RT_REG_SZ,
                               nullptr, result, &bytes);
    if (status == ERROR_FILE_NOT_FOUND) return {};
    return status == ERROR_SUCCESS ? result : L"?";
}

UINT pressedModifiers() {
    auto down = [](int vk) { return (GetKeyState(vk) & 0x8000) != 0; };
    return (down(VK_CONTROL) ? MOD_CONTROL : 0) | (down(VK_MENU) ? MOD_ALT : 0) |
           (down(VK_SHIFT) ? MOD_SHIFT : 0) | (down(VK_LWIN) || down(VK_RWIN) ? MOD_WIN : 0);
}
} // namespace

bool startsOnLogin() { return currentLogin() == loginCommand(); }

bool setStartOnLogin(bool enable) {
    auto existing = currentLogin(), command = loginCommand();
    if (!existing.empty() && existing != command) return false;
    if (enable) {
        return RegSetKeyValueW(HKEY_CURRENT_USER, runKey, L"Ladno", REG_SZ, command.c_str(),
                               DWORD((command.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
    }
    return existing.empty() || RegDeleteKeyValueW(HKEY_CURRENT_USER, runKey, L"Ladno") == ERROR_SUCCESS;
}

int Panel::px(float value) const { return int(std::lround(value * scale)); }

void Panel::paint(HDC dc) const {
    RECT bounds{};
    GetClientRect(window, &bounds);
    Surface s(dc, bounds.right, bounds.bottom, scale);
    s.fill(canvas);
    HICON icon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1),
                                IMAGE_ICON, px(40), px(40), LR_DEFAULTCOLOR));
    if (icon) {
        DrawIconEx(s.dc, px(23), px(17), icon, px(40), px(40), 0, nullptr, DI_NORMAL);
        DestroyIcon(icon);
    }
    s.label(L"Ладно", 76, 11, 225, 28, 22, ink, FW_SEMIBOLD);
    s.label(L"Русский  ↔  English", 77, 39, 222, 19, 13, muted);
    s.box(24, 74, 450, 40, 10, subtle);
    s.label(L"Горячие клавиши", 25, 125, 320, 32, 17, ink, FW_SEMIBOLD);
    s.box(24, 163, 450, 188, 12, white);
    const wchar_t* icons[] = {L"\uE70F", L"\uE7A7", L"\uE8AB", L"\uE769"};
    for (int i = 0; i < 4; ++i) {
        float y = 163.f + i * 47.f;
        s.symbol(icons[i], 36, y, 47, muted);
        s.label(actions[i], 66, y, 222, 47, 14, ink);
        if (i) s.box(40, y, 418, 1, 0, subtle);
    }
    auto message = hint.empty() ? L"Нажмите на сочетание справа, чтобы изменить его." : hint;
    s.label(message, 25, 353, 449, 33, 13, alert ? warning : muted);
    s.box(24, 393, 450, 180, 12, white);
    s.box(40, 439, 418, 1, 0, subtle);
    s.box(40, 482, 418, 1, 0, subtle);
    s.box(40, 525, 418, 1, 0, subtle);
}

void Panel::button(const DRAWITEMSTRUCT& item) const {
    const UINT id = item.CtlID;
    const auto& p = controls[id - tryExample];
    Surface s(item.hDC, item.rcItem.right, item.rcItem.bottom, scale);
    const float w = float(p.w), h = float(p.h);
    const bool down = item.itemState & ODS_SELECTED;
    if (id >= modeAuto && id <= modePaused) {
        const bool selected = id - modeAuto == UINT(settings->mode);
        s.fill(subtle);
        if (selected || down) s.box(0, 0, w, h, 8, down ? mint : white);
        s.label(p.name, 0, 0, w, h, 14, selected ? teal : muted, selected ? FW_SEMIBOLD : FW_NORMAL, DT_CENTER);
    } else if (id >= keyFirst && id <= keyPause) {
        s.fill(white);
        const auto index = id - keyFirst;
        const auto shortcut = settings->shortcuts[index];
        const bool recordingNow = recording == int(index);
        auto value = recordingNow ? L"Нажмите клавиши…" : shortcut.name();
        auto color = recordingNow ? teal : unavailable[index] ? warning : shortcut.key ? ink : teal;
        s.box(0, 0, w, h, 7, recordingNow ? teal : down ? mint : line);
        s.box(1, 1, w - 2, h - 2, 6, recordingNow || down ? mint : canvas);
        s.label(value, 3, 0, w - 6, h, value.size() > 19 ? 12 : 13, color, FW_SEMIBOLD, DT_CENTER);
    } else if (id >= useCommon && id <= runOnLogin) {
        const bool on = id == useCommon ? settings->expanded : id == useCodex ? settings->codex :
                        id == useBrowsers ? settings->browsers : login;
        s.fill(white);
        const auto glyph = id == useCommon ? L"\uE82D" : id == useCodex ? L"\uE8BD" :
                           id == useBrowsers ? L"\uE774" : L"\uE7E8";
        s.symbol(glyph, 6, 0, h, muted);
        s.label(p.name, 36, 0, w - 100, h, 14, ink);
        if (id == useCommon) {
            s.box(191, 12, 128, 19, 6, subtle);
            s.label(L"426 тыс. словоформ", 191, 12, 128, 19, 11, muted, FW_SEMIBOLD, DT_CENTER);
        } else if (id == useBrowsers || id == useCodex) {
            s.box(191, 12, 42, 19, 6, subtle);
            s.label(L"Бета", 191, 12, 42, 19, 11, muted, FW_SEMIBOLD, DT_CENTER);
        }
        const float x = w - 48, y = 11;
        s.box(x, y, 38, 21, 10.5f, on ? teal : RGB(161, 174, 180));
        s.box(x + (on ? 19 : 3), y + 3, 15, 15, 7.5f, white);
    } else {
        s.fill(canvas);
        if (id == tryExample) {
            s.box(0, 0, w, h, 9, down ? RGB(0, 88, 76) : teal);
            s.symbol(L"\uE765", 11, 0, h, white);
            s.label(p.name, 34, 0, w - 43, h, 14, white, FW_SEMIBOLD, DT_CENTER);
        } else if (id == resetKeys) {
            s.label(p.name, 0, 0, w - 2, h, 13, down ? ink : teal, FW_SEMIBOLD, DT_RIGHT);
        } else {
            auto text = std::wstring(p.name);
            const auto total = settings->excluded.size() + settings->exceptions.words.size();
            if (id == appList && total) text += L" (" + std::to_wstring(total) + L")";
            s.symbol(id == myWords ? L"\uE8E5" : L"\uE8FD", id == myWords ? 0.f : w - 22, 0, h, teal, 14);
            s.label(text, id == myWords ? 26.f : 0.f, 0, w - 26, h, 14, down ? ink : teal,
                    FW_SEMIBOLD, id == myWords ? DT_LEFT : DT_RIGHT);
        }
    }
    if ((item.itemState & (ODS_FOCUS | ODS_NOFOCUSRECT)) == ODS_FOCUS) {
        RECT focus = item.rcItem;
        InflateRect(&focus, -3, -3);
        DrawFocusRect(s.dc, &focus);
    }
}

void Panel::createButtons() {
    for (auto& p : controls)
        CreateWindowExW(0, L"BUTTON", p.name, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                        0, 0, 1, 1, window, HMENU(UINT_PTR(p.id)), GetModuleHandleW(nullptr), nullptr);
}

void Panel::position() {
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &info);
    const RECT& area = info.rcWork;
    const auto dpi = GetDpiForWindow(window);
    scale = std::min({float(dpi) / 96, float(area.bottom - area.top - 65) / height,
                      float(area.right - area.left - 32) / width});
    RECT rect{0, 0, px(width), px(height)};
    AdjustWindowRectExForDpi(&rect, DWORD(GetWindowLongPtrW(window, GWL_STYLE)), FALSE, 0, dpi);
    const int w = rect.right - rect.left, h = rect.bottom - rect.top;
    SetWindowPos(window, nullptr, (area.left + area.right - w) / 2, (area.top + area.bottom - h) / 2,
                 w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    for (auto& p : controls) {
        const int x = px(float(p.x)), y = px(float(p.y));
        SetWindowPos(GetDlgItem(window, p.id), nullptr, x, y, px(float(p.x + p.w)) - x,
                     px(float(p.y + p.h)) - y, SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

void Panel::status(std::wstring text, bool warningState) {
    hint = std::move(text);
    alert = warningState;
    redraw();
}

void Panel::redraw() {
    if (!window) return;
    for (auto& p : controls) {
        std::wstring desc = p.name;
        if (p.id >= keyFirst && p.id <= keyPause)
            desc += L"  " + settings->shortcuts[p.id - keyFirst].name();
        if (p.id >= modeAuto && p.id <= modePaused && p.id - modeAuto == UINT(settings->mode))
            desc += L"  выбран";
        if (p.id >= useCommon && p.id <= runOnLogin) {
            bool enabled = p.id == useCommon ? settings->expanded : p.id == useCodex ? settings->codex :
                           p.id == useBrowsers ? settings->browsers : login;
            desc += enabled ? L"  включено" : L"  выключено";
        }
        wchar_t current[128]{};
        GetDlgItemTextW(window, p.id, current, int(std::size(current)));
        if (desc != current) SetDlgItemTextW(window, p.id, desc.c_str());
    }
    RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

POINT Panel::anchor(UINT id) const {
    RECT rect{};
    GetWindowRect(GetDlgItem(window, int(id)), &rect);
    return {rect.left, rect.bottom};
}

void Panel::cancelCapture() {
    if (recording < 0) return;
    recording = -1;
    SendMessageW(owner, panelAction, captureCancel, 0);
    status();
}

void Panel::click(UINT id) {
    bool stop = id == UINT(int(keyFirst) + recording);
    if (recording >= 0) {
        cancelCapture();
        if (stop) return;
    }
    if (id >= keyFirst && id <= keyPause) {
        recording = int(id - keyFirst);
        SendMessageW(owner, panelAction, captureBegin, 0);
        status(L"Нажмите сочетание. Esc — отменить, Delete — убрать.");
    } else {
        SendMessageW(owner, panelAction, id, 0);
    }
}

bool Panel::route(MSG& message) {
    if (!window) return false;
    if (recording >= 0 && (message.message == WM_KEYDOWN || message.message == WM_SYSKEYDOWN) &&
        (message.hwnd == window || IsChild(window, message.hwnd))) {
        const UINT key = UINT(message.wParam);
        if (isModifier(key) || (message.lParam & (1L << 30))) return true;
        if (key == VK_ESCAPE || key == VK_TAB) { cancelCapture(); return key != VK_TAB; }
        const UINT mods = pressedModifiers();
        const Chord chord = key == VK_DELETE && !mods ? Chord{} : Chord{mods, key};
        if (!chord.allowed()) {
            status(L"Добавьте Ctrl или Alt либо нажмите Pause или F1–F11.", true);
            return true;
        }
        if (duplicate(settings->shortcuts, size_t(recording), chord)) {
            status(L"Сочетание уже назначено другой команде. Нажмите другое.", true);
            return true;
        }
        if (!Bindings::available(owner, chord)) {
            status(L"Сочетание занято другой программой. Выберите другое.", true);
            return true;
        }
        const int index = std::exchange(recording, -1);
        SendMessageW(owner, panelAction, keyFirst + index, chord.packed());
        return true;
    }
    return !!IsDialogMessageW(window, &message);
}

LRESULT CALLBACK Panel::procedure(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_NCCREATE) {
        auto* panel = static_cast<Panel*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        panel->window = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, LONG_PTR(panel));
    }
    auto* panel = reinterpret_cast<Panel*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!panel) return DefWindowProcW(hwnd, msg, w, l);
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        panel->paint(BeginPaint(hwnd, &ps));
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_PRINTCLIENT: panel->paint(HDC(w)); return 0;
    case WM_DRAWITEM:
        if (w >= tryExample && w <= appList) {
            panel->button(*reinterpret_cast<DRAWITEMSTRUCT*>(l));
            return TRUE;
        }
        break;
    case WM_COMMAND:
        if (LOWORD(w) == IDCANCEL) { DestroyWindow(hwnd); return 0; }
        if (HIWORD(w) == BN_CLICKED && LOWORD(w) >= tryExample && LOWORD(w) <= appList) {
            panel->click(LOWORD(w));
            return 0;
        }
        break;
    case WM_ACTIVATE:
        if (LOWORD(w) == WA_INACTIVE) panel->cancelCapture();
        break;
    case WM_DPICHANGED: {
        const RECT& target = *reinterpret_cast<RECT*>(l);
        SetWindowPos(hwnd, nullptr, target.left, target.top, target.right - target.left, target.bottom - target.top,
                     SWP_NOACTIVATE | SWP_NOZORDER);
        panel->position();
        panel->redraw();
        return 0;
    }
    case WM_DESTROY:
        panel->cancelCapture();
        panel->window = nullptr;
        if (panel->graphicsToken) GdiplusShutdown(std::exchange(panel->graphicsToken, 0));
        break;
    }
    return DefWindowProcW(hwnd, msg, w, l);
}

void Panel::open(HWND parent, const Settings& prefs) {
    if (!window) {
        owner = parent;
        settings = &prefs;
        GdiplusStartupInput input;
        if (GdiplusStartup(&graphicsToken, &input, nullptr) != Ok) return;
        const auto h = GetModuleHandleW(nullptr);
        WNDCLASSW cls{};
        cls.lpfnWndProc = procedure;
        cls.lpszClassName = className;
        cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        cls.hIcon = LoadIconW(h, MAKEINTRESOURCEW(1));
        cls.hInstance = h;
        RegisterClassW(&cls);
        if (!CreateWindowExW(0, className, L"Ладно  ·  Настройки",
                             WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN,
                             CW_USEDEFAULT, CW_USEDEFAULT, 510, 610, nullptr, nullptr, h, this)) {
            GdiplusShutdown(std::exchange(graphicsToken, 0));
            return;
        }
        createButtons();
        position();
    }
    login = startsOnLogin();
    redraw();
    ShowWindow(window, IsIconic(window) ? SW_RESTORE : SW_SHOW);
    // A background launcher may override the first ShowWindow with SW_HIDE.
    if (!IsWindowVisible(window)) ShowWindow(window, SW_SHOWNORMAL);
    SetForegroundWindow(window);
}

namespace {
// The stock button calls SetFocus on mouse-down even when the top-level
// window has WS_EX_NOACTIVATE. Preserve keyboard focus in the editor and
// cancel the press if the pointer leaves. No mouse capture is needed.
LRESULT CALLBACK promptButton(HWND button, UINT msg, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR) {
    switch (msg) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_LBUTTONDBLCLK:
    case WM_LBUTTONDOWN: {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, button, 0};
        if (TrackMouseEvent(&track)) SendMessageW(button, BM_SETSTATE, TRUE, 0);
        return 0;
    }
    case WM_MOUSELEAVE:
        SendMessageW(button, BM_SETSTATE, FALSE, 0);
        return 0;
    case WM_LBUTTONUP: {
        const auto down = SendMessageW(button, BM_GETSTATE, 0, 0) & BST_PUSHED;
        SendMessageW(button, BM_SETSTATE, FALSE, 0);
        RECT rect{};
        if (down && GetClientRect(button, &rect) &&
            PtInRect(&rect, POINT{short(LOWORD(l)), short(HIWORD(l))}))
            SendMessageW(GetParent(button), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(button), BN_CLICKED), LPARAM(button));
        return 0;
    }
    case WM_NCDESTROY:
        RemoveWindowSubclass(button, promptButton, id);
        break;
    }
    return DefSubclassProc(button, msg, w, l);
}
} // namespace

void ExceptionPrompt::close() {
    if (window) DestroyWindow(window);
}

void ExceptionPrompt::show(HWND owner, const std::wstring& key) {
    close();
    if (key.empty()) return;
    const auto foreground = GetForegroundWindow();
    MONITORINFO screen{sizeof(screen)};
    if (!GetMonitorInfoW(MonitorFromWindow(foreground, MONITOR_DEFAULTTOPRIMARY), &screen)) return;
    GdiplusStartupInput input;
    if (GdiplusStartup(&graphicsToken, &input, nullptr) != Ok) return;
    const auto instance = GetModuleHandleW(nullptr);
    WNDCLASSW cls{};
    cls.lpfnWndProc = procedure;
    cls.lpszClassName = L"LadnoWordPrompt";
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.hInstance = instance;
    RegisterClassW(&cls);
    word = key;
    auto dpi = foreground ? GetDpiForWindow(foreground) : 0;
    scale = float(dpi ? dpi : GetDpiForSystem()) / 96.f;
    const auto px = [this](float n) { return int(std::lround(n * scale)); };
    const auto title = L"Ладно · Добавить «" + word + L"» в исключения?";
    if (!CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        cls.lpszClassName, title.c_str(), WS_POPUP | WS_CLIPCHILDREN,
        screen.rcWork.right - px(380), screen.rcWork.bottom - px(174), px(364), px(158),
        owner, nullptr, instance, this)) {
        if (graphicsToken) GdiplusShutdown(std::exchange(graphicsToken, 0));
        return;
    }
    auto button = [&](int id, const wchar_t* label, float x) {
        auto child = CreateWindowExW(WS_EX_NOACTIVATE, L"BUTTON", label, WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                    px(x), px(106), px(158), px(34), window, HMENU(INT_PTR(id)), instance, nullptr);
        return child && SetWindowSubclass(child, promptButton, 1, 0);
    };
    if (!button(IDNO, L"Не сейчас", 18) || !button(IDYES, L"Добавить", 188) ||
        !SetTimer(window, 1, 18000, nullptr)) {
        close();
        return;
    }
    SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOSIZE | SWP_NOMOVE);
}

LRESULT CALLBACK ExceptionPrompt::procedure(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_NCCREATE) {
        auto* p = static_cast<ExceptionPrompt*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        p->window = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, LONG_PTR(p));
    }
    auto* p = reinterpret_cast<ExceptionPrompt*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!p) return DefWindowProcW(hwnd, msg, w, l);
    switch (msg) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT:
    case WM_PRINTCLIENT: {
        PAINTSTRUCT ps{};
        HDC dc = msg == WM_PAINT ? BeginPaint(hwnd, &ps) : HDC(w);
        RECT bounds{};
        GetClientRect(hwnd, &bounds);
        {
            Surface s(dc, bounds.right, bounds.bottom, p->scale);
            s.fill(line);
            s.box(1, 1, 362, 156, 0, white);
            s.box(18, 15, 23, 23, 6, teal);
            s.label(L"Л", 18, 15, 23, 22, 14, white, FW_BOLD, DT_CENTER);
            s.label(L"Ладно", 49, 14, 100, 24, 14, teal, FW_SEMIBOLD);
            s.label(L"Три отмены за 30 мин", 156, 14, 190, 24, 13, muted, FW_NORMAL, DT_RIGHT);
            s.label(L"Добавить в исключения?", 18, 43, 328, 28, 19, ink, FW_SEMIBOLD);
            s.label(L"Больше не исправлять «" + p->word + L"»", 18, 70, 328, 24, 14, muted);
        }
        if (msg == WM_PAINT) EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(l);
        Surface s(item.hDC, item.rcItem.right, item.rcItem.bottom, p->scale);
        const bool accept = item.CtlID == IDYES;
        const bool down = item.itemState & ODS_SELECTED;
        s.fill(white);
        s.box(0, 0, 158, 34, 8, accept ? (down ? RGB(0, 88, 76) : teal) : (down ? line : subtle));
        s.label(accept ? L"Добавить" : L"Не сейчас", 0, 0, 158, 34, 14, accept ? white : ink, FW_SEMIBOLD, DT_CENTER);
        return TRUE;
    }
    case WM_COMMAND:
        if (HIWORD(w) == BN_CLICKED && (LOWORD(w) == IDYES || LOWORD(w) == IDNO) &&
            HWND(l) == GetDlgItem(hwnd, LOWORD(w))) {
            SendMessageW(GetWindow(hwnd, GW_OWNER), exceptionChoice, LOWORD(w), LPARAM(hwnd));
            return 0;
        }
        break;
    case WM_TIMER:
        p->close();
        return 0;
    case WM_DESTROY:
        p->window = nullptr;
        p->word.clear();
        if (p->graphicsToken) GdiplusShutdown(std::exchange(p->graphicsToken, 0));
        return 0;
    }
    return DefWindowProcW(hwnd, msg, w, l);
}
} // namespace ladno
