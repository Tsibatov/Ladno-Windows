#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "input.hpp"
#include "worker.hpp"
#include <cstdio>
#include <vector>

namespace {
using namespace ladno;

template<typename... Args>
void logResult(const char* format, Args... args) {
    char text[512];
    int n = sprintf_s(text, format, args...);
    if (n > 0) {
        DWORD ignored;
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), text, DWORD(n), &ignored, nullptr);
    }
}

#define CHECK(code, ...) do { if (!(__VA_ARGS__)) { logResult("FAIL %d, line %d\n", code, __LINE__); return code; } } while (0)

int checkCore() {
    CHECK(10, ladno_load("", 0));
    auto result = [](const std::wstring& prefix, bool english = true, bool manual = false) {
        auto edit = propose(prefix, DWORD(prefix.size()), english, manual, true);
        return edit ? edit->replacement : std::wstring{};
    };
    CHECK(11, result(L"ghbdtn ") == L"привет " && result(L"руддщ ", false) == L"hello ");
    CHECK(58, result(L"письмо ghbdtn ghbdtn ") == L"привет " &&
              result(L"письмо ghbdtn ghbdtn\u00a0") == L"привет\u00a0");
    CHECK(12, result(L"🍎 Z,kjrj\u00a0") == L"Яблоко\u00a0" && result(L"Z", true, true) == L"Я");
    CHECK(12, result(L"Ghbdtn, ") == L"Привет, " && result(L"руддщ?! ", false) == L"hello?! " &&
              result(L"cgfcb,j... ") == L"спасибо... " && result(L"ghbdtn/ ").empty());
    const auto punctuated = propose(L"Ghbdtn?! ", 9, true, false, true);
    const auto manual = propose(L"ghbdtn", 6, true, true, true);
    const auto russian = propose(L"Руддщ...\u00a0", 9, false, false, true);
    CHECK(62, punctuated && punctuated->tokenLength == 6 && manual && !manual->tokenLength &&
              russian && russian->tokenLength == 5);
    UndoHistory history;
    const auto now = Clock::now();
    CHECK(63, history.record(punctuated->inverse(), now).empty() &&
              history.record(russian->inverse(), now + 1s).empty() &&
              history.record(manual->inverse(), now + 2s).empty() &&
              history.record(punctuated->inverse(), now + 3s).empty() &&
              history.record(punctuated->inverse(), now + 4s) == L"ghbdtn" &&
              history.record(punctuated->inverse(), now + 5s).empty() &&
              history.record(russian->inverse(), now + 6s).empty() &&
              history.record(russian->inverse(), now + 7s) == L"руддщ" &&
              history.record(punctuated->inverse(), now + 31min).empty() &&
              history.record(punctuated->inverse(), now + 32min).empty() &&
              history.record(punctuated->inverse(), now + 33min) == L"ghbdtn");
    UndoHistory rolling;
    CHECK(73, rolling.record(punctuated->inverse(), now).empty() &&
              rolling.record(punctuated->inverse(), now + 25min).empty() &&
              rolling.record(punctuated->inverse(), now + 31min).empty() &&
              rolling.record(punctuated->inverse(), now + 32min) == L"ghbdtn" &&
              rolling.record(punctuated->inverse(), now + 35min).empty() &&
              rolling.record(punctuated->inverse(), now + 36min).empty() &&
              rolling.record(punctuated->inverse(), now + 37min).empty());
    WordExceptions words;
    CHECK(64, words.decode(L"v1 Ghbdtn Руддщ cgfcb,j \"test\"") && words.words.size() == 4 &&
              !words.decode(L"v2 broken") && !words.decode(L"v1 a\nb") &&
              !words.decode(L"v1 x\tkeep") && !words.decode(L"v1 " + std::wstring(65, L'a')) &&
              words.words.contains(L"ghbdtn") && words.words.contains(L"руддщ"));
    WordExceptions readBack;
    const auto exceptions = words.rules();
    CHECK(65, readBack.decode(words.encode()) && readBack.words == words.words &&
              ladno_load(exceptions.c_str(), int32_t(exceptions.size())) &&
              result(L"ghbdtn! ").empty() && result(L"Руддщ ", false).empty() &&
              result(L"cgfcb,j ").empty() && result(L"ghbdtn ", true, true) == L"привет " &&
              result(L"rjat ") == L"кофе ");
    const char withEnding[] = "ru\tлюблю\n";
    CHECK(66, ladno_load(withEnding, sizeof(withEnding) - 1));
    const auto ending = propose(L"k.,k. ", 6, true, false, true);
    CHECK(67, ending && ending->replacement == L"люблю " && ending->tokenLength == 5);
    for (auto sample : {L"", L"Z ", L"ghbdtn", L"ghbdtn  ", L"ghbdtn\t", L"GHBDTN ", L"HELLO ",
                        L"a@ghbdtn ", L"https://ghbdtn ", L"x.ghbdtn ", L"пghbdtn ", L"C++ "})
        CHECK(13, result(sample).empty());
    CHECK(14, result(std::wstring(65, L'a'), true, true).empty() &&
              !propose(L"ghbdtn ", 128, true, false, false) &&
              propose(L"до ghbdtn ", 128, true, false, false) &&
              propose(L"до ghbdtn ", 128, true, false, false)->start == 121);
    const char custom[] = "keep\tRJAT\r\nswitch\trjat\r\nru\tладушки\nen\tghbdtn\nswitch\tz\nkeep\trybuf!\n";
    CHECK(15, ladno_load(custom, sizeof(custom) - 1) && result(L"rjat ").empty() &&
              result(L"ghbdtn ").empty() && result(L"kfleirb ") == L"ладушки " &&
              result(L"Z ") == L"Я " && result(L"rjat", true, true) == L"кофе" &&
              result(L"rybuf! ").empty() && result(L"ghbdtn! ").empty());
    KeyFilter keys;
    auto press = [&](UINT key, UINT modifiers = 0, Mode mode = Mode::automatic) {
        return keys.key(key, false, modifiers, defaults, mode);
    };
    CHECK(16, press(VK_SPACE) == KeyAction::check && press(VK_SPACE) == KeyAction::cancel);
    for (auto mask : {MOD_CONTROL, MOD_SHIFT, MOD_ALT, MOD_WIN}) {
        keys.key(VK_SPACE, true, 0, defaults, Mode::automatic);
        CHECK(17, press(VK_SPACE, mask) == KeyAction::cancel);
    }
    CHECK(18, press('X') == KeyAction::cancel && press('X', MOD_CONTROL | MOD_ALT) == KeyAction::ignore &&
              press('A', 0, Mode::paused) == KeyAction::ignore);
    keys.spaceDown = false;
    CHECK(19, press(VK_SPACE, 0, Mode::manual) == KeyAction::cancel);
    CHECK(19, (ladno::Chord{0, VK_PAUSE}.allowed() && ladno::Chord{MOD_SHIFT, VK_PAUSE}.allowed() &&
               !ladno::Chord{0, 'T'}.allowed() && !ladno::Chord{MOD_SHIFT, 'L'}.allowed() &&
               !ladno::Chord{MOD_ALT, VK_F4}.allowed() && !ladno::Chord{MOD_WIN, 'K'}.allowed() &&
               duplicate(defaults, 2, defaults[0]) && !duplicate(defaults, 2, {}) &&
               ladno::Chord::unpack(defaults[0].packed()) == defaults[0]));
    auto functionKeys = defaults;
    functionKeys[undoWord] = ladno::Chord::unpack(VK_F1);
    CHECK(74, functionKeys[undoWord].allowed() && functionKeys[undoWord].name() == L"F1" &&
              keys.key(VK_F1, false, 0, functionKeys, Mode::automatic) == KeyAction::ignore &&
              keys.key(VK_F1, true, 0, functionKeys, Mode::automatic) == KeyAction::ignore &&
              keys.key(VK_F1, false, MOD_SHIFT, functionKeys, Mode::automatic) == KeyAction::cancel);
    CHECK(80, printableKey('A') && printableKey(VK_OEM_4) && printableKey(VK_OEM_COMMA) &&
              printableKey('2') && printableKey(VK_OEM_2) && !printableKey(VK_BACK) &&
              !printableKey(VK_LEFT) && !printableKey(VK_F1) && !printableKey(VK_RETURN));
    // The compact index is optional. Reject broken ordering, duplicate keys,
    // malformed rows and empty files without dropping an active personal rule.
    const std::string miniature = "# index\r\nen\tcat\r\nen\tcats\nru\tкот\nru\tкотик";
    const std::string keep = "keep\tghbdtn\n";
    const auto load = [&](const std::string& data, const std::string& rules = "") {
        return ladno_load_indexed(rules.data(), int32_t(rules.size()), data.data(), int32_t(data.size()));
    };
    CHECK(81, load(miniature, keep) && result(L"rjnbr ") == L"котик " && result(L"rjnb ").empty() &&
              result(L"сфеы ", false) == L"cats " && result(L"ghbdtn ").empty());
    CHECK(82, !load("") && !load("en\ta\n") && !load("en\tword\nru\tдва слова\n") &&
              !load(miniature + "\nru\tкотик") && !load(miniature + "\nen\tbad") &&
              !load(miniature + "\nkeep\thello") && result(L"ghbdtn ").empty() &&
              result(L"rjnbr ") == L"котик ");
    for (bool expanded : {false, true}) {
        CHECK(83, loadVocabulary({}, expanded) && result(L"cfkfv ") == L"салам " &&
                  result(L"Cfkfv!\u00a0") == L"Салам!\u00a0" && result(L"cfkzv ") == L"салям " &&
                  result(L"[fq ") == L"хай " && result(L"[tq ") == L"хей " &&
                  result(L"['q ") == L"хэй " && result(L"рун ", false) == L"hey " &&
                  result(L"Рш ", false) == L"Hi " && result(L"щл ", false) == L"ok ");
        CHECK(84, result(L"салам ", false).empty() && result(L"рыж ", false).empty() &&
                  result(L"хай ", false).empty() && result(L"hey ").empty() && result(L"hi ").empty() &&
                  result(L"CFKFV ").empty() && result(L"https://cfkfv ").empty() &&
                  result(L"me@cfkfv ").empty() && result(L"pre.cfkfv ").empty() && result(L"'[ ").empty());
    }
    CHECK(85, result(L"gthtyfcnhjbnm ") == L"перенастроить " &&
              result(L"rkfdbfnehjq ") == L"клавиатурой " &&
              result(L"вуигппштп ", false) == L"debugging " &&
              result(L"вшсешщтфкшуы ", false) == L"dictionaries ");
    auto run = [](std::wstring_view text, TypedWords typed, bool english = true) {
        return proposeRun(text, DWORD(text.size()), english, true, typed);
    };
    const auto pair = run(L"cfkfv cfkfv cfkfv ", {5, 5});
    const auto phrase = run(L"🙂 cfkfv rfr ltkf ", {4, 3, 5});
    const auto shortWords = run(L"рун рш ", {2, 3}, false);
    CHECK(86, pair && pair->start == 6 && pair->tokenLength == 5 &&
              pair->replacement == L"салам салам " && pair->inverse().replacement == L"cfkfv cfkfv " &&
              phrase && phrase->start == 3 && !phrase->tokenLength && phrase->replacement == L"салам как дела " &&
              shortWords && shortWords->replacement == L"hey hi ");
    for (auto lengths : {TypedWords{}, TypedWords{5, 4}, TypedWords{4, 5}, TypedWords{5, 0, 5}}) {
        auto last = run(L"cfkfv cfkfv ", lengths);
        CHECK(87, last && last->start == 6 && last->replacement == L"салам ");
    }
    CHECK(88, loadVocabulary({}, true, "keep\tcfkfv\nkeep\tрун\n") &&
              result(L"cfkfv! ").empty() && result(L"рун ", false).empty() &&
              result(L"cfkfv ", true, true) == L"салам ");
    const auto kept = run(L"cfkfv ghbdtn ", {6, 5});
    CHECK(89, kept && kept->start == 6 && kept->replacement == L"привет " &&
              !run(L"cfkfv cfkfv ", {5, 5}) && !run(L"cfkfv hello ", {5, 5}));
    return 0;
}

