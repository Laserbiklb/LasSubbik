#include "cutout.h"
#include "sequence.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>

namespace core {
namespace {
constexpr int kEven = 28, kNear = 34;                      // отличие от фона: у края картинки и при заливке
constexpr double kShare = .6, kMost = .97, kLeast = .01;
constexpr double kFaint = 16, kFaintMost = .2;             // цвет через границу выреза почти не меняется; столько таких мест — фон не одноцветный, а плавный
constexpr int kSoft = 2;                                   // ширина плавного края
const std::string &place() { static const std::string s = dataName("cut/"); return s; }
bool locked(const Project &p, const Clip &c) { const auto t = p.get<Track>(c.track); return t && t->locked; }
}  // namespace

bool cutFlat(std::span<std::uint8_t> dots, int w, int h) {
    if (w <= 0 || h <= 0 || dots.size() != std::size_t(w) * std::size_t(h) * 4) return false;
    const std::size_t all = std::size_t(w) * std::size_t(h);
    const auto solid = [&](std::size_t i) { return dots[i * 4 + 3] >= 128; };
    // Край — точки у границы картинки или у прозрачного места
    std::vector<std::uint32_t> edge;
    std::size_t opaque = 0;
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
        const std::size_t i = std::size_t(y) * std::size_t(w) + std::size_t(x);
        if (!solid(i)) continue;
        ++opaque;
        if (!x || !y || x == w - 1 || y == h - 1 || !solid(i - 1) || !solid(i + 1) || !solid(i - std::size_t(w)) || !solid(i + std::size_t(w))) edge.push_back(std::uint32_t(i));
    }
    if (edge.empty()) return false;
    std::array<int, 3> back{};
    for (std::size_t c = 0; c < 3; ++c) {
        std::array<std::size_t, 256> count{};
        for (const std::uint32_t i : edge) ++count[dots[std::size_t(i) * 4 + c]];
        std::size_t seen = 0;
        for (int v = 0; v < 256; ++v) if ((seen += count[std::size_t(v)]) * 2 >= edge.size()) { back[c] = v; break; }
    }
    const auto away = [&](std::size_t i) { int r = 0; for (std::size_t c = 0; c < 3; ++c) r = std::max(r, std::abs(int(dots[i * 4 + c]) - back[c])); return r; };
    std::size_t even = 0;
    for (const std::uint32_t i : edge) even += away(i) < kEven;
    if (double(even) < kShare * double(edge.size())) return false;
    // Заливка от края: такое же пятно внутри рисунка остаётся
    std::vector<std::uint8_t> gone(all);
    std::vector<std::uint32_t> todo;
    std::size_t taken = 0;
    const auto touch = [&](std::size_t i) { if (!gone[i] && solid(i) && away(i) < kNear) { gone[i] = 1; ++taken; todo.push_back(std::uint32_t(i)); } };
    for (const std::uint32_t i : edge) touch(i);
    while (!todo.empty()) {
        const std::size_t i = todo.back(), x = i % std::size_t(w);
        todo.pop_back();
        if (x) touch(i - 1);
        if (x + 1 < std::size_t(w)) touch(i + 1);
        if (i >= std::size_t(w)) touch(i - std::size_t(w));
        if (i + std::size_t(w) < all) touch(i + std::size_t(w));
    }
    if (double(taken) > kMost * double(opaque) || double(taken) < kLeast * double(opaque)) return false;
    const auto around = [&](int x, int y, int r, const auto &f) { for (int v = std::max(0, y - r); v <= std::min(h - 1, y + r); ++v) for (int u = std::max(0, x - r); u <= std::min(w - 1, x + r); ++u) f(std::size_t(v) * std::size_t(w) + std::size_t(u)); };
    // Фон переходит из цвета в цвет — заливка остановилась посреди него, а не у предмета: пусть смотрит нейросеть
    {
        std::vector<std::uint32_t> line;
        for (std::size_t i = 0; i < all; ++i) if (!gone[i] && solid(i)) {
            const std::size_t x = i % std::size_t(w);
            if ((x && gone[i - 1]) || (x + 1 < std::size_t(w) && gone[i + 1]) || (i >= std::size_t(w) && gone[i - std::size_t(w)]) || (i + std::size_t(w) < all && gone[i + std::size_t(w)])) line.push_back(std::uint32_t(i));
        }
        const std::size_t step = std::max<std::size_t>(1, line.size() / 20000);
        std::size_t faint = 0, looked = 0;
        for (std::size_t n = 0; n < line.size(); n += step) {
            double in = 0, out = 0;
            int ins = 0, outs = 0;
            around(int(line[n] % std::uint32_t(w)), int(line[n] / std::uint32_t(w)), 4, [&](std::size_t k) { if (!solid(k)) return; if (gone[k]) { out += away(k); ++outs; } else { in += away(k); ++ins; } });
            ++looked;
            faint += in / std::max(1, ins) - out / std::max(1, outs) < kFaint;
        }
        if (double(faint) > kFaintMost * double(looked)) return false;
    }
    // Плавный край: точка у границы — смесь фона и предмета. Предмет — самая непохожая на фон точка рядом
    struct Soft { std::size_t at; std::array<std::uint8_t, 4> dot; };
    std::vector<Soft> soft;
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
        const std::size_t i = std::size_t(y) * std::size_t(w) + std::size_t(x);
        if (gone[i] || !solid(i)) continue;
        bool by = false;
        around(x, y, kSoft, [&](std::size_t k) { by = by || gone[k]; });
        if (!by) continue;
        std::size_t thing = i;
        int most = away(i);
        around(x, y, kSoft, [&](std::size_t k) { if (!gone[k] && solid(k)) if (const int d = away(k); d > most) { most = d; thing = k; } });
        double up = 0, down = 0;
        for (std::size_t c = 0; c < 3; ++c) { const double f = int(dots[thing * 4 + c]) - back[c]; up += (int(dots[i * 4 + c]) - back[c]) * f; down += f * f; }
        const double part = down > 0 ? std::clamp(up / down, 0., 1.) : 1;
        if (part >= 1) continue;
        Soft s{i, {}};
        for (std::size_t c = 0; c < 3; ++c) s.dot[c] = part > 0 ? std::uint8_t(std::clamp(std::lround((int(dots[i * 4 + c]) - (1 - part) * back[c]) / part), 0L, 255L)) : dots[i * 4 + c];
        s.dot[3] = std::uint8_t(std::lround(part * dots[i * 4 + 3]));
        soft.push_back(s);
    }
    for (std::size_t i = 0; i < all; ++i) if (gone[i]) for (std::size_t c = 0; c < 4; ++c) dots[i * 4 + c] = 0;
    for (const Soft &s : soft) for (std::size_t c = 0; c < 4; ++c) dots[s.at * 4 + c] = s.dot[c];
    return true;
}

