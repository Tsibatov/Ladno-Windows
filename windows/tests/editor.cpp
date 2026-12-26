// Standalone integration test. The browser, test runner and UIA calls are
// confined to a private desktop. No hooks, hotkeys or system input.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "worker.hpp"
#include <uiautomation.h>
#include <wrl/client.h>
#include <cstdio>

namespace {
using namespace ladno;
using Microsoft::WRL::ComPtr;
DWORD browserPid{};
HWND browser{};
std::wstring_view scenario;
unsigned selectionRequests{};
Worker* workerForCollision{};
std::atomic<uint64_t> undoId{}, repeatId{};
constexpr auto desktopPrefix = L"LadnoTests-";

bool ourWindow(HWND hwnd) {
    DWORD pid{};
    return hwnd && browserPid && GetWindowThreadProcessId(hwnd, &pid) && pid == browserPid &&
           chromiumWindow(hwnd);
}

// Inject a request at a deterministic editor boundary. The fixture's main
// thread is waiting for the result, so there is still only one producer.
void undoTwice() {
    if (!workerForCollision || !ourWindow(browser)) return;
    auto ctx = focused(browser);
    if (!ctx || ctx->process != browserPid || ctx->field != browser) return;
    undoId = workerForCollision->request(Action::undo, *ctx, WebTarget::browser);
    repeatId = workerForCollision->request(Action::undo, *ctx, WebTarget::browser);
}

BOOL CALLBACK findFixture(HWND hwnd, LPARAM) {
    if (!ourWindow(hwnd) || !IsWindowVisible(hwnd)) return TRUE;
    wchar_t text[128]{};
    GetWindowTextW(hwnd, text, int(std::size(text)));
    if (!std::wstring_view(text).starts_with(L"LadnoFixture ")) return TRUE;
    browser = hwnd;
    return FALSE;
}

bool reports(const wchar_t* state) {
    const auto expected = std::wstring(L"LadnoFixture ") + state;
    auto until = Clock::now() + 2s;
    while (ourWindow(browser) && Clock::now() < until) {
        wchar_t text[128]{};
        GetWindowTextW(browser, text, int(std::size(text)));
        if (std::wstring_view(text).starts_with(expected)) return true;
        Sleep(10);
    }
    return false;
}

int reply(HWND owner, UINT type, uint64_t id = 0) {
    const auto until = Clock::now() + 4s;
    while (Clock::now() < until) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            if (m.hwnd == owner && m.message == type && (!id || id == uint64_t(m.lParam)))
                return int(m.wParam);
            DispatchMessageW(&m);
        }
        MsgWaitForMultipleObjectsEx(0, nullptr, 100, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    }
    return -1;
}