struct Fixture {
    // All operations are confined to our own windows. No system input, clipboard,
    // shell icon, user profile, or global hotkey is needed by these tests.
    HKL original = GetKeyboardLayout(0), en = installed(us), russian = installed(ru);
    HWND frame = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"Ladno fixture", WS_POPUP,
                                 -2000, -2000, 900, 200, nullptr, nullptr, nullptr, nullptr);
    HWND field{};
    Worker worker{frame, {}, frame};

    ~Fixture() {
        ActivateKeyboardLayout(original, 0);
        DestroyWindow(frame);
    }

    HWND create(const wchar_t* name = L"EDIT", DWORD flags = ES_AUTOHSCROLL) {
        return CreateWindowExW(0, name, L"", WS_CHILD | WS_VISIBLE | flags,
                               0, 0, 890, 120, frame, nullptr, nullptr, nullptr);
    }
    bool prepare(HWND control, const std::wstring& text, HKL from, DWORD caret = MAXDWORD) {
        field = control;
        if (!field) return false;
        SetFocus(field);
        ActivateKeyboardLayout(from, 0);
        if (!SetWindowTextW(field, text.c_str())) return false;
        if (caret == MAXDWORD) caret = DWORD(text.size());
        SendMessageW(field, EM_SETSEL, caret, caret);
        auto ctx = focused(frame);
        return ctx && ctx->field == field && ctx->layout == from;
    }
    bool is(const std::wstring& text, HKL layout, DWORD caret = MAXDWORD) const {
        if (caret == MAXDWORD) caret = DWORD(text.size());
        std::wstring actual(text.size() + 2, 0);
        const int chars = GetWindowTextW(field, actual.data(), int(actual.size()));
        actual.resize(chars);
        return actual == text && GetKeyboardLayout(0) == layout &&
               NativeField(field, Clock::now() + 1s).selection() == Selection{caret, caret};
    }
    uint64_t schedule(Action action = Action::automatic) {
        auto ctx = focused(frame);
        return ctx ? worker.request(action, *ctx) : 0;
    }
    int wait(UINT type, uint64_t generation = 0) const {
        const auto limit = Clock::now() + 3s;
        while (Clock::now() < limit) {
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.hwnd == frame && msg.message == type &&
                    (!generation || uint64_t(msg.lParam) == generation)) return int(msg.wParam);
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            MsgWaitForMultipleObjectsEx(0, nullptr, 250, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        }
        return -1;
    }
    int run(Action action = Action::automatic) {
        auto id = schedule(action);
        return id ? wait(testFinished, id) : -1;
    }
};