namespace {
using Plane_ = std::vector<float>;
// Среднее в окне (2r + 1)², у края — по тому, что есть
Plane_ mean(const Plane_ &in, int w, int h, int r) {
    Plane_ a(in.size()), b(in.size());
    const auto run = [r](const Plane_ &from, Plane_ &to, int lines, int n, std::size_t along, std::size_t across) {
        for (int k = 0; k < lines; ++k) {
            const std::size_t base = std::size_t(k) * across;
            double sum = 0;
            for (int i = 0; i <= std::min(r, n - 1); ++i) sum += from[base + std::size_t(i) * along];
            for (int i = 0; i < n; ++i) {
                to[base + std::size_t(i) * along] = float(sum / (std::min(n - 1, i + r) - std::max(0, i - r) + 1));
                if (i + r + 1 < n) sum += from[base + std::size_t(i + r + 1) * along];
                if (i - r >= 0) sum -= from[base + std::size_t(i - r) * along];
            }
        }
    };
    run(in, a, h, w, 1, std::size_t(w));
    run(a, b, w, h, std::size_t(w), 1);
    return b;
}
float between(const Plane_ &p, int w, int h, double x, double y) {       // x, y — в точках плоскости, середина первой — 0
    x = std::clamp(x, 0., double(w - 1));
    y = std::clamp(y, 0., double(h - 1));
    const int i = std::min(int(x), std::max(0, w - 2)), j = std::min(int(y), std::max(0, h - 2)), di = w > 1, dj = h > 1;
    const float u = float(x - i), v = float(y - j);
    const auto at = [&](int a, int b) { return p[std::size_t(b) * std::size_t(w) + std::size_t(a)]; };
    return (at(i, j) * (1 - u) + at(i + di, j) * u) * (1 - v) + (at(i, j + dj) * (1 - u) + at(i + di, j + dj) * u) * v;
}
}  // namespace