int exercise(HWND owner, std::wstring_view mode, int gap) {
    const bool locked = mode == L"password" || mode == L"readonly";
    const bool burst = mode.starts_with(L"quick-");
    const bool reverse = mode == L"reverse" || mode == L"hey" || mode == L"hi" ||
                         mode == L"quick-hey" || mode == L"quick-hi";
    const bool manual = mode == L"manual" || mode == L"manual-ignored";
    if (!reports(locked ? L"original" : L"ready")) return 10;
    Worker worker(owner, {}, browser);
    workerForCollision = &worker;
    if (!worker.start(true, mode == L"quick-keep" ? "keep\tcfkfv\n" : "") ||
        reply(owner, dictionaryStatus) != 1) return 11;
    auto from = installed(reverse ? ru : us), to = installed(reverse ? us : ru);
    if (!from || !to || !ourWindow(browser)) return 12;
    SendMessageW(browser, WM_INPUTLANGCHANGEREQUEST, 0, LPARAM(from));
    Sleep(60);
    auto ctx = focused(browser);
    if (!ctx || ctx->field != browser || ctx->process != browserPid || ctx->layout != from) return 13;
    auto request = [&](Action action) -> uint64_t {
        auto focus = focused(browser);
        return focus && focus->process == browserPid && focus->field == browser
               ? worker.request(action, *focus, WebTarget::browser) : 0;
    };
    auto run = [&](Action action) {
        auto id = request(action);
        return id ? reply(owner, testFinished, id) : -1;
    };
    auto key = [&](WORD vk) {
        LPARAM bits = 1 | (MapVirtualKeyExW(vk, MAPVK_VK_TO_VSC, from) << 16);
        return ourWindow(browser) && vk != 0xff && PostMessageW(browser, WM_KEYDOWN, vk, bits) &&
               PostMessageW(browser, WM_KEYUP, vk, bits | 0xc0000000U);
    };
    if (locked) {
        if (run(Action::prepare) != 1) return 14;
        Sleep(100);
        return run(Action::automatic) == 0 && run(Action::manual) == 0 && reports(L"original") ? 0 : 15;
    }
    const bool away = mode == L"focus";
    if (mode == L"race" || mode == L"late" || mode == L"character" || away) {
        // Start each interruption with the same known word and caret.
        // The delimiter and competing key still arrive asynchronously.
        if (run(Action::prepare) != 1) return 17;
        Sleep(100);
        const auto start = Clock::now();
        if (!ourWindow(browser) || !PostMessageW(browser, WM_CHAR, L' ', 1)) return 16;
        auto id = request(Action::automatic);
        if (!id) return 18;
        Sleep(gap);
        auto actual = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        if (away) {
            // No cancellation notification: exercise same-HWND focus validation.
            if (!key(VK_F2)) return 20;
        } else {
            // Either process can receive the next key first.
            if (mode != L"late") worker.cancel(true);
            if (mode == L"character") {
                if (!ourWindow(browser) || !PostMessageW(browser, WM_CHAR, L'x', 1)) return 19;
            } else if (!key('X')) return 19;
            if (mode == L"late") worker.cancel(true);
        }
        const int result = reply(owner, testFinished, id);
        if (result < 0) return 21;
        Sleep(450);
        if (reports(away ? L"away" : L"safe")) return 0;
        wchar_t title[128]{};
        if (ourWindow(browser)) GetWindowTextW(browser, title, int(std::size(title)));
        printf("arrival %.2f ms result %d, fixture %.32ls, ", actual, result, title);
        return 22;
    }
    std::wstring_view word = reverse ? L"руддщ " : manual ? L"ghbdtn" : L"ghbdtn ";
    if (mode == L"salam") word = L"cfkfv ";
    if (mode == L"hey") word = L"рун ";
    if (mode == L"hi") word = L"рш ";
    if (mode == L"hai") word = L"[fq ";
    if (mode == L"quick-salam") word = L"cfkfv cfkfv ";
    if (mode == L"quick-break" || mode == L"quick-field") word = L"ghbdtn ghbdtn ";
    if (mode == L"quick-hey") word = L"рун рун ";
    if (mode == L"quick-hi") word = L"рш рш ";
    if (mode == L"quick-hai") word = L"[fq [fq ";
    if (mode == L"quick-mixed") word = L"cfkfv rfr ltkf ";
    if (mode == L"quick-keep") word = L"cfkfv ghbdtn ";
    for (size_t i = 0; i < word.size(); ++i) {
        if (i && word[i - 1] != L' ') Sleep(burst ? 24 : 45);
        if (word[i] == L' ' && i + 1 == word.size() && !reports(L"word")) return 27;
        if (burst && word[i] != L' ') worker.cancel(true);
        if (!key(LOBYTE(VkKeyScanExW(word[i], from)))) return 16;
        if (!i && run(Action::prepare) != 1) return 17;
        if (burst && word[i] == L' ' && i + 1 < word.size()) {
            if (!request(Action::automatic)) return 39;
            // Supersede the first job immediately. A navigation barrier
            // or a different UIA field must prevent looking back.
            if (mode == L"quick-break") worker.cancel();
            if (mode == L"quick-field" && !key(VK_F4)) return 40;
        }
    }
    const auto start = Clock::now();
    const auto result = run(manual ? Action::manual : Action::automatic);
    if (mode == L"late-select")
        return result == 0 && selectionRequests == 1 && reports(L"released") &&
               GetKeyboardLayout(ctx->thread) == from ? 0 : 36;
    if (mode == L"late-other" || mode == L"late-focus") {
        if (result || selectionRequests != 1 || !reports(L"untouched")) return 37;
        Sleep(150); // catch an erroneous deferred collapse of the other selection
        return reports(L"untouched") && GetKeyboardLayout(ctx->thread) == from ? 0 : 38;
    }
    if (mode == L"undo-select" || mode == L"undo-late" || mode == L"undo-commit") {
        const int written = mode == L"undo-commit";
        const auto id = undoId.load();
        const auto expected = mode == L"undo-late" ? L"released" : L"original";
        const int undone = id ? reply(owner, testFinished, id) : -1;
        if (result != written || !id || repeatId.load() != id || undone != written ||
            selectionRequests != 1u + written || !reports(expected) ||
            GetKeyboardLayout(ctx->thread) != from) {
            printf("applied=%d undo=%d requests=%u queued=%d, ", result, undone,
                   selectionRequests, int(id != 0));
            return 31;
        }
        return run(Action::undo) == 0 && reports(expected) ? 0 : 32;
    }
    if (mode.starts_with(L"collision")) {
        Sleep(250);
        if (selectionRequests == 1 && result == 0 && reports(L"continued") &&
            GetKeyboardLayout(ctx->thread) == from) return 0;
        wchar_t title[128]{};
        if (ourWindow(browser)) GetWindowTextW(browser, title, int(std::size(title)));
        printf("interrupted %d, fixture %.32ls, ", result, title);
        return 30;
    }
    if (mode == L"ignored" || mode == L"manual-ignored" || mode == L"collapsed") {
        Sleep(100);
        if (mode == L"collapsed" && result == 1 && reports(L"fixed") &&
            GetKeyboardLayout(ctx->thread) == to) return 0;
        if (selectionRequests != 1 || result != 0 || !reports(L"original") ||
            GetKeyboardLayout(ctx->thread) != from) {
            printf("result=%d requests=%u appended=%d, ", result, selectionRequests, int(reports(L"extra")));
            return 28;
        }
        return 0;
    }
    if (result != 1) return 23;
    const auto ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    if (!reports(L"fixed") || GetKeyboardLayout(ctx->thread) != to) return 24;
    if (mode == L"undo-ignored") {
        const auto undone = run(Action::undo);
        Sleep(100);
        return selectionRequests == 2 && !undone && reports(L"fixed") &&
               GetKeyboardLayout(ctx->thread) == to ? 0 : 29;
    }
    if (mode == L"undo-repeat") {
        const auto id = request(Action::undo);
        return id && reply(owner, testFinished, id) == 1 && undoId.load() == id &&
               repeatId.load() == id && selectionRequests == 2 && reports(L"original") &&
               GetKeyboardLayout(ctx->thread) == from && run(Action::undo) == 0 ? 0 : 33;
    }
    if (mode == L"undo-focus" || mode == L"undo-caret" || mode == L"undo-typing") {
        if (mode == L"undo-typing") {
            worker.cancel(true);
            if (!ourWindow(browser) || !PostMessageW(browser, WM_CHAR, L'x', 1)) return 34;
        } else if (!key(mode == L"undo-focus" ? VK_F2 : VK_LEFT)) return 34;
        return reports(L"untouched") && run(Action::undo) == 0 && reports(L"untouched") &&
               selectionRequests == 1 && GetKeyboardLayout(ctx->thread) == to ? 0 : 35;
    }
    if (run(Action::undo) != 1 || !reports(L"original") || GetKeyboardLayout(ctx->thread) != from) return 25;
    if (run(Action::undo) != 0 || !reports(L"original")) return 26;
    printf("correction %.1f ms, ", ms);
    return 0;
}

