#include "wav.h"
#include <algorithm>
#include <cstring>
#include <vector>
#include <windows.h>

namespace sound {
namespace {
constexpr int kHeader = 92;
core::Error why() {
    const DWORD e = GetLastError();
    return e == ERROR_DISK_FULL || e == ERROR_HANDLE_DISK_FULL ? core::Error::NoSpace : e == ERROR_ACCESS_DENIED || e == ERROR_WRITE_PROTECT ? core::Error::ReadOnly : core::Error::Io;
}
template <class T> void put(char *&p, T v) { std::memcpy(p, &v, sizeof v); p += sizeof v; }
void name(char *&p, const char *s) { std::memcpy(p, s, 4); p += 4; }
template <class T> T get(const char *p) { T v; std::memcpy(&v, p, sizeof v); return v; }
bool readAt(HANDLE f, std::int64_t at, void *out, std::int64_t size) {
    for (auto *to = static_cast<char *>(out); size > 0;) {
        OVERLAPPED o{};
        o.Offset = DWORD(at);
        o.OffsetHigh = DWORD(at >> 32);
        DWORD got = 0;
        if (!ReadFile(f, to, DWORD(std::min<std::int64_t>(size, 1 << 24)), &got, &o) || !got) return false;
        at += got;
        to += got;
        size -= got;
    }
    return true;
}
}  // namespace

core::Error WavWriter::create(const std::filesystem::path &file, int rate, int channels) {
    close();
    const HANDLE f = CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return why();
    m_file = f;
    m_rate = rate;
    m_channels = channels;
    m_frames = 0;
    return header();
}

core::Error WavWriter::header() {
    if (!m_file) return core::Error::Io;
    const std::uint64_t data = std::uint64_t(m_frames) * std::uint64_t(m_channels) * 4;
    const bool big = data + kHeader > 0xFFFFFF00u;
    char h[kHeader], *p = h;
    name(p, big ? "RF64" : "RIFF");
    put(p, big ? 0xFFFFFFFFu : std::uint32_t(data + kHeader - 8));
    name(p, "WAVE");
    name(p, big ? "ds64" : "JUNK");                // место под длины держится всегда: файл может вырасти
    put(p, 28u);
    put(p, big ? data + kHeader - 8 : 0ull);
    put(p, big ? data : 0ull);
    put(p, big ? std::uint64_t(m_frames) : 0ull);
    put(p, 0u);
    name(p, "fmt ");
    put(p, 16u);
    put(p, std::uint16_t(3));
    put(p, std::uint16_t(m_channels));
    put(p, std::uint32_t(m_rate));
    put(p, std::uint32_t(m_rate * m_channels * 4));
    put(p, std::uint16_t(m_channels * 4));
    put(p, std::uint16_t(32));
    name(p, "fact");
    put(p, 4u);
    put(p, big ? 0xFFFFFFFFu : std::uint32_t(m_frames));
    name(p, "data");
    put(p, big ? 0xFFFFFFFFu : std::uint32_t(data));
    OVERLAPPED o{};
    DWORD done = 0;
    return WriteFile(m_file, h, kHeader, &done, &o) && done == kHeader ? core::Error::None : why();
}

core::Error WavWriter::add(const float *s, std::int64_t frames) {
    if (!m_file) return core::Error::Io;
    const int frame = m_channels * 4;
    while (frames > 0) {
        const std::int64_t n = std::min<std::int64_t>(frames, (1 << 22) / frame), at = kHeader + m_frames * frame;
        OVERLAPPED o{};
        o.Offset = DWORD(at);
        o.OffsetHigh = DWORD(at >> 32);
        DWORD done = 0;
        if (!WriteFile(m_file, s, DWORD(n * frame), &done, &o) || done != DWORD(n * frame)) return why();
        m_frames += n;
        s += n * m_channels;
        frames -= n;
    }
    return core::Error::None;
}

core::Error WavWriter::close() {
    if (!m_file) return core::Error::None;
    core::Error e = header();
    if (!FlushFileBuffers(m_file) && e == core::Error::None) e = why();
    CloseHandle(m_file);
    m_file = nullptr;
    return e;
}

std::shared_ptr<WavFile> WavFile::open(const std::filesystem::path &file) {
    const HANDLE f = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_RANDOM_ACCESS, nullptr);
    if (f == INVALID_HANDLE_VALUE) return nullptr;
    std::shared_ptr<WavFile> w(new WavFile);
    w->m_file = f;
    char h[kHeader];
    LARGE_INTEGER size;
    if (!GetFileSizeEx(f, &size) || !readAt(f, 0, h, kHeader)) return nullptr;
    if ((std::memcmp(h, "RIFF", 4) && std::memcmp(h, "RF64", 4)) || std::memcmp(h + 8, "WAVE", 4) || std::memcmp(h + 48, "fmt ", 4) || std::memcmp(h + 84, "data", 4) || get<std::uint16_t>(h + 56) != 3) return nullptr;
    w->m_channels = get<std::uint16_t>(h + 58);
    w->m_rate = int(get<std::uint32_t>(h + 60));
    if (w->m_channels < 1 || w->m_channels > 64 || w->m_rate < 1000) return nullptr;
    w->m_frames = (size.QuadPart - kHeader) / (w->m_channels * 4);
    return w;
}

WavFile::~WavFile() { if (m_file) CloseHandle(m_file); }

bool WavFile::read(std::int64_t from, float *out, std::int64_t frames) const {
    const int frame = m_channels * 4;
    return from >= 0 && from + frames <= m_frames && readAt(m_file, kHeader + from * frame, out, frames * frame);
}

}  // namespace sound
