#include "files.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <mutex>
#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace core {

static std::atomic<std::uint32_t> g_last{0};
std::uint32_t lastSystemError() { return g_last; }
void clearSystemError() { g_last = 0; }

std::string toUtf8(const fs::path &p) { const auto s = p.u8string(); return {reinterpret_cast<const char *>(s.data()), s.size()}; }
fs::path fromUtf8(std::string_view s) { return fs::path(std::u8string_view(reinterpret_cast<const char8_t *>(s.data()), s.size())); }
std::int64_t nowMs() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }

#ifdef _WIN32
namespace {
HANDLE handle(std::intptr_t h) { return reinterpret_cast<HANDLE>(h); }
Error last() {
    const DWORD code = GetLastError();
    if (code) g_last = code;
    switch (code) {
    case ERROR_SUCCESS: return Error::None;
    case ERROR_FILE_NOT_FOUND: case ERROR_PATH_NOT_FOUND: case ERROR_INVALID_DRIVE: case ERROR_NOT_READY: return Error::NotFound;
    case ERROR_SHARING_VIOLATION: case ERROR_LOCK_VIOLATION: return Error::Busy;
    case ERROR_DISK_FULL: case ERROR_HANDLE_DISK_FULL: return Error::NoSpace;
    case ERROR_ACCESS_DENIED: case ERROR_WRITE_PROTECT: return Error::ReadOnly;
    default: return Error::Io;
    }
}
std::string narrow(const wchar_t *w) { return toUtf8(fs::path(w)); }
}  // namespace

Error AppendFile::create(const fs::path &p) {
    close();
    const HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return last();
    m_h = reinterpret_cast<std::intptr_t>(h);
    return Error::None;
}
Error AppendFile::openEnd(const fs::path &p) {
    close();
    const HANDLE h = CreateFileW(p.c_str(), FILE_APPEND_DATA | SYNCHRONIZE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return last();
    m_h = reinterpret_cast<std::intptr_t>(h);
    return Error::None;
}
Error AppendFile::append(std::string_view d) {
    while (!d.empty()) {
        DWORD n = 0;
        if (!WriteFile(handle(m_h), d.data(), DWORD(std::min<std::size_t>(d.size(), 1 << 26)), &n, nullptr)) return last();
        d.remove_prefix(n);
    }
    return Error::None;
}
Error AppendFile::flush() { return FlushFileBuffers(handle(m_h)) ? Error::None : last(); }
void AppendFile::close() { if (m_h != -1) CloseHandle(handle(m_h)); m_h = -1; }

Error LockFile::acquire(const fs::path &p, std::string &owner) {
    release();
    const HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE | DELETE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        Error e = last();
        // Скрытый файл от упавшей программы Windows не даёт перезаписать — тогда просто открываем
        if (e == Error::ReadOnly) {
            const DWORD a = GetFileAttributesW(p.c_str());
            if (a != INVALID_FILE_ATTRIBUTES && DeleteFileW(p.c_str())) return acquire(p, owner);
            if (a != INVALID_FILE_ATTRIBUTES && last() == Error::Busy) e = Error::Busy;
        }
        if (e == Error::Busy) {
            const HANDLE r = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
            char buf[512];
            DWORD n = 0;
            if (r != INVALID_HANDLE_VALUE) { if (ReadFile(r, buf, sizeof buf, &n, nullptr)) owner.assign(buf, n); CloseHandle(r); }
        }
        return e;
    }
    wchar_t pc[256]{}, user[256]{};
    DWORD a = 256, b = 256;
    GetComputerNameW(pc, &a);
    GetUserNameW(user, &b);
    const std::string me = narrow(pc) + ", " + narrow(user);
    DWORD n = 0;
    WriteFile(h, me.data(), DWORD(me.size()), &n, nullptr);
    m_h = reinterpret_cast<std::intptr_t>(h);
    return Error::None;
}
void LockFile::release() { if (m_h != -1) CloseHandle(handle(m_h)); m_h = -1; }

Error replaceFile(const fs::path &from, const fs::path &to) {
    // Антивирус и поиск Windows на мгновение берут только что записанный файл себе: это не отказ, надо чуть подождать
    for (int wait = 10;; wait *= 2) {
        if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return Error::None;
        const DWORD e = GetLastError(), a = GetFileAttributesW(to.c_str());
        const bool closed = a != INVALID_FILE_ATTRIBUTES && (a & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_DIRECTORY));
        if (wait > 160 || closed || (e != ERROR_ACCESS_DENIED && e != ERROR_SHARING_VIOLATION && e != ERROR_LOCK_VIOLATION)) { SetLastError(e); return last(); }
        Sleep(DWORD(wait));
    }
}

