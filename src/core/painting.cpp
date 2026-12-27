#include "painting.h"
#include <algorithm>
#include <cmath>

namespace core {

std::vector<PaintPart> paintPieces(int frames, int piece, int lap) {
    std::vector<PaintPart> r;
    for (int a = 0; frames > 0 && (a == 0 || a + lap < frames); a += piece - lap) r.push_back({a, std::min(frames, a + piece)});
    return r;
}
double paintShare(const std::vector<PaintPart> &p, std::size_t k, int f) {
    if (k >= p.size() || f < p[k].from || f >= p[k].to) return 0;
    const auto ramp = [&](const PaintPart &a, const PaintPart &b) { const int n = a.to - b.from; return f < b.from ? 0. : f >= a.to ? 1. : (f - b.from + 1.) / (n + 1); };      // насколько пришёл b
    return (k ? ramp(p[k - 1], p[k]) : 1) * (k + 1 < p.size() ? 1 - ramp(p[k], p[k + 1]) : 1);
}

Hole widened(const Hole &in, int w, int h, int by) {
    Hole a = in, b;
    for (; by > 0; --by) {
        b = a;
        for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
            const std::size_t i = std::size_t(y) * std::size_t(w) + std::size_t(x);
            if (!a[i] && ((x && a[i - 1]) || (x + 1 < w && a[i + 1]) || (y && a[i - std::size_t(w)]) || (y + 1 < h && a[i + std::size_t(w)]))) b[i] = 1;
        }
        a.swap(b);
    }
    return a;
}

Carried carried(std::vector<Pixels> frames, std::vector<Hole> holes, const std::vector<Moves> &fore, const std::vector<Moves> &back, const std::function<void()> &check) {
    Carried r{std::move(frames), std::move(holes)};
    const int n = int(r.frames.size());
    if (!n) return r;
    const int w = r.frames[0].w, h = r.frames[0].h;
    const std::size_t W = std::size_t(w);
    // Четыре точки вокруг; за краем — ноль
    const auto between = [&](double x, double y, auto &&at) {
        const double fx = std::floor(x), fy = std::floor(y), ax = x - fx, ay = y - fy;
        const int x0 = int(fx), y0 = int(fy);
        for (int j = 0; j < 2; ++j) for (int i = 0; i < 2; ++i) {
            const int cx = x0 + i, cy = y0 + j;
            if (cx >= 0 && cy >= 0 && cx < w && cy < h) at(std::size_t(cy) * W + std::size_t(cx), (i ? ax : 1 - ax) * (j ? ay : 1 - ay));
        }
    };
    for (const bool backwards : {true, false}) {
        const std::vector<Moves> &move = backwards ? fore : back, &other = backwards ? back : fore;
        for (int k = 1; k < n; ++k) {
            if (check) check();
            const int i = backwards ? n - 1 - k : k, last = backwards ? i + 1 : i - 1;
            const Moves &f = move[std::size_t(std::min(i, last))], &c = other[std::size_t(std::min(i, last))];
            Pixels &to = r.frames[std::size_t(i)];
            Hole &hole = r.left[std::size_t(i)];
            const Pixels &from = r.frames[std::size_t(last)];
            const Hole &shut = r.left[std::size_t(last)];
            for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
                const std::size_t at = std::size_t(y) * W + std::size_t(x);
                if (!hole[at]) continue;
                const double fx = f[at * 2], fy = f[at * 2 + 1], px = x + fx, py = y + fy;
                if (!(std::abs(px) < 1e6 && std::abs(py) < 1e6)) continue;
                double bx = 0, by = 0, closed = 0;
                between(px, py, [&](std::size_t j, double part) { bx += c[j * 2] * part; by += c[j * 2 + 1] * part; closed += shut[j] * part; });
                // Туда и обратно должно вернуть на место
                if (!((fx + bx) * (fx + bx) + (fy + by) * (fy + by) < .01 * (fx * fx + fy * fy + bx * bx + by * by) + .5) || closed > .1) continue;
                const int nx = int(std::nearbyint(px)), ny = int(std::nearbyint(py));
                if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;          // уехало за край: там брать нечего
                to.data[at] = from.data[std::size_t(ny) * W + std::size_t(nx)];
                hole[at] = 0;
            }
        }
    }
    return r;
}

