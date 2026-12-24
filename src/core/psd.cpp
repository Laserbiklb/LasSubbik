#include "psd.h"
#include "inflate.h"
#include <algorithm>
#include <cstring>

namespace core {

// Числа — старшим байтом вперёд. Вышли за край — bad, и всё дальше — нули
class Psd::Reader {
public:
    Reader(const std::string &d, std::size_t at, std::size_t end) : m_d(d), m_at(at), m_end(std::min(end, d.size())) {}
    std::uint64_t u(int bytes) {
        if (!room(std::size_t(bytes))) return 0;
        std::uint64_t v = 0;
        for (int i = 0; i < bytes; ++i) v = v << 8 | static_cast<unsigned char>(m_d[m_at++]);
        return v;
    }
    int i16() { return std::int16_t(u(2)); }
    int i32() { return std::int32_t(u(4)); }
    std::string s(std::size_t n) { if (!room(n)) return {}; m_at += n; return m_d.substr(m_at - n, n); }
    void skip(std::uint64_t n) { if (n > m_end - m_at) bad = true; else m_at += std::size_t(n); }
    void to(std::size_t at) { if (at > m_end || at < m_at) bad = true; else m_at = at; }
    std::size_t at() const { return m_at; }
    std::size_t left() const { return m_end - m_at; }
    bool bad = false;

private:
    bool room(std::size_t n) { if (bad || n > m_end - m_at) bad = true; return !bad; }
    const std::string &m_d;
    std::size_t m_at, m_end;
};

namespace {
constexpr int kSide = 300000;                      // больше не бывает и у .psb
constexpr std::int64_t kPoints = 400'000'000;      // испорченный размер не должен съесть всю память
void utf8(std::string &s, std::uint32_t c) {
    if (c < 0x80) s += char(c);
    else if (c < 0x800) { s += char(0xc0 | c >> 6); s += char(0x80 | (c & 63)); }
    else if (c < 0x10000) { s += char(0xe0 | c >> 12); s += char(0x80 | (c >> 6 & 63)); s += char(0x80 | (c & 63)); }
    else { s += char(0xf0 | c >> 18); s += char(0x80 | (c >> 12 & 63)); s += char(0x80 | (c >> 6 & 63)); s += char(0x80 | (c & 63)); }
}
}  // namespace

Psd::Fail Psd::open(const fs::path &p) {
    std::string data;
    if (readFile(p, data) != Error::None) return Fail::NotFound;
    return read(std::move(data));
}

Psd::Fail Psd::read(std::string data) {
    *this = {};
    m_data = std::move(data);
    Reader r(m_data, 0, m_data.size());
    if (r.s(4) != "8BPS") return Fail::NotPsd;
    const auto version = r.u(2);
    if (version != 1 && version != 2) return Fail::NotPsd;
    m_big = version == 2;
    r.skip(6);
    m_channels = int(r.u(2));
    m_height = r.i32();
    m_width = r.i32();
    m_depth = int(r.u(2));
    m_mode = int(r.u(2));
    if (r.bad || m_width <= 0 || m_height <= 0 || m_width > kSide || m_height > kSide || m_channels < 1 || m_channels > 56 || std::int64_t(m_width) * m_height > kPoints) return Fail::Broken;
    if ((m_mode != 3 && m_mode != 1) || (m_depth != 8 && m_depth != 16)) return Fail::Unsupported;
    r.skip(r.u(4));                                // палитра
    r.skip(r.u(4));                                // настройки файла
    const std::uint64_t size = r.u(m_big ? 8 : 4);
    if (r.bad || size > r.left()) return Fail::Broken;
    const std::size_t end = r.at() + std::size_t(size);
    m_image = end;
    if (!size) return Fail::None;
    const std::uint64_t info = r.u(m_big ? 8 : 4);
    if (r.bad || r.at() > end || info > end - r.at()) return Fail::Broken;
    if (info) {
        const std::size_t to = r.at() + std::size_t(info);
        Reader list(m_data, r.at(), to);
        if (!records(list, to)) return Fail::Broken;
    } else if (end - r.at() >= 4) {                // 16 бит: слои лежат отдельным куском в конце
        r.skip(r.u(4));
        while (!r.bad && r.at() + 12 <= end) {
            const std::string mark = r.s(4), key = r.s(4);
            if (mark != "8BIM" && mark != "8B64") break;
            const bool wide = m_big && (key == "Lr16" || key == "Lr32" || key == "Layr" || key == "LMsk" || key == "Mt16" || key == "Mt32" || key == "Mtrn" || key == "Alph" || key == "FMsk" || key == "lnk2" || key == "FEid" || key == "FXid" || key == "PxSD");
            const std::uint64_t n = r.u(wide ? 8 : 4);
            if (r.bad || r.at() > end || n > end - r.at()) break;
            if (key == "Lr16" || key == "Layr") {
                const std::size_t to = r.at() + std::size_t(n);
                Reader list(m_data, r.at(), to);
                if (!records(list, to)) return Fail::Broken;
                break;
            }
            r.skip(std::min<std::uint64_t>((n + 3) / 4 * 4, end - r.at()));
        }
    }
    return Fail::None;
}

bool Psd::records(Reader &r, std::size_t end) {
    const int count = std::abs(r.i16());
    struct Raw { PsdLayer layer; Source source; int section = 0; };       // section: 1 и 2 — папка, 3 — её нижний край
    std::vector<Raw> all;
    for (int i = 0; i < count; ++i) {
        Raw x;
        PsdLayer &l = x.layer;
        l.top = r.i32();
        l.left = r.i32();
        const std::int64_t bottom = r.i32(), right = r.i32();
        const std::int64_t h = bottom - l.top, w = right - l.left;
        if (r.bad || w < 0 || h < 0 || w > kSide || h > kSide || w * h > kPoints) return false;
        l.width = int(w);
        l.height = int(h);
        const auto channels = r.u(2);
        if (channels > 56) return false;
        for (std::uint64_t k = 0; k < channels; ++k) { const int id = r.i16(); x.source.channels.push_back({id, 0, std::size_t(r.u(m_big ? 8 : 4))}); }
        if (r.s(4) != "8BIM") return false;
        l.blend = r.s(4);
        l.opacity = double(r.u(1)) / 255;
        l.clipped = r.u(1) != 0;
        l.hidden = r.u(1) & 2;
        r.skip(1);
        const std::uint64_t extra = r.u(4);
        if (r.bad || extra > r.left()) return false;
        const std::size_t to = r.at() + std::size_t(extra);
        if (const std::uint64_t n = r.u(4); n) {   // маска слоя
            const std::size_t after = r.at() + std::size_t(n);
            if (n >= 18) {
                Mask &m = x.source.mask;
                m.top = r.i32();
                m.left = r.i32();
                const std::int64_t b = r.i32(), q = r.i32();
                m.outside = std::uint8_t(r.u(1));
                m.on = !(r.u(1) & 2);
                if (b - m.top < 0 || q - m.left < 0 || b - m.top > kSide || q - m.left > kSide || (b - m.top) * (q - m.left) > kPoints) return false;
                m.height = int(b - m.top);
                m.width = int(q - m.left);
            }
            r.to(after);
        }
        r.skip(r.u(4));                            // пределы смешивания
        const std::size_t name = std::size_t(r.u(1));
        l.name = r.s(name);
        r.skip((4 - (name + 1) % 4) % 4);
        while (!r.bad && r.at() + 12 <= to) {
            const std::string mark = r.s(4), key = r.s(4);
            if (mark != "8BIM" && mark != "8B64") break;
            const std::uint64_t n = r.u(m_big && mark == "8B64" ? 8 : 4);
            const std::size_t from = r.at();
            if (n > to - from) return false;
            if (key == "luni") {                   // имя в Юникоде: обычное — в старой кодировке
                std::string s;
                std::uint32_t high = 0;
                for (std::uint64_t k = std::min<std::uint64_t>(r.u(4), n >= 4 ? (n - 4) / 2 : 0); k; --k) {
                    const auto c = std::uint32_t(r.u(2));
                    if (c >= 0xd800 && c < 0xdc00) { high = c; continue; }
                    if (c >= 0xdc00 && c < 0xe000) { if (high) utf8(s, 0x10000 + ((high - 0xd800) << 10) + (c - 0xdc00)); high = 0; continue; }
                    if (c) utf8(s, c);
                }
                if (!s.empty()) l.name = s;
            } else if (key == "lsct" || key == "lsdk") x.section = int(r.u(4));
            r.to(from + std::size_t(n));
        }
        if (r.bad) return false;
        r.to(to);
        all.push_back(std::move(x));
    }
    for (Raw &x : all)                             // данные каналов — подряд, в том же порядке
        for (Channel &c : x.source.channels) { c.at = r.at(); r.skip(c.size); if (r.bad || r.at() > end) return false; }

    // Папка идёт сверху вниз: сначала её заголовок, ниже — содержимое, в конце — край
    struct Group { double opacity; bool hidden; };
    std::vector<Group> open{{1, false}};
    std::vector<Group> of(all.size());
    for (std::size_t i = all.size(); i-- > 0;) {
        const Raw &x = all[i];
        if (x.section == 1 || x.section == 2) open.push_back({open.back().opacity * x.layer.opacity, open.back().hidden || x.layer.hidden});
        else if (x.section == 3) { if (open.size() > 1) open.pop_back(); }
        of[i] = open.back();
    }
    int base = -1;                                 // к какому слою обрезаются следующие
    for (std::size_t i = 0; i < all.size(); ++i) {
        Raw &x = all[i];
        if (x.section) { base = -1; continue; }
        const bool drawn = x.layer.width && x.layer.height && std::any_of(x.source.channels.begin(), x.source.channels.end(), [](const Channel &c) { return c.id >= 0; });
        if (!drawn) { if (!x.layer.clipped) base = -1; continue; }     // пустой или корректирующий
        x.layer.opacity *= of[i].opacity;
        x.layer.hidden = x.layer.hidden || of[i].hidden;
        if (x.layer.clipped) { x.source.base = base; x.layer.hidden = x.layer.hidden || (base >= 0 && m_layers[std::size_t(base)].hidden); }
        else base = int(m_layers.size());
        m_layers.push_back(std::move(x.layer));
        m_sources.push_back(std::move(x.source));
    }
    return true;
}

// Один канал → по байту на точку
bool Psd::plane(std::size_t at, std::size_t size, int w, int h, std::vector<std::uint8_t> &out) const {
    const std::size_t bytes = std::size_t(m_depth / 8), row = std::size_t(w) * bytes, need = row * std::size_t(h);
    out.assign(std::size_t(w) * std::size_t(h), 0);
    if (!need) return true;
    Reader r(m_data, at, at + size);
    const auto how = r.u(2);
    const auto *d = reinterpret_cast<const std::uint8_t *>(m_data.data());
    std::vector<std::uint8_t> v;
    if (r.bad) return false;
    if (how == 0) { if (r.left() < need) return false; v.assign(d + r.at(), d + r.at() + need); }
    else if (how == 1) {
        std::vector<std::size_t> rows(static_cast<std::size_t>(h));
        for (std::size_t &n : rows) n = std::size_t(r.u(m_big ? 4 : 2));
        if (r.bad) return false;
        v.reserve(need);
        std::size_t p = r.at();
        const std::size_t end = p + r.left();
        for (const std::size_t n : rows) {
            if (n > end - p) return false;
            const std::size_t stop = p + n, full = v.size() + row;
            while (p < stop && v.size() < full) {
                const int c = std::int8_t(d[p++]);
                if (c >= 0) { const std::size_t k = std::min<std::size_t>(std::size_t(c) + 1, full - v.size()); if (k > stop - p) return false; v.insert(v.end(), d + p, d + p + k); p += k; }
                else if (c != -128) { if (p >= stop) return false; v.insert(v.end(), std::min<std::size_t>(std::size_t(1 - c), full - v.size()), d[p++]); }
            }
            if (v.size() != full) return false;
            p = stop;
        }
    } else if (how == 2 || how == 3) {
        if (!inflate(d + r.at(), r.left(), v, need)) return false;
        if (how == 3)                              // каждая точка — разница с прошлой в строке
            for (int y = 0; y < h; ++y) {
                std::uint8_t *q = v.data() + std::size_t(y) * row;
                if (bytes == 1) for (std::size_t x = 1; x < row; ++x) q[x] = std::uint8_t(q[x] + q[x - 1]);
                else for (std::size_t x = 2; x + 1 < row; x += 2) { const unsigned s = (unsigned(q[x]) << 8 | q[x + 1]) + (unsigned(q[x - 2]) << 8 | q[x - 1]); q[x] = std::uint8_t(s >> 8); q[x + 1] = std::uint8_t(s); }
            }
    } else return false;
    if (bytes == 1) out = std::move(v);
    else for (std::size_t i = 0; i < out.size(); ++i) out[i] = std::uint8_t(((unsigned(v[i * 2]) << 8 | v[i * 2 + 1]) * 255u + 32767u) / 65535u);
    return true;
}

bool Psd::raw(int layer, std::vector<std::uint8_t> &rgba) const {
    const PsdLayer &l = m_layers[std::size_t(layer)];
    const Source &s = m_sources[std::size_t(layer)];
    const std::size_t points = std::size_t(l.width) * std::size_t(l.height);
    rgba.assign(points * 4, 0);
    for (std::size_t i = 0; i < points; ++i) rgba[i * 4 + 3] = 255;
    std::vector<std::uint8_t> v;
    for (const Channel &c : s.channels) {
        if (c.id < -1 || c.id > (m_mode == 1 ? 0 : 2)) continue;
        if (!plane(c.at, c.size, l.width, l.height, v)) return false;
        const std::size_t to = c.id < 0 ? 3 : std::size_t(c.id);
        for (std::size_t i = 0; i < points; ++i) rgba[i * 4 + to] = v[i];
        if (m_mode == 1 && !c.id) for (std::size_t i = 0; i < points; ++i) rgba[i * 4 + 1] = rgba[i * 4 + 2] = v[i];
    }
    if (!s.mask.on) return true;
    const auto c = std::find_if(s.channels.begin(), s.channels.end(), [](const Channel &x) { return x.id == -2; });
    if (c == s.channels.end()) return true;
    if (!plane(c->at, c->size, s.mask.width, s.mask.height, v)) return false;
    for (int y = 0; y < l.height; ++y)
        for (int x = 0; x < l.width; ++x) {
            const std::int64_t mx = std::int64_t(l.left) + x - s.mask.left, my = std::int64_t(l.top) + y - s.mask.top;
            const unsigned m = mx < 0 || my < 0 || mx >= s.mask.width || my >= s.mask.height ? s.mask.outside : v[std::size_t(my) * std::size_t(s.mask.width) + std::size_t(mx)];
            std::uint8_t &a = rgba[(std::size_t(y) * std::size_t(l.width) + std::size_t(x)) * 4 + 3];
            a = std::uint8_t((a * m + 127) / 255);
        }
    return true;
}

bool Psd::pixels(int layer, std::vector<std::uint8_t> &rgba) const {
    if (layer < 0 || layer >= int(m_layers.size()) || !raw(layer, rgba)) return false;
    const int under = m_sources[std::size_t(layer)].base;
    if (under < 0) return true;
    std::vector<std::uint8_t> shape;
    if (!raw(under, shape)) return false;
    const PsdLayer &l = m_layers[std::size_t(layer)], &b = m_layers[std::size_t(under)];
    for (int y = 0; y < l.height; ++y)
        for (int x = 0; x < l.width; ++x) {
            const std::int64_t bx = std::int64_t(l.left) + x - b.left, by = std::int64_t(l.top) + y - b.top;
            const unsigned m = bx < 0 || by < 0 || bx >= b.width || by >= b.height ? 0 : shape[(std::size_t(by) * std::size_t(b.width) + std::size_t(bx)) * 4 + 3];
            std::uint8_t &a = rgba[(std::size_t(y) * std::size_t(l.width) + std::size_t(x)) * 4 + 3];
            a = std::uint8_t((a * m + 127) / 255);
        }
    return true;
}

bool Psd::merged(std::vector<std::uint8_t> &rgba) const {
    // Все каналы одним куском: способ сжатия и длины строк — общие
    const std::size_t bytes = std::size_t(m_depth / 8), row = std::size_t(m_width) * bytes, points = std::size_t(m_width) * std::size_t(m_height);
    const int used = std::min(m_channels, m_mode == 1 ? 1 : 3);
    Reader r(m_data, m_image, m_data.size());
    const auto how = r.u(2);
    if (r.bad || how > 1) return false;
    std::vector<std::size_t> rows;
    if (how == 1) { if (std::size_t(m_channels) * std::size_t(m_height) * (m_big ? 4u : 2u) > r.left()) return false; rows.resize(std::size_t(m_channels) * std::size_t(m_height)); for (std::size_t &n : rows) n = std::size_t(r.u(m_big ? 4 : 2)); }
    else if (row * std::size_t(m_height) * std::size_t(used) > r.left()) return false;
    rgba.assign(points * 4, 255);
    const auto *d = reinterpret_cast<const std::uint8_t *>(m_data.data());
    std::size_t p = r.at();
    const std::size_t end = m_data.size();
    std::vector<std::uint8_t> line(row);
    for (int c = 0; c < used; ++c)
        for (int y = 0; y < m_height; ++y) {
            if (!how) { std::memcpy(line.data(), d + p, row); p += row; }
            else {
                const std::size_t n = rows[std::size_t(c) * std::size_t(m_height) + std::size_t(y)];
                if (n > end - p) return false;
                std::size_t at = 0, q = p;
                while (q < p + n && at < row) {
                    const int k = std::int8_t(d[q++]);
                    if (k >= 0) { const std::size_t m = std::min<std::size_t>(std::size_t(k) + 1, row - at); if (m > p + n - q) return false; std::memcpy(line.data() + at, d + q, m); q += m; at += m; }
                    else if (k != -128) { if (q >= p + n) return false; const std::size_t m = std::min<std::size_t>(std::size_t(1 - k), row - at); std::memset(line.data() + at, d[q++], m); at += m; }
                }
                if (at != row) return false;
                p += n;
            }
            for (int x = 0; x < m_width; ++x) {
                std::uint8_t *to = &rgba[(std::size_t(y) * std::size_t(m_width) + std::size_t(x)) * 4];
                const std::uint8_t v = line[std::size_t(x) * bytes];
                if (m_mode == 1) to[0] = to[1] = to[2] = v; else to[c] = v;
            }
        }
    return true;
}

}  // namespace core