bool cutThing(std::span<std::uint8_t> dots, int w, int h, std::span<const float> mask, int side, const Cell &where) {
    if (w <= 0 || h <= 0 || side < 2 || where.w() <= 0 || where.h() <= 0 || dots.size() != std::size_t(w) * std::size_t(h) * 4 || mask.size() != std::size_t(side) * std::size_t(side)) return false;
    // У самого края картинки нейросеть видит хуже: берётся то, что чуть глубже
    Plane_ told(mask.begin(), mask.end());
    {
        constexpr int deep = 4;
        const auto at = [&](int x, int y) -> float & { return told[std::size_t(y) * std::size_t(side) + std::size_t(x)]; };
        if (side > deep * 4) for (int i = 0; i < side; ++i) for (int k = 0; k < deep; ++k) {
            if (where.x0 <= 0) at(k, i) = std::max(at(k, i), at(deep, i));
            if (where.x1 >= w) at(side - 1 - k, i) = std::max(at(side - 1 - k, i), at(side - 1 - deep, i));
        }
        if (side > deep * 4) for (int i = 0; i < side; ++i) for (int k = 0; k < deep; ++k) {
            if (where.y0 <= 0) at(i, k) = std::max(at(i, k), at(i, deep));
            if (where.y1 >= h) at(i, side - 1 - k) = std::max(at(i, side - 1 - k), at(i, side - 1 - deep));
        }
    }
    // Крошки меньше сотой доли самой большой части — ошибка нейросети; так же и мелкие дырки, и те, в которых она сомневается.
    // Остальные части и настоящие просветы остаются
    const Plane_ first = told;
    {
        struct Patch { std::size_t size = 0; bool edge = false; float least = 0; };
        std::vector<int> of(told.size(), -1);
        std::vector<Patch> all;
        std::vector<std::size_t> todo;
        const std::size_t row = std::size_t(side);
        for (std::size_t k = 0; k < told.size(); ++k) if (of[k] < 0) {
            const bool thing = told[k] > 0;
            of[k] = int(all.size());
            Patch now;
            todo = {k};
            while (!todo.empty()) {
                const std::size_t i = todo.back(), x = i % row;
                todo.pop_back();
                ++now.size;
                now.least = std::min(now.least, told[i]);
                now.edge = now.edge || !x || x + 1 == row || i < row || i + row >= told.size();
                const auto go = [&](std::size_t q) { if (of[q] < 0 && (told[q] > 0) == thing) { of[q] = of[k]; todo.push_back(q); } };
                if (x) go(i - 1);
                if (x + 1 < row) go(i + 1);
                if (i >= row) go(i - row);
                if (i + row < told.size()) go(i + row);
            }
            all.push_back(now);
        }
        std::size_t most = 0;
        for (std::size_t k = 0; k < told.size(); ++k) if (told[k] > 0) most = std::max(most, all[std::size_t(of[k])].size);
        if (!most) return false;
        for (std::size_t k = 0; k < told.size(); ++k) {
            const Patch &z = all[std::size_t(of[k])];
            if (first[k] > 0) { if (z.size * 100 < most) told[k] = -8; }
            else if (!z.edge && (z.size * 250 < most || (z.least > -3 && z.size * 80 < most))) told[k] = 8;
        }
    }
    // Расчёт — на картинке не больше 1024 точек по длинной стороне участка, ответ — по полной
    const double less = std::max(1., std::max(where.w(), where.h()) / 1024.);
    const int W = std::max(2, int(std::lround(where.w() / less))), H = std::max(2, int(std::lround(where.h() / less)));
    const std::size_t n = std::size_t(W) * std::size_t(H);
    Plane_ c[3], p(n), solid(n);
    for (Plane_ &x : c) x.resize(n);
    const int fine = std::max(1, int(std::ceil(less)));
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
        const std::size_t at = std::size_t(y) * std::size_t(W) + std::size_t(x);
        double sum[4] = {};
        for (int j = 0; j < fine; ++j) for (int i = 0; i < fine; ++i) {
            const int px = std::clamp(where.x0 + int((x + (i + .5) / fine) * where.w() / W), 0, w - 1), py = std::clamp(where.y0 + int((y + (j + .5) / fine) * where.h() / H), 0, h - 1);
            const std::uint8_t *d = &dots[(std::size_t(py) * std::size_t(w) + std::size_t(px)) * 4];
            for (std::size_t k = 0; k < 3; ++k) sum[k] += d[k];
            sum[3] += d[3];
        }
        for (std::size_t k = 0; k < 3; ++k) c[k][at] = float(sum[k] / (255. * fine * fine));
        solid[at] = float(sum[3] / (255. * fine * fine));
        p[at] = 1 / (1 + std::exp(-between(told, side, side, (x + .5) * side / W - .5, (y + .5) * side / H - .5)));
        if (solid[at] < .5f) p[at] = 0;
    }
    // Край по картинке: в каждом окне прозрачность — линейная от трёх цветов (направленный фильтр)
    const int r = std::max(5, int(std::lround(std::max(W, H) / double(side) * 3)));
    Plane_ a[3], b;
    {
        constexpr float eps = 2e-4f;
        const auto by = [&](const Plane_ &x, const Plane_ &y) { Plane_ z(n); for (std::size_t i = 0; i < n; ++i) z[i] = x[i] * y[i]; return mean(z, W, H, r); };
        const Plane_ mp = mean(p, W, H, r), m0 = mean(c[0], W, H, r), m1 = mean(c[1], W, H, r), m2 = mean(c[2], W, H, r);
        const Plane_ *m[3]{&m0, &m1, &m2};
        const Plane_ v00 = by(c[0], c[0]), v01 = by(c[0], c[1]), v02 = by(c[0], c[2]), v11 = by(c[1], c[1]), v12 = by(c[1], c[2]), v22 = by(c[2], c[2]), q0 = by(c[0], p), q1 = by(c[1], p), q2 = by(c[2], p);
        for (Plane_ &x : a) x.resize(n);
        b.resize(n);
        for (std::size_t i = 0; i < n; ++i) {
            const double A = v00[i] - m0[i] * m0[i] + eps, B = v01[i] - m0[i] * m1[i], C = v02[i] - m0[i] * m2[i], D = v11[i] - m1[i] * m1[i] + eps, E = v12[i] - m1[i] * m2[i], F = v22[i] - m2[i] * m2[i] + eps;
            const double t[3]{q0[i] - m0[i] * mp[i], q1[i] - m1[i] * mp[i], q2[i] - m2[i] * mp[i]};
            const double k0 = D * F - E * E, k1 = C * E - B * F, k2 = B * E - C * D, det = A * k0 + B * k1 + C * k2;
            double s[3]{};
            if (det > 1e-14) {
                s[0] = (k0 * t[0] + k1 * t[1] + k2 * t[2]) / det;
                s[1] = (k1 * t[0] + (A * F - C * C) * t[1] + (B * C - A * E) * t[2]) / det;
                s[2] = (k2 * t[0] + (B * C - A * E) * t[1] + (A * D - B * B) * t[2]) / det;
            }
            double base = mp[i];
            for (int k = 0; k < 3; ++k) { a[k][i] = float(s[k]); base -= s[k] * (*m[k])[i]; }
            b[i] = float(base);
        }
        const int half = std::max(1, r * 2 / 3);
        for (Plane_ &x : a) x = mean(mean(x, W, H, half), W, H, half);
        b = mean(mean(b, W, H, half), W, H, half);
    }
    // Дальше от края сомнений нет: внутри — целиком, снаружи — ничего
    Plane_ hard(n);
    for (std::size_t i = 0; i < n; ++i) hard[i] = p[i] > .5f;
    const int third = std::max(1, r / 2);
    const Plane_ near_ = mean(mean(mean(hard, W, H, third), W, H, third), W, H, third);          // трижды — окно круглое, а не квадратом
    // Свой цвет предмета и цвет фона рядом — для вычитания примеси
    Plane_ fore[3], back[3];
    {
        Plane_ in(n), out(n);
        for (std::size_t i = 0; i < n; ++i) { in[i] = near_[i] > .97f ? 1.f : 0.f; out[i] = near_[i] < .03f && solid[i] > .5f ? 1.f : 0.f; }
        const int far_ = r * 3;
        const auto of = [&](const Plane_ &on, Plane_ (&to)[3]) {
            const Plane_ all = mean(on, W, H, far_);
            for (std::size_t k = 0; k < 3; ++k) {
                Plane_ x(n);
                for (std::size_t i = 0; i < n; ++i) x[i] = c[k][i] * on[i];
                to[k] = mean(x, W, H, far_);
                for (std::size_t i = 0; i < n; ++i) to[k][i] = all[i] > 1e-5f ? to[k][i] / all[i] : -1;
            }
        };
        of(in, fore);
        of(out, back);
    }
    std::size_t kept = 0, opaque = 0;
    std::vector<std::uint8_t> done(dots.begin(), dots.end());
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
        std::uint8_t *d = &done[(std::size_t(y) * std::size_t(w) + std::size_t(x)) * 4];
        opaque += d[3] >= 128;
        double part = 0;
        const double u = (x + .5 - where.x0) * W / where.w() - .5, v = (y + .5 - where.y0) * H / where.h() - .5;
        if (x >= where.x0 && x < where.x1 && y >= where.y0 && y < where.y1) {
            const float sure = between(near_, W, H, u, v);
            if (sure > .999f) part = 1;
            else if (sure > .001f) {
                double q = between(b, W, H, u, v);
                for (int k = 0; k < 3; ++k) q += double(between(a[k], W, H, u, v)) * d[k] / 255;
                part = std::clamp((q - .22) / .56, 0., 1.);
            }
        }
        if (part <= .02) { d[0] = d[1] = d[2] = d[3] = 0; continue; }
        if (part < .98) for (int k = 0; k < 3; ++k) {
            const double f = between(fore[k], W, H, u, v), g = between(back[k], W, H, u, v), now = d[k] / 255.;
            double own = g >= 0 ? (now - (1 - part) * g) / part : now;
            if (f >= 0) { const double trust = std::min(1., part * 1.5); own = std::clamp(own, f - .35, f + .35) * trust + f * (1 - trust); }       // почти прозрачной точке верить нечему
            d[k] = std::uint8_t(std::lround(std::clamp(own, 0., 1.) * 255));
        } else part = 1;
        d[3] = std::uint8_t(std::lround(part * d[3]));
        kept += d[3] >= 128;
    }
    if (kept < 16 || double(kept) < .0005 * double(opaque) || double(kept) > .995 * double(opaque)) return false;
    std::copy(done.begin(), done.end(), dots.begin());
    return true;
}

