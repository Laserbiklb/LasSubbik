#pragma once
// Файл Photoshop, собранный по описанию формата: для проверок
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace psdfile {
inline void put(std::string &s, std::uint64_t v, int n) { for (int i = n - 1; i >= 0; --i) s += char(v >> (8 * i) & 255); }
enum Way { Raw, Rle, Zip, Delta };
struct Doc { bool big = false; int depth = 8, mode = 3, w = 64, h = 40; };
struct Layer {
    std::string name = "слой";
    int left = 0, top = 0, w = 0, h = 0, opacity = 255, section = 0;
    bool hidden = false, clipped = false;
    Way way = Raw;
    int mask = -1;                                 // левая половина маски закрыта
};
inline unsigned value(int c, int x, int y) { return unsigned(c == 0 ? x * 3 + y : c == 1 ? 200 - x : c == 2 ? y * 5 : x < 4 ? 0 : 255) & 255; }

inline std::string packed(const Doc &d, Way way, int w, int h, const auto &at) {
    const int bytes = d.depth / 8;
    std::vector<std::string> rows;
    for (int y = 0; y < h; ++y) {
        std::string r;
        unsigned before = 0;
        for (int x = 0; x < w; ++x) {
            const unsigned v = at(x, y) * (bytes == 2 ? 257u : 1u);
            put(r, way == Delta ? v - before : v, bytes);
            before = v;
        }
        rows.push_back(r);
    }
    std::string s;
    put(s, unsigned(way), 2);
    if (way == Rle) {
        std::vector<std::string> out;
        for (const std::string &r : rows) {        // то повтором, то как есть
            std::string o;
            for (std::size_t i = 0; i < r.size();) {
                std::size_t n = 1;
                while (i + n < r.size() && n < 128 && r[i + n] == r[i]) ++n;
                if (n > 2) { o += char(1 - int(n)); o += r[i]; } else { n = std::min<std::size_t>(5, r.size() - i); o += char(n - 1); o += r.substr(i, n); }
                i += n;
            }
            out.push_back(o + (out.size() % 2 ? "" : std::string(1, char(-128))));
        }
        for (const std::string &o : out) put(s, o.size(), d.big ? 4 : 2);
        for (const std::string &o : out) s += o;
    } else if (way == Raw) for (const std::string &r : rows) s += r;
    else {                                         // zlib без сжатия: само сжатие проверяется отдельно
        std::string all;
        for (const std::string &r : rows) all += r;
        s += "\x78\x01";
        for (std::size_t i = 0; i < all.size() || !i; i += 65535) {
            const std::size_t n = std::min<std::size_t>(65535, all.size() - i);
            s += char(i + n >= all.size());
            for (const std::size_t v : {n, n ^ 0xffff}) { s += char(v & 255); s += char(v >> 8 & 255); }
            s += all.substr(i, n);
        }
        s += "0000";
    }
    return s;
}

inline std::string build(const Doc &d, const std::vector<Layer> &layers, bool merged = true) {
    std::string s = "8BPS";
    put(s, d.big ? 2 : 1, 2); s.append(6, '\0'); put(s, d.mode == 1 ? 1 : 3, 2); put(s, unsigned(d.h), 4); put(s, unsigned(d.w), 4); put(s, unsigned(d.depth), 2); put(s, unsigned(d.mode), 2);
    put(s, 0, 4); put(s, 6, 4); s += "всё";        // настройки пропускаются
    const int wide = d.big ? 8 : 4;
    std::string heads, data;
    for (const Layer &l : layers) {
        put(heads, unsigned(l.top), 4); put(heads, unsigned(l.left), 4); put(heads, unsigned(l.top + l.h), 4); put(heads, unsigned(l.left + l.w), 4);
        std::vector<int> ids{-1, 0, 1, 2};
        if (d.mode == 1) ids = {-1, 0};
        if (l.mask >= 0) ids.push_back(-2);
        put(heads, ids.size(), 2);
        for (const int id : ids) {
            const std::string c = id == -2 ? packed(d, l.way, l.w, l.h, [&](int x, int) { return x < l.w / 2 ? 0u : 255u; }) : packed(d, l.way, l.w, l.h, [&](int x, int y) { return value(id < 0 ? 3 : id, x, y); });
            put(heads, unsigned(id) & 0xffff, 2); put(heads, c.size(), wide);
            data += c;
        }
        heads += "8BIMnorm"; heads += char(l.opacity); heads += char(l.clipped); heads += char(l.hidden ? 2 : 0); heads += '\0';
        std::string extra;
        if (l.mask >= 0) { put(extra, 20, 4); put(extra, unsigned(l.top), 4); put(extra, unsigned(l.left), 4); put(extra, unsigned(l.top + l.h), 4); put(extra, unsigned(l.left + l.w), 4); extra += char(l.mask); extra.append(3, '\0'); } else put(extra, 0, 4);
        put(extra, 0, 4);
        extra += char(5); extra += "Layer"; extra.append(2, '\0');
        std::string name;                          // «слой» и смайлик: пара половинок
        std::vector<unsigned> units;
        for (std::size_t i = 0; i < l.name.size(); ++i) { const unsigned a = static_cast<unsigned char>(l.name[i]); if (a < 0x80) units.push_back(a); else if (a < 0xe0) { units.push_back((a & 31) << 6 | (static_cast<unsigned char>(l.name[i + 1]) & 63)); ++i; } else { units.push_back(0xd83d); units.push_back(0xde00); i += 3; } }
        put(name, units.size(), 4); for (const unsigned u : units) put(name, u, 2);
        name.append(name.size() % 4 ? 4 - name.size() % 4 : 0, '\0');
        extra += "8BIMluni"; put(extra, name.size(), 4); extra += name;
        if (l.section) { extra += "8BIMlsct"; put(extra, 4, 4); put(extra, unsigned(l.section), 4); }
        put(heads, extra.size(), 4); heads += extra;
    }
    std::string info;
    put(info, layers.size(), 2); info += heads + data;
    if (info.size() % 2) info += '\0';
    std::string part;
    if (layers.empty()) { put(part, 0, wide); put(part, 0, 4); }
    else if (d.depth == 16) { put(part, 0, wide); put(part, 0, 4); part += d.big ? "8B64Lr16" : "8BIMLr16"; put(part, info.size(), wide); part += info; }
    else { put(part, info.size(), wide); part += info; put(part, 0, 4); }
    put(s, part.size(), wide); s += part;
    if (merged) { put(s, 0, 2); for (int c = 0; c < (d.mode == 1 ? 1 : 3); ++c) for (int y = 0; y < d.h; ++y) for (int x = 0; x < d.w; ++x) put(s, value(c, x, y) * (d.depth == 16 ? 257u : 1u), d.depth / 8); }
    return s;
}
}  // namespace psdfile