Pixels filledOnce(const Pixels &p, const Hole &hole, const FillNet &net) {
    constexpr int n = kFillNet;
    constexpr std::size_t dots = std::size_t(n) * std::size_t(n);
    int x0 = p.w, y0 = p.h, x1 = 0, y1 = 0;
    for (int y = 0; y < p.h; ++y) for (int x = 0; x < p.w; ++x) if (hole[std::size_t(y) * std::size_t(p.w) + std::size_t(x)]) { x0 = std::min(x0, x); x1 = std::max(x1, x + 1); y0 = std::min(y0, y); y1 = std::max(y1, y + 1); }
    if (x0 >= x1) return p;
    // Вокруг — четверть стороны, но не меньше 32 точек: по ним нейросеть и рисует
    const double most = std::max(x1 - x0, y1 - y0), side = std::max(most * 1.5, most + 64), left = (x0 + x1 - side) / 2, top = (y0 + y1 - side) / 2, step = side / n;
    const auto fold = [](int v, int size) { const int t = 2 * size; v = (v % t + t) % t; return v < size ? v : t - 1 - v; };
    FillSheet s;
    s.rgb.resize(dots * 3);
    s.hole.resize(dots);
    const int fine = std::max(1, int(std::ceil(step)));    // уменьшая, берём среднее, а не каждую третью точку
    for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) {
        const std::size_t to = std::size_t(y) * std::size_t(n) + std::size_t(x);
        double sum[3] = {};
        for (int j = 0; j < fine; ++j) for (int i = 0; i < fine; ++i) {
            const int px = fold(int(std::floor(left + (x + (i + .5) / fine) * step)), p.w), py = fold(int(std::floor(top + (y + (j + .5) / fine) * step)), p.h);
            const std::size_t at = std::size_t(py) * std::size_t(p.w) + std::size_t(px);
            for (int c = 0; c < 3; ++c) sum[c] += double(p.data[at] >> c * 10 & 1023);
            if (hole[at]) s.hole[to] = 1;
        }
        for (std::size_t c = 0; c < 3; ++c) s.rgb[c * dots + to] = float(sum[c] / (1023. * fine * fine));
    }
    const std::vector<std::vector<float>> all = net({s});
    if (all.size() != 1 || all[0].size() != dots * 3) return p;
    const std::vector<float> &got = all[0];
    Pixels r = p;
    for (int y = y0; y < y1; ++y) for (int x = x0; x < x1; ++x) {
        const std::size_t at = std::size_t(y) * std::size_t(p.w) + std::size_t(x);
        if (!hole[at]) continue;
        const double u = std::clamp((x + .5 - left) / step - .5, 0., n - 1.001), v = std::clamp((y + .5 - top) / step - .5, 0., n - 1.001), fu = u - std::floor(u), fv = v - std::floor(v);
        const std::size_t a = std::size_t(v) * std::size_t(n) + std::size_t(u);
        std::uint32_t out = 3u << 30;
        for (std::size_t c = 0; c < 3; ++c) {
            const float *g = got.data() + c * dots + a;
            const double q = (g[0] * (1 - fu) + g[1] * fu) * (1 - fv) + (g[n] * (1 - fu) + g[n + 1] * fu) * fv;
            out |= std::uint32_t(std::clamp(q, 0., 1.) * 1023 + .5) << c * 10;
        }
        r.data[at] = out;
    }
    return r;
}

Carried carriedWhole(std::vector<Pixels> frames, std::vector<Hole> holes, const std::vector<Moves> &fore, const std::vector<Moves> &back, const FillNet &net, const std::function<void()> &check, int rounds) {
    Carried r = carried(std::move(frames), std::move(holes), fore, back, check);
    for (; net && rounds > 0; --rounds) {
        std::size_t worst = 0;
        std::ptrdiff_t most = 0;
        // Поровну — ближе к середине куска: оттуда нести недалеко в обе стороны
        const auto away = [&](std::size_t i) { return std::abs(std::ptrdiff_t(i) * 2 - std::ptrdiff_t(r.left.size())); };
        for (std::size_t i = 0; i < r.left.size(); ++i) { const auto c = std::count(r.left[i].begin(), r.left[i].end(), std::uint8_t(1)); if (c > most || (c && c == most && away(i) < away(worst))) { most = c; worst = i; } }
        if (!most) break;
        if (check) check();
        Pixels done = filledOnce(r.frames[worst], r.left[worst], net);
        if (done.data == r.frames[worst].data) break;
        r.frames[worst] = std::move(done);
        std::fill(r.left[worst].begin(), r.left[worst].end(), std::uint8_t(0));
        r = carried(std::move(r.frames), std::move(r.left), fore, back, check);
    }
    return r;
}

