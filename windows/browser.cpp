#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "browser.hpp"
#include "input.hpp"
#include <imm.h>
#include <uiautomation.h>
#include <wrl/client.h>

namespace ladno {
using Microsoft::WRL::ComPtr;
using Element = ComPtr<IUIAutomationElement>;
using Pattern = ComPtr<IUIAutomationTextPattern>;
using Range = ComPtr<IUIAutomationTextRange>;
#ifdef LADNO_WEB_FIXTURE
HRESULT fixtureFocus(IUIAutomation*, IUIAutomationCacheRequest*, IUIAutomationElement**);
HRESULT fixtureSelect(IUIAutomationTextRange*);
void fixtureWritten(bool undo);
#endif
namespace {
constexpr auto left = TextPatternRangeEndpoint_Start;
constexpr auto right = TextPatternRangeEndpoint_End;

Range selection(const Pattern& pattern) {
    ComPtr<IUIAutomationTextRangeArray> list;
    int count = 0;
    Range range;
    if (FAILED(pattern->GetSelection(&list)) || !list || FAILED(list->get_Length(&count)) ||
        count != 1 || FAILED(list->GetElement(0, &range))) return {};
    return range;
}

bool equal(const Range& a, const Range& b) {
    BOOL same = FALSE;
    return a && b && SUCCEEDED(a->Compare(b.Get(), &same)) && same;
}

bool collapsed(const Range& range) {
    int diff = 0;
    return range && SUCCEEDED(range->CompareEndpoints(left, range.Get(), right, &diff)) && diff == 0;
}

bool atEnd(const Pattern& pattern, const Range& caret) {
    // Chromium's character navigation can cross the boundary into the
    // following paragraph or control. Compare positions without reading it.
    int delta = -1;
    Range document;
    return caret && SUCCEEDED(pattern->get_DocumentRange(&document)) && document &&
           SUCCEEDED(caret->CompareEndpoints(right, document.Get(), right, &delta)) && delta >= 0;
}

// Chromium exposes its current selection size through the IME, independently
// of the accessibility snapshot. Request only the size, never any IME text.
bool hasSelection(HWND hwnd, size_t characters) {
    DWORD_PTR bytes = 0;
    return SendMessageTimeoutW(hwnd, WM_IME_REQUEST, IMR_RECONVERTSTRING, 0,
                               SMTO_BLOCK | SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT, 32, &bytes) &&
           bytes == sizeof(RECONVERTSTRING) + sizeof(wchar_t) * characters;
}

bool typingUnit(wchar_t unit) {
    return (unit >= L' ' && unit <= L'~') || unit == 0xa0 || (unit >= L'А' && unit <= L'я') ||
           unit == L'ё' || unit == L'Ё' || unit == L'№';
}

std::wstring read(const Range& range, int limit) {
    BSTR value = nullptr;
    if (!range || FAILED(range->GetText(limit + 1, &value)) || !value) return {};
    const auto length = SysStringLen(value);
    std::wstring result;
    if (length <= UINT(limit)) result.assign(value, length);
    SysFreeString(value);
    return result;
}

Range preceding(const Range& caret, int count, int& moved) {
    Range copy;
    if (!caret || FAILED(caret->Clone(&copy)) || !copy ||
        FAILED(copy->MoveEndpointByUnit(left, TextUnit_Character, -count, &moved)) ||
        moved > 0 || moved < -count) return {};
    return copy;
}

// Read only capability flags. A missing property is not evidence that a
// password field is clear or that a document is writable.
bool flag(const Element& element, PROPERTYID id, bool expected) {
    VARIANT value{};
    auto hr = element->GetCachedPropertyValueEx(id, TRUE, &value);
    bool ok = SUCCEEDED(hr) && value.vt == VT_BOOL &&
              value.boolVal == (expected ? VARIANT_TRUE : VARIANT_FALSE);
    VariantClear(&value);
    return ok;
}

bool editable(const Element& field, DWORD process) {
    int pid{};
    CONTROLTYPEID type{};
    if (!field || FAILED(field->get_CachedProcessId(&pid)) || DWORD(pid) != process ||
        FAILED(field->get_CachedControlType(&type)) || !flag(field, UIA_HasKeyboardFocusPropertyId, true) ||
        !flag(field, UIA_IsEnabledPropertyId, true) || !flag(field, UIA_IsPasswordPropertyId, false) ||
        !flag(field, UIA_IsKeyboardFocusablePropertyId, true) || !flag(field, UIA_IsTextPatternAvailablePropertyId, true))
        return false;
    // Chromium exposes a contenteditable without role="textbox" as Group.
    // Require TextEdit and check the range's read-only attribute before reading.
    if (type == UIA_GroupControlTypeId) return flag(field, UIA_IsTextEditPatternAvailablePropertyId, true);
    return type == UIA_EditControlTypeId && flag(field, UIA_ValueIsReadOnlyPropertyId, false);
}

bool writableRange(const Range& range) {
    VARIANT value{};
    auto hr = range->GetAttributeValue(UIA_IsReadOnlyAttributeId, &value);
    bool ok = SUCCEEDED(hr) && value.vt == VT_BOOL && value.boolVal == VARIANT_FALSE;
    VariantClear(&value);
    return ok;
}

bool sameText(std::wstring_view a, std::wstring_view b) {
    if (a == b) return true;
    // A rich text host may render the final space as NBSP and vice versa.
    auto space = [](wchar_t c) { return c == 0x20 || c == 0xa0; };
    return !a.empty() && a.size() == b.size() && space(a.back()) && space(b.back()) &&
           a.substr(0, a.size() - 1) == b.substr(0, b.size() - 1);
}
} // namespace

struct BrowserEditor::State {
    bool initialized = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    ComPtr<IUIAutomation2> automation;
    ComPtr<IUIAutomationTreeWalker> documents;
    ComPtr<IUIAutomationCacheRequest> properties;
    Element lastField, primedField, typingField;
    Range lastCaret;