bool isCut(const Project &p, const Clip &c) { const auto m = p.get<Media>(c.media); return m && m->source; }
bool canCut(const Project &p, const Clip &c) {
    const auto m = p.get<Media>(c.media);
    return m && m->type == int(MediaType::Image) && !m->source && !locked(p, c);
}
bool canUncut(const Project &p, const Clip &c) {
    const auto m = p.get<Media>(c.media);
    return m && m->source && p.get<Media>(m->source) && !locked(p, c);
}

Id cutFor(const Project &p, const Media &source) {
    Id r;
    p.each<Media>([&](const Media &m) { if (m.source == source.id && m.source && m.taken == source.print) r = m.id; });
    return r;
}

bool putCut(Project &p, const std::vector<Id> &clips, const Id &source, Media cut) {
    const auto from = p.get<Media>(source);
    if (!from) return false;
    std::vector<Clip> list;
    for (const Id &id : clips) if (const auto c = p.get<Clip>(id); c && c->media == source && canCut(p, *c)) list.push_back(*c);
    if (list.empty()) return false;
    if (!p.get<Media>(cut.id)) {
        if (!cut.id) cut.id = Id::make();
        cut.source = source;
        cut.taken = from->print;
        p.put(cut);
    }
    for (Clip &c : list) { c.media = cut.id; p.put(std::move(c)); }
    return true;
}

