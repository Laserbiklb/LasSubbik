#include "unzip.h"
#include "download.h"
#include "filetools.h"
#include <algorithm>
#include <fstream>
#include <vector>
#include "third_party/zlib/zlib_crashpad.h"

using core::Error;

namespace {
std::uint64_t le(const char *p, int n) { std::uint64_t v = 0; for (int i = 0; i < n; ++i) v |= std::uint64_t(static_cast<unsigned char>(p[i])) << (8 * i); return v; }
struct Entry { std::uint64_t method, crc, packed, size, at; core::fs::path to; };

Error extract(std::ifstream &f, const Entry &e, std::stop_token stop, const std::function<void(std::uint64_t)> &step) {
    char h[30];
    f.clear();
    f.seekg(std::streamoff(e.at));
    if (!f.read(h, 30) || le(h, 4) != 0x04034b50) return Error::Broken;
    f.seekg(std::streamoff(e.at + 30 + le(h + 26, 2) + le(h + 28, 2)));
    core::fs::path temp = e.to;
    temp += ".tmp";
    std::error_code ec;
    core::fs::create_directories(e.to.parent_path(), ec);
    core::AppendFile out;
    if (const Error r = out.create(temp); r != Error::None) return r;
    std::vector<char> in(1 << 18), buf(1 << 20);
    z_stream z{};
    if (e.method == 8 && inflateInit2(&z, -MAX_WBITS) != Z_OK) return Error::Io;
    std::uint64_t left = e.packed, wrote = 0;
    uLong crc = crc32(0, nullptr, 0);
    Error r = Error::None;
    const auto put = [&](const char *d, std::size_t n) {
        wrote += n;
        if (wrote > e.size) { r = Error::Broken; return; }
        crc = crc32(crc, reinterpret_cast<const Bytef *>(d), uInt(n));
        r = out.append({d, n});
    };
    bool end = false;
    while (left && !end && r == Error::None && !stop.stop_requested()) {
        const auto n = std::min<std::uint64_t>(left, in.size());
        if (!f.read(in.data(), std::streamsize(n))) { r = Error::Broken; break; }
        left -= n;
        if (e.method == 0) put(in.data(), std::size_t(n));
        else {
            z.next_in = reinterpret_cast<Bytef *>(in.data());
            z.avail_in = uInt(n);
            do {
                z.next_out = reinterpret_cast<Bytef *>(buf.data());
                z.avail_out = uInt(buf.size());
                const int k = inflate(&z, Z_NO_FLUSH);
                if (k != Z_OK && k != Z_STREAM_END && k != Z_BUF_ERROR) { r = Error::Broken; break; }
                put(buf.data(), buf.size() - z.avail_out);
                end = k == Z_STREAM_END;
            } while (r == Error::None && !end && (z.avail_in || !z.avail_out));
        }
        step(n);
    }
    if (e.method == 8) inflateEnd(&z);
    if (r == Error::None && !stop.stop_requested() && (wrote != e.size || crc != e.crc)) r = Error::Broken;
    if (r == Error::None) r = out.flush();
    out.close();
    if (r == Error::None && !stop.stop_requested()) r = core::replaceFile(temp, e.to);
    core::fs::remove(temp, ec);
    return r;
}
}  // namespace