int child(std::wstring_view mode, int gap) {
    scenario = mode;
    wchar_t name[128]{};
    DWORD length{};
    auto desktop = GetThreadDesktop(GetCurrentThreadId());
    if (!GetUserObjectInformationW(desktop, UOI_NAME, name, sizeof(name), &length) ||
        !std::wstring_view(name).starts_with(desktopPrefix)) return 3;
    auto root = fs::current_path();
    const auto page = (root / L"windows/tests/editor.html").generic_wstring();
    auto profile = (root / L".build/windows/fixture-profile").wstring();
    wchar_t programs[MAX_PATH]{};
    if (!GetEnvironmentVariableW(L"ProgramFiles", programs, MAX_PATH)) return 4;
    auto chrome = fs::path(programs) / L"Google/Chrome/Application/chrome.exe";
    std::wstring command = L"\"" + chrome.wstring() + L"\" --no-first-run --no-default-browser-check "
        L"--disable-background-networking --disable-component-update --disable-sync --disable-extensions "
        L"--disable-background-timer-throttling --disable-renderer-backgrounding "
        L"--disable-backgrounding-occluded-windows --user-data-dir=\"" + profile +
        L"\" --app=\"file:///" + page + L"#" + std::wstring(mode) + L"\"";
    STARTUPINFOW si{sizeof(si)};
    si.lpDesktop = name;
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(chrome.c_str(), command.data(), nullptr, nullptr, FALSE, 0,
                        nullptr, nullptr, &si, &process)) return 5;
    browserPid = process.dwProcessId;
    for (int i = 0; i < 150 && !browser; ++i) {
        Sleep(100);
        EnumDesktopWindows(desktop, findFixture, 0);
    }
    Sleep(450);
    auto owner = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 0, 0,
                                 nullptr, nullptr, nullptr, nullptr);
    int status = owner && ourWindow(browser) ? exercise(owner, mode, gap) : 6;
    if (owner) DestroyWindow(owner);
    if (ourWindow(browser)) PostMessageW(browser, WM_CLOSE, 0, 0);
    if (WaitForSingleObject(process.hProcess, 12000) != WAIT_OBJECT_0 && !status) status = 7;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return status;
}
} // namespace

