#pragma once
#include "core.hpp"
#include "exceptions.hpp"
#include "hotkeys.hpp"
#include <shlobj.h>
#include <shellapi.h>
#include <set>

namespace ladno {
enum class Mode : int { automatic, manual, paused };
struct CaseInsensitive {
    bool operator()(const std::wstring& a, const std::wstring& b) const {
        return _wcsicmp(a.c_str(), b.c_str()) < 0;
    }
};

inline fs::path dataDirectory() {
    wchar_t path[MAX_PATH];
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, path))) return {};
    return fs::path(path) / L"Ladno";
}

inline std::wstring appName(HWND window) {
    DWORD pid = 0;
    if (!window || !GetWindowThreadProcessId(window, &pid) || pid == GetCurrentProcessId()) return {};
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return {};
    wchar_t path[32768];
    DWORD size = DWORD(std::size(path));
    bool ok = QueryFullProcessImageNameW(process, 0, path, &size) != 0;
    CloseHandle(process);
    return ok ? fs::path(path).filename().wstring() : std::wstring{};
}

inline bool createOnce(const fs::path& path, const void* bytes, DWORD size) {
    std::error_code error;
    fs::create_directories(path.parent_path(), error);
    if (error) return false;
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                              CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_EXISTS;
    DWORD written = 0;
    bool ok = WriteFile(file, bytes, size, &written, nullptr) && written == size;
    CloseHandle(file);
    return ok;
}

struct Settings {
    fs::path directory = dataDirectory();
    Mode mode = Mode::automatic;
    Shortcuts shortcuts = defaults;
    bool expanded = true;
    bool codex = true;
    bool browsers = false;
    std::set<std::wstring, CaseInsensitive> excluded;
    WordExceptions exceptions;
    bool validExceptions = true;

    fs::path personal() const { return directory / L"personal.tsv"; }

    void load() {
        if (directory.empty()) return;
        auto file = directory / L"settings.ini";
        auto number = [&](const wchar_t* key, int fallback) {
            return GetPrivateProfileIntW(L"Ladno", key, fallback, file.c_str());
        };
        auto value = number(L"mode", 0);
        if (value <= UINT(Mode::paused)) mode = Mode(value);
        for (size_t i = 0; i < shortcuts.size(); ++i) {
            const auto key = L"key" + std::to_wstring(i);
            auto chord = Chord::unpack(number(key.c_str(), defaults[i].packed()));
            shortcuts[i] = chord.allowed() ? chord : defaults[i];
        }
        for (size_t i = 0; i < shortcuts.size(); ++i)
            if (duplicate(shortcuts, i, shortcuts[i])) { shortcuts = defaults; break; }
        expanded = number(L"expanded", 1) != 0;
        codex = number(L"codex", 1) != 0;
        browsers = number(L"browsers", 0) != 0;
        wchar_t buffer[16384];
        const auto count = GetPrivateProfileStringW(L"Ladno", L"keptWords", L"v1", buffer,
                                                     DWORD(std::size(buffer)), file.c_str());
        validExceptions = exceptions.decode(std::wstring_view(buffer, count));
        GetPrivateProfileStringW(L"Ladno", L"excluded", L"", buffer, DWORD(std::size(buffer)), file.c_str());
        std::wstring_view list(buffer);
        while (!list.empty()) {
            auto split = list.find(L'|');
            if (split) excluded.emplace(list.substr(0, split));
            if (split == list.npos) break;
            list.remove_prefix(split + 1);
        }
    }

    bool keepWord(std::wstring_view word, bool keep) {
        if (directory.empty() || !validExceptions) return false;
        const auto key = wordKey(word);
        if (key.empty()) return false;
        if (exceptions.words.contains(key) == keep) return true;
        WordExceptions next = exceptions;
        if (keep) next.words.insert(key);
        else next.words.erase(key);
        auto value = next.encode();
        const auto file = directory / L"settings.ini";
        const wchar_t bom = 0xfeff;
        if (value.size() >= WordExceptions::capacity - 1 ||
            !createOnce(file, &bom, sizeof(bom)) ||
            !WritePrivateProfileStringW(L"Ladno", L"keptWords", value.c_str(), file.c_str())) return false;
        exceptions = std::move(next);
        return true;
    }

    bool save() const {
        if (directory.empty()) return false;
        auto file = directory / L"settings.ini";
        const wchar_t bom = 0xfeff;
        if (!createOnce(file, &bom, sizeof(bom))) return false;
        std::wstring list;
        for (const auto& app : excluded) {
            if (!list.empty()) list += L'|';
            list += app;
        }
        auto write = [&](const wchar_t* key, const std::wstring& value) {
            return WritePrivateProfileStringW(L"Ladno", key, value.c_str(), file.c_str()) != FALSE;
        };
        for (size_t i = 0; i < shortcuts.size(); ++i)
            if (!write((L"key" + std::to_wstring(i)).c_str(), std::to_wstring(shortcuts[i].packed()))) return false;
        return list.size() < 16383 && write(L"mode", std::to_wstring(int(mode))) &&
               write(L"expanded", expanded ? L"1" : L"0") &&
               write(L"codex", codex ? L"1" : L"0") &&
               write(L"browsers", browsers ? L"1" : L"0") && write(L"excluded", list);
    }

    bool editWords(HWND owner) const {
        constexpr char instructions[] =
            "# Ладно. Одно правило на строку. Между типом и словом поставьте Tab.\r\n"
            "# Уберите знак # перед нужным примером или добавьте своё слово.\r\n"
            "#ru\tладушки\r\n#en\tbacklog\r\n#keep\trjat\r\n#switch\trj\r\n"
            "# Сохраните файл в UTF-8 и выберите в трее «Перечитать словарь».\r\n";
        if (directory.empty() || !createOnce(personal(), instructions, sizeof(instructions) - 1)) return false;
        wchar_t system[MAX_PATH]{};
        if (!GetSystemDirectoryW(system, MAX_PATH)) return false;
        const auto editor = fs::path(system) / L"notepad.exe";
        auto arg = L"\"" + personal().wstring() + L"\"";
        return INT_PTR(ShellExecuteW(owner, L"open", editor.c_str(), arg.c_str(), nullptr, SW_SHOW)) > 32;
    }
};
} // namespace ladno