enum class Interruption { none, cancelSelection, refuseLayout, slowRead, slowCommit,
                          undoAfterWrite, repeatUndo, cancelUndo, undoBeforeWrite };
Interruption interrupt{};
WNDPROC normal{};
Worker* activeWorker{};
int writes{};
uint64_t firstUndo{}, secondUndo{};

LRESULT CALLBACK instrument(HWND field, UINT msg, WPARAM w, LPARAM l) {
    if (msg == EM_REPLACESEL) ++writes;
    if (msg == EM_GETLINE && interrupt == Interruption::slowRead) Sleep(50);
    if (msg == WM_INPUTLANGCHANGEREQUEST && interrupt == Interruption::refuseLayout) return 0;
    auto result = CallWindowProcW(normal, field, msg, w, l);
    if (msg == EM_REPLACESEL && interrupt == Interruption::slowCommit) Sleep(45);
    if (msg == EM_SETSEL && w != WPARAM(l) && interrupt == Interruption::cancelSelection)
        activeWorker->cancel();
    // The edit has reached the field, but the worker has not yet verified it.
    // Request from the fixture's input thread, just as a real hotkey would.
    if ((msg == EM_REPLACESEL && (interrupt == Interruption::undoAfterWrite ||
                                 interrupt == Interruption::repeatUndo ||
                                 interrupt == Interruption::cancelUndo)) ||
        (msg == EM_SETSEL && w != WPARAM(l) && interrupt == Interruption::undoBeforeWrite)) {
        const auto mode = std::exchange(interrupt, Interruption::none);
        if (auto focus = focused(GetParent(field))) {
            firstUndo = activeWorker->request(Action::undo, *focus);
            secondUndo = activeWorker->request(Action::undo, *focus);
            if (mode == Interruption::cancelUndo) activeWorker->cancel();
        }
    }
    return result;
}