namespace ladno {
void fixtureWritten(bool undo) {
    if ((!undo && scenario == L"undo-commit") || (undo && scenario == L"undo-repeat"))
        undoTwice();
}

// A provider may acknowledge a request before the renderer acts, or the
// editor may discard it. Never touch any window outside the isolated fixture.
HRESULT fixtureSelect(IUIAutomationTextRange* range) {
    if (!ourWindow(browser)) return E_FAIL;
    ++selectionRequests;
    if (scenario == L"ignored" || scenario == L"manual-ignored" ||
        (scenario == L"undo-ignored" && selectionRequests > 1)) return S_OK;
    const bool earlyUndo = scenario == L"undo-select" || scenario == L"undo-late";
    if (earlyUndo && selectionRequests == 1) undoTwice();
    if ((scenario == L"delayed" || scenario.starts_with(L"late-") || earlyUndo) && selectionRequests == 1)
        return PostMessageW(browser, WM_KEYDOWN, VK_F3, 1) && PostMessageW(browser, WM_KEYUP, VK_F3, 1)
               ? S_OK : E_FAIL;
    const bool ahead = scenario == L"collision-ahead";
    if (ahead && workerForCollision) {
        if (!PostMessageW(browser, WM_CHAR, L'x', 1)) return E_FAIL;
        workerForCollision->cancel(true);
        Sleep(45);
    }
    const HRESULT hr = range->Select();
    if (hr == S_OK && scenario.starts_with(L"collision") && !ahead && workerForCollision) {
        const int count = scenario == L"collision-many" ? 3 : 1;
        for (int i = 0; i < count; ++i) {
            if (!ourWindow(browser) || !PostMessageW(browser, WM_CHAR, L'x', 1)) return E_FAIL;
            workerForCollision->cancel(true);
        }
    }
    return hr;
}

// UI Automation's global focused element belongs to the interactive desktop,
// so the test binary locates only #ladno inside its own launched browser.
HRESULT fixtureFocus(IUIAutomation* ui, IUIAutomationCacheRequest* props, IUIAutomationElement** field) {
    ComPtr<IUIAutomationElement> root;
    if (!ourWindow(browser) || FAILED(ui->ElementFromHandle(browser, &root)) || !root) return E_FAIL;
    VARIANT id{};
    id.vt = VT_BSTR;
    id.bstrVal = SysAllocString(L"ladno");
    ComPtr<IUIAutomationCondition> match;
    auto hr = ui->CreatePropertyCondition(UIA_AutomationIdPropertyId, id, &match);
    VariantClear(&id);
    if (FAILED(hr) || !match) return E_FAIL;
    return root->FindFirstBuildCache(TreeScope_Subtree, match.Get(), props, field);
}
} // namespace ladno

