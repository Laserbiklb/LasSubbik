#include "surface.h"
#include "keyrules.h"
#include "sequence.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <random>

namespace core {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kThin = .0012;                            // насколько угол может уйти, если ключ убрать: доля кадра
constexpr double kStraight = .6;                           // за весь проход повернулся меньше — не поворачивался вовсе, градусы
constexpr std::int64_t kStart = kFlicks / 25;

Plane turnedBy(double turn, double size, const Spot &from, const Spot &to) {
    const double c = std::cos(turn * kPi / 180) * size, s = std::sin(turn * kPi / 180) * size;
    Plane r;
    r.m = {c, -s, to.x - c * from.x + s * from.y, s, c, to.y - s * from.x - c * from.y, 0, 0, 1};
    return r;
}
std::optional<Moved> likeness(const std::vector<Pair> &v) {
    if (v.size() < 2) return {};
    Spot a, b;
    for (const Pair &p : v) { a.x += p.was.x; a.y += p.was.y; b.x += p.now.x; b.y += p.now.y; }
    const double n = double(v.size());
    a = {a.x / n, a.y / n};
    b = {b.x / n, b.y / n};
    double c = 0, s = 0, d = 0;
    for (const Pair &p : v) {
        const double x = p.was.x - a.x, y = p.was.y - a.y, u = p.now.x - b.x, w = p.now.y - b.y;
        c += x * u + y * w;
        s += x * w - y * u;
        d += x * x + y * y;
    }
    if (d < 1e-9) return {};
    Moved r;
    r.size = std::hypot(c, s) / d;
    r.turn = std::atan2(s, c) * 180 / kPi;
    if (r.size < 1e-6) return {};
    r.plane = turnedBy(r.turn, r.size, a, b);
    return r;
}
std::optional<Moved> lean(const std::vector<Pair> &v) {
    if (v.size() < 4) return {};
    // Около нуля и размером в единицу: иначе уравнения теряют точность
    const auto around = [&](auto get) {
        Spot c;
        for (const Pair &p : v) { c.x += get(p).x / double(v.size()); c.y += get(p).y / double(v.size()); }
        double k = 0;
        for (const Pair &p : v) k += std::hypot(get(p).x - c.x, get(p).y - c.y) / double(v.size());
        Plane r;
        r.m = {1 / k, 0, -c.x / k, 0, 1 / k, -c.y / k, 0, 0, 1};
        return std::pair(r, k);
    };
    const auto [a, ka] = around([](const Pair &p) { return p.was; });
    const auto [b, kb] = around([](const Pair &p) { return p.now; });
    if (!(ka > 1e-6) || !(kb > 1e-6)) return {};
    std::array<std::array<double, 9>, 8> e{};
    for (const Pair &p : v) {
        const Spot s = a(p.was.x, p.was.y), t = b(p.now.x, p.now.y);
        const double row[2][9]{{s.x, s.y, 1, 0, 0, 0, -t.x * s.x, -t.x * s.y, t.x}, {0, 0, 0, s.x, s.y, 1, -t.y * s.x, -t.y * s.y, t.y}};
        for (const auto &q : row) for (std::size_t i = 0; i < 8; ++i) for (std::size_t j = 0; j < 9; ++j) e[i][j] += q[i] * q[j];
    }
    for (std::size_t i = 0; i < 8; ++i) {
        std::size_t top = i;
        for (std::size_t k = i + 1; k < 8; ++k) if (std::abs(e[k][i]) > std::abs(e[top][i])) top = k;
        if (std::abs(e[top][i]) < 1e-9) return {};
        std::swap(e[i], e[top]);
        for (std::size_t k = 0; k < 8; ++k) if (k != i) { const double q = e[k][i] / e[i][i]; for (std::size_t j = i; j < 9; ++j) e[k][j] -= q * e[i][j]; }
    }
    Plane mid;
    for (std::size_t i = 0; i < 8; ++i) mid.m[i] = e[i][8] / e[i][i];
    mid.m[8] = 1;
    Moved r;
    r.plane = a.then(mid).then(b.back());
    if (!(std::abs(r.plane.m[8]) > 1e-12)) return {};
    const double k = r.plane.m[8];
    for (double &x : r.plane.m) { x /= k; if (!std::isfinite(x)) return {}; }
    return r;
}
void agree(Moved &m, const std::vector<Pair> &all, double reach) {
    m.good.assign(all.size(), false);
    m.count = 0;
    for (std::size_t i = 0; i < all.size(); ++i) {
        if (!(m.plane.depth(all[i].was.x, all[i].was.y) > 0)) continue;
        const Spot s = m.plane(all[i].was.x, all[i].was.y);
        if (std::hypot(s.x - all[i].now.x, s.y - all[i].now.y) <= reach) { m.good[i] = true; ++m.count; }
    }
}
bool inShape(const MaskLook &l, double u, double v) {
    if (u < 0 || v < 0 || u > 1 || v > 1) return false;
    if (l.form == MaskForm::Oval) return std::hypot(u - .5, v - .5) <= .5;
    if (l.form != MaskForm::Poly || l.points.size() < 3) return true;
    bool in = false;
    for (std::size_t i = 0, k = l.points.size() - 1; i < l.points.size(); k = i++) {
        const Spot &a = l.points[i], &b = l.points[k];
        if ((a.y > v) != (b.y > v) && u < (b.x - a.x) * (v - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}
std::vector<Spot> outline(const MaskLook &l) {
    if (l.form == MaskForm::Poly && l.points.size() >= 3) return l.points;
    std::vector<Spot> r;
    if (l.form == MaskForm::Oval) for (int i = 0; i < 72; ++i) r.push_back({.5 + std::cos(2 * kPi * i / 72) / 2, .5 + std::sin(2 * kPi * i / 72) / 2});
    else r = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    return r;
}
Corners boxCorners(const Spot &c, double w, double h, double turn) {
    const Plane r = turnedBy(turn, 1, {0, 0}, c);
    return {r(-w / 2, -h / 2), r(w / 2, -h / 2), r(w / 2, h / 2), r(-w / 2, h / 2)};
}
// Ключи, без которых прямой переход ушёл бы дальше допуска. shape(i, a, b, k) — углы на i, если идти от a к b, k — доля пути
template <class F> std::vector<std::size_t> needed(std::size_t n, const std::vector<Corners> &real, double w, double h, const F &between) {
    std::vector<bool> keep(n);
    keep.front() = keep.back() = true;
    std::vector<std::pair<std::size_t, std::size_t>> parts{{0, n - 1}};
    while (!parts.empty()) {
        const auto [a, b] = parts.back();
        parts.pop_back();
        double worst = kThin;
        std::size_t at = 0;
        for (std::size_t i = a + 1; i < b; ++i) {
            const Corners c = between(i, a, b);
            for (std::size_t k = 0; k < 4; ++k) if (const double d = std::max(std::abs(c[k].x - real[i][k].x) / w, std::abs(c[k].y - real[i][k].y) / h); d > worst) { worst = d; at = i; }
        }
        if (at) { keep[at] = true; parts.push_back({a, at}); parts.push_back({at, b}); }
    }
    std::vector<std::size_t> r;
    for (std::size_t i = 0; i < n; ++i) if (keep[i]) r.push_back(i);
    return r;
}
}  // namespace

std::optional<Moved> movedAs(const std::vector<Pair> &all, double reach, bool surface) {
    const std::size_t n = all.size(), least = surface ? 4 : 2;
    if (n < least) return {};
    std::optional<Moved> best;
    const auto attempt = [&](const std::vector<Pair> &few) {
        auto m = surface ? lean(few) : likeness(few);
        if (!m) return;
        agree(*m, all, reach);
        if (!best || m->count > best->count) best = std::move(m);
    };
    if (!surface) { for (std::size_t i = 0; i < n; ++i) for (std::size_t k = i + 1; k < n; ++k) attempt({all[i], all[k]}); }
    else {
        attempt(all);
        std::mt19937 dice(5);                              // всегда одинаковый: то же видео — тот же ответ
        for (int i = 0; i < 500; ++i) {
            std::array<std::size_t, 4> at{};
            for (std::size_t k = 0; k < 4; ++k) { bool again; do { at[k] = dice() % n; again = false; for (std::size_t j = 0; j < k; ++j) again = again || at[j] == at[k]; } while (again); }
            attempt({all[at[0]], all[at[1]], all[at[2]], all[at[3]]});
        }
    }
    // По всем согласным сразу: так точнее, чем по двум или четырём
    for (int i = 0; best && i < 4; ++i) {
        std::vector<Pair> good;
        for (std::size_t k = 0; k < n; ++k) if (best->good[k]) good.push_back(all[k]);
        auto m = surface ? lean(good) : likeness(good);
        if (!m) break;
        agree(*m, all, reach);
        if (m->count < best->count) break;
        const bool same = m->good == best->good;
        best = std::move(m);
        if (same) break;
    }
    if (!best || best->count < int(least)) return {};
    return best;
}

MaskBox trackBox(const Project &p, const Mask &m, std::int64_t time) {
    const double w = p.settings()->width, h = p.settings()->height;
    const MaskBox own = maskBox(m, lookAt(m, time), time, w, h);
    const Ride d = rideNow(p, m.bind, time);
    if (d.still() || own.free) return carried(own, d);
    MaskBox r = own;
    const Spot c = d.plane(own.cx, own.cy);
    r.cx = c.x;
    r.cy = c.y;
    r.w *= d.size;
    r.h *= d.size;
    r.turn += d.turn;
    r.at = boxCorners(c, r.w, r.h, r.turn);
    return r;
}

std::vector<Spot> trackDots(const MaskLook &l, const MaskBox &b, double w, double h, int most) {
    Plane to;
    if (!planeOf(b.at, to)) return {};
    std::vector<Spot> r;
    for (int n = 8; n <= 40; n += n < 16 ? 1 : 4) {
        r.clear();
        for (int j = 0; j < n; ++j) for (int i = 0; i < n; ++i) {
            const double u = .02 + .96 * i / (n - 1), v = .02 + .96 * j / (n - 1);
            if (!inShape(l, u, v)) continue;
            const Spot s = to(u, v);
            if (s.x >= 0 && s.y >= 0 && s.x < w && s.y < h) r.push_back(s);
        }
        if (int(r.size()) >= most) break;
    }
    if (int(r.size()) <= most) return r;
    std::vector<Spot> few;
    for (int i = 0; i < most; ++i) few.push_back(r[std::size_t((double(i) + .5) * double(r.size()) / most)]);
    return few;
}
double quadArea(const Corners &c) { double s = 0; for (std::size_t i = 0; i < 4; ++i) s += c[i].x * c[(i + 1) % 4].y - c[(i + 1) % 4].x * c[i].y; return s / 2; }
bool quadGood(const Corners &c) {
    for (std::size_t i = 0; i < 4; ++i) {
        const Spot &a = c[i], &b = c[(i + 1) % 4], &d = c[(i + 2) % 4];
        if (!((b.x - a.x) * (d.y - b.y) - (b.y - a.y) * (d.x - b.x) > 0)) return false;
    }
    return true;
}

int putPath(Project &p, const Id &mask, std::vector<PathAt> path, std::int64_t begin, bool surface) {
    auto was = p.get<Mask>(mask);
    const auto lane = was ? p.get<Track>(was->track) : nullptr;
    if (!was || !lane || lane->locked) return 0;
    const Grid g(p);
    const double w = p.settings()->width, h = p.settings()->height;
    std::erase_if(path, [&](const PathAt &a) { const std::int64_t t = g.time(a.frame); return t < was->start || t > was->end; });
    std::sort(path.begin(), path.end(), [](const PathAt &a, const PathAt &b) { return a.frame < b.frame; });
    if (path.size() < 2) return 0;
    const std::int64_t started = g.time(begin);
    const MaskBox from = trackBox(p, *was, started);
    const MaskLook then = lookAt(*was, started);
    const std::size_t n = path.size();

    // ---- сгладить: два кадра в каждую сторону, только годные
    const bool still = !surface && std::all_of(path.begin(), path.end(), [](const PathAt &a) { return std::abs(a.turn) < kStraight; });
    struct Shape { Spot middle; double turn = 0, size = 1; Corners at; };
    std::vector<Shape> raw(n), v(n);
    for (std::size_t i = 0; i < n; ++i) {
        raw[i].middle = path[i].plane(from.cx, from.cy);
        raw[i].turn = still ? 0 : path[i].turn;
        raw[i].size = path[i].size;
        for (std::size_t k = 0; k < 4; ++k) raw[i].at[k] = path[i].plane(from.at[k].x, from.at[k].y);
    }
    for (std::size_t i = 0; i < n; ++i) {
        Shape s{{0, 0}, 0, 0, {}};
        double all = 0;
        for (std::size_t k = i > 2 ? i - 2 : 0; k < std::min(n, i + 3); ++k) {
            const double far_ = double(path[k].frame - path[i].frame);
            if (std::abs(far_) > 2) continue;
            // У краёв прохода окно остаётся ровным: иначе первый кадр уехал бы вслед за движением
            const std::int64_t mirror = 2 * path[i].frame - path[k].frame;
            if (k != i && !std::any_of(path.begin() + std::ptrdiff_t(i > 2 ? i - 2 : 0), path.begin() + std::ptrdiff_t(std::min(n, i + 3)), [&](const PathAt &a) { return a.frame == mirror; })) continue;
            const double q = std::exp(-.5 * far_ * far_);
            all += q;
            s.middle.x += raw[k].middle.x * q;
            s.middle.y += raw[k].middle.y * q;
            s.turn += raw[k].turn * q;
            s.size += raw[k].size * q;
            for (std::size_t c = 0; c < 4; ++c) { s.at[c].x += raw[k].at[c].x * q; s.at[c].y += raw[k].at[c].y * q; }
        }
        v[i] = {{s.middle.x / all, s.middle.y / all}, s.turn / all, s.size / all, s.at};
        for (Spot &c : v[i].at) c = {c.x / all, c.y / all};
        if (!surface) {
            if (from.free) { const Plane q = turnedBy(v[i].turn, v[i].size, {from.cx, from.cy}, v[i].middle); for (std::size_t c = 0; c < 4; ++c) v[i].at[c] = q(from.at[c].x, from.at[c].y); }
            else v[i].at = boxCorners(v[i].middle, from.w * v[i].size, from.h * v[i].size, from.turn + v[i].turn);
        }
    }

    // ---- форма от нейросети и перспектива: на каждом кадре свой контур
    if (surface && formed(*was)) {
        std::vector<FormAt> lines;
        const std::vector<Spot> edge = outline(then);
        for (std::size_t i = 0; i < n; ++i) {
            Plane to;
            if (!planeOf(v[i].at, to)) continue;
            FormAt f{path[i].frame, {}};
            for (const Spot &s : edge) { const Spot q = to(s.x, s.y); f.line.push_back({q.x / w, q.y / h}); }
            lines.push_back(std::move(f));
        }
        return putForms(p, mask, lines, begin);
    }
    const bool free = surface || from.free, contour = formed(*was);
    if (free && !lookOf(*was).corners) { freeCorners(p, mask); was = p.get<Mask>(mask); }

    // ---- какие ключи нужны
    std::vector<std::size_t> keep;
    if (contour) for (std::size_t i = 0; i < n; ++i) keep.push_back(i);
    else {
        std::vector<Corners> real;
        for (const Shape &s : v) real.push_back(s.at);
        keep = needed(n, real, w, h, [&](std::size_t i, std::size_t a, std::size_t b) {
            const double k = double(path[i].frame - path[a].frame) / double(path[b].frame - path[a].frame);
            const auto mix = [k](double x, double y) { return x + (y - x) * k; };
            Corners c;
            if (free) { for (std::size_t q = 0; q < 4; ++q) c[q] = {mix(v[a].at[q].x, v[b].at[q].x), mix(v[a].at[q].y, v[b].at[q].y)}; return c; }
            const double size = mix(v[a].size, v[b].size);
            return boxCorners({mix(v[a].middle.x, v[b].middle.x), mix(v[a].middle.y, v[b].middle.y)}, from.w * size, from.h * size, from.turn + mix(v[a].turn, v[b].turn));
        });
    }

    // ---- в собственные координаты маски и в ключи
    Mask m = *was;
    const MaskLook old = lookOf(m);
    const std::int64_t half = g.time(1) / 2, first = g.time(path.front().frame) - m.start, last = g.time(path.back().frame) - m.start;
    std::vector<std::int64_t> rest;
    for (const std::int64_t at : m.keys.frames()) if (at < first - half || at > last + half) rest.push_back(at);
    if (m.keys.empty() && started - m.start > kStart && first > half) rest.push_back(0);
    std::vector<std::pair<std::int64_t, MaskLook>> now;
    bool turned = m.keys.find("turn") != nullptr;
    for (const std::size_t i : keep) {
        const std::int64_t t = g.time(path[i].frame);
        const Ride d = rideNow(p, m.bind, t);
        MaskLook l = old;
        if (free) {
            Corners c = v[i].at;
            if (!d.still() && !d.flat()) { const Plane q = d.plane.back(); for (Spot &s : c) s = q(s.x, s.y); }
            for (Spot &s : c) s = {s.x / w, s.y / h};
            l.corners = c;
        } else {
            const Spot c = d.flat() ? v[i].middle : d.back(v[i].middle);
            const double k = d.flat() ? 1 : d.size;
            l.middle = {c.x / w, c.y / h};
            l.size = {from.w * v[i].size / k / w, from.h * v[i].size / k / h};
            l.turn = from.turn + v[i].turn - d.turn;
            turned = turned || std::abs(l.turn - old.turn) > 1e-9;
            if (contour) { l.form = MaskForm::Poly; l.points = outline(then); }
        }
        now.push_back({t - m.start, std::move(l)});
    }
    for (const char *name : {"place", "size", "turn", "form", "corners"}) {
        const std::string row = name;
        if (free != (row == "corners") || (row == "turn" && !turned) || (row == "form" && !contour)) continue;
        Row to;
        to.blend = row == "form" ? Blend::Step : Blend::Number;
        if (const Row *r = m.keys.find(row)) { for (const AnimKey &k : r->keys) if (k.at < first - half || k.at > last + half) to.keys.push_back(k); }
        else for (const std::int64_t at : rest) { AnimKey k; k.at = at; k.value = maskValue(old, row); to.keys.push_back(std::move(k)); }
        for (const auto &[at, l] : now) { AnimKey k; k.at = at; k.value = maskValue(l, row); to.keys.push_back(std::move(k)); }
        std::sort(to.keys.begin(), to.keys.end(), [](const AnimKey &a, const AnimKey &b) { return a.at < b.at; });
        m.keys.set(row, std::move(to));
    }
    now.front().second.tracked = true;
    setLook(m, now.front().second);
    p.put(std::move(m));
    return int(now.size());
}

}  // namespace core