    State() {
        if (!initialized || FAILED(CoCreateInstance(CLSID_CUIAutomation8, nullptr, CLSCTX_INPROC_SERVER,
                                                    IID_PPV_ARGS(&automation)))) return;
        automation->put_ConnectionTimeout(150);
        automation->put_TransactionTimeout(75);
        // One cross-process call for the allowlist. Do not fetch names or values.
        if (FAILED(automation->CreateCacheRequest(&properties)) || !properties) return;
        for (auto id : {UIA_ProcessIdPropertyId, UIA_ControlTypePropertyId, UIA_HasKeyboardFocusPropertyId,
                        UIA_IsEnabledPropertyId, UIA_IsPasswordPropertyId, UIA_IsKeyboardFocusablePropertyId,
                        UIA_IsTextPatternAvailablePropertyId, UIA_IsTextEditPatternAvailablePropertyId,
                        UIA_ValueIsReadOnlyPropertyId}) {
            if (FAILED(properties->AddProperty(id))) { properties.Reset(); return; }
        }
        VARIANT type{};
        type.vt = VT_I4;
        type.lVal = UIA_DocumentControlTypeId;
        ComPtr<IUIAutomationCondition> match;
        if (SUCCEEDED(automation->CreatePropertyCondition(UIA_ControlTypePropertyId, type, &match)))
            automation->CreateTreeWalker(match.Get(), &documents);
    }
    ~State() {
        lastField.Reset();
        primedField.Reset();
        typingField.Reset();
        lastCaret.Reset();
        properties.Reset();
        documents.Reset();
        automation.Reset();
        if (initialized) CoUninitialize();
    }

    Element focusedElement() const {
        Element field;
#ifdef LADNO_WEB_FIXTURE
        // The system-wide UIA focus belongs to the interactive desktop.
        // Resolve only the test control in our private browser process.
        if (!properties || FAILED(fixtureFocus(automation.Get(), properties.Get(), &field))) return {};
#else
        if (!properties || FAILED(automation->GetFocusedElementBuildCache(properties.Get(), &field))) return {};
#endif
        return field;
    }

