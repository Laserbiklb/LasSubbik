#include "refining.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace core {

std::vector<PaintPart> refineWindows(int total, bool shifted) {
    constexpr int n = kRefineFrames, step = n - n / 4;
    if (total <= n) return {{0, total}};
    std::vector<PaintPart> r;
    int last = 0;
    if (shifted) r.push_back({0, n});
    for (int k = shifted ? n / 2 : 0; k < total - n; k += step) { r.push_back({k, k + n}); last = k; }
    if (r.empty() || last + n < total) r.push_back({total - n, total});
    return r;
}
std::vector<float> refineShare(int over, int frames) {
    std::vector<float> r(std::size_t(std::max(0, frames)), 1.f);
    // Последний из общих кадров целиком от нового окна — так у авторов
    for (int i = 0; i + 1 < over && i < frames; ++i) r[std::size_t(i)] = float(i + 1) / float(over + 1);
    return r;
}
std::vector<PaintPart> refinePieces(int frames) {
    auto r = paintPieces(frames);
    if (!r.empty() && r.back().size() < kRefineFrames) r.back().from = std::max(0, r.back().to - kRefineFrames);
    return r;
}

double Draws::unit() {                                     // splitmix64
    std::uint64_t z = m_state += 0x9e3779b97f4a7c15ull;
    z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ z >> 27) * 0x94d049bb133111ebull;
    return (double((z ^ z >> 31) >> 11) + .5) / 9007199254740992.;
}
std::vector<float> Draws::operator()(std::size_t n) {
    std::vector<float> r(n);
    for (std::size_t i = 0; i < n; i += 2) {
        const double a = std::sqrt(-2 * std::log(unit())), b = 2 * std::numbers::pi * unit();
        r[i] = float(a * std::cos(b));
        if (i + 1 < n) r[i + 1] = float(a * std::sin(b));
    }
    return r;
}

void refineStep(std::vector<float> &x, const std::vector<float> &noise, int step) {
    static const std::array<double, 1000> all = [] {
        std::array<double, 1000> a{};
        double now = 1;
        const double from = std::sqrt(.00085), to = std::sqrt(.012);
        for (int i = 0; i < 1000; ++i) { const double b = from + (to - from) * i / 999; now *= 1 - b * b; a[std::size_t(i)] = now; }
        return a;
    }();
    const double at = all[std::size_t(kRefineSteps[step])], next = step == 0 ? all[std::size_t(kRefineSteps[1])] : all[0];
    const double a = std::sqrt(next / at), b = std::sqrt(1 - next) - a * std::sqrt(1 - at);
    for (std::size_t i = 0; i < x.size(); ++i) x[i] = float(a * x[i] + b * noise[i]);
}

Hole swollen(const Hole &h, int w, int hh, int by) {
    if (by <= 0) return h;
    // По строкам, потом по столбцам: сколько точек до ближайшей дыры
    const auto pass = [](const Hole &in, int count, int length, std::size_t step, std::size_t line, int far_) {
        Hole r(in.size());
        for (int j = 0; j < count; ++j) {
            const std::size_t first = std::size_t(j) * line;
            int gone = far_ + 1;
            for (int i = 0; i < length; ++i) { const std::size_t p = first + std::size_t(i) * step; gone = in[p] ? 0 : gone + 1; if (gone <= far_) r[p] = 1; }
            gone = far_ + 1;
            for (int i = length - 1; i >= 0; --i) { const std::size_t p = first + std::size_t(i) * step; gone = in[p] ? 0 : gone + 1; if (gone <= far_) r[p] = 1; }
        }
        return r;
    };
    return pass(pass(h, hh, w, 1, std::size_t(w), by), w, hh, std::size_t(w), 1, by);
}

