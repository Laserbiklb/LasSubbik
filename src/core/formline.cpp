#include "formline.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <unordered_map>

namespace core {
namespace {
constexpr double kWide = 960, kLeastArea = 16, kStray = .002, kLooser = 1.4;      // мерки старой программы: кадр шириной 960
constexpr char kSigns[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

double off(const Spot &p, const Spot &a, const Spot &b) {
    const double dx = b.x - a.x, dy = b.y - a.y, n = std::hypot(dx, dy);
    return n < 1e-12 ? std::hypot(p.x - a.x, p.y - a.y) : std::abs((p.x - a.x) * dy - (p.y - a.y) * dx) / n;
}
// Дуглас — Пекер по замкнутой ломаной: начало — две самые далёкие точки
std::vector<Spot> simpler(const std::vector<Spot> &v, double stray) {
    const std::size_t n = v.size();
    const auto far_ = [&](std::size_t from) { std::size_t best = from; double d = -1; for (std::size_t i = 0; i < n; ++i) if (const double x = std::hypot(v[i].x - v[from].x, v[i].y - v[from].y); x > d) { d = x; best = i; } return best; };
    const std::size_t a = far_(0), b = far_(a);
    if (a == b) return {};
    std::vector<bool> keep(n);
    keep[a] = keep[b] = true;
    std::vector<std::pair<std::size_t, std::size_t>> todo{{a, b < a ? b + n : b}, {b, a < b ? a + n : a}};
    while (!todo.empty()) {
        const auto [i, j] = todo.back();
        todo.pop_back();
        std::size_t best = i;
        double most = stray;
        for (std::size_t k = i + 1; k < j; ++k) if (const double d = off(v[k % n], v[i % n], v[j % n]); d > most) { most = d; best = k; }
        if (best == i) continue;
        keep[best % n] = true;
        todo.push_back({i, best});
        todo.push_back({best, j});
    }
    std::vector<Spot> r;
    for (std::size_t i = 0; i < n; ++i) if (keep[i]) r.push_back(v[i]);
    return r;
}
}  // namespace

double formArea(const std::vector<Spot> &v) {
    double s = 0;
    for (std::size_t i = 0; i < v.size(); ++i) { const Spot &a = v[i], &b = v[(i + 1) % v.size()]; s += a.x * b.y - a.y * b.x; }
    return s / 2;
}

std::vector<Spot> formLine(const float *chance, int w, int h, double aspect) {
    if (w <= 0 || h <= 0 || !(aspect > 0)) return {};
    // Сетка шире на два ряда с каждой стороны: край кадра с тем же ответом и сразу за ним пустота, чтобы контур замкнулся по краю
    const int W = w + 4, H = h + 4;
    const auto value = [&](int x, int y) -> double {
        if (x == 0 || y == 0 || x == W - 1 || y == H - 1) return -1;
        const float v = chance[std::size_t(std::clamp(y - 2, 0, h - 1)) * std::size_t(w) + std::size_t(std::clamp(x - 2, 0, w - 1))];
        return std::isfinite(v) ? double(v) : -1.;
    };
    const auto place = [](int i, int n) { return i <= 1 ? 0. : i >= n + 2 ? 1. : (i - 1.5) / n; };
    // Стороны клеток: чётные — вбок от узла, нечётные — вниз. Каждую край проходит не больше раза
    const auto side = [&](int x, int y, bool down) { return (std::int64_t(y) * W + x) * 2 + down; };
    const auto spot = [&](std::int64_t e) {
        const int x = int(e / 2 % W), y = int(e / 2 / W);
        const bool down = e % 2;
        const double a = value(x, y), b = down ? value(x, y + 1) : value(x + 1, y), k = a / (a - b);
        const double px = place(x, w), py = place(y, h);
        return down ? Spot{px, py + (place(y + 1, h) - py) * k} : Spot{px + (place(x + 1, w) - px) * k, py};
    };
    std::unordered_map<std::int64_t, std::int64_t> next;
    for (int y = 0; y + 1 < H; ++y) for (int x = 0; x + 1 < W; ++x) {
        const double v[4]{value(x, y), value(x + 1, y), value(x + 1, y + 1), value(x, y + 1)};
        const int in = (v[0] > 0) | (v[1] > 0) << 1 | (v[2] > 0) << 2 | (v[3] > 0) << 3;
        if (in == 0 || in == 15) continue;
        const std::int64_t s[4]{side(x, y, false), side(x + 1, y, true), side(x, y + 1, false), side(x, y, true)};       // верх, право, низ, лево
        // Обход по часовой: предмет справа по ходу. Сторона i — между углами i и i + 1: на ней край входит или выходит
        const auto enters = [&](int i) { return !(in >> i & 1) && (in >> ((i + 1) % 4) & 1); };       // из пустоты в предмет: здесь отрезок кончается
        const bool both = in == 5 || in == 10, solid = both && v[0] + v[1] + v[2] + v[3] > 0;
        for (int i = 0; i < 4; ++i) {
            if (!(in >> i & 1) || (in >> ((i + 1) % 4) & 1)) continue;     // из предмета в пустоту: отсюда отрезок начинается
            int to = -1;
            // Без седла второй конец один; в седле предмет либо сплошной, либо из двух кусков
            for (int k = 1; k < 4 && to < 0; ++k) { const int j = both && !solid ? (i + 4 - k) % 4 : (i + k) % 4; if (enters(j)) to = j; }
            if (to >= 0) next[s[i]] = s[to];
        }
    }
    std::vector<Spot> best;
    double most = 0;
    while (!next.empty()) {
        std::vector<Spot> loop;
        std::int64_t e = next.begin()->first;
        for (auto i = next.find(e); i != next.end(); i = next.find(e)) { loop.push_back(spot(e)); e = i->second; next.erase(i); }
        double a = formArea(loop);                         // дыры обходятся в другую сторону
        if (a < 0) a = 0;
        if (a > most) { most = a; best = std::move(loop); }
    }
    const double kx = kWide, ky = kWide / aspect;
    if (most * kx * ky < kLeastArea) return {};
    for (Spot &s : best) s = {s.x * kx, s.y * ky};
    double around = 0;
    for (std::size_t i = 0; i < best.size(); ++i) { const Spot &a = best[i], &b = best[(i + 1) % best.size()]; around += std::hypot(a.x - b.x, a.y - b.y); }
    double stray = kStray * around;
    std::vector<Spot> r = simpler(best, stray);
    while (r.size() > kFormMost) r = simpler(best, stray *= kLooser);
    if (r.size() < 3) return {};
    for (Spot &s : r) s = {s.x / kx, s.y / ky};
    return r;
}

std::string packForm(const std::vector<Spot> &v) {
    std::string r;
    r.reserve(v.size() * 4);
    for (const Spot &s : v) for (const double x : {s.x, s.y}) { const int n = int(std::lround(std::clamp(x, 0., 1.) * 4095)); r += kSigns[n >> 6]; r += kSigns[n & 63]; }
    return r;
}
std::vector<Spot> unpackForm(std::string_view s) {
    static const auto back = [] { std::array<int, 256> t; t.fill(-1); for (int i = 0; i < 64; ++i) t[std::uint8_t(kSigns[i])] = i; return t; }();
    std::vector<Spot> r;
    if (s.size() % 4 || s.size() < 12 || s.size() > 40000) return r;
    const auto one = [&](std::size_t i) { const int a = back[std::uint8_t(s[i])], b = back[std::uint8_t(s[i + 1])]; return a < 0 || b < 0 ? -1. : (a * 64 + b) / 4095.; };
    for (std::size_t i = 0; i < s.size(); i += 4) { const Spot p{one(i), one(i + 2)}; if (p.x < 0 || p.y < 0) return {}; r.push_back(p); }
    return r;
}

}  // namespace core
