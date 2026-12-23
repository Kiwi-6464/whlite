// The language of whlite. Texts in the code are Dutch and serve as the key; ui\lang.tsv holds one column per language, so a new language is a new column.
// English unless settings\general.txt says otherwise: "system" follows Windows, and what has no translation becomes English.
#pragma once
#include <windows.h>
#include <string>
#include <unordered_map>
#include <vector>

namespace wh {

struct Words {
    std::unordered_map<std::wstring, std::wstring> map; std::wstring code = L"en";
    static std::wstring File(const std::wstring& p) {
        HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr); if (h == INVALID_HANDLE_VALUE) return L"";
        std::string s(GetFileSize(h, nullptr), 0); DWORD n = 0; ReadFile(h, s.data(), (DWORD)s.size(), &n, nullptr); CloseHandle(h);
        std::wstring w(MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)n, nullptr, 0), 0); MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)n, w.data(), (int)w.size()); return w;
    }
    static std::vector<std::wstring> Split(const std::wstring& s, wchar_t c) { std::vector<std::wstring> v; size_t a = 0; for (size_t b; (b = s.find(c, a)) != std::wstring::npos; a = b + 1) v.push_back(s.substr(a, b - a)); v.push_back(s.substr(a)); return v; }
    Words() {
        wchar_t e[MAX_PATH]; GetModuleFileNameW(nullptr, e, MAX_PATH); std::wstring root = e, txt;
        for (int i = 0; i < 4 && txt.empty(); i++) { size_t k = root.find_last_of(L'\\'); if (k == std::wstring::npos) break; root.resize(k); txt = File(root + L"\\ui\\lang.tsv"); }   // whlite.exe lies in the root, a part in mods\<id>
        if (txt.empty()) return;
        std::wstring want = L"en", g = File(root + L"\\settings\\general.txt"); size_t k = g.find(L"Language\ts\t"); if (k != std::wstring::npos) want = g.substr(k + 11, g.find_first_of(L"\r\n", k) - k - 11);
        if (want == L"system") { wchar_t l[16] = L"en"; GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_SISO639LANGNAME, l, 16); LANGID u = GetUserDefaultUILanguage(); GetLocaleInfoW(MAKELCID(u, SORT_DEFAULT), LOCALE_SISO639LANGNAME, l, 16); want = l; }
        auto lines = Split(txt, L'\n'); for (auto& l : lines) if (!l.empty() && l.back() == L'\r') l.pop_back();
        auto head = Split(lines[0], L'\t'); size_t col = 1; for (size_t i = 0; i < head.size(); i++) if (head[i] == want) col = i;
        code = head[col]; if (!col) return;   // Dutch: the texts themselves
        for (size_t i = 1; i < lines.size(); i++) { auto c = Split(lines[i], L'\t'); if (c.size() > 1) map[c[0]] = col < c.size() && !c[col].empty() ? c[col] : c[1]; }
    }
};
inline Words& Lang() { static Words w; return w; }
inline const wchar_t* Tr(const wchar_t* nl) { auto& m = Lang().map; auto i = m.find(nl); return i == m.end() ? nl : i->second.c_str(); }
inline const wchar_t* Loc() { return Lang().code.c_str(); }   // for dates: the language of the texts

}  // namespace wh
