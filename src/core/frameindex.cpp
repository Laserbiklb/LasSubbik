#include "frameindex.h"
#include <algorithm>
#include <cstring>
#include <limits>

namespace core {
namespace {
constexpr std::int64_t kNone = std::numeric_limits<std::int64_t>::min();
constexpr char kMark[8] = {'L', 'S', '2', 'I', 'D', 'X', '0', '1'};
constexpr std::int64_t kMaxFrames = 50'000'000;   // больше полутора суток при 360 к/с — файл испорчен

std::uint64_t sum(std::string_view s) {           // FNV-1a: ловит оборванный и испорченный файл
    std::uint64_t h = 14695981039346656037ull;
    for (const char c : s) h = (h ^ std::uint8_t(c)) * 1099511628211ull;
    return h;
}
// Числа пишутся разностями по 7 бит: указатель часа видео — сотни килобайт
void put(std::string &s, std::int64_t v) {
    std::uint64_t u = (std::uint64_t(v) << 1) ^ std::uint64_t(v >> 63);
    for (; u >= 128; u >>= 7) s += char(u | 128);
    s += char(u);
}
struct In {
    std::string_view s;
    bool ok = true;
    std::int64_t get() {
        std::uint64_t u = 0;
        for (int shift = 0;; shift += 7) {
            if (s.empty() || shift > 63) { ok = false; return 0; }
            const auto c = std::uint8_t(s.front());
            s.remove_prefix(1);
            u |= std::uint64_t(c & 127) << shift;
            if (c < 128) break;
        }
        return std::int64_t(u >> 1) ^ -std::int64_t(u & 1);
    }
};
}  // namespace

std::int64_t scaled(std::int64_t a, std::int64_t b, std::int64_t c) {
    // Делим по частям: целое число c, затем остаток. Остаток меньше c, поэтому помещается при c × b < 2^63;
    // если нет — ещё раз по частям через b.
    const bool minus = a < 0;
    const std::uint64_t ua = minus ? 0 - std::uint64_t(a) : std::uint64_t(a), ub = std::uint64_t(b), uc = std::uint64_t(c);
    std::uint64_t r = ua / uc * ub, rest = ua % uc;
    if (!rest || rest <= std::numeric_limits<std::uint64_t>::max() / 2 / ub) r += (rest * ub + uc / 2) / uc;
    else {  // столбиком по битам
        std::uint64_t q = 0, m = 0;
        for (int i = 63; i >= 0; --i) {
            q <<= 1;
            m <<= 1;
            if (m >= uc) { m -= uc; ++q; }
            if (ub >> i & 1) { m += rest; if (m >= uc) { m -= uc; ++q; } }
        }
        r += q + (m >= uc - m ? 1 : 0);
    }
    return minus ? -std::int64_t(r) : std::int64_t(r);
}

FrameIndex FrameIndex::build(std::span<const Packet> packets, std::int64_t num, std::int64_t den, std::int64_t zero) {
    FrameIndex x;
    x.m_num = num;
    x.m_den = den;
    x.m_zero = zero;
    struct Item { std::int64_t pts; std::int32_t key; std::int64_t end; };
    std::vector<Item> all;
    all.reserve(packets.size());
    for (const Packet &p : packets) {
        if (p.key) x.m_keys.push_back({p.pts, p.dts});
        // Кадр показывается раньше своего опорного, а в файле стоит позже: ему нужен прошлый опорный
        int k = int(x.m_keys.size()) - 1;
        while (k >= 0 && x.m_keys[std::size_t(k)].pts > p.pts) --k;
        if (k < 0 || p.hidden) continue;          // до первого опорного кадра картинки нет
        all.push_back({p.pts, k, p.pts + std::max<std::int64_t>(p.duration, 0)});
    }
    std::stable_sort(all.begin(), all.end(), [](const Item &a, const Item &b) { return a.pts < b.pts; });
    all.erase(std::unique(all.begin(), all.end(), [](const Item &a, const Item &b) { return a.pts == b.pts; }), all.end());
    x.m_pts.reserve(all.size());
    x.m_key.reserve(all.size());
    for (const Item &i : all) { x.m_pts.push_back(i.pts); x.m_key.push_back(i.key); }
    if (!all.empty()) {
        x.m_end = all.back().end;
        // Длина последнего кадра неизвестна — как у предпоследнего
        if (x.m_end <= all.back().pts) x.m_end = all.back().pts + (all.size() > 1 ? all.back().pts - all[all.size() - 2].pts : 1);
    }
    return x;
}

std::int64_t FrameIndex::time(int i) const { return scaled(pts(i) - m_zero, m_num * kFlicks, m_den); }
std::int64_t FrameIndex::duration() const { return empty() ? 0 : scaled(m_end - m_zero, m_num * kFlicks, m_den); }

int FrameIndex::last(std::int64_t flicks, bool strict) const {
    if (empty()) return -1;
    // Файл хранит время с округлением до своей единицы (у MKV — до 1 мс), поэтому кадр на половину единицы
    // раньше срока уже виден. Иначе ролик 23,976 к/с в таком же проекте местами повторял бы кадры.
    // Единица крупнее (у AVI — целый кадр) — время в файле точное, запас не больше 1 мс.
    const std::int64_t half = std::min(scaled(1, m_num * kFlicks, m_den) / 2, kFlicks / 1000);
    int a = 0, b = size();
    while (a < b) {
        const int m = (a + b) / 2;
        const std::int64_t t = time(m) - half;
        if (strict ? t + 2 * half < flicks : t <= flicks) a = m + 1; else b = m;
    }
    return std::max(a - 1, 0);
}
int FrameIndex::at(std::int64_t flicks) const { return last(flicks, false); }
int FrameIndex::before(std::int64_t flicks) const { return last(flicks, true); }

int FrameIndex::find(std::int64_t p) const {
    const auto it = std::lower_bound(m_pts.begin(), m_pts.end(), p);
    return it != m_pts.end() && *it == p ? int(it - m_pts.begin()) : -1;
}

bool FrameIndex::variable() const {
    if (size() < 3) return false;
    std::int64_t lo = std::numeric_limits<std::int64_t>::max(), hi = 0;
    for (std::size_t i = 1; i < m_pts.size(); ++i) {
        lo = std::min(lo, m_pts[i] - m_pts[i - 1]);
        hi = std::max(hi, m_pts[i] - m_pts[i - 1]);
    }
    return hi - lo > 1 && hi * 10 > lo * 11;      // единица — округление самого файла
}

std::string FrameIndex::save() const {
    std::string s(kMark, sizeof kMark);
    for (const std::int64_t v : {m_num, m_den, m_zero, m_end, std::int64_t(m_pts.size()), std::int64_t(m_keys.size())}) put(s, v);
    std::int64_t a = 0, d = 0, k = 0;
    for (const std::int64_t v : m_pts) { const std::int64_t step = v - a; put(s, step - d); d = step; a = v; }
    for (const std::int32_t v : m_key) { put(s, v - k); k = v; }
    a = d = 0;
    for (const Key &v : m_keys) { put(s, v.pts - a); put(s, v.dts == kNone ? 1 : 0); if (v.dts != kNone) put(s, v.dts - d), d = v.dts; a = v.pts; }
    const std::uint64_t h = sum(s);
    for (int i = 0; i < 8; ++i) s += char(h >> (8 * i));
    return s;
}

bool FrameIndex::load(std::string_view data, FrameIndex &out) {
    if (data.size() < sizeof kMark + 8 || std::memcmp(data.data(), kMark, sizeof kMark)) return false;
    const std::string_view body = data.substr(0, data.size() - 8);
    std::uint64_t h = 0;
    for (int i = 0; i < 8; ++i) h |= std::uint64_t(std::uint8_t(data[body.size() + std::size_t(i)])) << (8 * i);
    if (h != sum(body)) return false;
    In in{body.substr(sizeof kMark)};
    FrameIndex x;
    x.m_num = in.get();
    x.m_den = in.get();
    x.m_zero = in.get();
    x.m_end = in.get();
    const std::int64_t n = in.get(), m = in.get();
    if (!in.ok || x.m_num <= 0 || x.m_den <= 0 || n < 0 || m < 0 || n > kMaxFrames || m > kMaxFrames || (n && !m)) return false;
    x.m_pts.resize(std::size_t(n));
    x.m_key.resize(std::size_t(n));
    x.m_keys.resize(std::size_t(m));
    std::int64_t a = 0, d = 0, k = 0;
    for (auto &v : x.m_pts) { d += in.get(); v = a += d; }
    for (auto &v : x.m_key) { k += in.get(); if (k < 0 || k >= m) return false; v = std::int32_t(k); }
    a = d = 0;
    for (Key &v : x.m_keys) { v.pts = a += in.get(); if (in.get()) v.dts = kNone; else v.dts = d += in.get(); }
    if (!in.ok || !in.s.empty()) return false;
    out = std::move(x);
    return true;
}

}  // namespace core
