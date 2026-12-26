#pragma once
#include "core.hpp"
#include <algorithm>
#include <chrono>
#include <set>

namespace ladno {
// Tokens have already passed through LadnoCore. In particular, do not
// guess whether punctuation at the end of a token is a letter or a suffix.
inline std::wstring wordKey(std::wstring_view word) {
    if (word.empty() || word.size() > 64) return {};
    for (auto c : word)
        if (c <= 32 || c == 0x7f || c == 0xa0 || iswspace(c)) return {};
    wchar_t result[64]{};
    const auto n = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, word.data(), int(word.size()),
                                 result, int(std::size(result)), nullptr, nullptr, 0);
    return n > 0 ? std::wstring(result, n) : std::wstring{};
}

// Only confirmed exceptions are persistent. Keep them separate from
// hand-edited personal.tsv so removing a suggestion cannot damage that file.
struct WordExceptions {
    std::set<std::wstring> words;
    static constexpr DWORD capacity = 16384;

    std::wstring encode() const {
        // The prefix prevents the INI reader from treating literal quotes
        // in a keyboard-layout token as enclosing quotes for the entire list.
        std::wstring value = L"v1";
        for (const auto& word : words) { value += L' '; value += word; }
        return value;
    }
    bool decode(std::wstring_view value) {
        std::set<std::wstring> parsed;
        if (value.size() >= capacity - 1 || !value.starts_with(L"v1")) return false;
        value.remove_prefix(2);
        while (!value.empty()) {
            if (value.front() != L' ') return false;
            value.remove_prefix(1);
            const auto split = value.find(L' ');
            const auto word = wordKey(value.substr(0, split));
            if (word.empty()) return false;
            parsed.insert(word);
            if (split == value.npos) break;
            value.remove_prefix(split);
        }
        words.swap(parsed);
        return true;
    }
    std::string rules() const {
        std::string result;
        for (const auto& word : words) {
            char bytes[256];
            const int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, word.data(), int(word.size()),
                                              bytes, int(sizeof(bytes)), nullptr, nullptr);
            if (n <= 0) continue;
            result += "keep\t";
            result.append(bytes, size_t(n));
            result += '\n';
        }
        return result;
    }
};

// At most 32 recently undone words live in RAM. No timing thread, no
// history on disk and no count for a failed or manual correction.
class UndoHistory {
    using Time = std::chrono::steady_clock;
    static constexpr auto window = std::chrono::minutes(30);
    struct Entry {
        std::wstring key;
        Time::time_point older{}, latest{}, quietUntil{};
    };
    std::array<Entry, 32> recent{};
public:
    std::wstring record(const Edit& restored, Time::time_point now = Time::now()) {
        if (!restored.tokenLength || restored.tokenLength > restored.replacement.size()) return {};
        const auto word = wordKey(std::wstring_view(restored.replacement).substr(0, restored.tokenLength));
        if (word.empty()) return {};
        auto* slot = &recent.front();
        for (auto& entry : recent) {
            if (entry.key == word) { slot = &entry; break; }
            if (entry.latest < slot->latest) slot = &entry;
        }
        if (slot->key != word) *slot = {word};
        if (now < slot->quietUntil) return {};
        // Rolling window: e.g. minutes 0, 25, 31 and 32 qualify at minute 32.
        const bool third = slot->older != Time::time_point{} && now - slot->older <= window;
        slot->older = slot->latest;
        slot->latest = now;
        if (!third) return {};
        slot->older = {};
        slot->quietUntil = now + window;
        return word;
    }
};
} // namespace ladno
