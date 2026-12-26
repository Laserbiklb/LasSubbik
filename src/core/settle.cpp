#include "settle.h"
#include <algorithm>
#include <cmath>

namespace core {
namespace {
double bright(const Dots &p, int x, int y) {
    const std::uint8_t *q = p.rgb.data() + (std::size_t(std::clamp(y, 0, p.h - 1)) * std::size_t(p.w) + std::size_t(std::clamp(x, 0, p.w - 1))) * 3;
    return .299 * q[0] + .587 * q[1] + .114 * q[2];
}
double bright(const Dots &p, double x, double y) {         // середина точки — на половинке
    x -= .5;
    y -= .5;
    const double fx = std::floor(x), fy = std::floor(y), u = x - fx, v = y - fy;
    const int i = int(fx), j = int(fy);
    return (bright(p, i, j) * (1 - u) + bright(p, i + 1, j) * u) * (1 - v) + (bright(p, i, j + 1) * (1 - u) + bright(p, i + 1, j + 1) * u) * v;
}
struct Five { double value, dx, dy; };                     // середина и четыре соседа: и сглажено, и наклон известен
Five five(const Dots &p, const Spot &s, double h) {
    const double l = bright(p, s.x - h, s.y), r = bright(p, s.x + h, s.y), u = bright(p, s.x, s.y - h), d = bright(p, s.x, s.y + h);
    return {(bright(p, s.x, s.y) + l + r + u + d) / 5, (r - l) / (2 * h), (d - u) / (2 * h)};
}
bool solved(std::vector<double> &a, std::vector<double> &b) {          // a — n × n, ответ — в b
    const std::size_t n = b.size();
    for (std::size_t i = 0; i < n; ++i) {
        std::size_t top = i;
        for (std::size_t k = i + 1; k < n; ++k) if (std::abs(a[k * n + i]) > std::abs(a[top * n + i])) top = k;
        if (std::abs(a[top * n + i]) < 1e-12) return false;
        if (top != i) { for (std::size_t j = 0; j < n; ++j) std::swap(a[i * n + j], a[top * n + j]); std::swap(b[i], b[top]); }
        for (std::size_t k = 0; k < n; ++k) if (k != i) { const double q = a[k * n + i] / a[i * n + i]; for (std::size_t j = i; j < n; ++j) a[k * n + j] -= q * a[i * n + j]; b[k] -= q * b[i]; }
    }
    for (std::size_t i = 0; i < n; ++i) b[i] /= a[i * n + i];
    return true;
}
double zoomOf(const Plane &p, const Spot &s) {             // во сколько раз крупнее стало в этом месте
    const Spot a = p(s.x, s.y), b = p(s.x + 1, s.y), c = p(s.x, s.y + 1);
    return std::sqrt(std::abs((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x)));
}
// Обычная ошибка по отсчётам, из которых больше половины может быть чужими: предмет бывает закрыт
double usual(std::vector<double> &v) {
    const std::size_t at = v.size() * 35 / 100;
    std::nth_element(v.begin(), v.begin() + std::ptrdiff_t(at), v.end());
    return v[at] / .4538;
}
constexpr double kStep[]{4, 2, 1};                         // шаг размытия, если между точками одна точка картинки
}  // namespace

Likeness::Likeness(const Dots &p, const MaskLook &shape, const Corners &at) {
    MaskBox b;
    b.at = at;
    m_at = trackDots(shape, b, p.w, p.h, 4096);
    if (m_at.size() < 64) return;
    for (const Spot &s : m_at) { m_mid.x += s.x / double(m_at.size()); m_mid.y += s.y / double(m_at.size()); }
    m_size = std::sqrt(std::max(1., std::abs(quadArea(at)))) / 2;
    const double gap = std::max(1., std::sqrt(std::abs(quadArea(at)) / double(m_at.size())) / 2);
    for (std::size_t k = 0; k < 3; ++k) { m_far.push_back(kStep[k] * gap); for (const Spot &s : m_at) m_was[k].push_back(float(five(p, s, m_far[k]).value)); }
    double mid = 0, wide = 0;
    for (const float v : m_was[1]) mid += v / double(m_at.size());
    for (const float v : m_was[1]) wide += (v - mid) * (v - mid) / double(m_at.size());
    m_wide = std::sqrt(wide);
    m_plain = m_wide < 1.5;                       // видно только шум
}

double Likeness::alike(const Dots &p, const Plane &moved) const {
    if (m_at.empty()) return 0;
    const double zoom = zoomOf(moved, m_mid);
    double n = 0, a = 0, b = 0, aa = 0, bb = 0, ab = 0;
    for (std::size_t i = 0; i < m_at.size(); i += 2) {
        if (!(moved.depth(m_at[i].x, m_at[i].y) > 0)) return 0;
        const Spot s = moved(m_at[i].x, m_at[i].y);
        if (s.x < 0 || s.y < 0 || s.x >= p.w || s.y >= p.h) continue;          // за край кадра уехало — не спорим
        const double x = m_was[1][i], y = five(p, s, std::max(.5, m_far[1] * zoom)).value;
        ++n; a += x; b += y; aa += x * x; bb += y * y; ab += x * y;
    }
    if (n < 32) return 0;
    const double down = (aa - a * a / n) * (bb - b * b / n);
    return down > 1e-6 ? (ab - a * b / n) / std::sqrt(down) : 0;
}

std::vector<bool> Likeness::open(const Dots &p, const Plane &moved, const std::vector<Spot> &places) const {
    std::vector<bool> r(places.size());
    if (m_at.empty()) return r;
    // Яркость и контраст — по середине и размаху: закрытая часть их почти не сдвигает
    const double zoom = zoomOf(moved, m_mid);
    std::vector<double> a, b;
    std::vector<char> here(m_at.size());
    std::vector<double> now(m_at.size());
    for (std::size_t i = 0; i < m_at.size(); ++i) {
        if (!(moved.depth(m_at[i].x, m_at[i].y) > 0)) continue;
        const Spot s = moved(m_at[i].x, m_at[i].y);
        here[i] = s.x >= 0 && s.y >= 0 && s.x < p.w && s.y < p.h;
        if (here[i]) now[i] = five(p, s, std::max(.5, m_far[1] * zoom)).value;
    }
    double gain = 1, shift = 0, wide = 1e9;
    for (int pass = 0; pass < 5; ++pass) {
        double n = 0, x = 0, y = 0, xx = 0, xy = 0;
        for (std::size_t i = 0; i < m_at.size(); ++i) if (here[i] && std::abs(now[i] - gain * m_was[1][i] - shift) < 2.5 * wide) { const double u = m_was[1][i], v = now[i]; ++n; x += u; y += v; xx += u * u; xy += u * v; }
        const double down = xx - x * x / std::max(n, 1.);
        if (n < 32 || down < 1e-6) return r;
        gain = std::clamp((xy - x * y / n) / down, .5, 2.);  // бледнее — уже не он: к ровному подойдёт что угодно
        shift = (y - gain * x) / n;
        std::vector<double> size;
        for (std::size_t i = 0; i < m_at.size(); ++i) if (here[i]) size.push_back(std::abs(now[i] - gain * m_was[1][i] - shift));
        wide = std::max(4., usual(size));
    }
    const double round = m_size / 7;                       // судим по окрестности: одна точка могла совпасть случайно
    for (std::size_t q = 0; q < places.size(); ++q) {
        int all = 0, same = 0;
        for (std::size_t i = 0; i < m_at.size(); ++i) {
            if (std::hypot(m_at[i].x - places[q].x, m_at[i].y - places[q].y) > round) continue;
            ++all;
            same += here[i] && std::abs(now[i] - gain * m_was[1][i] - shift) < std::min({2.5 * wide, 24., std::max(4., .6 * gain * m_wide)});
        }
        r[q] = all && same * 4 >= all * 3;
    }
    return r;
}

double Likeness::seen(const Dots &p, const Plane &moved) const {
    std::vector<Spot> some;
    for (std::size_t i = 0; i < m_at.size(); i += 16) some.push_back(m_at[i]);
    const std::vector<bool> r = open(p, moved, some);
    return r.empty() ? 0 : double(std::count(r.begin(), r.end(), true)) / double(r.size());
}

bool Likeness::settle(const Dots &p, Plane &moved, double reach, bool surface) const {
    if (m_plain || m_at.size() < 64) return false;
    const std::size_t n = surface ? 8 : 4;
    // Считаем около середины и размером в единицу: x = (место − середина) / размер
    Plane in, out;
    in.m = {1 / m_size, 0, -m_mid.x / m_size, 0, 1 / m_size, -m_mid.y / m_size, 0, 0, 1};
    out.m = {m_size, 0, m_mid.x, 0, m_size, m_mid.y, 0, 0, 1};
    Plane now = out.then(moved);
    for (double &v : now.m) v /= now.m[8];
    const Plane from = now;
    std::vector<Spot> at;
    for (const Spot &s : m_at) at.push_back(in(s.x, s.y));
    std::vector<double> off(at.size());
    const double hold = reach / 6;
    constexpr Spot kEdge[]{{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    // Как меняется место точки на экране вдоль (dx, dy) от каждого числа движения
    const auto slope = [surface](const Plane &p, const Spot &s, const Spot &to, double dx, double dy) -> std::array<double, 8> {
        if (!surface) return {dx * s.x + dy * s.y, dy * s.x - dx * s.y, dx, dy};
        const double d = p.depth(s.x, s.y), u = dx / d, v = dy / d, w = -(u * to.x + v * to.y);
        return {u * s.x, u * s.y, u, v * s.x, v * s.y, v, w * s.x, w * s.y};
    };
    for (std::size_t level = 0; level < 3; ++level) {
        const auto &was = m_was[level];
        for (int turn = 0; turn < 12; ++turn) {
            const double h = std::max(.5, m_far[level] * zoomOf(now, {0, 0}) / m_size);
            std::vector<Five> seen(at.size());
            std::vector<Spot> to(at.size());
            std::vector<char> here(at.size());
            for (std::size_t i = 0; i < at.size(); ++i) {
                if (!(now.depth(at[i].x, at[i].y) > .05)) return false;
                to[i] = now(at[i].x, at[i].y);
                here[i] = to[i].x >= 0 && to[i].y >= 0 && to[i].x < p.w && to[i].y < p.h;
                if (here[i]) seen[i] = five(p, to[i], h);
            }
            // Свет мог измениться: яркость и контраст подбираем заодно. Закрытое и блики в счёт не идут
            double gain = 1, shift = 0, wide = 1e9;
            for (int pass = 0; pass < 4; ++pass) {
                double q = 0, a = 0, b = 0, aa = 0, ab = 0;
                for (std::size_t i = 0; i < at.size(); ++i) if (here[i] && (!pass || std::abs(off[i]) < 3 * wide)) { const double x = was[i], y = seen[i].value; ++q; a += x; b += y; aa += x * x; ab += x * y; }
                const double down = aa - a * a / std::max(q, 1.);
                if (q < 40 || down < 1e-6) return false;
                gain = std::clamp((ab - a * b / q) / down, .3, 3.);
                shift = (b - gain * a) / q;
                std::vector<double> size;
                for (std::size_t i = 0; i < at.size(); ++i) if (here[i]) { off[i] = seen[i].value - gain * was[i] - shift; size.push_back(std::abs(off[i])); }
                wide = std::max(1., usual(size));
            }
            std::vector<double> a(n * n), b(n);
            const auto add = [&](const std::array<double, 8> &j, double miss, double q) { for (std::size_t r = 0; r < n; ++r) { b[r] -= q * j[r] * miss; for (std::size_t c = 0; c < n; ++c) a[r * n + c] += q * j[r] * j[c]; } };
            for (std::size_t i = 0; i < at.size(); ++i) {
                if (!here[i]) continue;
                const double t = off[i] / (4.7 * wide);
                if (std::abs(t) >= 1) continue;
                const double q = (1 - t * t) * (1 - t * t);
                const auto j = slope(now, at[i], to[i], seen[i].dx, seen[i].dy);
                add(j, off[i], q / (wide * wide * 16));    // соседние точки повторяют друг друга: шестнадцать — за одну
            }
            // Где рисунка мало, картинка молчит — там верим начальному месту: оно известно с ошибкой в hold точек
            for (const Spot &c : kEdge) {
                const Spot to_ = now(c.x, c.y), was_ = from(c.x, c.y);
                add(slope(now, c, to_, 1, 0), to_.x - was_.x, 1 / (hold * hold));
                add(slope(now, c, to_, 0, 1), to_.y - was_.y, 1 / (hold * hold));
            }
            for (std::size_t r = 0; r < n; ++r) a[r * n + r] *= 1.0001;
            if (!solved(a, b)) return false;
            const Plane before = now;
            if (surface) for (std::size_t r = 0; r < 8; ++r) now.m[r] += b[r];
            else { now.m[0] += b[0]; now.m[4] += b[0]; now.m[3] += b[1]; now.m[1] -= b[1]; now.m[2] += b[2]; now.m[5] += b[3]; }
            double step = 0;
            for (const Spot &c : kEdge) {
                if (!(now.depth(c.x, c.y) > .05)) return false;
                const Spot x = now(c.x, c.y), y = before(c.x, c.y), z = from(c.x, c.y);
                step = std::max(step, std::hypot(x.x - y.x, x.y - y.y));
                if (!(std::hypot(x.x - z.x, x.y - z.y) <= reach)) return false;
            }
            if (step < .01) break;
        }
    }
    const Plane r = in.then(now);
    if (alike(p, r) < alike(p, moved) - .01 && seen(p, r) <= seen(p, moved)) return false;
    moved = r;
    return true;
}

}  // namespace core
