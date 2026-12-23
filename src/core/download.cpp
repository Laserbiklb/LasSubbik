#include "download.h"
#include "json.h"
#include "log.h"
#include "sha256.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace core {
namespace {

using Clock = std::chrono::steady_clock;

// Файл, в который пишут сразу в несколько мест
class WideFile {
public:
    ~WideFile() { close(); }
#ifdef _WIN32
    Error open(const fs::path &p) {
        m_h = CreateFileW(p.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        return m_h == INVALID_HANDLE_VALUE ? why() : Error::None;
    }
    Error write(std::uint64_t at, const char *d, std::size_t n) {
        while (n) {
            OVERLAPPED o{};
            o.Offset = DWORD(at);
            o.OffsetHigh = DWORD(at >> 32);
            DWORD w = 0;
            if (!WriteFile(m_h, d, DWORD(n), &w, &o)) return why();
            at += w; d += w; n -= w;
        }
        return Error::None;
    }
    Error flush() { return FlushFileBuffers(m_h) ? Error::None : why(); }
    void close() { if (m_h != INVALID_HANDLE_VALUE) CloseHandle(m_h); m_h = INVALID_HANDLE_VALUE; }

private:
    static Error why() {
        switch (GetLastError()) {
        case ERROR_DISK_FULL: case ERROR_HANDLE_DISK_FULL: return Error::NoSpace;
        case ERROR_SHARING_VIOLATION: return Error::Busy;
        default: return Error::Io;
        }
    }
    HANDLE m_h = INVALID_HANDLE_VALUE;
#else
    Error open(const fs::path &p) { m_h = ::open(p.c_str(), O_WRONLY | O_CREAT, 0644); return m_h < 0 ? Error::Io : Error::None; }
    Error write(std::uint64_t at, const char *d, std::size_t n) {
        while (n) {
            const auto w = ::pwrite(m_h, d, n, off_t(at));
            if (w < 0) return errno == ENOSPC ? Error::NoSpace : Error::Io;
            at += std::uint64_t(w); d += w; n -= std::size_t(w);
        }
        return Error::None;
    }
    Error flush() { return ::fsync(m_h) ? Error::Io : Error::None; }
    void close() { if (m_h != -1) ::close(m_h); m_h = -1; }

private:
    int m_h = -1;
#endif
};

struct Piece { std::uint64_t from = 0, to = 0, have = 0; bool taken = false; std::uint64_t left() const { return to - from - have; } };

fs::path with(const fs::path &p, const char *tail) { fs::path r = p; r += tail; return r; }

// «имя.part.json»: чей это файл и что в нём уже есть
bool loadPieces(const fs::path &target, const RemoteFile *f, std::vector<Piece> &out) {
    std::string s;
    Json j;
    std::error_code ec;
    out.clear();
    if (!fs::exists(with(target, ".part"), ec) || readFile(with(target, ".part.json"), s) != Error::None || !Json::parse(s, j)) return false;
    if (f && (j["sha256"].toString() != f->sha256 || std::uint64_t(j["size"].toInt()) != f->size)) return false;
    std::uint64_t at = 0;
    for (const Json &p : j["pieces"].array()) {
        Piece x{at, std::uint64_t(p[ "to"].toInt()), std::uint64_t(p["have"].toInt())};
        if (x.to <= x.from || x.have > x.to - x.from) return false;
        at = x.to;
        out.push_back(x);
    }
    return !out.empty() && at == std::uint64_t(j["size"].toInt());
}

std::string dumpPieces(const RemoteFile &f, const std::vector<Piece> &pieces) {
    Json::Array a;
    for (const Piece &p : pieces) a.push_back(Json::Object{{"to", std::int64_t(p.to)}, {"have", std::int64_t(p.have)}});
    return Json(Json::Object{{"sha256", f.sha256}, {"size", std::int64_t(f.size)}, {"pieces", std::move(a)}}).dump();
}

class Job {
public:
    Job(Http &http, const RemoteFile &f, const fs::path &target, const FetchOptions &o, std::stop_token stop, const std::function<void(std::uint64_t, bool)> &progress)
        : m_http(http), m_f(f), m_target(target), m_o(o), m_stop(std::move(stop)), m_progress(progress) {}

