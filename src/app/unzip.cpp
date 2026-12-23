#include "unzip.h"
#include <algorithm>
#include <fstream>
#include <vector>
#include "third_party/zlib/zlib_crashpad.h"

using core::Error;

namespace {
std::uint32_t le(const char *p, int n) { std::uint32_t v = 0; for (int i = 0; i < n; ++i) v |= std::uint32_t(static_cast<unsigned char>(p[i])) << (8 * i); return v; }
struct Entry { std::uint32_t method, crc, packed, size, at; core::fs::path to; };

Error extract(std::ifstream &f, const Entry &e, std::stop_token stop, const std::function<void(std::uint64_t)> &step) {
    char h[30];
    f.clear();
    f.seekg(e.at);
    if (!f.read(h, 30) || le(h, 4) != 0x04034b50) return Error::Broken;
    f.seekg(std::streamoff(e.at) + 30 + le(h + 26, 2) + le(h + 28, 2));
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

Error unzip(const core::fs::path &zip, const std::function<core::fs::path(const std::string &)> &where, std::stop_token stop, const std::function<void(double)> &progress) {
    std::ifstream f(zip, std::ios::binary);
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
    const std::uint32_t count = le(&t[std::size_t(end) + 10], 2), length = le(&t[std::size_t(end) + 12], 4), start = le(&t[std::size_t(end) + 16], 4);
    if (std::int64_t(start) + length > size) return Error::Broken;
    std::vector<char> d(length);
    f.seekg(start);
    if (length && !f.read(d.data(), length)) return Error::Broken;
    std::vector<Entry> all;
    std::uint64_t total = 0, done = 0;
    for (std::size_t at = 0, i = 0; i < count; ++i) {
        if (at + 46 > d.size() || le(&d[at], 4) != 0x02014b50) return Error::Broken;
        const std::size_t n = le(&d[at + 28], 2), more = le(&d[at + 30], 2) + le(&d[at + 32], 2);
        if (at + 46 + n > d.size()) return Error::Broken;
        const std::string name(&d[at] + 46, n);
        const std::uint32_t method = le(&d[at + 10], 2);
        const core::fs::path to = name.ends_with('/') ? core::fs::path() : where(name);
        if (!to.empty()) {
            if (method != 0 && method != 8) return Error::Broken;
            all.push_back({method, le(&d[at + 16], 4), le(&d[at + 20], 4), le(&d[at + 24], 4), le(&d[at + 42], 4), to});
            total += all.back().packed;
        }
        at += 46 + n + more;
    }
    if (all.empty()) return Error::NotFound;
    for (const Entry &e : all) {
        const Error r = extract(f, e, stop, [&](std::uint64_t n) { done += n; if (progress && total) progress(double(done) / double(total)); });
        if (r != Error::None || stop.stop_requested()) return r;
    }
    return Error::None;
}