bool dropCut(Project &p, const std::vector<Id> &clips) {
    bool any = false;
    for (const Id &id : clips) if (const auto c = p.get<Clip>(id); c && canUncut(p, *c)) {
        Clip n = *c;
        n.media = p.get<Media>(c->media)->source;
        p.put(std::move(n));
        any = true;
    }
    return any;
}

std::vector<CutSource> cutSources(const Project &p) {
    std::vector<CutSource> r;
    std::set<Id> seen;
    p.each<Clip>([&](const Clip &c) {
        const auto m = p.get<Media>(c.media);
        const auto from = m && m->source && seen.insert(m->id).second ? p.get<Media>(m->source) : nullptr;
        if (from) r.push_back({from->id, from->path, m->taken});
    });
    return r;
}

bool renewSource(Project &p, const Id &media, std::int64_t size, const std::string &print) {
    const auto from = p.get<Media>(media);
    if (!from) return false;
    std::vector<Clip> list;
    p.each<Clip>([&](const Clip &c) { if (const auto m = p.get<Media>(c.media); m && m->source == media && m->taken != print) list.push_back(c); });
    if (list.empty()) return false;
    Media n = *from;
    n.size = size;
    n.print = print;
    p.put(n);
    for (Clip &c : list) { c.media = media; p.put(std::move(c)); }
    return true;
}