    FetchResult run() {
        std::error_code ec;
        fs::create_directories(m_target.parent_path(), ec);
        if (!loadPieces(m_target, &m_f, m_pieces)) { dropPart(m_target); split(); }
        for (const Piece &p : m_pieces) m_have += p.have;
        const std::uint64_t rest = m_f.size - m_have, need = rest + m_o.reserve;
        const std::uint64_t free = m_o.freeSpace ? m_o.freeSpace(m_target) : freeSpace(m_target);
        if (free < need) return {Fetch::NoSpace, 0, need, free};
        if (const Error e = m_file.open(with(m_target, ".part")); e != Error::None) return disk(e);
        report();
        for (std::size_t i = 0; m_have < m_f.size && i < m_f.urls.size(); ++i) {
            const Source r = from(m_f.urls[i]);
            save(true);
            if (m_stop.stop_requested()) return {Fetch::Stopped};
            if (m_disk != Error::None) return disk(m_disk);
            core::note("download.source", {{"n", int(i)}, {"code", r.code}, {"mb", std::int64_t(m_have >> 20)}});
            // Последнюю причину называем точнее: отказ сервера важнее, чем обрыв у запасного адреса
            if (r.code) m_code = r.code;
        }
        if (m_have < m_f.size) return m_code ? FetchResult{Fetch::Refused, m_code} : FetchResult{Fetch::Offline};
        m_file.close();
        return check();
    }

private:
    struct Source { int code = 0; };

    void split() {
        m_pieces.clear();
        m_have = 0;
        std::uint64_t n = m_o.piece ? m_o.piece : std::clamp<std::uint64_t>(m_f.size / 16, 4ull << 20, 32ull << 20);
        if (m_whole) n = m_f.size;
        for (std::uint64_t at = 0; at < m_f.size; at += n) m_pieces.push_back({at, std::min(at + n, m_f.size)});
    }

    // Качать с одного адреса, пока он отвечает
    Source from(const std::string &url) {
        m_dead = false;
        m_refused = 0;
        {
            std::vector<std::jthread> t;
            for (int i = 0; i < (m_whole ? 1 : std::max(m_o.threads, 1)); ++i) t.emplace_back([this, &url] { worker(url); });
        }
        if (m_noRange.exchange(false) && !m_whole) {
            // Сервер не умеет отдавать кусками — один поток с начала
            m_whole = true;
            { std::lock_guard l(m_mutex); split(); }
            save(true);
            return from(url);
        }
        return {m_refused};
    }

    void worker(const std::string &url) {
        std::size_t fails = 0;
        std::uint64_t seen = m_have;
        for (;;) {
            Piece *p = take();
            if (!p) return;
            const std::uint64_t from = p->from + p->have, before = p->have;
            bool other = false, whole = false;
            std::uint64_t skip = 0;
            const Http::Reply r = m_http.get(url, from, p->to, [&](const Http::Reply &h) {
                if (h.total && h.total != m_f.size) { other = true; return false; }   // по этому адресу другой файл
                if (h.code == 200 && (from || p->to != m_f.size)) {
                    if (!m_whole) { whole = true; return false; }
                    skip = from;
                }
                return h.code == 200 || h.code == 206;
            }, [&](const char *d, std::size_t n) {
                if (skip) { const auto k = std::min<std::uint64_t>(skip, n); skip -= k; d += k; n -= std::size_t(k); if (!n) return true; }
                std::uint64_t at;
                { std::lock_guard l(m_mutex); at = p->from + p->have; n = std::size_t(std::min<std::uint64_t>(n, p->left())); }
                if (const Error e = m_file.write(at, d, n); e != Error::None) { std::lock_guard l(m_mutex); m_disk = e; m_dead = true; return false; }
                { std::lock_guard l(m_mutex); p->have += n; m_have += n; }
                report();
                save(false);
                std::lock_guard l(m_mutex);
                return p->left() > 0 && !m_dead;
            }, m_stop);
            bool done;
            { std::lock_guard l(m_mutex); p->taken = false; done = !p->left(); if (p->have > before) fails = 0; }
            if (m_stop.stop_requested() || m_dead) { m_wake.notify_all(); return; }
            if (whole) { m_noRange = true; m_dead = true; m_wake.notify_all(); return; }
            if (done) { m_wake.notify_all(); continue; }
            const bool refuse = other || (r.code >= 400 && r.code < 500 && r.code != 408 && r.code != 429);
            if (refuse) { m_refused = other ? 200 : r.code; m_dead = true; m_wake.notify_all(); return; }
            // Кто-то другой качает — связь есть, счёт неудач сначала
            if (m_have != seen) { seen = m_have; fails = 0; }
            if (fails >= m_o.waits.size()) { if (r.code >= 400) m_refused = r.code; m_wake.notify_all(); return; }
            std::unique_lock l(m_mutex);
            m_wake.wait_for(l, m_stop, std::chrono::milliseconds(m_o.waits[fails++]), [this] { return m_dead.load(); });
            if (m_stop.stop_requested() || m_dead) return;
        }
    }

