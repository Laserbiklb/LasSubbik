#include "reading.h"
#include <algorithm>
#include <cmath>

namespace core {

Dots cut(const Dots &s, Cell c) {
    c = {std::clamp(c.x0, 0, s.w), std::clamp(c.y0, 0, s.h), std::clamp(c.x1, 0, s.w), std::clamp(c.y1, 0, s.h)};
    Dots r;
    if (c.w() <= 0 || c.h() <= 0) return r;
    r.w = c.w();
    r.h = c.h();
    r.rgb.resize(std::size_t(r.w) * std::size_t(r.h) * 3);
    for (int y = 0; y < r.h; ++y) std::copy_n(s.rgb.begin() + (std::ptrdiff_t(c.y0 + y) * s.w + c.x0) * 3, std::ptrdiff_t(r.w) * 3, r.rgb.begin() + std::ptrdiff_t(y) * r.w * 3);
    return r;
}

namespace {
// Доли соседних точек вдоль одной стороны: при уменьшении усредняет, при увеличении — плавно между двумя
struct Mix { int from = 0; std::vector<float> part; };
std::vector<Mix> mixes(int was, int now) {
    std::vector<Mix> r(static_cast<std::size_t>(now));
    const double k = double(was) / now, reach = std::max(1., k);
    for (int i = 0; i < now; ++i) {
        const double c = (i + .5) * k;
        Mix &m = r[std::size_t(i)];
        m.from = std::max(0, int(std::floor(c - reach)));
        const int to = std::min(was, int(std::ceil(c + reach)));
        double sum = 0;
        for (int x = m.from; x < to; ++x) { const double v = std::max(0., 1 - std::abs(x + .5 - c) / reach); m.part.push_back(float(v)); sum += v; }
        for (float &v : m.part) v = float(v / sum);
    }
    return r;
}
}  // namespace

Dots resized(const Dots &s, int w, int h) {
    if (s.w <= 0 || s.h <= 0 || w <= 0 || h <= 0) return {};
    if (w == s.w && h == s.h) return s;
    const auto xs = mixes(s.w, w), ys = mixes(s.h, h);
    std::vector<float> wide(std::size_t(w) * std::size_t(s.h) * 3);
    for (int y = 0; y < s.h; ++y) for (int x = 0; x < w; ++x) {
        const Mix &m = xs[std::size_t(x)];
        const std::uint8_t *in = s.rgb.data() + (std::size_t(y) * std::size_t(s.w) + std::size_t(m.from)) * 3;
        float *out = wide.data() + (std::size_t(y) * std::size_t(w) + std::size_t(x)) * 3;
        for (const float p : m.part) { for (int c = 0; c < 3; ++c) out[c] += p * float(in[c]); in += 3; }
    }
    Dots r{w, h, std::vector<std::uint8_t>(std::size_t(w) * std::size_t(h) * 3)};
    std::vector<float> row(std::size_t(w) * 3);
    for (int y = 0; y < h; ++y) {
        const Mix &m = ys[std::size_t(y)];
        std::fill(row.begin(), row.end(), 0.f);
        for (std::size_t k = 0; k < m.part.size(); ++k) {
            const float *in = wide.data() + (std::size_t(m.from) + k) * row.size();
            for (std::size_t x = 0; x < row.size(); ++x) row[x] += m.part[k] * in[x];
        }
        for (std::size_t x = 0; x < row.size(); ++x) r.rgb[std::size_t(y) * row.size() + x] = std::uint8_t(std::clamp(row[x] + .5f, 0.f, 255.f));
    }
    return r;
}

std::vector<float> forFinding(const Dots &s, int &wide, int &high) {
    wide = (s.w + 31) / 32 * 32;
    high = (s.h + 31) / 32 * 32;
    constexpr float mean[3] = {.485f, .456f, .406f}, spread[3] = {.229f, .224f, .225f};
    const std::size_t all = std::size_t(wide) * std::size_t(high);
    std::vector<float> r(all * 3);
    for (int c = 0; c < 3; ++c) for (int y = 0; y < s.h; ++y) {
        const std::uint8_t *in = s.rgb.data() + std::size_t(y) * std::size_t(s.w) * 3 + (2 - c);
        float *out = r.data() + all * std::size_t(c) + std::size_t(y) * std::size_t(wide);
        for (int x = 0; x < s.w; ++x) out[x] = (float(in[x * 3]) / 255.f - mean[c]) / spread[c];
    }
    return r;
}

std::vector<Cell> linesIn(const float *chance, int wide, int w, int h) {
    constexpr float kText = .2f, kSure = .45f;     // из настроек модели
    constexpr double kUp = .45, kSide = .7;        // запас от высоты: так читается точнее всего
    struct Spot { Cell at; double sum = 0; int n = 0; };
    std::vector<Spot> spots;
    std::vector<char> seen(std::size_t(w) * std::size_t(h));
    std::vector<int> walk;
    for (int i = 0; i < w * h; ++i) {              // связные пятна
        if (seen[std::size_t(i)] || chance[(i / w) * wide + i % w] <= kText) continue;
        Spot p;
        p.at = {w, h, 0, 0};
        seen[std::size_t(i)] = 1;
        walk.assign(1, i);
        while (!walk.empty()) {
            const int at = walk.back(), x = at % w, y = at / w;
            walk.pop_back();
            p.sum += double(chance[y * wide + x]);
            ++p.n;
            p.at = {std::min(p.at.x0, x), std::min(p.at.y0, y), std::max(p.at.x1, x + 1), std::max(p.at.y1, y + 1)};
            for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
                const int nx = x + dx, ny = y + dy;
                if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                char &s = seen[std::size_t(ny) * std::size_t(w) + std::size_t(nx)];
                if (s || chance[ny * wide + nx] <= kText) continue;
                s = 1;
                walk.push_back(ny * w + nx);
            }
        }
        if (p.at.w() >= 3 && p.at.h() >= 3 && p.sum / p.n >= kSure) spots.push_back(p);
    }
    // Нейросеть отмечает строку уже, чем она есть
    std::vector<Cell> r;
    for (const Spot &p : spots) {
        const int up = int(p.at.h() * kUp) + 2, side = int(p.at.h() * kSide) + 2;
        r.push_back({std::max(0, p.at.x0 - side), std::max(0, p.at.y0 - up), std::min(w, p.at.x1 + side), std::min(h, p.at.y1 + up)});
    }
    // Слова одной строки, разошедшиеся на пробел, — вместе
    for (bool again = true; again;) {
        again = false;
        for (std::size_t a = 0; a < r.size() && !again; ++a) for (std::size_t b = a + 1; b < r.size(); ++b) {
            const Cell &p = r[a], &q = r[b];
            const int small = std::min(p.h(), q.h()), big = std::max(p.h(), q.h());
            if (std::min(p.y1, q.y1) - std::max(p.y0, q.y0) < small * .6 || big > small * 1.6) continue;
            if (std::max(p.x0, q.x0) - std::min(p.x1, q.x1) > small * .5) continue;
            r[a] = {std::min(p.x0, q.x0), std::min(p.y0, q.y0), std::max(p.x1, q.x1), std::max(p.y1, q.y1)};
            r.erase(r.begin() + std::ptrdiff_t(b));
            again = true;
            break;
        }
    }
    std::sort(r.begin(), r.end(), [](const Cell &a, const Cell &b) { return a.y0 != b.y0 ? a.y0 < b.y0 : a.x0 < b.x0; });
    return r;
}

