#pragma once
// Связь программы с помощником плагина. Звук — через общую память, остальное — сообщениями по трубе.
#include "json.h"
#include <atomic>
#include <cstdint>
#include <windows.h>

namespace plug {

inline constexpr std::uint32_t kVersion = 1;
inline constexpr int kMax = 1024;                      // наибольший кусок
inline constexpr int kRate = 48000;

struct Shared {
    enum Flags : std::uint32_t { Fresh = 1, Offline = 2 };       // Fresh — звук с нового места: прежнее забыть
    std::uint32_t version;
    std::atomic<std::uint32_t> asked, done;            // номер куска: спросили и ответили
    std::int32_t count;
    std::uint32_t flags;
    std::int64_t place;                                // отсчёт
    float in[kMax * 2], out[kMax * 2];
};

enum class Say : std::uint32_t {
    Load = 1, State, Show, Hide, Quit,                 // помощнику
    Ready = 100, Failed, Changed, Delay, Closed        // программе
};
struct Head { Say what; std::uint32_t size; };
inline constexpr std::uint32_t kLongest = 256u << 20;

inline bool writeAll(HANDLE h, const void *data, std::size_t size) {
    const char *p = static_cast<const char *>(data);
    while (size) { DWORD n = 0; if (!WriteFile(h, p, DWORD(size > 65536 ? 65536 : size), &n, nullptr) || !n) return false; p += n; size -= n; }
    return true;
}
inline bool readAll(HANDLE h, void *data, std::size_t size) {
    char *p = static_cast<char *>(data);
    while (size) { DWORD n = 0; if (!ReadFile(h, p, DWORD(size > 65536 ? 65536 : size), &n, nullptr) || !n) return false; p += n; size -= n; }
    return true;
}
inline bool say(HANDLE h, Say what, const core::Json &j = core::Json(core::Json::Object())) {
    const std::string s = j.dump();
    const Head head{what, std::uint32_t(s.size())};
    return writeAll(h, &head, sizeof head) && writeAll(h, s.data(), s.size());
}
inline bool hear(HANDLE h, Say &what, core::Json &j) {
    Head head{};
    if (!readAll(h, &head, sizeof head) || head.size > kLongest) return false;
    std::string s(head.size, 0);
    what = head.what;
    return readAll(h, s.data(), s.size()) && core::Json::parse(s, j);
}

}  // namespace plug