    Piece *take() {
        std::lock_guard l(m_mutex);
        for (Piece &p : m_pieces) if (!p.taken && p.left()) { p.taken = true; return &p; }
        return nullptr;
    }

    void report() { if (m_progress) m_progress(m_have, false); }

    // Сначала данные на диск, потом запись о них: после отключения света запись не обещает лишнего
    void save(bool now) {
        std::unique_lock one(m_saving, std::try_to_lock);
        if (!one) { if (!now) return; one.lock(); }
        if (!now && Clock::now() - m_saved < std::chrono::seconds(3)) return;
        std::string s;
        { std::lock_guard l(m_mutex); s = dumpPieces(m_f, m_pieces); }
        if (m_file.flush() == Error::None) writeFile(with(m_target, ".part.json"), s);
        m_saved = Clock::now();
    }

    FetchResult check() {
        const fs::path part = with(m_target, ".part");
        std::uint64_t done = 0;
        std::string sum;
        const Error e = sha256File(part, sum, [&](std::uint64_t n) { done += n; if (m_progress) m_progress(done, true); return !m_stop.stop_requested(); });
        if (e != Error::None) return disk(e);
        if (m_stop.stop_requested()) return {Fetch::Stopped};
        if (sum != m_f.sha256) {
            core::warn("download.sum", {{"mb", std::int64_t(m_f.size >> 20)}});
            dropPart(m_target);
            return {Fetch::BadSum};
        }
        if (const Error r = replaceFile(part, m_target); r != Error::None) return disk(r);
        std::error_code ec;
        fs::remove(with(m_target, ".part.json"), ec);
        return {Fetch::Done};
    }

    FetchResult disk(Error e) {
        if (e != Error::NoSpace) return {Fetch::Disk};
        return {Fetch::NoSpace, 0, m_f.size - m_have + m_o.reserve, m_o.freeSpace ? m_o.freeSpace(m_target) : freeSpace(m_target)};
    }

    Http &m_http;
    const RemoteFile &m_f;
    const fs::path m_target;
    const FetchOptions &m_o;
    std::stop_token m_stop;
    const std::function<void(std::uint64_t, bool)> &m_progress;
    WideFile m_file;
    std::mutex m_mutex, m_saving;
    std::condition_variable_any m_wake;
    std::vector<Piece> m_pieces;
    std::atomic<std::uint64_t> m_have{0};
    std::atomic<bool> m_dead{false}, m_noRange{false};
    std::atomic<int> m_refused{0};
    Error m_disk = Error::None;
    int m_code = 0;
    bool m_whole = false;
    Clock::time_point m_saved = Clock::now();
};

}  // namespace

std::uint64_t freeSpace(const fs::path &p) {
    std::error_code ec;
    fs::path d = fs::absolute(p, ec);
    while (!fs::is_directory(d, ec) && d.has_relative_path()) d = d.parent_path();
    const auto s = fs::space(d, ec);
    return ec ? 0 : s.available;
}

std::uint64_t partSize(const fs::path &target) {
    std::vector<Piece> p;
    std::uint64_t n = 0;
    if (loadPieces(target, nullptr, p)) for (const Piece &x : p) n += x.have;
    return n;
}

void dropPart(const fs::path &target) {
    std::error_code ec;
    fs::remove(with(target, ".part"), ec);
    fs::remove(with(target, ".part.json"), ec);
}

FetchResult fetchFile(Http &http, const RemoteFile &file, const fs::path &target, const FetchOptions &o, std::stop_token stop, const std::function<void(std::uint64_t, bool)> &progress) {
    FetchResult r = Job(http, file, target, o, stop, progress).run();
    if (r.what != Fetch::BadSum) return r;
    // Сумма не сошлась — ещё раз, начиная со следующего адреса
    RemoteFile again = file;
    if (again.urls.size() > 1) std::rotate(again.urls.begin(), again.urls.begin() + 1, again.urls.end());
    return Job(http, again, target, o, stop, progress).run();
}

}  // namespace core