std::vector<float> forReading(const Dots &line, int &wide) {
    wide = std::clamp(int(std::lround(double(line.w) * kLineHigh / std::max(1, line.h))), 16, 1600);
    const Dots s = resized(line, wide, kLineHigh);
    const std::size_t all = std::size_t(wide) * kLineHigh;
    std::vector<float> r(all * 3);
    for (std::size_t c = 0; c < 3; ++c) for (std::size_t i = 0; i < all && !s.rgb.empty(); ++i) r[all * c + i] = float(s.rgb[i * 3 + 2 - c]) / 127.5f - 1.f;
    return r;
}

Letters Letters::parse(std::string_view s) {
    Letters r;
    const std::size_t at = s.find("character_dict:");
    if (at == s.npos) return r;
    for (std::size_t i = s.find('\n', at); i != s.npos && i + 1 < s.size();) {
        const std::size_t end = std::min(s.find('\n', i + 1), s.size());
        std::string_view l = s.substr(i + 1, end - i - 1);
        i = end;
        if (!l.empty() && l.back() == '\r') l.remove_suffix(1);
        const std::size_t dash = l.find_first_not_of(' ');
        if (dash == l.npos || l.substr(dash, 2) != "- ") break;
        l.remove_prefix(dash + 2);
        if (l.size() >= 3 && l.front() == '\'' && l.back() == '\'') { l = l.substr(1, l.size() - 2); if (l == "''") l = "'"; }
        r.m_all.emplace_back(l);
    }
    return r;
}

