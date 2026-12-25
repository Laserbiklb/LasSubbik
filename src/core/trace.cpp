#include "trace.h"
#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace core {
namespace {
// Лишние точки прямых участков: отклонение не больше tol
void thin(Loop &l, double w, double h, double tol) {
    if (l.size() < 8) return;
    std::vector<char> keep(l.size() + 1);
    l.push_back(l.front());
    const std::size_t half = l.size() / 2;
    keep[0] = keep[half] = keep[l.size() - 1] = 1;
    std::vector<std::pair<std::size_t, std::size_t>> todo{{0, half}, {half, l.size() - 1}};
    while (!todo.empty()) {
        const auto [a, b] = todo.back();
        todo.pop_back();
        const double ax = l[a].first * w, ay = l[a].second * h, dx = l[b].first * w - ax, dy = l[b].second * h - ay, n = std::hypot(dx, dy);
        double most = tol;
        std::size_t at = 0;
        for (std::size_t i = a + 1; i < b; ++i) {
            const double x = l[i].first * w - ax, y = l[i].second * h - ay, d = n > 1e-9 ? std::abs(x * dy - y * dx) / n : std::hypot(x, y);
            if (d > most) { most = d; at = i; }
        }
        if (at) { keep[at] = 1; todo.push_back({a, at}); todo.push_back({at, b}); }
    }
    Loop r;
    for (std::size_t i = 0; i + 1 < l.size(); ++i) if (keep[i]) r.push_back(l[i]);
    l = std::move(r);
}
}  // namespace

Traced plainShape(const double (&c)[4]) {
    const double l = std::clamp(c[0], 0., 1.), t = std::clamp(c[1], 0., 1.), r = 1 - std::clamp(c[2], 0., 1.), b = 1 - std::clamp(c[3], 0., 1.);
    if (l >= r || t >= b) return {};
    return {{{{l, t}, {r, t}, {r, b}, {l, b}}}, false};
}

Traced traceShape(std::span<const float> alpha, int w, int h, const double (&crop)[4]) {
    if (w <= 0 || h <= 0 || alpha.size() < std::size_t(w) * std::size_t(h)) return {};
    const int x0 = int(std::lround(std::clamp(crop[0], 0., 1.) * w)), y0 = int(std::lround(std::clamp(crop[1], 0., 1.) * h));
    const int x1 = w - int(std::lround(std::clamp(crop[2], 0., 1.) * w)), y1 = h - int(std::lround(std::clamp(crop[3], 0., 1.) * h));
    if (x0 >= x1 || y0 >= y1) return {};
    const auto at = [&](int x, int y) { return x < x0 || y < y0 || x >= x1 || y >= y1 ? 0. : double(alpha[std::size_t(y) * std::size_t(w) + std::size_t(x)]); };
    const auto in = [](double v) { return v >= .5; };
    Traced r;
    // Клетки между серединами точек, с пустой каймой. Ребро клетки: номер точки, вправо — чётный, вниз — нечётный
    const std::int64_t wide = w + 2;
    const auto across = [&](int x, int y) { return ((y + 1) * wide + x + 1) * 2; };
    const auto down = [&](int x, int y) { return ((y + 1) * wide + x + 1) * 2 + 1; };
    std::unordered_map<std::int64_t, std::int64_t> next;
    std::size_t solid = 0, glassy = 0;
    for (int y = y0 - 1; y < y1; ++y) for (int x = x0 - 1; x < x1; ++x) {
        const double a = at(x, y), b = at(x + 1, y), c = at(x + 1, y + 1), d = at(x, y + 1);
        const int kind = int(in(a)) | int(in(b)) << 1 | int(in(c)) << 2 | int(in(d)) << 3;
        if (kind == 15) { ++solid; glassy += (a + b + c + d) / 4 < .95 && std::min({a, b, c, d}) < .95 && std::max({a, b, c, d}) < .97; }
        if (kind == 0 || kind == 15) continue;
        const std::int64_t top = across(x, y), right = down(x + 1, y), bottom = across(x, y + 1), left = down(x, y);
        if (kind == 5 || kind == 10) {
            const bool whole = in((a + b + c + d) / 4);
            if (kind == 5) { next[top] = whole ? right : left; next[bottom] = whole ? left : right; }
            else { next[right] = whole ? bottom : top; next[left] = whole ? top : bottom; }
            continue;
        }
        // По часовой стрелке: где вышли из предмета и где вошли
        const std::int64_t side[4]{top, right, bottom, left};
        const bool q[4]{in(a), in(b), in(c), in(d)};
        std::int64_t from = 0, to = 0;
        for (int i = 0; i < 4; ++i) { const bool one = q[i], two = q[(i + 1) % 4]; if (one && !two) from = side[i]; if (!one && two) to = side[i]; }
        next[from] = to;
    }
    r.glass = solid && double(glassy) > .002 * double(solid);
    const auto spot = [&](std::int64_t e) {
        const bool vertical = e & 1;
        const int x = int(e / 2 % wide) - 1, y = int(e / 2 / wide) - 1;
        const double a = at(x, y), b = vertical ? at(x, y + 1) : at(x + 1, y), t = a == b ? .5 : std::clamp((.5 - a) / (b - a), 0., 1.);
        return std::pair{(x + .5 + (vertical ? 0 : t)) / w, (y + .5 + (vertical ? t : 0)) / h};
    };
    while (!next.empty()) {
        Loop l;
        double area = 0;
        for (auto i = next.begin(); i != next.end();) {
            l.push_back(spot(i->first));
            const std::int64_t to = i->second;
            next.erase(i);
            i = next.find(to);
        }
        for (std::size_t i = 0; i < l.size(); ++i) { const auto &p = l[i], &q = l[(i + 1) % l.size()]; area += (p.first * q.second - q.first * p.second) * w * h; }
        if (std::abs(area) < 2) continue;                  // одинокая точка — сор
        thin(l, w, h, .15);
        r.loops.push_back(std::move(l));
    }
    return r;
}

}  // namespace core