bool isCloudOrNetwork(const fs::path &p) {
    std::error_code ec;
    const fs::path full = fs::absolute(p, ec);
    const std::wstring root = full.root_path().wstring();
    if (root.starts_with(L"\\\\") || GetDriveTypeW(root.c_str()) == DRIVE_REMOTE) return true;
    for (const fs::path &part : full.parent_path()) {
        std::wstring s = part.wstring();
        std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return wchar_t(towlower(c)); });
        if (s.starts_with(L"onedrive") || s.starts_with(L"dropbox") || s == L"google drive" || s == L"googledrive" || s == L"мой диск" || s == L"my drive") return true;
    }
    return false;
}
#else
namespace {
Error last() {
    switch (errno) {
    case ENOENT: case ENOTDIR: return Error::NotFound;
    case ENOSPC: return Error::NoSpace;
    case EACCES: case EROFS: case EPERM: return Error::ReadOnly;
    default: return Error::Io;
    }
}
}  // namespace
Error AppendFile::create(const fs::path &p) { close(); m_h = ::open(p.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644); return m_h < 0 ? last() : Error::None; }
Error AppendFile::openEnd(const fs::path &p) { close(); m_h = ::open(p.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644); return m_h < 0 ? last() : Error::None; }
Error AppendFile::append(std::string_view d) {
    while (!d.empty()) { const auto n = ::write(int(m_h), d.data(), d.size()); if (n < 0) return last(); d.remove_prefix(std::size_t(n)); }
    return Error::None;
}
Error AppendFile::flush() { return ::fsync(int(m_h)) ? last() : Error::None; }
void AppendFile::close() { if (m_h != -1) ::close(int(m_h)); m_h = -1; }
Error LockFile::acquire(const fs::path &p, std::string &) {
    release();
    for (int i = 0; i < 100; ++i) {
        const int h = ::open(p.c_str(), O_WRONLY | O_CREAT, 0644);
        if (h < 0) return last();
        if (::flock(h, LOCK_EX | LOCK_NB)) { ::close(h); return Error::Busy; }
        // Прежний хозяин мог стереть файл, пока мы его открывали: тогда замок ни от чего не защищает
        struct stat a{}, b{};
        if (!::fstat(h, &a) && !::stat(p.c_str(), &b) && a.st_ino == b.st_ino && a.st_dev == b.st_dev) { m_h = h; m_path = p; return Error::None; }
        ::close(h);
    }
    return Error::Busy;
}
void LockFile::release() {
    if (m_h == -1) return;
    ::unlink(m_path.c_str());
    ::close(int(m_h));
    m_h = -1;
}
Error replaceFile(const fs::path &from, const fs::path &to) { return ::rename(from.c_str(), to.c_str()) ? last() : Error::None; }
bool isCloudOrNetwork(const fs::path &) { return false; }
#endif

Error readFile(const fs::path &p, std::string &out) {
    std::error_code ec;
    if (!fs::exists(p, ec)) return Error::NotFound;
    std::ifstream f(p, std::ios::binary);
#ifdef _WIN32
    for (int wait = 10; !f && wait <= 160 && fs::is_regular_file(p, ec); wait *= 2) { Sleep(DWORD(wait)); f.clear(); f.open(p, std::ios::binary); }     // занят на мгновение — как в replaceFile
#endif
    if (!f) return Error::Io;
    out.assign(std::istreambuf_iterator<char>(f), {});
    return f.bad() ? Error::Io : Error::None;
}

Error writeFile(const fs::path &p, std::string_view data) {
    fs::path t = p;
    t += ".tmp";
    AppendFile f;
    Error e = f.create(t);
    if (e == Error::None) e = f.append(data);
    if (e == Error::None) e = f.flush();
    f.close();
    if (e == Error::None) e = replaceFile(t, p);
    std::error_code ec;
    if (e != Error::None) fs::remove(t, ec);
    return e;
}

Error copyTree(const fs::path &from, const fs::path &to) {
    std::error_code ec;
    fs::create_directories(to, ec);
    if (ec) return Error::Io;
    for (fs::recursive_directory_iterator it(from, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path t = to / fs::relative(it->path(), from, ec);
        if (it->is_directory(ec)) { fs::create_directories(t, ec); continue; }
        std::error_code link;
        fs::create_hard_link(it->path(), t, link);
        if (link) fs::copy_file(it->path(), t, fs::copy_options::overwrite_existing, ec);
        if (ec) return ec == std::errc::no_space_on_device ? Error::NoSpace : Error::Io;
    }
    return ec ? Error::Io : Error::None;
}

namespace {
constexpr std::string_view kData = ":data/";       // двоеточием имя файла начинаться не может
std::mutex g_dataLock;
fs::path g_data;
}  // namespace
std::string dataName(std::string_view inside) { return std::string(kData) + std::string(inside); }
void setDataFolder(const fs::path &folder) { std::lock_guard g(g_dataLock); g_data = folder; }
fs::path realPath(std::string_view s) {
    if (!s.starts_with(kData)) return fromUtf8(s);
    std::lock_guard g(g_dataLock);
    return g_data / fromUtf8(s.substr(kData.size()));
}

std::string quickHash(std::string_view s) {
    std::uint64_t a = 0xcbf29ce484222325, b = 0x84222325cbf29ce4;
    for (const unsigned char c : s) { a = (a ^ c) * 0x100000001b3; b = (b ^ c) * 0x10000000233; b ^= b >> 29; }
    static constexpr char hex[] = "0123456789abcdef";
    std::string r;
    for (const std::uint64_t v : {a, b}) for (int i = 60; i >= 0; i -= 4) r += hex[v >> i & 15];
    return r;
}

std::string quickPrint(const fs::path &p) {
    std::error_code ec;
    const auto size = fs::file_size(p, ec);
    std::ifstream f(p, std::ios::binary);
    if (ec || !f) return {};
    constexpr std::uintmax_t kPart = 65536;
    std::string all = std::to_string(size) + ' ';
    for (const std::uintmax_t at : {std::uintmax_t(0), size / 2, size > kPart ? size - kPart : 0}) {
        std::string part(std::size_t(std::min(kPart, size - at)), 0);
        f.seekg(std::streamoff(at));
        f.read(part.data(), std::streamsize(part.size()));
        part.resize(std::size_t(f.gcount()));
        f.clear();
        all += part;
    }
    return quickHash(all);
}

}  // namespace core
