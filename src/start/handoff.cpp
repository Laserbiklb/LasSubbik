#include "handoff.h"

namespace handoff {

std::wstring instanceName(std::wstring s) {
    for (wchar_t &c : s) if (c == L'\\') c = L'/';
    while (!s.empty() && s.back() == L'/') s.pop_back();
    CharLowerBuffW(s.data(), DWORD(s.size()));
    unsigned long long h = 14695981039346656037ull;
    for (const wchar_t c : s) h = (h ^ c) * 1099511628211ull;
    wchar_t t[40];
    swprintf_s(t, L"LasSubbik2.%llx", h);
    return t;
}

bool running(const std::wstring &name) {
    const HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, (L"Local\\" + name).c_str());
    if (m) CloseHandle(m);
    return m || GetLastError() == ERROR_ACCESS_DENIED;   // занят копией с другими правами
}

Reply call(const std::wstring &name, const std::wstring &file, DWORD silentMs) {
    struct Find { const wchar_t *name; HWND found; };
    const ULONGLONG from = GetTickCount64();
    bool closing = false;
    for (;;) {
        if (!running(name)) return Reply::None;
        Find f{name.c_str(), nullptr};
        EnumWindows([](HWND h, LPARAM p) -> BOOL {
            auto *d = reinterpret_cast<Find *>(p);
            if (GetPropW(h, d->name)) d->found = h;
            return !d->found;
        }, LPARAM(&f));
        if (f.found && !closing) {
            DWORD pid = 0;
            GetWindowThreadProcessId(f.found, &pid);
            AllowSetForegroundWindow(pid);    // только что запущенной копии Windows разрешает передать право выйти вперёд
            COPYDATASTRUCT d{kMagic, DWORD((file.size() + 1) * sizeof(wchar_t)), const_cast<wchar_t *>(file.c_str())};
            DWORD_PTR answer = 0;
            const bool sent = SendMessageTimeoutW(f.found, WM_COPYDATA, 0, LPARAM(&d), SMTO_NORMAL, silentMs, &answer) != 0;
            if (sent && answer == kTaken) return Reply::Taken;
            if (sent && answer == kClosing) closing = true;
            // Окно пропало посреди разговора — программа закрывается; иначе она молчит
            else if (!sent && IsWindow(f.found)) return Reply::Silent;
        }
        // Окна ещё нет (запускается) или уже нет (закрывается)
        if (GetTickCount64() - from > (closing ? 60000u : 20000u)) return Reply::Silent;
        Sleep(30);
    }
}

}  // namespace handoff