Seats seatsOf(int w, int h, const std::vector<Hole> &holes) {
    Seats s;
    const int nw = (w - 1) / 3 + 1, nh = (h - 1) / 3 + 1, ww = (nw + 8) / 9, wh = (nh + 4) / 5;
    s.wide = ww * 9;
    s.high = wh * 5;
    const std::int64_t none = std::int64_t(nw) * nh;
    const auto seat = [&](int y, int x) { y = (y + s.high) % s.high; x = (x + s.wide) % s.wide; return y < nh && x < nw ? std::int64_t(y) * nw + x : none; };
    for (int y = 0; y < s.high; ++y) for (int x = 0; x < s.wide; ++x) s.all.push_back(seat(y, x));
    // Место занято, если дыра есть в квадрате 7 × 7 вокруг каждой третьей точки
    std::vector<char> busy(std::size_t(ww) * std::size_t(wh));
    for (const Hole &m : holes) for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) if (m[std::size_t(y) * std::size_t(w) + std::size_t(x)])
        for (int b = std::max(0, (y - 1) / 3); b < nh && b * 3 <= y + 3; ++b) for (int a = std::max(0, (x - 1) / 3); a < nw && a * 3 <= x + 3; ++a)
            if (std::abs(b * 3 - y) <= 3 && std::abs(a * 3 - x) <= 3) busy[std::size_t(b / 5) * std::size_t(ww) + std::size_t(a / 9)] = 1;
    std::vector<int> close, rest;
    for (int i = 0; i < ww * wh; ++i) (busy[std::size_t(i)] ? close : rest).push_back(i);
    if (close.empty()) { close.push_back(0); rest.erase(rest.begin()); }
    while (close.size() % 4) close.push_back(close.back());
    if (rest.empty()) rest.push_back(close[0]);
    s.closeCount = std::int64_t(close.size());
    s.restCount = std::int64_t(rest.size());
    std::vector<std::int64_t> where(std::size_t(ww * wh), -1);
    for (std::size_t i = 0; i < rest.size(); ++i) where[std::size_t(rest[i])] = std::int64_t(close.size() + i);
    for (std::size_t i = close.size(); i--;) where[std::size_t(close[i])] = std::int64_t(i);
    const auto own = [&](int i, int dy, int dx, auto &&skip, std::vector<std::int64_t> &to) {
        for (int y = 0; y < 5; ++y) for (int x = 0; x < 9; ++x) if (!skip(y, x)) to.push_back(seat(i / ww * 5 + y - dy, i % ww * 9 + x - dx));
    };
    const auto keep = [](int, int) { return false; };
    for (const int i : close) {
        own(i, 0, 0, keep, s.close);
        for (const int dy : {-3, 3}) for (const int dx : {-5, 5})      // то, что уже есть в самом окне, второй раз не берётся
            own(i, dy, dx, [&](int y, int x) { return (dy < 0 ? y < 2 : y >= 3) && (dx < 0 ? x < 4 : x >= 5); }, s.close);
    }
    for (const int i : rest) own(i, 0, 0, keep, s.rest);
    for (int y = 0; y < nh; ++y) for (int x = 0; x < nw; ++x) s.order.push_back(where[std::size_t(y / 5 * ww + x / 9)] * 45 + y % 5 * 9 + x % 9);
    return s;
}

std::vector<float> seatCuts(int side) {
    const int n = ((side - 1) / 3 + 1) * 7;
    std::vector<float> m(std::size_t(n) * std::size_t(side));
    for (int i = 0; i < n; ++i) if (const int at = i / 7 * 3 + i % 7 - 3; at >= 0 && at < side) m[std::size_t(i) * std::size_t(side) + std::size_t(at)] = 1;
    return m;
}

std::vector<Sweep> sweeps(int frames, std::int64_t dots, int side) {
    constexpr std::int64_t kRoom = 7'000'000;              // точек за раз: около 1,5 ГБ видеопамяти, замерено на RTX 3050 Ti
    const int size = std::min(frames, int(std::clamp<std::int64_t>(kRoom / std::max<std::int64_t>(dots, 1), side * 2 + 1, side * 4)));
    std::vector<Sweep> r;
    for (int a = 0; a < frames;) {
        const int from = std::clamp(a - side, 0, frames - size), to = from + size == frames ? frames : from + size - side;
        r.push_back({from, size, {a, to}});
        a = to;
    }
    return r;
}
std::vector<Glance> glances(int frames) {
    std::vector<Glance> r;
    for (int f = 0; f < frames; f += 5) {
        Glance g;
        for (int i = std::max(0, f - 5); i <= std::min(frames - 1, f + 5); ++i) g.own.push_back(i);
        for (int i = 0; i < frames; i += 10) if (i < g.own.front() || i > g.own.back()) g.rare.push_back(i);
        if ((g.own.size() + g.rare.size()) % 2) {
            int more = 5;                                  // лишний — между десятыми
            while (more < frames && more >= g.own.front() && more <= g.own.back()) more += 10;
            if (more < frames) g.rare.insert(std::lower_bound(g.rare.begin(), g.rare.end(), more), more);
            else if (!g.rare.empty()) g.rare.pop_back();
        }
        r.push_back(std::move(g));
    }
    return r;
}

}  // namespace core
