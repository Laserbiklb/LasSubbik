#pragma once
// Запуск процессов-помощников. Закрылась программа как угодно — помощники закрываются вместе с ней.
#include <string>
#include <utility>
#include <vector>
#include <windows.h>

namespace sound {

struct Handle {
    HANDLE h = nullptr;
    Handle() = default;
    explicit Handle(HANDLE x) : h(x) {}
    Handle(Handle &&o) noexcept : h(std::exchange(o.h, nullptr)) {}
    Handle &operator=(Handle &&o) noexcept { std::swap(h, o.h); return *this; }
    ~Handle() { close(); }
    void close() { if (h) CloseHandle(std::exchange(h, nullptr)); }
};
std::wstring hex(HANDLE h);
// Помощнику достаются только названные ручки; их номера он узнаёт из args. Не запустился — пусто
// io — первые три ручки: откуда читать, куда писать и куда жаловаться
Handle launch(const std::wstring &exe, const std::wstring &args, std::vector<HANDLE> give, DWORD *pid = nullptr, DWORD flags = 0, bool io = false);

}  // namespace sound
