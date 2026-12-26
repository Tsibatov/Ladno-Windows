#pragma once
#include <windows.h>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>

extern "C" int32_t ladno_load(const char*, int32_t);
extern "C" int32_t ladno_load_indexed(const char*, int32_t, const char*, int32_t);
extern "C" int32_t ladno_plan(const wchar_t*, int32_t, uint32_t, int32_t, int32_t, wchar_t*, int32_t, int32_t*);

namespace ladno {
namespace fs = std::filesystem;
constexpr size_t contextSize = 128;

inline fs::path applicationDirectory() {
    wchar_t file[32768];
    const auto n = GetModuleFileNameW(nullptr, file, DWORD(std::size(file)));
    return n && n < std::size(file) ? fs::path(file).parent_path() : fs::path{};
}

inline bool appendVocabulary(const fs::path& path, std::string& data, bool optional = false) {
    std::error_code error;
    if (optional && !fs::exists(path, error) && !error) return true;
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) return false;
    const auto size = file.tellg();
    if (size < 0 || size > 16 * 1024 * 1024) return false;
    if (!size) return true;
    const size_t start = data.size();
    data.resize(start + size_t(size));
    if (!file.seekg(0).read(data.data() + start, size)) return false;
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, data.data() + start, int(size), nullptr, 0))
        return false;
    if (data.compare(start, 3, "\xef\xbb\xbf") == 0) data.erase(start, 3);
    data += '\n';
    return true;
}

// Reload atomically on the editor thread. A broken personal file must not erase exceptions.
inline bool loadVocabulary(const fs::path& personal, bool expanded, std::string_view rules = {}) {
    const auto root = applicationDirectory();
    std::string data, common;
    if (root.empty() || !appendVocabulary(root / "desktop.tsv", data) ||
        (expanded && !appendVocabulary(root / "common.tsv", common)) ||
        (!personal.empty() && !appendVocabulary(personal, data, true))) return false;
    data += rules;
    return ladno_load_indexed(data.c_str(), int32_t(data.size()),
                              expanded ? common.c_str() : nullptr, int32_t(common.size())) != 0;
}

struct Edit {
    DWORD start;
    std::wstring original, replacement;
    // Only automatic corrections carry a source token, excluding delimiters.
    DWORD tokenLength{};
    DWORD end() const { return start + DWORD(original.size()); }
    Edit inverse() const { return {start, replacement, original, tokenLength}; }
};

// Prefix is the bounded portion of a single logical line immediately before the caret.
inline std::optional<Edit> propose(std::wstring_view prefix, DWORD caret, bool english,
                                   bool manual, bool atBoundary, bool selection = false) {
    if (prefix.empty() || prefix.size() > contextSize || prefix.size() > caret) return {};
    wchar_t out[65];
    int32_t token{};
    const auto length = ladno_plan(prefix.data(), int32_t(prefix.size()),
                                   atBoundary ? 0 : caret - DWORD(prefix.size()),
                                   english, manual ? (selection ? 2 : 1) : 0,
                                   out, int32_t(std::size(out)), &token);
    if (length <= 0 || size_t(length) > prefix.size() || size_t(length) > std::size(out) ||
        token < 0 || token > length) return {};
    return Edit{caret - DWORD(length), std::wstring(prefix.substr(prefix.size() - length)),
                std::wstring(out, length), DWORD(token)};
}

// Newest word first. Zero means that there is no evidence for a word.
// The keyboard path supplies counts only, never characters or scan codes.
using TypedWords = std::array<unsigned, 3>;

// A fast typist can cancel one or two pending checks before the renderer
// publishes the space. Retry only inside the continuous, just-typed span.
// Each word must independently pass the same recognizer and personal rules.
inline std::optional<Edit> proposeRun(std::wstring_view prefix, DWORD caret, bool english,
                                      bool atBoundary, const TypedWords& typed) {
    auto edit = propose(prefix, caret, english, false, atBoundary);
    if (!edit || !typed[1] || edit->original.size() != typed[0] + 1) return edit;
    for (size_t i = 1; i < typed.size() && typed[i]; ++i) {
        if (typed[i] + 1 + edit->original.size() > 65) break;
        auto prior = propose(prefix.substr(0, prefix.size() - edit->original.size()),
                             edit->start, english, false, atBoundary);
        if (!prior || prior->original.size() != typed[i] + 1) break;
        // Count a repeated-word undo once. A mixed phrase must never
        // nominate a word the user may have wanted to keep corrected.
        if (!edit->tokenLength || edit->tokenLength != prior->tokenLength ||
            edit->original.compare(0, edit->tokenLength, prior->original, 0, prior->tokenLength))
            edit->tokenLength = 0;
        edit->start = prior->start;
        edit->original.insert(0, prior->original);
        edit->replacement.insert(0, prior->replacement);
    }
    return edit;
}
} // namespace ladno
