#include "guard.h"
#include "client/crashpad_client.h"
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

namespace {
LPTOP_LEVEL_EXCEPTION_FILTER g_next = nullptr;
LONG WINAPI onCrash(EXCEPTION_POINTERS *e) {
    // Остальные потоки ещё живы: журнал и файл восстановления успевают дописать последнее
    Sleep(100);
    return g_next ? g_next(e) : EXCEPTION_CONTINUE_SEARCH;
}
void onInvalid(const wchar_t *, const wchar_t *, const wchar_t *, unsigned, uintptr_t) { std::abort(); }

// Без этой записи Windows не зовёт нас при сбоях, которые программа поймать не может
void allowWer(const std::wstring &dll) {
    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\Windows Error Reporting\\RuntimeExceptionHelperModules", 0, nullptr, 0, KEY_READ | KEY_WRITE, nullptr, &k, nullptr)) return;
    DWORD v = 1, size = sizeof v;
    if (RegQueryValueExW(k, dll.c_str(), nullptr, nullptr, reinterpret_cast<BYTE *>(&v), &size) || v) {
        v = 0;
        RegSetValueExW(k, dll.c_str(), 0, REG_DWORD, reinterpret_cast<const BYTE *>(&v), sizeof v);
    }
    RegCloseKey(k);
}
}  // namespace

Guard::Guard(const Options &o) {
    m_name = L"Local\\LasSubbik2.guard." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetTickCount64());
    m_map = std::make_unique<GuardMap>(m_name, true);
    GuardBlock *b = m_map->get();
    if (!b) return;
    b->pid = GetCurrentProcessId();
    b->render = -1;
    putText(b->app, o.app);
    putText(b->program, o.program);
    putText(b->arguments, o.arguments);
    putText(b->data, o.data);
    putText(b->settings, o.settings);
    b->version = GuardBlock::kVersion;

    ULONG stack = 64 * 1024;                             // место, чтобы разобраться с переполнением стека
    SetThreadStackGuarantee(&stack);
    _set_invalid_parameter_handler(onInvalid);
    static crashpad::CrashpadClient client;
    const base::FilePath db(o.data + L"\\reports\\dumps\\" + std::to_wstring(b->pid));
    std::error_code ec;
    core::fs::create_directories(db.value(), ec);
    const std::string utf8 = core::toUtf8(m_name);
    if (!client.StartHandler(base::FilePath(o.exe), db, {}, {}, {}, {}, {"--no-rate-limit", "--no-periodic-tasks", "--no-upload-gzip", "--las-block=" + utf8}, false, true)) return;
    const std::wstring dll = o.exe.substr(0, o.exe.find_last_of(L"\\/") + 1) + L"crashpad_wer.dll";
    if (GetFileAttributesW(dll.c_str()) != INVALID_FILE_ATTRIBUTES) { allowWer(dll); client.RegisterWerModule(dll); }
    // Запустившая нас программа могла запретить Windows сообщать о падениях, и запрет достался нам:
    // тогда сбой, который ловит только Windows, остался бы без снимка памяти
    SetErrorMode(GetErrorMode() & ~UINT(SEM_NOGPFAULTERRORBOX));
    g_next = SetUnhandledExceptionFilter(onCrash);
}

Guard::~Guard() { if (m_map->get()) m_map->get()->state = GuardBlock::Closing; }