std::vector<float> refineCover(const Hole &h, int w, int hh, int by) {
    const Hole m = swollen(h, w, hh, by);
    constexpr int side = 10;
    std::array<float, side * 2 + 1> k{};
    float sum = 0;
    for (int i = -side; i <= side; ++i) sum += k[std::size_t(i + side)] = float(std::exp(-i * i / (2 * 3.5 * 3.5)));
    for (float &x : k) x /= sum;
    const auto turned = [](int i, int n) { if (n == 1) return 0; while (i < 0 || i >= n) i = i < 0 ? -i : 2 * n - 2 - i; return i; };       // за краем — отражение
    std::vector<float> a(m.size()), r(m.size());
    for (int y = 0; y < hh; ++y) for (int x = 0; x < w; ++x) {
        float s = 0;
        for (int i = -side; i <= side; ++i) s += k[std::size_t(i + side)] * float(m[std::size_t(y) * std::size_t(w) + std::size_t(turned(x + i, w))]);
        a[std::size_t(y) * std::size_t(w) + std::size_t(x)] = s;
    }
    for (int y = 0; y < hh; ++y) for (int x = 0; x < w; ++x) {
        const std::size_t p = std::size_t(y) * std::size_t(w) + std::size_t(x);
        if (m[p]) { r[p] = 1; continue; }
        for (int i = -side; i <= side; ++i) r[p] += k[std::size_t(i + side)] * a[std::size_t(turned(y + i, hh)) * std::size_t(w) + std::size_t(x)];
    }
    return r;
}

void untint(Pixels &made, const Pixels &frame, const Hole &wide) {
    // Клетки 16 × 16: средняя ошибка там, где кадр известен; в дыре — от соседей, всё шире и шире
    constexpr int side = 16;
    const int w = made.w, h = made.h, cw = (w + side - 1) / side, ch = (h + side - 1) / side;
    struct Cell { double sum[3]{}, n = 0; };
    std::vector<Cell> cells(std::size_t(cw) * std::size_t(ch));
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
        const std::size_t p = std::size_t(y) * std::size_t(w) + std::size_t(x);
        if (wide[p]) continue;
        Cell &c = cells[std::size_t(y / side) * std::size_t(cw) + std::size_t(x / side)];
        for (int i = 0; i < 3; ++i) c.sum[i] += double(frame.data[p] >> i * 10 & 1023) - double(made.data[p] >> i * 10 & 1023);
        ++c.n;
    }
    // Соседние клетки весят меньше, но пустых не остаётся
    std::vector<Cell> even(cells.size());
    double most = 0;
    for (const Cell &c : cells) most += c.n;
    if (most <= 0) return;
    for (int y = 0; y < ch; ++y) for (int x = 0; x < cw; ++x) {
        Cell &to = even[std::size_t(y) * std::size_t(cw) + std::size_t(x)];
        for (int j = 0; j < ch; ++j) for (int i = 0; i < cw; ++i) {
            const Cell &c = cells[std::size_t(j) * std::size_t(cw) + std::size_t(i)];
            if (c.n <= 0) continue;
            const double d = double((i - x) * (i - x) + (j - y) * (j - y)), k = 1 / ((1 + d) * (1 + d));
            for (int v = 0; v < 3; ++v) to.sum[v] += c.sum[v] * k;
            to.n += c.n * k;
        }
        for (double &v : to.sum) v /= to.n;
    }
    for (int y = 0; y < h; ++y) {
        const double fy = std::clamp((y + .5) / side - .5, 0., double(ch - 1));
        const int y0 = int(fy), y1 = std::min(ch - 1, y0 + 1);
        for (int x = 0; x < w; ++x) {
            const double fx = std::clamp((x + .5) / side - .5, 0., double(cw - 1)), ax = fx - int(fx), ay = fy - y0;
            const int x0 = int(fx), x1 = std::min(cw - 1, x0 + 1);
            std::uint32_t &p = made.data[std::size_t(y) * std::size_t(w) + std::size_t(x)], v = 3u << 30;
            for (int i = 0; i < 3; ++i) {
                const auto at = [&](int a, int b) { return even[std::size_t(b) * std::size_t(cw) + std::size_t(a)].sum[i]; };
                const double add = (at(x0, y0) * (1 - ax) + at(x1, y0) * ax) * (1 - ay) + (at(x0, y1) * (1 - ax) + at(x1, y1) * ax) * ay;
                v |= std::uint32_t(std::clamp(double(p >> i * 10 & 1023) + add, 0., 1023.) + .5) << i * 10;
            }
            p = v;
        }
    }
}

}  // namespace core