std::string freeCut(const fs::path &data, const std::string &name) {
    std::error_code ec;
    for (int n = 1;; ++n) if (const std::string s = "cut/" + std::to_string(n); !fs::exists(data / fromUtf8(s), ec)) return s + "/" + name + ".png";
}

std::set<std::string> cutsIn(const State &s) {
    std::set<std::string> r;
    const auto see = [&](const ObjectPtr &o) { if (o && o->kind() == Kind::Media) if (const auto &m = static_cast<const Media &>(*o); m.path.starts_with(place())) r.insert(m.path); };
    s.project.table(Kind::Media).each(see);
    for (const StepPtr &x : s.steps) {
        if (const std::string &raw = x->stored(); !raw.empty() && raw.find(place()) == std::string::npos) continue;
        for (const Change &c : x->changes()) { see(c.before); see(c.after); }
    }
    return r;
}

void sweepCuts(const fs::path &data, const std::set<std::string> &keep, std::int64_t snapshot) {
    std::set<std::string> used;                            // папки, в которых лежит нужное
    for (const std::string &s : keep) if (s.starts_with(place())) used.insert(s.substr(place().size(), s.find('/', place().size()) - place().size()));
    std::error_code ec;
    std::vector<fs::path> old;
    for (fs::directory_iterator it(data / "cut", ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = toUtf8(it->path().filename());
        std::error_code no;
        if (name.empty() || name.find_first_not_of("0123456789") != std::string::npos || used.contains(name) || !it->is_directory(no)) continue;
        const auto age = std::chrono::duration_cast<std::chrono::milliseconds>(fs::file_time_type::clock::now() - fs::last_write_time(it->path(), no)).count();
        if (no || nowMs() - age > snapshot) continue;      // только что записанная ещё не встала в проект
        old.push_back(it->path());
    }
    for (const fs::path &f : old) {
        std::vector<fs::path> files;
        for (fs::directory_iterator it(f, ec), end; !ec && it != end; it.increment(ec)) if (it->path().extension() == ".png") files.push_back(it->path());
        for (const fs::path &x : files) fs::remove(x, ec);
        fs::remove(f, ec);                                 // чужое внутри — папка остаётся
    }
}

}  // namespace core
