// Подпись списка обновления. В программу не входит.
//   LasSubbik2Sign keys файл               — новая пара: секретный ключ — в файл, открытый — на экран
//   LasSubbik2Sign sign список итог        — подписать; секретный ключ — в переменной LAS_UPDATE_SECRET или в файле LAS_UPDATE_SECRET_FILE
//   LasSubbik2Sign check итог открытый     — проверить
#include "files.h"
#include "sign.h"
#include <cstdio>
#include <windows.h>

using namespace core;
static std::string env(const wchar_t *n) {
    wchar_t b[4096];
    const DWORD k = GetEnvironmentVariableW(n, b, 4096);
    return k && k < 4096 ? toUtf8(fs::path(std::wstring(b, k))) : std::string();
}
static std::string trim(std::string s) { while (!s.empty() && s.back() <= ' ') s.pop_back(); return s; }

int wmain(int n, wchar_t **a) {
    const std::wstring what = n > 1 ? a[1] : L"";
    std::error_code ec;
    if (what == L"keys" && n == 3) {
        if (fs::exists(a[2], ec)) { std::puts("Файл уже есть: ключ не перезаписываю"); return 1; }
        const SignKeys k = makeSignKeys();
        if (k.open.empty() || writeFile(a[2], k.secret) != Error::None) return 1;
        std::puts(k.open.c_str());
        return 0;
    }
    if (what == L"sign" && n == 4) {
        std::string body, secret = env(L"LAS_UPDATE_SECRET");
        if (secret.empty()) readFile(fromUtf8(env(L"LAS_UPDATE_SECRET_FILE")), secret);
        if (readFile(a[2], body) != Error::None) { std::puts("Нет списка"); return 1; }
        const std::string s = signText(body, trim(secret));
        if (s.empty()) { std::puts("Ключа нет или он не подходит"); return 1; }
        return writeFile(a[3], "LasSubbik-update-1 " + s + "\n" + body) == Error::None ? 0 : 1;
    }
    if (what == L"check" && n == 4) {
        std::string t;
        if (readFile(a[2], t) != Error::None) return 1;
        const auto e = t.find('\n');
        const bool ok = e != t.npos && e > 19 && checkSign(std::string_view(t).substr(e + 1), t.substr(19, e - 19), toUtf8(fs::path(a[3])));
        std::puts(ok ? "Подпись верна" : "Подпись не сходится");
        return ok ? 0 : 1;
    }
    std::puts("LasSubbik2Sign keys файл | sign список итог | check итог открытый_ключ");
    return 2;
}