// Список файлов архива: для каждого спрашивается, куда его положить
static Error listed(std::ifstream &f, const core::fs::path &zip, const std::function<core::fs::path(const std::string &, std::uint64_t size)> &where, std::vector<Entry> &all) {
    f.open(zip, std::ios::binary);
    if (!f) return Error::NotFound;
    f.seekg(0, std::ios::end);
    const std::int64_t size = f.tellg(), tail = std::min<std::int64_t>(size, 65557);
    if (tail < 22) return Error::Broken;
    std::vector<char> t(static_cast<std::size_t>(tail));
    f.seekg(size - tail);
    f.read(t.data(), tail);
    std::int64_t end = -1;
    for (std::int64_t i = tail - 22; i >= 0; --i) if (le(&t[std::size_t(i)], 4) == 0x06054b50) { end = i; break; }
    if (!f || end < 0) return Error::Broken;
    std::uint64_t count = le(&t[std::size_t(end) + 10], 2), length = le(&t[std::size_t(end) + 12], 4), start = le(&t[std::size_t(end) + 16], 4);
    if (end >= 20 && le(&t[std::size_t(end) - 20], 4) == 0x07064b50) {     // ZIP64: настоящие числа — в отдельной записи
        const std::uint64_t at = le(&t[std::size_t(end) - 12], 8);
        char h[56];
        if (at > std::uint64_t(size) || std::uint64_t(size) - at < 56) return Error::Broken;
        f.seekg(std::streamoff(at));
        if (!f.read(h, 56) || le(h, 4) != 0x06064b50) return Error::Broken;
        count = le(h + 32, 8);
        length = le(h + 40, 8);
        start = le(h + 48, 8);
    }
    if (start > std::uint64_t(size) || length > std::uint64_t(size) - start || length > (1u << 30)) return Error::Broken;
    std::vector<char> d(static_cast<std::size_t>(length));
    f.seekg(std::streamoff(start));
    if (length && !f.read(d.data(), std::streamsize(length))) return Error::Broken;
    std::size_t at = 0;
    for (std::uint64_t i = 0; i < count; ++i) {
        if (at + 46 > d.size() || le(&d[at], 4) != 0x02014b50) return Error::Broken;
        const std::size_t n = std::size_t(le(&d[at + 28], 2)), extra = std::size_t(le(&d[at + 30], 2)), more = extra + std::size_t(le(&d[at + 32], 2));
        if (at + 46 + n + extra > d.size()) return Error::Broken;
        const std::string name(&d[at] + 46, n);
        const std::uint64_t method = le(&d[at + 10], 2);
        if (!name.ends_with('/')) {
            Entry e{method, le(&d[at + 16], 4), le(&d[at + 20], 4), le(&d[at + 24], 4), le(&d[at + 42], 4), {}};
            for (std::size_t x = at + 46 + n, bound = x + extra; x + 4 <= bound;) {      // не поместилось в 4 байта — по порядку здесь
                const std::size_t id = std::size_t(le(&d[x], 2)), last = x + 4 + std::size_t(le(&d[x + 2], 2));
                if (last > bound) break;
                if (std::size_t q = x + 4; id == 1)
                    for (std::uint64_t *v : {&e.size, &e.packed, &e.at}) if (*v == 0xffffffff) { if (q + 8 > last) return Error::Broken; *v = le(&d[q], 8); q += 8; }
                x = last;
            }
            if (e.at > std::uint64_t(size) || e.packed > std::uint64_t(size) - e.at) return Error::Broken;
            e.to = where(name, e.size);
            if (!e.to.empty()) {
                if (method != 0 && method != 8) return Error::Broken;
                all.push_back(std::move(e));
            }
        }
        at += 46 + n + more;
    }
    return Error::None;
}

Error unzip(const core::fs::path &zip, const std::function<core::fs::path(const std::string &)> &where, std::stop_token stop, const std::function<void(double)> &progress) {
    std::ifstream f;
    std::vector<Entry> all;
    if (const Error e = listed(f, zip, [&](const std::string &n, std::uint64_t) { return where(n); }, all); e != Error::None) return e;
    std::uint64_t total = 0, done = 0;
    for (const Entry &e : all) total += e.packed;
    if (all.empty()) return Error::NotFound;
    for (const Entry &e : all) {
        const Error r = extract(f, e, stop, [&](std::uint64_t n) { done += n; if (progress && total) progress(double(done) / double(total)); });
        if (r != Error::None || stop.stop_requested()) return r;
    }
    return Error::None;
}

Unpacked unpackProject(const core::fs::path &zip, std::stop_token stop, const std::function<void(double)> &progress, const std::function<std::uint64_t(const core::fs::path &)> &space) {
    Unpacked r;
    std::string project;
    bool safe = true;
    {
        std::ifstream f;
        std::vector<Entry> none;
        r.error = listed(f, zip, [&](const std::string &n, std::uint64_t size) {
            safe = safe && core::safeName(n);
            r.need += size;
            if (n.ends_with(".lsub") && n.find('/') == std::string::npos && project.empty()) project = n;
            return core::fs::path();
        }, none);
    }
    if (r.error != Error::None) return r;
    if (!safe) { r.error = Error::Broken; return r; }
    if (project.empty()) { r.error = Error::NotProject; return r; }
    const core::fs::path home = zip.parent_path();
    if ((space ? space(home) : core::freeSpace(home)) < r.need + 50'000'000) { r.error = Error::NoSpace; return r; }
    std::error_code ec;
    core::fs::path to = home / zip.stem();
    // Папка заводится здесь же: чужая с таким именем не тронута
    for (int i = 2; !core::fs::create_directory(to, ec); ++i) {
        if (ec && !core::fs::exists(to)) { r.error = ec == std::errc::permission_denied ? Error::ReadOnly : Error::Io; return r; }
        to = home / (zip.stem().wstring() + L" (" + std::to_wstring(i) + L")");
    }
    r.error = unzip(zip, [&](const std::string &n) { return to / core::fromUtf8(n); }, stop, progress);
    if (r.error == Error::None && stop.stop_requested()) r.error = Error::Io;
    if (r.error != Error::None) core::fs::remove_all(to, ec); else r.project = to / core::fromUtf8(project);
    return r;
}
