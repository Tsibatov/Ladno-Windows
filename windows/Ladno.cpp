#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "input.hpp"
#include "web-target.hpp"
#include "worker.hpp"
#include "guide.hpp"
#include "panel.hpp"
#include <memory>
#include <vector>
#include <tlhelp32.h>
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace {
using namespace ladno;
constexpr UINT trayMessage = WM_APP + 1;
enum Command : UINT {
    automatic = 1, manual, pause, editWords, reloadWords, help, quit, preferences,
    excludeCurrent, acceptWord, dismissWord, includeFirst = 100, removeWordFirst = 20000
};
const UINT explorerStarted = RegisterWindowMessageW(L"TaskbarCreated");

bool anotherSwitcher() {
    HANDLE list = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (list == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W entry{sizeof(entry)};
    bool found = false;
    if (Process32FirstW(list, &entry)) {
        do {
            if (!_wcsicmp(entry.szExeFile, L"punto.exe") || !_wcsicmp(entry.szExeFile, L"puntoswitcher.exe")) {
                found = true;
                break;
            }
        } while (Process32NextW(list, &entry));
    }
    CloseHandle(list);
    return found;
}

struct Application {
    HWND owner{};
    Settings settings;
    Guide guide;
    Panel panel;
    ExceptionPrompt prompt;
    std::wstring pendingWord;
    Bindings bindings;
    Mode resume = Mode::automatic;
    KeyFilter keys;
    std::unique_ptr<Worker> worker;
    NOTIFYICONDATAW icon{};
    HWINEVENTHOOK foregroundHook{};
    HWND lastWindow{};
    std::wstring lastApp;
    WebTarget web = WebTarget::none;
    bool prepareWeb{};
    bool listening{}, suppressed{}, ready{}, loaded{}, suspended{};
    bool shortcutsOK{true}, showSettings{}, conflict{};

    void notify(const wchar_t* message, bool warning = false) {
        icon.uFlags = NIF_INFO;
        wcscpy_s(icon.szInfoTitle, L"Ладно");
        wcsncpy_s(icon.szInfo, message, _TRUNCATE);
        icon.dwInfoFlags = (warning ? NIIF_WARNING : NIIF_INFO) | NIIF_NOSOUND;
        Shell_NotifyIconW(NIM_MODIFY, &icon);
    }

    bool showIcon(bool add = false) {
        const auto mode = settings.mode;
        const bool error = mode != Mode::paused && !suppressed && loaded &&
                           (!ready || !listening || !shortcutsOK);
        const int id = error ? 4 : (mode == Mode::paused || suppressed) ? 3 :
                       mode == Mode::manual ? 2 : 1;
        HICON next = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(id),
            IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
        if (!next) return false;
        HICON old = icon.hIcon;
        icon.cbSize = sizeof(icon);
        icon.hWnd = owner;
        icon.uID = 1;
        icon.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        icon.uCallbackMessage = trayMessage;
        icon.hIcon = next;
        std::wstring tip = L"Ладно · ";
        tip += mode == Mode::paused ? L"Пауза" : suppressed ? L"Приложение исключено" :
               !loaded ? L"Подготовка словаря…" : !ready ? L"Проверьте словарь" :
               !listening ? L"Ввод недоступен" : mode == Mode::automatic ? L"Автозамена" : L"Только вручную";
        if (bindings.active[correctWord]) tip += L"\nИсправить   " + settings.shortcuts[correctWord].name();
        if (bindings.active[undoWord]) tip += L"\nОтменить   " + settings.shortcuts[undoWord].name();
        if (error && listening) tip += L"\nЧасть сочетаний занята";
        wcsncpy_s(icon.szTip, tip.c_str(), _TRUNCATE);
        const bool ok = Shell_NotifyIconW(add ? NIM_ADD : NIM_MODIFY, &icon) != FALSE;
        if (old) DestroyIcon(old);
        return ok;
    }

    void unbind() {
        bindings.release(owner);
        if (listening) listen(nullptr);
        listening = false;
        keys = {};
    }

    void updateTarget() {
        web = !suppressed && lastWindow && chromiumWindow(lastWindow)
              ? webTarget(lastWindow, lastApp, settings.codex, settings.browsers) : WebTarget::none;
        prepareWeb = web != WebTarget::none;
    }

    void configure() {
        worker->cancel();
        unbind();
        if (panel.recording >= 0) return;
        updateTarget();
        if (settings.mode != Mode::paused && !suppressed && ready) listening = listen(owner);
        shortcutsOK = suppressed || !ready || bindings.bind(owner, settings.shortcuts, listening);
        for (size_t i = 0; i < shortcutCount; ++i)
            panel.unavailable[i] = (listening || i == togglePause) && !suppressed &&
                                   settings.shortcuts[i].key && !bindings.active[i];
        guide.mode = settings.mode;
        guide.shortcut = bindings.active[correctWord] ? settings.shortcuts[correctWord].name() : L"";
        guide.undoShortcut = bindings.active[undoWord] ? settings.shortcuts[undoWord].name() : L"";
        guide.available = ready && (listening || settings.mode == Mode::paused);
        guide.update();
        panel.redraw();
        showIcon();
    }

    void track(HWND window) {
        if (!window || window == owner) return;
        if (window == guide.window || window == panel.window) {
            if (suppressed) { suppressed = false; configure(); }
            return;
        }
        // The tray takes focus before sending a click. Keep the last real
        // foreground application's name available in the exclusion menu.
        wchar_t name[80]{};
        GetClassNameW(window, name, int(std::size(name)));
        if (!_wcsicmp(name, L"Shell_TrayWnd") || !_wcsicmp(name, L"Shell_SecondaryTrayWnd") ||
            !_wcsicmp(name, L"NotifyIconOverflowWindow") || !_wcsicmp(name, L"TopLevelWindowForOverflowXamlIsland"))
            return;
        lastWindow = window;
        lastApp = appName(window);
        bool excluded = settings.excluded.contains(lastApp);
        if (suppressed != excluded) {
            suppressed = excluded;
            configure();
        } else updateTarget();
    }

    void request(Action action) {
        if (!listening || suspended || suppressed || !ready || settings.mode == Mode::paused) return;
        auto window = GetForegroundWindow();
        auto ctx = focused(window);
        if (!ctx || (window != guide.window && !settings.excluded.empty() &&
            (window != lastWindow || lastApp.empty() || settings.excluded.contains(lastApp)))) {
            worker->cancel();
            return;
        }
        auto target = window == lastWindow ? web : WebTarget::none;
        if (action == Action::prepare && target == WebTarget::none) return;
        worker->request(action, *ctx, target);
    }

    void rawKey(LPARAM data) {
        if (!listening || suspended) return;
        RAWINPUT record{};
        UINT size = sizeof(record);
        const auto bytes = GetRawInputData(HRAWINPUT(data), RID_INPUT, &record, &size, sizeof(RAWINPUTHEADER));
        if (bytes == UINT(-1) || bytes < sizeof(RAWINPUTHEADER) + sizeof(RAWKEYBOARD) ||
            record.header.dwType != RIM_TYPEKEYBOARD) return;
        const auto& key = record.data.keyboard;
        const bool released = (key.Flags & RI_KEY_BREAK) != 0;
        bool chord = key.VKey == VK_SPACE;
        for (auto shortcut : settings.shortcuts) chord |= shortcut.key == key.VKey;
        const auto event = keys.key(key.VKey, released, !released && chord ? modifiersDown() : 0,
                                    settings.shortcuts, settings.mode);
        if (event == KeyAction::ignore) return;
        if (GetTickCount() - DWORD(GetMessageTime()) > 100) {
            worker->cancel();
        } else if (event == KeyAction::cancel) {
            const bool printable = web != WebTarget::none && settings.mode == Mode::automatic &&
                                   printableKey(key.VKey) &&
                                   !(modifiersDown() & (MOD_CONTROL | MOD_ALT | MOD_WIN));
            worker->cancel(printable);
            if (printable && prepareWeb) {
                prepareWeb = false;
                request(Action::prepare);
            }
        } else request(Action::automatic);
    }

    void save() {
        configure();
        if (!settings.save()) {
            panel.status(L"Не удалось сохранить настройки. Проверьте папку «Ладно».", true);
            notify(L"Настройки действуют до выхода. Не удалось сохранить файл.", true);
        } else if (!shortcutsOK) panel.status(L"Выделенное сочетание занято. Выберите другое.", true);
        else if (!listening && !suppressed && settings.mode != Mode::paused)
            panel.status(L"Не удалось подключить ввод. Проверьте словарь.", true);
    }

    void mode(Mode next) {
        if (next != Mode::paused && anotherSwitcher()) {
            panel.status(L"Сначала завершите Punto Switcher.", true);
            notify(L"Сначала завершите Punto Switcher.", true);
            return;
        }
        if (settings.mode != Mode::paused) resume = settings.mode;
        conflict = false;
        settings.mode = next;
        if (next != Mode::automatic) { prompt.close(); pendingWord.clear(); }
        panel.status();
        save();
    }

    void hotkey(UINT id) {
        if (id < 1 || id > shortcutCount || !bindings.active[id - 1] || suspended) return;
        switch (id - 1) {
        case correctWord: request(Action::manual); break;
        case undoWord: request(Action::undo); break;
        case togglePause: mode(settings.mode == Mode::paused ? resume : Mode::paused); break;
        case changeLayout: {
            worker->cancel();
            auto ctx = focused(GetForegroundWindow());
            if (!ctx || (!settings.excluded.empty() && ctx->window != guide.window &&
                         (ctx->window != lastWindow || lastApp.empty() || settings.excluded.contains(lastApp)))) return;
            auto layout = other(ctx->layout);
            if (layout && ctx == focused(GetForegroundWindow())) {
                PostMessageW(ctx->field, WM_INPUTLANGCHANGEREQUEST, 0, LPARAM(layout));
                if (ctx->window == guide.window) PostMessageW(guide.window, WM_LADNO_LAYOUT, 0, 0);
            }
            break;
        }
        }
    }

    void openPanel() {
        if (!worker) return;
        panel.open(owner, settings);
        if (!shortcutsOK) panel.status(L"Выделенное сочетание занято. Выберите другое.", true);
        else if (conflict) panel.status(L"Пауза. Для работы завершите Punto Switcher.", true);
    }

    void suggest() {
        auto word = worker->takeSuggestion();
        if (word.empty() || suspended || suppressed || settings.mode != Mode::automatic ||
            settings.exceptions.words.contains(word)) return;
        pendingWord = std::move(word);
        prompt.show(owner, pendingWord);
    }

    void reload() {
        worker->requestReload(settings.expanded, settings.exceptions.rules());
    }

    void changeWord(const std::wstring& word, bool keep) {
        if (!settings.keepWord(word, keep)) {
            panel.status(L"Не удалось сохранить исключение.", true);
            notify(L"Не удалось сохранить список исключений. Проверьте настройки.", true);
            return;
        }
        if (keep) pendingWord.clear();
        reload();
        panel.status(keep ? L"Слово добавлено в исключения." : L"Слово убрано из исключений.");
    }

    void answer(bool keep) {
        prompt.close();
        if (pendingWord.empty()) return;
        if (keep) changeWord(pendingWord, true);
        else pendingWord.clear();
    }

    void action(UINT id, LPARAM value) {
        if (!worker) return;
        if (id == captureBegin) { worker->cancel(); unbind(); return; }
        if (id == captureCancel) { configure(); return; }
        if (id == tryExample) { guide.show(); return; }
        if (id == myWords || id == appList) { menu(id); return; }
        if (id == runOnLogin) {
            bool accepted = setStartOnLogin(!panel.login);
            panel.login = startsOnLogin();
            panel.status(accepted ? L"Параметр запуска сохранён." : L"Не удалось изменить запуск при входе.", !accepted);
            return;
        }
        if (id >= modeAuto && id <= modePaused) {
            mode(Mode(id - modeAuto));
            return;
        }
        const auto old = settings.shortcuts;
        panel.status();
        if (id == resetKeys || (id >= keyFirst && id <= keyPause)) {
            unbind();
            auto proposed = old;
            if (id == resetKeys) proposed = defaults;
            else proposed[id - keyFirst] = Chord::unpack(UINT(value));
            for (size_t i = 0; i < proposed.size(); ++i) {
                if (proposed[i] == old[i]) continue;
                if (!proposed[i].allowed() || duplicate(proposed, i, proposed[i]) ||
                    !Bindings::available(owner, proposed[i])) {
                    configure();
                    panel.status(L"Сочетание занято. Прежние клавиши сохранены.", true);
                    return;
                }
            }
            settings.shortcuts = proposed;
            configure();
            for (size_t i = 0; i < proposed.size(); ++i) {
                if (proposed[i] != old[i] && panel.unavailable[i]) {
                    settings.shortcuts = old;
                    configure();
                    panel.status(L"Не удалось назначить. Прежние клавиши сохранены.", true);
                    return;
                }
            }
            panel.status(id == resetKeys ? L"Возвращены исходные сочетания." : L"Сочетание сохранено.");
        } else if (id == useCommon) {
            settings.expanded = !settings.expanded;
            reload();
        } else if (id == useCodex) {
            settings.codex = !settings.codex;
            panel.status(settings.codex ? L"Исправления в поле ввода Codex включены." :
                                         L"Исправления в поле ввода Codex выключены.");
        } else if (id == useBrowsers) {
            settings.browsers = !settings.browsers;
            if (settings.browsers) panel.status(L"Бета для текстовых полей Chrome и Edge.");
        } else return;
        save();
    }

    void menu(UINT section = 0) {
        if (suspended || !worker) return;
        suspended = true;
        worker->cancel();
        HMENU popup = CreatePopupMenu();
        auto add = [](HMENU menu, UINT_PTR id, const std::wstring& label, UINT flags = 0) {
            AppendMenuW(menu, MF_STRING | flags, id, label.c_str());
        };
        auto separator = [](HMENU menu) { AppendMenuW(menu, MF_SEPARATOR, 0, nullptr); };
        const auto active = lastApp;
        auto escaped = [](std::wstring value) {
            for (size_t i = 0; (i = value.find(L'&', i)) != value.npos; i += 2) value.insert(i, 1, L'&');
            return value;
        };
        std::vector<std::wstring> excluded(settings.excluded.begin(), settings.excluded.end());
        const std::vector<std::wstring> words(settings.exceptions.words.begin(), settings.exceptions.words.end());
        if (!section) {
            add(popup, preferences, L"Настройки…");
            SetMenuDefaultItem(popup, preferences, FALSE);
            add(popup, help, L"Проверить «Ладно»…");
            separator(popup);
            add(popup, automatic, L"Автозамена после пробела");
            add(popup, manual, L"Только вручную");
            add(popup, pause, L"Пауза");
            CheckMenuRadioItem(popup, automatic, pause, automatic + UINT(settings.mode), MF_BYCOMMAND);
            separator(popup);
        }
        if (section != myWords) {
            HMENU apps = section ? popup : CreatePopupMenu();
            if (!pendingWord.empty()) {
                add(apps, acceptWord, L"Не исправлять «" + escaped(pendingWord) + L"»");
                add(apps, dismissWord, L"Не сейчас");
                separator(apps);
            }
            if (words.empty()) add(apps, 0, L"Нет исключённых слов", MF_GRAYED);
            else {
                HMENU list = CreatePopupMenu();
                for (size_t i = 0; i < words.size(); ++i)
                    add(list, removeWordFirst + i, L"Убрать «" + escaped(words[i]) + L"»");
                add(apps, UINT_PTR(list), L"Слова (" + std::to_wstring(words.size()) + L")", MF_POPUP);
            }
            separator(apps);
            if (!active.empty())
                add(apps, excludeCurrent, (settings.excluded.contains(active) ? L"Разрешить в " : L"Исключить ") +
                                         escaped(active));
            if (!excluded.empty() && !active.empty()) separator(apps);
            if (active.empty() && excluded.empty()) add(apps, 0, L"Сначала откройте приложение", MF_GRAYED);
            for (size_t i = 0; i < excluded.size(); ++i)
                add(apps, includeFirst + i, escaped(excluded[i]), MF_CHECKED);
            if (!section) add(popup, UINT_PTR(apps), L"Исключения", MF_POPUP);
        }
        if (section != appList) {
            add(popup, editWords, L"Открыть личный словарь…");
            add(popup, reloadWords, L"Перечитать словарь");
        }
        if (!section) {
            separator(popup);
            add(popup, quit, L"Выйти из «Ладно»");
        }
        POINT point{};
        if (section) point = panel.anchor(section);
        else GetCursorPos(&point);
        HWND parent = section ? panel.window : owner;
        SetForegroundWindow(parent);
        UINT choice = TrackPopupMenu(popup, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
                                     point.x, point.y, 0, parent, nullptr);
        PostMessageW(parent, WM_NULL, 0, 0);
        DestroyMenu(popup);
        suspended = false;
        if (!choice) return;
        if (choice == quit) { DestroyWindow(owner); return; }
        if (choice == preferences) { openPanel(); return; }
        if (choice == help) { guide.show(); return; }
        if (choice == editWords) {
            if (!settings.editWords(owner)) notify(L"Не удалось открыть personal.tsv.", true);
            return;
        }
        if (choice == reloadWords) { reload(); return; }
        if (choice == acceptWord || choice == dismissWord) { answer(choice == acceptWord); return; }
        if (choice >= removeWordFirst && choice - removeWordFirst < words.size()) {
            changeWord(words[choice - removeWordFirst], false);
            return;
        }
        if (choice <= pause) { mode(Mode(choice - automatic)); return; }
        if (choice == excludeCurrent && !active.empty()) {
            if (!settings.excluded.erase(active)) settings.excluded.insert(active);
        }
        if (choice >= includeFirst && choice - includeFirst < excluded.size())
            settings.excluded.erase(excluded[choice - includeFirst]);
        suppressed = GetForegroundWindow() == lastWindow && settings.excluded.contains(lastApp);
        save();
    }
};
Application app;

void CALLBACK foregroundChanged(HWINEVENTHOOK, DWORD, HWND window, LONG, LONG, DWORD, DWORD) {
    if (app.worker) {
        app.worker->cancel();
        app.track(window);
    }
}

LRESULT CALLBACK windowProc(HWND w, UINT msg, WPARAM a, LPARAM b) {
    if (msg == explorerStarted && app.owner) { app.showIcon(true); return 0; }
    switch (msg) {
    case WM_INPUT:
        app.rawKey(b);
        break; // DefWindowProc handles WM_INPUT cleanup
    case WM_HOTKEY:
        app.hotkey(UINT(a));
        return 0;
    case panelAction:
        app.action(UINT(a), b);
        return 0;
    case wordSuggested:
        if (app.worker) app.suggest();
        return 0;
    case exceptionChoice:
        if (app.worker && app.prompt.window && HWND(b) == app.prompt.window &&
            (a == IDYES || a == IDNO)) app.answer(a == IDYES);
        return 0;
    case dictionaryStatus: {
        const bool initial = !app.loaded;
        app.loaded = true;
        app.ready = b != 0;
        app.configure();
        if (!a) app.notify(app.ready ? L"Ошибка чтения. Сохранён прежний словарь." :
            L"Не удалось прочитать словари. Проверьте файлы рядом с приложением и кодировку personal.tsv.", true);
        else if (!initial) app.notify(L"Словарь обновлён.");
        else if (app.conflict) app.notify(L"Ладно на паузе. Закройте Punto Switcher и включите автозамену в меню «Л».", true);
        else if (!installed(us) || !installed(ru))
            app.notify(L"Для переключения добавьте раскладки США и Русская (ПК).", true);
        else if (app.listening && !app.shortcutsOK)
            app.notify(L"Сочетание занято. Выберите другое в настройках.", true);
        if (initial && app.showSettings) app.openPanel();
        return 0;
    }
    case webIdle:
        app.prepareWeb = app.web != WebTarget::none;
        return 0;
    case layoutFailed:
        app.notify(L"Текст изменён, но приложение не переключило раскладку.", true);
        return 0;
    case trayMessage:
        if (b == WM_RBUTTONUP || b == WM_CONTEXTMENU) app.menu();
        else if (b == WM_LBUTTONUP || b == NIN_KEYSELECT) app.openPanel();
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(w, msg, a, b);
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR args, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HANDLE guard = CreateMutexW(nullptr, FALSE, L"Local\\LadnoSwitcher");
    if (!guard) return 1;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (auto window = FindWindowW(L"LadnoSwitcher", nullptr)) {
            DWORD process{};
            GetWindowThreadProcessId(window, &process);
            if (process && std::wstring_view(args) != L"--background") {
                AllowSetForegroundWindow(process);
                PostMessageW(window, trayMessage, 0, WM_LBUTTONUP);
            }
        }
        CloseHandle(guard);
        return 0;
    }
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = windowProc;
    wc.lpszClassName = L"LadnoSwitcher";
    if (!RegisterClassW(&wc)) return 1;
    app.owner = CreateWindowExW(0, wc.lpszClassName, L"Ладно", WS_POPUP, 0, 0, 0, 0,
                                nullptr, nullptr, instance, nullptr);
    if (!app.owner) return 1;
    app.settings.load();
    app.showSettings = std::wstring_view(args) != L"--background";
    app.conflict = app.settings.mode != Mode::paused && anotherSwitcher();
    if (app.conflict) app.settings.mode = Mode::paused;
    if (app.settings.directory.empty() || !app.showIcon(true)) return 2;
    app.worker = std::make_unique<ladno::Worker>(app.owner, app.settings.personal());
    app.track(GetForegroundWindow());
    app.foregroundHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
        foregroundChanged, 0, 0, WINEVENT_OUTOFCONTEXT);
    if (!app.worker->start(app.settings.expanded, app.settings.exceptions.rules())) {
        Shell_NotifyIconW(NIM_DELETE, &app.icon);
        return 3;
    }
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (app.panel.route(msg)) continue;
        if (app.guide.window && IsDialogMessageW(app.guide.window, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    app.unbind();
    app.prompt.close();
    if (app.panel.window) DestroyWindow(app.panel.window);
    if (app.guide.window) DestroyWindow(app.guide.window);
    if (app.foregroundHook) UnhookWinEvent(app.foregroundHook);
    app.worker.reset();
    Shell_NotifyIconW(NIM_DELETE, &app.icon);
    DestroyIcon(app.icon.hIcon);
    CloseHandle(guard);
    return 0;
}
