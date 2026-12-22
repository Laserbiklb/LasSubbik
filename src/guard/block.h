#pragma once
// Память, общая у программы и сторожа. Программа пишет, сторож читает — и после падения тоже.
#include "log.h"
#include <atomic>
#include <windows.h>

struct GuardBlock {
    static constexpr std::uint32_t kVersion = 1;
    enum State : std::uint32_t { Running, Closing };     // Closing — программа закрывается сама или Windows выключается
    std::uint32_t version;
    DWORD pid;
    std::atomic<std::uint32_t> state;
    std::atomic<std::uint64_t> beat;                     // растёт, пока окно отвечает
    std::atomic<int> render;                             // рендер в процентах, −1 — не идёт
    char app[32], action[64], display[256];              // UTF-8
    wchar_t program[1024], arguments[2048];              // чем и как запустить снова
    wchar_t data[1024], settings[1024], project[1024];
    char id[48];                                         // номер открытого проекта; пусто — проекта нет
    core::LogTail tail;
};

// Отображение в память по имени
class GuardMap {
public:
    explicit GuardMap(const std::wstring &name, bool create) {
        m_h = create ? CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(GuardBlock), name.c_str())
                     : OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, name.c_str());
        if (m_h) m_b = static_cast<GuardBlock *>(MapViewOfFile(m_h, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(GuardBlock)));
        if (m_b && !create && m_b->version != GuardBlock::kVersion) { UnmapViewOfFile(m_b); m_b = nullptr; }
    }
    ~GuardMap() { if (m_b) UnmapViewOfFile(m_b); if (m_h) CloseHandle(m_h); }
    GuardMap(const GuardMap &) = delete;
    GuardMap &operator=(const GuardMap &) = delete;
    GuardBlock *get() const { return m_b; }

private:
    HANDLE m_h = nullptr;
    GuardBlock *m_b = nullptr;
};

template <std::size_t N> void putText(char (&to)[N], const std::string &s) { strncpy_s(to, s.c_str(), _TRUNCATE); }
template <std::size_t N> void putText(wchar_t (&to)[N], const std::wstring &s) { wcsncpy_s(to, s.c_str(), _TRUNCATE); }

// Ответы окна «Не отвечает» сторожу
enum HangAnswer : DWORD { kHangClosed = 0, kHangWait = 10 };