    bool stillEditable(const Element& field, DWORD process) const {
        Element updated;
        return field && SUCCEEDED(field->BuildUpdatedCache(properties.Get(), &updated)) && editable(updated, process);
    }

    bool same(const Element& a, const Element& b) const {
        BOOL result{};
        return a && b && SUCCEEDED(automation->CompareElements(a.Get(), b.Get(), &result)) && result;
    }

    bool inDocument(const Element& field) const {
        // Exclude the address bar, browser dialogs and search UI.
        Element parent;
        CONTROLTYPEID type{};
        return documents && SUCCEEDED(documents->NormalizeElement(field.Get(), &parent)) && parent &&
               SUCCEEDED(parent->get_CurrentControlType(&type)) && type == UIA_DocumentControlTypeId;
    }

    // Inserting the missing original leaves the caret before the user's
    // new text. Return it to the verified end in one collapsed selection.
    // Do not simulate a stream of Right keys or replay any typed letters.
    void finishRestore(const Focus& ctx, const Element& field, const Pattern& pattern,
                       const Range& point, int leftCount, const std::wstring& original,
                       const std::wstring& tail, const std::function<Continuation()>& continued) const {
        const int n = int(tail.size());
        const auto limit = Clock::now() + 135ms;
        for (int i = 0; Clock::now() < limit; ++i) {
            if (i) Sleep(4);
            if (continued().count != n || modifiersDown()) return;
            auto at = selection(pattern);
            if (!collapsed(at)) return;
            int moved{};
            // The same word can already be immediately to the left. A
            // matching suffix alone does not prove that our insertion landed.
            const int expected = std::min(int(contextSize), leftCount + int(original.size()));
            if (!preceding(at, int(contextSize), moved) || moved != -expected ||
                (leftCount == int(contextSize) && equal(at, point))) continue;
            auto written = preceding(at, int(original.size()), moved);
            if (moved != -int(original.size()) || !sameText(read(written, 65), original)) continue;
            Range last;
            if (FAILED(at->Clone(&last)) || !last ||
                FAILED(last->MoveEndpointByUnit(right, TextUnit_Character, n, &moved)) ||
                moved != n || !atEnd(pattern, last) || !sameText(read(last, n), tail)) return;
            if (FAILED(last->MoveEndpointByRange(left, last.Get(), right)) || !collapsed(last) ||
                !stillEditable(field, ctx.process) || !equal(at, selection(pattern)) ||
                continued().count != n || modifiersDown() || last->Select() != S_OK) return;
            // Do not let the next check see a caret that is still in transit.
            while (Clock::now() < limit && continued().count == n && !modifiersDown()) {
                auto seen = selection(pattern);
                if (equal(last, seen) || !equal(at, seen)) return;
                Sleep(3);
            }
            return;
        }
    }