Letters::Said Letters::said(const float *chance, int steps) const {
    constexpr float kHint = .02f;                  // пробел нейросеть замечает, но часто не решается поставить
    Said r;
    float gap = 0;                                 // самый сильный намёк на пробел после прошлой буквы
    double sum = 0;
    int n = 0;
    std::size_t last = 0;
    for (int i = 0; i < steps; ++i, chance += count()) {
        const std::size_t best = std::size_t(std::max_element(chance, chance + count()) - chance);
        if (best + 1 != count()) gap = std::max(gap, chance[count() - 1]);
        if (best && best != last) {
            if (best + 1 != count() && gap > kHint && !r.text.empty() && r.text.back() != ' ') r.text += ' ';
            gap = 0;
            r.text += best <= m_all.size() ? m_all[best - 1] : " ";
            sum += double(chance[best]);
            ++n;
        }
        last = best;
    }
    const std::size_t a = r.text.find_first_not_of(' '), b = r.text.find_last_not_of(' ');
    r.text = a == std::string::npos ? std::string() : r.text.substr(a, b - a + 1);
    r.sure = n ? sum / n : 0;
    return r;
}

void dropSpecks(std::vector<ReadLine> &lines) {
    if (std::none_of(lines.begin(), lines.end(), [](const ReadLine &l) { return l.sure >= .8; })) return;
    std::erase_if(lines, [](const ReadLine &l) { return l.sure < .6 && std::count_if(l.text.begin(), l.text.end(), [](char c) { return (c & 0xC0) != 0x80; }) <= 2; });
}

std::vector<ReadBlock> blocksOf(std::vector<ReadLine> lines, int high) {
    std::stable_sort(lines.begin(), lines.end(), [](const ReadLine &a, const ReadLine &b) { return a.at.y0 != b.at.y0 ? a.at.y0 < b.at.y0 : a.at.x0 < b.at.x0; });
    struct Open { ReadBlock b; int bottom; };
    std::vector<Open> all;
    for (ReadLine &l : lines) {
        Open *o = all.empty() ? nullptr : &all.back();
        if (o && l.at.y0 - o->bottom < .8 * l.at.h() && std::min(o->b.at.x1, l.at.x1) > std::max(o->b.at.x0, l.at.x0)) {
            Cell &c = o->b.at;
            c = {std::min(c.x0, l.at.x0), std::min(c.y0, l.at.y0), std::max(c.x1, l.at.x1), std::max(c.y1, l.at.y1)};
            o->b.text += " " + l.text;
            o->bottom = l.at.y1;
        } else all.push_back({{l.at, std::move(l.text)}, l.at.y1});
    }
    const double step = std::max(1., high * .01);
    std::vector<ReadBlock> r;
    for (Open &o : all) r.push_back(std::move(o.b));
    std::stable_sort(r.begin(), r.end(), [&](const ReadBlock &a, const ReadBlock &b) {
        const long p = std::lround(a.at.y0 / step), q = std::lround(b.at.y0 / step);
        return p != q ? p < q : a.at.x0 < b.at.x0;
    });
    return r;
}

double readingScale(int w, int h) { return std::min(4., std::max(.5, 1100 / std::max(double(w), h * 1.6))); }

}  // namespace core
