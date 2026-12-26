#pragma once
#include "settings.hpp"

namespace ladno {
constexpr UINT panelAction = WM_APP + 10;
constexpr UINT exceptionChoice = WM_APP + 11;
enum PanelId : UINT {
    tryExample = 400, modeAuto, modeManual, modePaused, resetKeys,
    keyFirst, keyUndo, keyChange, keyPause, useCommon, useCodex, useBrowsers, runOnLogin,
    myWords, appList, captureBegin, captureCancel
};

bool startsOnLogin();
bool setStartOnLogin(bool enable);

// A mouse-operated, non-activating prompt. The same choice is available
// from the tray menu for keyboard users, even after the prompt times out.
struct ExceptionPrompt {
    HWND window{};
    UINT_PTR graphicsToken{};
    std::wstring word;
    float scale{1};
    void show(HWND owner, const std::wstring& key);
    void close();
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM);
};

struct Panel {
    HWND owner{}, window{};
    const Settings* settings{};
    UINT_PTR graphicsToken{};
    float scale = 1;
    int recording = -1;
    bool login{}, alert{};
    std::wstring hint;
    std::array<bool, shortcutCount> unavailable{};

    void open(HWND parent, const Settings& prefs);
    void redraw();
    void status(std::wstring text = {}, bool warning = false);
    bool route(MSG& message);
    POINT anchor(UINT id) const;
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM);
private:
    void createButtons();
    void position();
    void paint(HDC dc) const;
    void button(const DRAWITEMSTRUCT& item) const;
    void click(UINT id);
    void cancelCapture();
    int px(float value) const;
};
} // namespace ladno
