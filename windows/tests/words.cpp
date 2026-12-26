// Standalone dictionary audit. No windows, input hooks or user word lists.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "editor.hpp"
#include <cstdio>
#include <unordered_set>

namespace {
using namespace ladno;
using Words = std::unordered_set<std::wstring>;

bool collect(std::string_view rows, Words& english, Words& russian) {
    while (!rows.empty()) {
        auto n = rows.find('\n');
        auto row = rows.substr(0, n);
        rows.remove_prefix(n == rows.npos ? rows.size() : n + 1);
        if (row.ends_with('\r')) row.remove_suffix(1);
        if (row.empty() || row.starts_with('#')) continue;
        auto& words = row.starts_with("en\t") ? english : russian;
        if (!row.starts_with("en\t") && !row.starts_with("ru\t")) return false;
        row.remove_prefix(3);
        wchar_t word[64];
        int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, row.data(), int(row.size()),
                                       word, int(std::size(word)));
        if (!size) return false;
        words.emplace(word, size);
    }
    return true;
}

bool audit(const Words& words, const Words& otherLanguage, bool english) {
    // Independent physical-key oracle for lower-case forms from both lists.
    constexpr std::wstring_view latin = L"qwertyuiop[]asdfghjkl;'zxcvbnm,.`";
    constexpr std::wstring_view cyrillic = L"йцукенгшщзхъфывапролджэячсмитьбюё";
    static_assert(latin.size() == cyrillic.size());
    const auto from = english ? latin : cyrillic;
    const auto to = english ? cyrillic : latin;
    size_t converted{}, ambiguous{}, changed{}, mismatches{};
    for (const auto& word : words) {
        const auto expected = word + L" ";
        const auto length = DWORD(expected.size());
        if (propose(expected, length, english, false, true)) ++changed;
        auto wrong = word;
        for (auto& ch : wrong) {
            const auto key = from.find(ch);
            if (key == from.npos) return false;
            ch = to[key];
        }
        // The recognizer conservatively ignores keys without a cased
        // letter. For instance, "'[" means "эх" but can also start code.
        const bool punctuation = !english && wrong.find_first_of(L"abcdefghijklmnopqrstuvwxyz") == wrong.npos;
        const bool protect = word.size() < 2 || punctuation || otherLanguage.contains(wrong);
        wrong += L' ';
        auto plan = propose(wrong, length, !english, false, true);
        if (protect && !plan) ++ambiguous;
        else if (!protect && plan && !plan->start && plan->tokenLength == word.size() &&
                 plan->original == wrong && plan->replacement == expected &&
                 plan->inverse().replacement == wrong) ++converted;
        else ++mismatches;
    }
    printf("%s unique=%zu conversions=%zu protected=%zu incorrect=%zu spoiled=%zu\n",
           english ? "EN" : "RU", words.size(), converted, ambiguous, mismatches, changed);
    return !mismatches && !changed && !words.empty();
}
} // namespace

int wmain() {
    const auto start = Clock::now();
    if (!loadVocabulary({}, true)) return 1;
    printf("Dictionary load %.2f ms\n", std::chrono::duration<double, std::milli>(Clock::now() - start).count());
    Words english, russian;
    std::string files;
    const auto root = applicationDirectory();
    auto resource = FindResourceW(nullptr, MAKEINTRESOURCEW(101), RT_RCDATA);
    auto handle = resource ? LoadResource(nullptr, resource) : nullptr;
    auto bundled = handle ? static_cast<const char*>(LockResource(handle)) : nullptr;
    if (!bundled || !collect({bundled, SizeofResource(nullptr, resource)}, english, russian) ||
        !appendVocabulary(root / "desktop.tsv", files) || !appendVocabulary(root / "common.tsv", files) ||
        !collect(files, english, russian)) return 2;
    const bool en = audit(english, russian, true);
    const bool ruOk = audit(russian, english, false);
    return en && ruOk ? 0 : 3;
}