int runEditorTests(Fixture& f, bool benchmark) {
    const auto started = Clock::now();
    CHECK(20, f.frame && f.worker.start(true) && f.wait(dictionaryStatus) == 1);
    auto startup = std::chrono::duration<double, std::milli>(Clock::now() - started).count();
    CHECK(21, f.en && f.russian);
    // A window title, executable name or Chromium class alone must never
    // turn on the packaged Codex path. Browser support is independent.
    Settings settings;
    CHECK(59, settings.codex && !settings.browsers &&
              webTarget(f.frame, L"chrome.exe", true, false) == WebTarget::none &&
              webTarget(f.frame, L"msedge.exe", false, true) == WebTarget::browser &&
              webTarget(f.frame, L"CHROME.EXE", true, true) == WebTarget::browser &&
              webTarget(f.frame, L"ChatGPT.exe", true, true) == WebTarget::none &&
              webTarget(f.frame, L"Codex.exe", true, false) == WebTarget::none &&
              webTarget(f.frame, L"other.exe", true, true) == WebTarget::none &&
              !chromiumWindow(f.frame));
    HWND plain = f.create(), second = f.create();
    CHECK(22, f.prepare(plain, L"ghbdtn ", f.en));
    HWND password = f.create(L"EDIT", ES_PASSWORD), readOnly = f.create(L"EDIT", ES_READONLY);
    for (HWND field : {password, readOnly, second}) {
        CHECK(23, f.prepare(field, L"ghbdtn ", f.en));
        if (field == second) SendMessageW(field, EM_SETPASSWORDCHAR, L'*', 0);
        CHECK(24, f.run() == 0 && f.run(Action::manual) == 0 && f.is(L"ghbdtn ", f.en));
    }
    SendMessageW(second, EM_SETPASSWORDCHAR, 0, 0);
    for (int i = 0; i < 4; ++i) {
        CHECK(68, f.prepare(plain, L"ghbdtn ", f.en) && f.run(Action::manual) == 1 &&
                  f.run(Action::undo) == 1 && f.worker.takeSuggestion().empty());
        CHECK(69, f.prepare(plain, i == 1 ? L"Ghbdtn! " : L"ghbdtn ", f.en) && f.run() == 1 &&
                  f.run(Action::undo) == 1 && f.run(Action::undo) == 0);
        CHECK(70, f.worker.takeSuggestion() == (i == 2 ? L"ghbdtn" : L""));
    }
    f.worker.requestReload(true, "keep\tghbdtn\n");
    CHECK(71, f.wait(dictionaryStatus) == 1 && f.prepare(plain, L"ghbdtn ", f.en) &&
              f.run() == 0 && f.is(L"ghbdtn ", f.en) && f.run(Action::manual) == 1 &&
              f.is(L"привет ", f.russian) && f.run(Action::undo) == 1 &&
              f.is(L"ghbdtn ", f.en) && f.worker.takeSuggestion().empty());
    f.worker.requestReload(true);
    CHECK(72, f.wait(dictionaryStatus) == 1 && f.prepare(plain, L"ghbdtn ", f.en) && f.run() == 1 &&
              f.is(L"привет ", f.russian));
    using Sample = std::pair<const wchar_t*, const wchar_t*>;
    const Sample samples[] = {
        {L"cfkfv ", L"салам "}, {L"Cfkfv! ", L"Салам! "}, {L"[fq ", L"хай "},
        {L"рун ", L"hey "}, {L"рш ", L"hi "}, {L"щл ", L"ok "}, {L"cfkzv ", L"салям "},
        {L"Z,kjrj ", L"Яблоко "}, {L"cgfcb,j ", L"спасибо "}, {L"rjat ", L"кофе "},
        {L"rybuf ", L"книга "}, {L"vbh ", L"мир "}, {L"ghbdtnbr ", L"приветик "},
        {L"Ghbdtn! ", L"Привет! "}, {L"руддщ...\u00a0", L"hello...\u00a0"},
        {L"руддщ ", L"hello "}, {L"сщаауу ", L"coffee "}, {L"ьууештп ", L"meeting "},
        {L"лунищфкв ", L"keyboard "}, {L"пшерги ", L"github "}, {L"фззду\u00a0", L"apple\u00a0"}
    };
    auto richModule = LoadLibraryExW(L"msftedit.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    HWND rich = richModule ? f.create(L"RICHEDIT50W", ES_MULTILINE | ES_AUTOHSCROLL) : nullptr;
    CHECK(25, rich);
    for (HWND field : {plain, rich}) {
        CHECK(60, f.prepare(field, L"письмо ghbdtn ghbdtn ", f.en) && f.run() == 1 &&
                  f.is(L"письмо ghbdtn привет ", f.russian));
        CHECK(61, f.run(Action::undo) == 1 && f.is(L"письмо ghbdtn ghbdtn ", f.en));
        for (auto [input, output] : samples) {
            const bool english = input[0] < 128;
            auto from = english ? f.en : f.russian, to = english ? f.russian : f.en;
            const auto prefix = std::wstring(L"🙂 до ");
            auto end = DWORD(prefix.size() + wcslen(input));
            CHECK(26, f.prepare(field, prefix + input + L"после", from, end));
            CHECK(27, f.run() == 1 && f.is(prefix + output + L"после", to, end));
            CHECK(28, f.run(Action::undo) == 1 && f.is(prefix + input + L"после", from, end));
            CHECK(29, f.run(Action::undo) == 0);
        }
    }
    for (auto source : {L"here ", L"keys ", L"hello ", L"HTTP ", L"a@ghbdtn ", L"ghbdtn  "}) {
        CHECK(30, f.prepare(plain, source, f.en) && f.run() == 0 && f.is(source, f.en));
    }
    CHECK(31, f.prepare(plain, L"руку ", f.russian) && f.run() == 0 && f.is(L"руку ", f.russian));
    CHECK(32, f.prepare(plain, L"Z", f.en) && f.run(Action::manual) == 1 && f.is(L"Я", f.russian));
    CHECK(33, f.prepare(plain, L"до ghbdtn после", f.en));
    SendMessageW(plain, EM_SETSEL, 3, 9);
    CHECK(34, f.run() == 0 && f.run(Action::manual) == 1 && f.is(L"до привет после", f.russian, 9));
    SendMessageW(plain, EM_SETSEL, 0, 0);
    CHECK(35, f.run(Action::undo) == 0 && f.is(L"до привет после", f.russian, 0));
    for (HWND field : {plain, rich}) {
        CHECK(53, f.prepare(field, L"до Ghbdtn  vbh после", f.en));
        SendMessageW(field, EM_SETSEL, 3, 14);
        CHECK(54, f.run(Action::manual) == 1 && f.is(L"до Привет  мир после", f.russian, 14));
        CHECK(55, f.run(Action::undo) == 1 && f.is(L"до Ghbdtn  vbh после", f.en, 14));
        CHECK(56, f.prepare(field, L"hello мир", f.en));
        SendMessageW(field, EM_SETSEL, 0, 9);
        CHECK(57, f.run(Action::manual) == 0);
    }
    HWND multi = f.create(L"EDIT", ES_MULTILINE | ES_AUTOHSCROLL);
    CHECK(36, f.prepare(multi, L"один\r\nghbdtn ", f.en) && f.run() == 1 &&
              f.is(L"один\r\nпривет ", f.russian));
    auto longLine = std::wstring(2300, L'a') + L" ";
    CHECK(37, f.prepare(plain, longLine + L"ghbdtn ", f.en) && f.run() == 1 &&
              f.is(longLine + L"привет ", f.russian));
    CHECK(38, f.prepare(plain, L"ghbdtn ", f.en));
    auto id = f.schedule();
    SetFocus(second);
    CHECK(39, f.wait(testFinished, id) == 0 && f.is(L"ghbdtn ", f.en));
    CHECK(40, f.prepare(plain, L"ghbdtn ", f.en));
    id = f.schedule();
    f.worker.cancel();
    SendMessageW(plain, WM_CHAR, 'x', 0);
    CHECK(41, f.wait(testFinished, id) == 0 && f.is(L"ghbdtn x", f.en));
    CHECK(42, f.prepare(plain, L"ghbdtn", f.en));
    id = f.schedule();
    PostMessageW(plain, WM_CHAR, L' ', 0);
    CHECK(43, f.wait(testFinished, id) == 1 && f.is(L"привет ", f.russian));

    activeWorker = &f.worker;
    normal = WNDPROC(SetWindowLongPtrW(plain, GWLP_WNDPROC, LONG_PTR(instrument)));
    CHECK(44, normal && f.prepare(plain, L"ghbdtn ", f.en));
    interrupt = Interruption::cancelSelection;
    CHECK(45, f.run() == 0 && writes == 0 && f.is(L"ghbdtn ", f.en));
    interrupt = Interruption::slowRead;
    CHECK(46, f.run() == 0 && writes == 0 && f.is(L"ghbdtn ", f.en));
    interrupt = Interruption::refuseLayout;
    CHECK(47, f.run() == 1 && writes == 1 && f.is(L"привет ", f.en));
    interrupt = Interruption::none;
    CHECK(48, f.run(Action::undo) == 1 && writes == 2 && f.is(L"ghbdtn ", f.en));
    interrupt = Interruption::slowCommit;
    CHECK(49, f.run() == 1 && writes == 3 && f.is(L"привет ", f.russian));
    interrupt = Interruption::none;
    CHECK(49, f.run(Action::undo) == 1 && writes == 4 && f.is(L"ghbdtn ", f.en));
    interrupt = Interruption::undoAfterWrite;
    CHECK(75, f.run() == 1 && firstUndo && firstUndo == secondUndo &&
              f.wait(testFinished, firstUndo) == 1 && writes == 6 && f.is(L"ghbdtn ", f.en));
    interrupt = Interruption::undoBeforeWrite;
    CHECK(76, f.run() == 0 && f.wait(testFinished, firstUndo) == 0 && writes == 6 &&
              f.is(L"ghbdtn ", f.en));
    CHECK(77, f.run() == 1 && writes == 7 && f.is(L"привет ", f.russian));
    interrupt = Interruption::repeatUndo;
    const auto reverting = f.schedule(Action::undo);
    CHECK(78, reverting && f.wait(testFinished, reverting) == 1 &&
              firstUndo == reverting && secondUndo == reverting && writes == 8 &&
              f.is(L"ghbdtn ", f.en) && f.run(Action::undo) == 0);
    interrupt = Interruption::cancelUndo;
    CHECK(79, f.run() == 0 && f.wait(testFinished, firstUndo) == 0 &&
              writes == 9 && f.is(L"привет ", f.en));
    SetWindowLongPtrW(plain, GWLP_WNDPROC, LONG_PTR(normal));

    if (benchmark) {
        for (auto field : {plain, rich}) {
            std::vector<double> samplesMs;
            for (int i = 0; i < 1010; ++i) {
                CHECK(50, f.prepare(field, L"ghbdtn ", f.en));
                auto start = Clock::now();
                const int applied = f.run();
                const auto elapsed = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
                if (applied != 1) {
                    logResult("%s case=%d applied=%d time=%.3f ms original=%d corrected=%d\n",
                              field == plain ? "Edit" : "RichEdit", i, applied, elapsed,
                              int(f.is(L"ghbdtn ", f.en)), int(f.is(L"привет ", f.russian)));
                    return 51;
                }
                CHECK(52, f.is(L"привет ", f.russian));
                if (i >= 10) samplesMs.push_back(elapsed);
            }
            std::sort(samplesMs.begin(), samplesMs.end());
            logResult("%s n=%zu p50=%.3f p95=%.3f p99=%.3f max=%.3f ms\n",
                      field == plain ? "Edit" : "RichEdit", samplesMs.size(),
                      samplesMs[499], samplesMs[949], samplesMs[989], samplesMs.back());
        }
    }
    logResult("PASS: core, input, Edit, RichEdit, layout, undo, suggestions, exclusions, focus, cancellation. Dictionary load %.2f ms.\n", startup);
    return 0;
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const bool benchmark = argc == 2 && std::wstring_view(argv[1]) == L"--benchmark";
    if (argc != 1 && !benchmark) return 2;
    if (int failed = checkCore()) return failed;
    Fixture fixture;
    return runEditorTests(fixture, benchmark);
}