int wmain(int argc, wchar_t** argv) {
    if (argc == 4 && std::wstring_view(argv[1]) == L"--private")
        return child(argv[2], _wtoi(argv[3]));
    std::wstring name = desktopPrefix + std::to_wstring(GetCurrentProcessId()) + L"-" +
                        std::to_wstring(GetTickCount64());
    auto desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desktop) return 1;
    const auto exe = applicationDirectory() / L"LadnoWebTests.exe";
    const auto run = [&](const wchar_t* mode, int gap) {
        std::wstring command = L"\"" + exe.wstring() + L"\" --private " + mode + L" " + std::to_wstring(gap);
        STARTUPINFOW si{sizeof(si)};
        si.lpDesktop = name.data();
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr,
                            &si, &pi)) return 2;
        WaitForSingleObject(pi.hProcess, INFINITE);
        DWORD result = 2;
        GetExitCodeProcess(pi.hProcess, &result);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        printf("%ls %d: %s (%lu)\n", mode, gap, result ? "FAIL" : "PASS", result);
        fflush(stdout);
        return int(result);
    };
    int failures{};
    if (argc > 1) {
        for (int i = 1; i < argc; ++i) {
            std::wstring mode = argv[i];
            auto split = mode.find(L':');
            int gap = split == mode.npos ? 0 : _wtoi(mode.c_str() + split + 1);
            failures += run(mode.substr(0, split).c_str(), gap) != 0;
        }
        CloseDesktop(desktop);
        return failures ? 1 : 0;
    }
    for (auto mode : {L"phrase", L"empty", L"reverse", L"middle", L"manual", L"textarea",
                      L"salam", L"hey", L"hi", L"hai", L"quick-salam", L"quick-hey", L"quick-hi",
                      L"quick-hai", L"quick-mixed", L"quick-break", L"quick-keep", L"quick-field",
                      L"ignored", L"manual-ignored", L"undo-ignored", L"delayed", L"collapsed",
                      L"undo-select", L"undo-commit", L"undo-repeat", L"undo-focus", L"undo-caret", L"undo-typing",
                      L"late-select", L"undo-late", L"late-other", L"late-focus",
                      L"collision", L"collision-empty", L"collision-many", L"collision-repeat", L"collision-ahead",
                      L"password", L"readonly", L"focus"})
        failures += run(mode, 0) != 0;
    for (int gap : {0, 10, 18, 22, 26, 40, 95, 160, 260, 480})
        failures += run(L"race", gap) != 0;
    for (int gap : {18, 20, 25, 40, 50, 95})
        failures += run(L"late", gap) != 0;
    for (int gap : {18, 22, 26, 50})
        failures += run(L"character", gap) != 0;
    for (int gap : {56, 60, 65, 70, 75, 80, 85, 90, 100, 120, 200, 245, 265, 270, 285, 305, 345})
        failures += run(L"late", gap) != 0;
    CloseDesktop(desktop);
    return failures ? 1 : 0;
}