    // Reconcile plain typing that crossed the Select request. This is
    // reachable only before the first replacement WM_CHAR. The focus,
    // layout and count of uninterrupted word keys and spaces must all agree.
    void preserveTyping(const Focus& ctx, const Element& field, const Pattern& pattern,
                         const Range& requested, const std::wstring& original,
                         std::wstring_view prefix, int prefixUnits,
                         const std::function<Continuation()>& continued) const {
        const auto until = Clock::now() + 3500ms;
        auto changed = Clock::now();
        int previous = continued().count;
        // Wait for the burst to settle. Moving the caret into the middle of
        // a word while it is still arriving could reorder the next letters.
        while (previous && Clock::now() < until) {
            Sleep(10);
            const auto input = continued();
            const int n = input.count;
            const auto mods = modifiersDown();
            if (!n || (mods & (MOD_CONTROL | MOD_ALT | MOD_WIN))) return;
            if (n != previous || (mods & MOD_SHIFT)) {
                previous = n;
                changed = Clock::now();
            }
            const auto quiet = Clock::now() - changed;
            if (quiet < (input.delimited ? 52ms : 265ms)) continue;
            if (quiet > (input.delimited ? 215ms : 440ms) || !stillEditable(field, ctx.process)) return;
            auto end = selection(pattern);
            int moved{}, delta{};
            if (!end) return;
            if (!collapsed(end)) {
                // The letter got there first. A late Select must not leave
                // the old word highlighted when the user types again.
                if (FAILED(end->CompareEndpoints(left, requested.Get(), left, &delta)) || delta) return;
                Range after;
                if (FAILED(end->Clone(&after)) || !after) return;
                if (sameText(read(end, 65), original) &&
                    (FAILED(after->MoveEndpointByUnit(right, TextUnit_Character, n, &moved)) || moved != n))
                    continue;
                const auto text = read(after, int(contextSize));
                if (text.size() != original.size() + n ||
                    !sameText(std::wstring_view(text).substr(0, original.size()), original) ||
                    !std::all_of(text.begin() + original.size(), text.end(), typingUnit)) continue;
                if (atEnd(pattern, after) && SUCCEEDED(after->MoveEndpointByRange(left, after.Get(), right)) &&
                    collapsed(after) && equal(selection(pattern), end) && stillEditable(field, ctx.process) &&
                    continued().count == n && !modifiersDown()) after->Select();
                return;
            }
            if (!atEnd(pattern, end)) continue;
            // The selection got there first. Insert only the missing original
            // before the new letters. Never select or replay those letters.
            auto letters = preceding(end, n, moved);
            if (!letters || moved != -n ||
                FAILED(letters->CompareEndpoints(left, requested.Get(), left, &delta))) continue;
            if (delta) {
                // A collapsed caret beyond the intact original needs no
                // recovery. Let the following space check both words now.
                auto span = preceding(letters, int(original.size()), moved);
                auto text = read(span, int(contextSize));
                if (moved == -int(original.size()) && text.size() == original.size() + n &&
                    sameText(std::wstring_view(text).substr(0, original.size()), original))
                    return;
                continue;
            }
            const auto tail = read(letters, n);
            if (tail.size() != size_t(n) || tail.front() == L' ' || tail.front() == 0xa0 ||
                (tail.back() == L' ' || tail.back() == 0xa0) != input.delimited ||
                !std::all_of(tail.begin(), tail.end(), typingUnit)) continue;
            auto witness = preceding(letters, prefixUnits + (prefixUnits < 16), moved);
            if (moved != -prefixUnits || read(witness, int(contextSize)) != std::wstring(prefix) + tail ||
                !writableRange(letters)) return;
            Range point;
            if (FAILED(letters->Clone(&point)) || !point ||
                FAILED(point->MoveEndpointByRange(right, letters.Get(), left)) ||
                !collapsed(point) || !equal(end, selection(pattern)) || continued().count != n ||
                modifiersDown() || point->Select() != S_OK) return;
            const auto limit = Clock::now() + 80ms;
            do {
                const auto actual = selection(pattern);
                if (continued().count != n || modifiersDown() || !collapsed(actual)) return;
                if (equal(actual, point)) {
                    int fromStart{};
                    if (!preceding(point, int(contextSize), fromStart) ||
                        read(letters, n) != tail || !stillEditable(field, ctx.process) ||
                        !equal(point, selection(pattern)) || continued().count != n || modifiersDown()) return;
                    for (auto c : original) if (!PostMessageW(ctx.field, WM_CHAR, c, 1)) return;
                    finishRestore(ctx, field, pattern, point, -fromStart, original, tail, continued);
                    return;
                }
                if (!equal(actual, end)) return;
                Sleep(2);
            } while (Clock::now() < limit);
            return;
        }
    }
};

BrowserEditor::BrowserEditor() = default;
BrowserEditor::~BrowserEditor() = default;
void BrowserEditor::disconnect() { state.reset(); }

namespace {
bool supported(const Focus& ctx, WebTarget target) {
    return target != WebTarget::none && ctx.field == ctx.window && chromiumWindow(ctx.window) &&
           webTarget(ctx.window, appName(ctx.window), true, true) == target;
}
} // namespace

void BrowserEditor::prepare(const Focus& ctx, WebTarget target) {
    if (!supported(ctx, target)) return;
    if (!state) state = std::make_unique<State>();
    // Let Chromium publish its first accessibility tree while the user is
    // still typing. Request capability flags only, without any text or value.
    auto field = state->focusedElement();
    for (int i = 0; !field && i < 4; ++i) {
        Sleep(6 << i);
        field = state->focusedElement();
    }
    if (editable(field, ctx.process) && state->inDocument(field)) state->typingField = field;
    else state->typingField.Reset();
}

void BrowserEditor::forget() {
    if (state) {
        state->lastField.Reset();
        state->lastCaret.Reset();
    }
}

std::optional<Edit> BrowserEditor::replace(const Focus& ctx, WebTarget target, bool manual, const Edit* inverse,
                                            Clock::time_point deadline, const TypedWords& typed,
                                            const std::function<bool()>& current,
                                            const std::function<bool(int)>& delay,
                                            const std::function<Continuation()>& continued,
                                            const std::function<bool()>& reserveEdit) {
    if (!supported(ctx, target)) return {};
    auto valid = [&] { return Clock::now() < deadline && current(); };
    while ((manual || inverse) && modifiersDown()) {
        if (!valid() || !delay(8)) return {};
    }
    if (!state) state = std::make_unique<State>();
    if (!valid()) return {};
    auto field = state->focusedElement();
    // On the first query the renderer may still be publishing its accessibility tree.
    for (int attempt = 0; attempt < 2 && !editable(field, ctx.process); ++attempt) {
        if (inverse || !valid() || !delay(8 << attempt)) return {};
        field = state->focusedElement();
    }
    if (!editable(field, ctx.process) || !valid() || !state->inDocument(field) || !valid()) return {};
    if (inverse && !state->same(field, state->lastField)) return {};
    // The top-level HWND is shared between editors. Never extend the
    // correction into earlier text on that evidence alone.
    const bool consecutive = !manual && !inverse && typed[1] && state->same(field, state->typingField);
    state->typingField = field;
    Pattern pattern;
    if (FAILED(field->GetCurrentPatternAs(UIA_TextPatternId, IID_PPV_ARGS(&pattern))) || !pattern) return {};
    Range caret, range;
    std::optional<Edit> edit;
    for (int attempt = 0; valid(); ++attempt) {
        caret = selection(pattern);
        if (!caret || !writableRange(caret)) return {};
        if (!collapsed(caret)) {
            if (!manual || inverse) return {};
            auto text = read(caret, 64);
            edit = propose(text, DWORD(text.size()), language(ctx.layout) == us, true, true, true);
            if (!edit || edit->start != 0) return {};
            range = caret;
            break;
        }
        int moved{};
        if (inverse) {
            if (!equal(caret, state->lastCaret)) return {};
            edit = *inverse;
        } else {
            auto prefix = preceding(caret, int(contextSize), moved);
            if (!prefix) return {};
            auto text = read(prefix, int(contextSize));
            if (!manual && (text.empty() || (text.back() != L' ' && text.back() != 0xa0))) {
                if (attempt >= 10 || !delay(2 << std::min(attempt, 3))) return {};
                continue;
            }
            // Relative UTF-16 offsets are sufficient. Never fetch the whole document.
            bool boundary = moved > -int(contextSize);
            const auto offset = DWORD(text.size() + !boundary);
            const bool english = language(ctx.layout) == us;
            edit = consecutive && atEnd(pattern, caret)
                ? proposeRun(text, offset, english, boundary, typed)
                : propose(text, offset, english, manual, boundary);
        }
        if (!edit) return {};
        range = preceding(caret, int(edit->original.size()), moved);
        if (moved != -int(edit->original.size())) return {};
        break;
    }
    if (!edit || !range || !valid()) return {};
    const bool ownSelection = range.Get() != caret.Get();
    // Live UIA endpoints can move as a rich-text node is split. Compare a
    // short, immutable left context instead. A matching suffix on its own
    // would also accept the replacement appended to an unchanged word.
    constexpr int context = 16;
    int extra{};
    auto witness = preceding(range, context, extra);
    const auto before = read(witness, int(contextSize));
    if (before.size() < edit->original.size() ||
        !sameText(std::wstring_view(before).substr(before.size() - edit->original.size()),
                  edit->original)) return {};
    const auto expected = before.substr(0, before.size() - edit->original.size()) + edit->replacement;
    const auto distance = int(edit->replacement.size()) - extra;
    // At the start of the field a suffix alone proves nothing. An append
    // would have the same suffix but one more character available to the left.
    const auto probe = distance + (extra > -context);
    // Do not race overlapping key presses or an auto-repeating space.
    // Only a recognized candidate can reach this wait. The input thread
    // remains free to cancel it as soon as the next key arrives.
    while (!manual && !inverse && (GetAsyncKeyState(VK_SPACE) & 0x8000)) {
        if (!valid() || !delay(8)) return {};
    }
    auto unchanged = [&] {
        return valid() && !modifiersDown() && state->stillEditable(field, ctx.process) &&
               equal(caret, selection(pattern)) && writableRange(range) &&
               sameText(read(range, 65), edit->original) && valid() && !modifiersDown();
    };
    if (!unchanged()) return {};
    // On the first selection Chromium can take much longer to reply than
    // on subsequent ones. Expose only the final space until that response.
    // Never move the caret with arrow keys while the next letter is arriving.
    const bool terminal = ownSelection && !manual && !inverse && atEnd(pattern, caret);
    if (terminal && !state->same(field, state->primedField)) {
        // Allow a cold renderer more time only while this job is still current.
        deadline += 180ms;
        if (!delay(36) || !unchanged()) return {};
        int moved{};
        auto delimiter = preceding(caret, 1, moved);
        if (moved != -1) return {};
        const auto space = read(delimiter, 1);
        auto nearby = preceding(delimiter, context, moved);
        auto anchor = read(nearby, int(contextSize));
        if (!sameText(space, L" ") || anchor.empty() || !anchor.ends_with(space) ||
            !valid() || modifiersDown() || !reserveEdit() || delimiter->Select() != S_OK) return {};
        anchor.pop_back();
        const auto until = Clock::now() + 365ms;
        bool observed = false;
        for (int i = 0; valid() && !modifiersDown() && Clock::now() < until; ++i) {
            auto live = selection(pattern);
            if (!collapsed(live)) {
                if (!equal(live, delimiter) || !sameText(read(live, 1), space)) break;
                if (hasSelection(ctx.field, 1)) { observed = true; break; }
            } else if (!equal(live, caret)) break;
            if (!delay(1 << std::min(i, 3))) break;
        }
        auto release = [&] {
            if (continued()) {
                state->preserveTyping(ctx, field, pattern, delimiter, space, anchor, -moved, continued);
            } else if (state->stillEditable(field, ctx.process) &&
                       sameText(read(witness, int(contextSize)), before) &&
                       equal(selection(pattern), delimiter)) {
                caret->Select();
            }
        };
        if (!observed || !valid() || modifiersDown() || !state->stillEditable(field, ctx.process) ||
            !equal(selection(pattern), delimiter) || !sameText(read(witness, int(contextSize)), before) ||
            !valid() || modifiersDown()) {
            release();
            if (!valid() || observed || !unchanged()) return {};
        } else {
            if (caret->Select() != S_OK) { release(); return {}; }
            for (int i = 0; valid() && i < 12; ++i) {
                if (equal(selection(pattern), caret)) break;
                if (!delay(2 << std::min(i, 2))) break;
            }
            if (!unchanged() || !sameText(read(witness, int(contextSize)), before)) { release(); return {}; }
            state->primedField = field;
        }
    }
    Clock::time_point releaseUntil{};
    if (ownSelection) {
        // A Select may be acknowledged before the renderer highlights the
        // text. If Undo arrives now, wait for that exact range, then release
        // it at the final checkpoint instead of leaving a late selection.
        if (!reserveEdit()) return {};
#ifdef LADNO_WEB_FIXTURE
        if (fixtureSelect(range.Get()) != S_OK) return {};
#else
        if (range->Select() != S_OK) return {};
#endif
        // S_OK acknowledges the request, not the selection. Only the exact
        // original caret is a pending state. Never type at a collapsed caret.
        const auto sent = Clock::now();
        const auto until = std::min(deadline, sent + 250ms);
        releaseUntil = sent + 500ms;
        for (int i = 0; valid() && !modifiersDown() && Clock::now() < until; ++i) {
            const auto seen = selection(pattern);
            if (!collapsed(seen) || !equal(seen, caret)) break;
            if (!delay(1 << std::min(i, 2))) break;
        }
    }
    // Verify the live selection itself, including its text, not just the
    // previously constructed range. A rich editor may have reset the caret.
    const auto selected = selection(pattern);
    const auto exact = [&](const Range& span) {
        return span && !collapsed(span) && equal(span, range) &&
               sameText(read(span, 65), edit->original);
    };
    if (!valid() || modifiersDown() || !exact(selected) ||
        !sameText(read(witness, int(contextSize)), before) ||
        !state->stillEditable(field, ctx.process) || !exact(selection(pattern)) ||
        !valid() || modifiersDown() || !hasSelection(ctx.field, edit->original.size()) ||
        !valid() || modifiersDown() || !reserveEdit()) {
        // A slow renderer can still highlight the word after the write
        // budget expires. The failed edit stays failed. Wait only to
        // release our own delayed selection, never to retry insertion.
        // A new key or focus change interrupts this wait immediately.
        auto pending = selected;
        while (ownSelection && Clock::now() < releaseUntil && current() && !modifiersDown() &&
               (!pending || (collapsed(pending) && equal(pending, caret)))) {
            if (!delay(16)) break;
            pending = selection(pattern);
        }
        // Never collapse a different selection or move focus to another field.
        if (terminal && continued()) {
            state->preserveTyping(ctx, field, pattern, range, edit->original,
                                   std::wstring_view(before).substr(0, before.size() - edit->original.size()),
                                   -extra, continued);
        } else if (ownSelection && collapsed(caret) && state->stillEditable(field, ctx.process) &&
                   sameText(read(witness, int(contextSize)), before) && exact(selection(pattern))) {
            caret->Select();
        }
        return {};
    }
    // Address only this window. No clipboard, system-wide simulated keystrokes,
    // destructive Backspace sequence, or retry after a partial/ambiguous write.
    for (wchar_t unit : edit->replacement)
        if (!PostMessageW(ctx.field, WM_CHAR, unit, 1)) return {};
#ifdef LADNO_WEB_FIXTURE
    fixtureWritten(inverse != nullptr);
#endif

    // The edit was submitted exactly once. Give the accessibility tree time
    // to confirm it even if the original deadline has just expired.
    deadline = Clock::now() + 350ms;
    for (int i = 0; valid(); ++i) {
        Range end = selection(pattern);
        if (collapsed(end)) {
            int moved{};
            auto after = preceding(end, probe, moved);
            if (moved == -distance && sameText(read(after, int(contextSize)), expected) &&
                state->stillEditable(field, ctx.process) && valid()) {
                state->lastField = field;
                state->primedField = field;
                state->lastCaret = end;
                return edit;
            }
        }
        if (!delay(2 << std::min(i, 3))) break;
    }
    return {};
}
} // namespace ladno
