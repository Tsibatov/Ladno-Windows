#pragma once
#include "core.hpp"
#include <algorithm>
#include <chrono>

namespace ladno {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

struct Focus {
    HWND window, field;
    DWORD thread, process;
    HKL layout;
    bool operator==(const Focus&) const = default;
};

inline std::optional<Focus> focused(HWND window) {
    if (!window) return {};
    GUITHREADINFO info{sizeof(info)};
    DWORD thread = GetWindowThreadProcessId(window, nullptr);
    if (!thread || !GetGUIThreadInfo(thread, &info) || !info.hwndFocus ||
        info.flags & (GUI_INMENUMODE | GUI_INMOVESIZE | GUI_POPUPMENUMODE)) return {};
    DWORD pid = 0;
    if (GetWindowThreadProcessId(info.hwndFocus, &pid) != thread) return {};
    return Focus{window, info.hwndFocus, thread, pid, GetKeyboardLayout(thread)};
}

inline constexpr WORD us = 0x0409, ru = 0x0419;
inline WORD language(HKL layout) {
    // Use the physical layout even when it is associated with another input language.
    // Unknown, phonetic and custom keyboard geometries must not use a US/PC table.
    return HIWORD(ULONG_PTR(layout));
}

inline HKL installed(WORD physical) {
    HKL layouts[64];
    int count = GetKeyboardLayoutList(int(std::size(layouts)), layouts);
    for (int i = 0; i < count; ++i)
        if (language(layouts[i]) == physical) return layouts[i];
    return nullptr;
}

inline HKL other(HKL layout) {
    switch (language(layout)) {
    case us: return installed(ru);
    case ru: return installed(us);
    default: return nullptr;
    }
}

using Selection = std::pair<DWORD, DWORD>;
struct Prefix {
    std::wstring text;
    bool atBoundary;
};

// Keep every cross-process call off the input thread. The total deadline also
// bounds a series of slow replies. Only system messages with Win32 marshalling.
class NativeField {
    HWND field;
    Clock::time_point deadline;

public:
    NativeField(HWND hwnd, Clock::time_point limit) : field(hwnd), deadline(limit) {}

    std::optional<LRESULT> send(UINT id, WPARAM w = 0, LPARAM l = 0) const {
        if (Clock::now() >= deadline) return {};
        DWORD_PTR result{};
        // A 15 ms SendMessageTimeout can expire on the very next scheduler
        // tick, even during a sub-millisecond edit. This is a ceiling, not a delay.
        if (!SendMessageTimeoutW(field, id, w, l, SMTO_ABORTIFHUNG | SMTO_BLOCK | SMTO_ERRORONEXIT,
                                 32, &result)) return {};
        return LRESULT(result);
    }

    bool writable() const {
        return IsWindowEnabled(field) && IsWindowUnicode(field) &&
               !(GetWindowLongPtrW(field, GWL_STYLE) & (ES_PASSWORD | ES_READONLY)) &&
               send(EM_GETPASSWORDCHAR) == 0;
    }

    bool supported() const {
        wchar_t name[80]{};
        if (!GetClassNameW(field, name, int(std::size(name)))) return false;
        if (_wcsicmp(name, L"Edit") && _wcsicmp(name, L"RichEdit20W") &&
            _wcsicmp(name, L"RichEdit50W") && _wcsicmp(name, L"RichEditD2DPT")) return false;
        return writable();
    }

    std::optional<Selection> selection() const {
        DWORD a = MAXDWORD, b = MAXDWORD;
        if (!send(EM_GETSEL, WPARAM(&a), LPARAM(&b)) || a > b || b > INT_MAX) return {};
        return Selection{a, b};
    }

    std::optional<Prefix> prefix(DWORD caret) const {
        if (!caret) return Prefix{{}, true};
        // Use the last character, so a caret on a soft wrap belongs to the preceding word.
        auto index = send(EM_LINEFROMCHAR, caret - 1);
        if (!index || *index < 0) return {};
        auto start = send(EM_LINEINDEX, *index);
        if (!start || *start < 0 || DWORD(*start) >= caret) return {};
        DWORD count = caret - DWORD(*start);
        // EM_GETLINE is line-relative. Never request text to the right of the caret
        // or fall back to reading the entire document.
        wchar_t buffer[4096]{};
        if (count > std::size(buffer)) return {};
        buffer[0] = wchar_t(count);
        auto copied = send(EM_GETLINE, *index, LPARAM(buffer));
        if (!copied || *copied != count) return {};
        const DWORD take = std::min(count, DWORD(contextSize));
        bool atBoundary = *start == 0 && take == count;
        if (*index && take == count) {
            // A wrapped line may start in the middle of a word. A gap means
            // there is a real line delimiter between this and the previous line.
            auto previous = send(EM_LINEINDEX, *index - 1);
            if (!previous || *previous < 0 || *previous >= *start) return {};
            auto length = send(EM_LINELENGTH, *previous);
            if (!length || *length < 0) return {};
            atBoundary = *previous + *length < *start;
        }
        return Prefix{std::wstring(buffer + count - take, take), atBoundary};
    }

    // Only collapse our own selection. The target may have changed it already.
    void restore(const Edit& edit) const {
        NativeField cleanup(field, Clock::now() + 32ms);
        if (cleanup.selection() == Selection{edit.start, edit.end()})
            cleanup.send(EM_SETSEL, edit.end(), edit.end());
    }

    template<class Valid, class BeginWrite>
    bool replace(const Edit& edit, Selection initial, Valid valid, BeginWrite beginWrite) const {
        auto before = prefix(edit.end());
        if (!before || !before->text.ends_with(edit.original) || !writable() ||
            selection() != initial || !valid()) return false;
        const Selection range{edit.start, edit.end()};
        const bool changedSelection = initial != range;
        if (changedSelection && !send(EM_SETSEL, range.first, range.second)) {
            restore(edit);
            return false;
        }
        if (selection() != range || !valid() || Clock::now() + 2ms >= deadline || !beginWrite()) {
            if (changedSelection) restore(edit);
            return false;
        }
        // After the one write, use a fresh, read-only verification budget.
        // A timeout can mean the editor already applied the replacement.
        auto sent = send(EM_REPLACESEL, TRUE, LPARAM(edit.replacement.c_str()));
        NativeField verify(field, Clock::now() + 40ms);
        const DWORD end = edit.start + DWORD(edit.replacement.size());
        const auto after = verify.prefix(end);
        const bool committed = after && after->text.ends_with(edit.replacement) &&
                               verify.selection() == Selection{end, end};
        if (!committed && !sent && changedSelection) restore(edit);
        return committed;  // worker checks foreground, layout and generation before switching
    }
};
} // namespace ladno
