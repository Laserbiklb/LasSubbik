#include "sheet.h"
#include <algorithm>
#include <cmath>

namespace core {
Plane Plane::then(const Plane &n) const {
    Plane r;
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) { double s = 0; for (int k = 0; k < 3; ++k) s += n.m[std::size_t(i * 3 + k)] * m[std::size_t(k * 3 + j)]; r.m[std::size_t(i * 3 + j)] = s; }
    return r;
}
Plane Plane::back() const {
    const auto &a = m;
    Plane r;
    r.m = {a[4] * a[8] - a[5] * a[7], a[2] * a[7] - a[1] * a[8], a[1] * a[5] - a[2] * a[4], a[5] * a[6] - a[3] * a[8], a[0] * a[8] - a[2] * a[6], a[2] * a[3] - a[0] * a[5], a[3] * a[7] - a[4] * a[6], a[1] * a[6] - a[0] * a[7], a[0] * a[4] - a[1] * a[3]};
    const double d = a[0] * r.m[0] + a[1] * r.m[3] + a[2] * r.m[6];
    for (double &x : r.m) x /= d;
    return r;
}

Plane Plane::zoomed(double k, double x, double y) const {
    Plane in, out;
    in.m = {1 / k, 0, -x / k, 0, 1 / k, -y / k, 0, 0, 1};
    out.m = {k, 0, x, 0, k, y, 0, 0, 1};
    return in.then(*this).then(out);
}

bool planeTo(const Frame &f, const std::array<Spot, 4> &q, Plane &r) {
    if (f.wide() < 1 || f.high() < 1) return false;
    // Обходит углы в одну сторону и нигде не складывается
    for (std::size_t i = 0; i < 4; ++i) {
        const Spot &a = q[i], &b = q[(i + 1) % 4], &c = q[(i + 2) % 4];
        const double turn = (b.x - a.x) * (c.y - b.y) - (b.y - a.y) * (c.x - b.x);
        if (!(turn > 1e-6 * std::max(1., f.wide() * f.high()))) return false;
    }
    // Единичный квадрат → четырёхугольник
    const double dx1 = q[1].x - q[2].x, dx2 = q[3].x - q[2].x, sx = q[0].x - q[1].x + q[2].x - q[3].x, dy1 = q[1].y - q[2].y, dy2 = q[3].y - q[2].y, sy = q[0].y - q[1].y + q[2].y - q[3].y;
    const double d = dx1 * dy2 - dx2 * dy1, g = (sx * dy2 - dx2 * sy) / d, h = (dx1 * sy - sx * dy1) / d;
    Plane one;
    one.m = {q[1].x - q[0].x + g * q[1].x, q[3].x - q[0].x + h * q[3].x, q[0].x, q[1].y - q[0].y + g * q[1].y, q[3].y - q[0].y + h * q[3].y, q[0].y, g, h, 1};
    Plane unit;
    unit.m = {1 / f.wide(), 0, -f.left / f.wide(), 0, 1 / f.high(), -f.top / f.high(), 0, 0, 1};
    r = unit.then(one);
    return true;
}
std::array<Spot, 4> cornersOf(const Json &j) {
    std::array<Spot, 4> r;
    if (j.isArray() && j.array().size() >= 8) for (std::size_t i = 0; i < 4; ++i) {
        const double x = j.array()[i * 2].toDouble(), y = j.array()[i * 2 + 1].toDouble();
        r[i] = {std::isfinite(x) ? x : 0, std::isfinite(y) ? y : 0};
    }
    return r;
}
Json cornersJson(const std::array<Spot, 4> &c) {
    Json::Array a;
    bool any = false;
    for (const Spot &s : c) for (const double v : {s.x, s.y}) { const double n = std::round(v * 100) / 100 + 0.; any = any || n != 0; a.push_back(n); }
    return any ? Json(std::move(a)) : Json();
}
bool perspective(const Frame &f, const Json &corners, double unit, Plane &r) {
    auto c = cornersOf(corners);
    if (std::all_of(c.begin(), c.end(), [](const Spot &s) { return s == Spot{}; })) return false;
    const Spot at[]{{f.left, f.top}, {f.right, f.top}, {f.right, f.bottom}, {f.left, f.bottom}};
    for (std::size_t i = 0; i < 4; ++i) c[i] = {at[i].x + c[i].x * unit, at[i].y + c[i].y * unit};
    return planeTo(f, c, r);
}

// ---------------------------------------------------------------- сетка

namespace {
std::array<double, 4> bern(double t) { const double s = 1 - t; return {s * s * s, 3 * s * s * t, 3 * s * t * t, t * t * t}; }
int pieceOf(const std::vector<double> &k, double t) { return std::clamp(int(std::upper_bound(k.begin(), k.end(), t) - k.begin()) - 1, 0, int(k.size()) - 2); }
double line(const std::vector<double> &k, int i) { const int p = std::min(i / 3, int(k.size()) - 2); return k[std::size_t(p)] + (k[std::size_t(p) + 1] - k[std::size_t(p)]) * (i - p * 3) / 3; }
}  // namespace

Mesh::Mesh(const Json &j) : off(16) {
    if (!j.isArray()) return;
    std::vector<double> d;
    for (const Json &x : j.array()) { const double v = x.toDouble(); d.push_back(std::isfinite(v) ? std::clamp(v, -1000., 1000.) : 0); }
    std::size_t from = 0;
    if (d.size() >= 3 && d[0] == -1) {
        const int nu = int(d[1]), nv = int(d[2]);
        if (nu < 1 || nv < 1 || nu > kMost || nv > kMost || d.size() < std::size_t(5 + nu + nv)) return;
        const std::vector<double> a(d.begin() + 3, d.begin() + 4 + nu), b(d.begin() + 4 + nu, d.begin() + 5 + nu + nv);
        const auto good = [](const std::vector<double> &k) { return k.front() == 0 && k.back() == 1 && std::adjacent_find(k.begin(), k.end(), [](double x, double y) { return y - x < 1e-4; }) == k.end(); };
        if (!good(a) || !good(b)) return;
        us = a;
        vs = b;
        from = std::size_t(5 + nu + nv);
    }
    off.assign(std::size_t(rows()) * cols(), {});
    for (std::size_t i = 0; i < off.size() && from + i * 2 + 1 < d.size(); ++i) off[i] = {d[from + i * 2], d[from + i * 2 + 1]};
}
bool Mesh::bent() const { return std::any_of(off.begin(), off.end(), [](const Spot &s) { return std::abs(s.x) > 1e-9 || std::abs(s.y) > 1e-9; }); }
Json Mesh::json() const {
    const bool plain = us.size() == 2 && vs.size() == 2;
    if (plain && !bent()) return {};
    Json::Array a;
    const auto put = [&](double v, double by) { a.push_back(std::round(v * by) / by + 0.); };
    if (!plain) {
        a.push_back(-1.); a.push_back(double(us.size() - 1)); a.push_back(double(vs.size() - 1));
        for (const auto *k : {&us, &vs}) for (const double v : *k) put(v, 1e6);
    }
    for (const Spot &s : off) { put(s.x, 1e5); put(s.y, 1e5); }
    return a;
}
Spot Mesh::flat(int i) const { return {line(us, i % cols()), line(vs, i / cols())}; }
Spot Mesh::at(double u, double v) const {
    const double uc = std::clamp(u, 0., 1.), vc = std::clamp(v, 0., 1.);
    const int pu = pieceOf(us, uc), pv = pieceOf(vs, vc), n = cols();
    const std::size_t a = std::size_t(pu), b = std::size_t(pv);
    const auto bu = bern((uc - us[a]) / (us[a + 1] - us[a])), bv = bern((vc - vs[b]) / (vs[b + 1] - vs[b]));
    Spot r{u, v};                                  // ровная часть сама собой: точки стоят по третям
    for (int y = 0; y < 4; ++y) for (int x = 0; x < 4; ++x) {
        const Spot &s = off[std::size_t((pv * 3 + y) * n + pu * 3 + x)];
        const double w = bu[std::size_t(x)] * bv[std::size_t(y)];
        r.x += s.x * w;
        r.y += s.y * w;
    }
    return r;
}
Spot Mesh::beyond(double u, double v) const {
    const double uc = std::clamp(u, 0., 1.), vc = std::clamp(v, 0., 1.);
    Spot r = at(uc, vc);
    const Spot p = r;
    constexpr double e = 1e-5;
    if (u != uc) { const double s = u < uc ? e : -e; const Spot q = at(uc + s, vc); r.x += (q.x - p.x) / s * (u - uc); r.y += (q.y - p.y) / s * (u - uc); }
    if (v != vc) { const double s = v < vc ? e : -e; const Spot q = at(uc, vc + s); r.x += (q.x - p.x) / s * (v - vc); r.y += (q.y - p.y) / s * (v - vc); }
    return r;
}
bool Mesh::inverse(const Spot &to, double &u, double &v) const {
    // Самое близкое из редких мест, потом несколько шагов Ньютона
    double best = 1e300;
    for (int i = 0; i <= 24; ++i) for (int j = 0; j <= 24; ++j) { const Spot p = at(j / 24., i / 24.); const double d = std::hypot(p.x - to.x, p.y - to.y); if (d < best) { best = d; u = j / 24.; v = i / 24.; } }
    for (int i = 0; i < 12; ++i) {
        const double e = 1e-4;
        const Spot p = at(u, v), a = at(u + e, v), b = at(u, v + e);
        const double xx = (a.x - p.x) / e, yx = (a.y - p.y) / e, xy = (b.x - p.x) / e, yy = (b.y - p.y) / e, d = xx * yy - xy * yx;
        if (std::abs(d) < 1e-9) break;
        const double dx = to.x - p.x, dy = to.y - p.y;
        u = std::clamp(u + (dx * yy - dy * xy) / d, -.5, 1.5);
        v = std::clamp(v + (dy * xx - dx * yx) / d, -.5, 1.5);
    }
    const Spot p = at(u, v);
    return std::hypot(p.x - to.x, p.y - to.y) < 1e-3 && u >= -1e-6 && u <= 1 + 1e-6 && v >= -1e-6 && v <= 1 + 1e-6;
}
void Mesh::pull(double u, double v, const Spot &by) {
    // Каждая точка сдвигается по тому, как влияет на это место; само место уходит ровно на by
    const int pu = pieceOf(us, u), pv = pieceOf(vs, v), n = cols();
    const std::size_t a = std::size_t(pu), b = std::size_t(pv);
    const auto bu = bern((u - us[a]) / (us[a + 1] - us[a])), bv = bern((v - vs[b]) / (vs[b + 1] - vs[b]));
    double sum = 0;
    for (const double x : bu) for (const double y : bv) sum += x * y * x * y;
    for (int y = 0; y < 4; ++y) for (int x = 0; x < 4; ++x) {
        Spot &s = off[std::size_t((pv * 3 + y) * n + pu * 3 + x)];
        const double w = bu[std::size_t(x)] * bv[std::size_t(y)] / sum;
        s.x += by.x * w;
        s.y += by.y * w;
    }
}
std::vector<int> Mesh::moved(int i) const {
    const int n = cols(), r = i / n, c = i % n;
    if (r % 3 || c % 3) return {i};
    std::vector<int> all;
    for (int y = std::max(0, r - 1); y <= std::min(rows() - 1, r + 1); ++y) for (int x = std::max(0, c - 1); x <= std::min(n - 1, c + 1); ++x) all.push_back(y * n + x);
    return all;
}
bool Mesh::split(double u, double v) {
    const auto cut = [this](bool across, double t) {
        std::vector<double> &k = across ? us : vs;
        const std::size_t p = std::size_t(pieceOf(k, t));
        if (t - k[p] < kGap || k[p + 1] - t < kGap || int(k.size()) - 1 >= kMost) return false;
        const double s = (t - k[p]) / (k[p + 1] - k[p]);
        const int n = cols(), lines = across ? rows() : n, along = across ? n : rows();
        std::vector<Spot> all(off.size());
        for (std::size_t i = 0; i < all.size(); ++i) all[i] = point(int(i));
        const auto was = [&](int l, int i) { return all[std::size_t(across ? l * n + i : i * n + l)]; };
        std::vector<std::vector<Spot>> now(static_cast<std::size_t>(lines));
        const auto mix = [s](const Spot &a, const Spot &b) { return Spot{a.x + (b.x - a.x) * s, a.y + (b.y - a.y) * s}; };
        for (int l = 0; l < lines; ++l) {          // де Кастельжо
            const int f = int(p) * 3;
            const Spot a = was(l, f), b = was(l, f + 1), c = was(l, f + 2), d = was(l, f + 3), ab = mix(a, b), bc = mix(b, c), cd = mix(c, d), x = mix(ab, bc), y = mix(bc, cd);
            auto &o = now[std::size_t(l)];
            for (int i = 0; i < f; ++i) o.push_back(was(l, i));
            o.insert(o.end(), {a, ab, x, mix(x, y), y, cd, d});
            for (int i = f + 4; i < along; ++i) o.push_back(was(l, i));
        }
        k.insert(k.begin() + std::ptrdiff_t(p) + 1, t);
        off.assign(std::size_t(rows()) * cols(), {});
        for (std::size_t i = 0; i < off.size(); ++i) {
            const int r = int(i) / cols(), c = int(i) % cols();
            const Spot q = now[std::size_t(across ? r : c)][std::size_t(across ? c : r)], f = flat(int(i));
            off[i] = {q.x - f.x, q.y - f.y};
        }
        return true;
    };
    const bool a = cut(true, u), b = cut(false, v);
    return a || b;
}
bool Mesh::extra(int i) const { const int r = i / cols(), c = i % cols(); return (r % 3 == 0 && r > 0 && r < rows() - 1) || (c % 3 == 0 && c > 0 && c < cols() - 1); }
bool Mesh::drop(int index) {
    if (!extra(index)) return false;
    const int n = cols(), r = index / n, c = index % n;
    const bool byC = c % 3 == 0 && c > 0 && c < n - 1, byR = r % 3 == 0 && r > 0 && r < rows() - 1;
    std::vector<Spot> keep;
    for (int y = 0; y < rows(); ++y) for (int x = 0; x < n; ++x) if (!(byC && std::abs(x - c) <= 1) && !(byR && std::abs(y - r) <= 1)) keep.push_back(point(y * n + x));
    if (byC) us.erase(us.begin() + c / 3);
    if (byR) vs.erase(vs.begin() + r / 3);
    off.assign(keep.size(), {});
    for (std::size_t i = 0; i < off.size(); ++i) { const Spot f = flat(int(i)); off[i] = {keep[i].x - f.x, keep[i].y - f.y}; }
    return true;
}

Mesh bendMesh(Bend shape, double power, bool upright, double ratio) {
    const double v = std::clamp(power, -100., 100.) / 100;
    Mesh m;
    if (shape == Bend::None || std::abs(v) < 1e-6 || !(ratio > 0) || !std::isfinite(ratio)) return m;
    if (shape == Bend::Twist) upright = false;     // в Photoshop «По вертикали» его не меняет
    const double k = upright ? 1 / ratio : ratio, w = std::abs(v) * 3.14159265358979323846 / 2, side = v < 0 ? -1 : 1;
    // Дуга одной кривой: половина угла w, хорда — ширина рамки; ручка длиной 4/3·tg(w/2) радиуса
    const double hand = 4. / 3 * std::tan(w / 2), radius = .5 / std::sin(w), hx = hand * radius * std::cos(w), hy = hand * radius * std::sin(w) * k;
    for (int j = 0; j < 4; ++j) for (int i = 0; i < 4; ++i) {
        const double x = i / 3., y = j / 3.;
        const bool cx = i == 1 || i == 2, cy = j == 1 || j == 2;       // средние столбцы и строки
        const double ox = 2 * x - 1, oy = 2 * y - 1;                   // в какую сторону от середины
        Spot q{x, y};
        switch (shape) {
        case Bend::Arc: {                          // внутренний край прежней ширины, внешний — на высоту рамки дальше
            const double off = (v > 0 ? 1 - y : y) / k, r = radius + off, edge = -off * std::sin(w), in = cx ? hand * r : 0;
            const double px = edge + in * std::cos(w), py = (off * std::cos(w) + in * std::sin(w)) * k;
            q = {i < 2 ? px : 1 - px, v > 0 ? 1 - py : py};
            break;
        }
        case Bend::Arch: if (cx) q = {i == 1 ? hx : 1 - hx, y - side * hy}; break;
        case Bend::Bulge: if (cx) q = {i == 1 ? hx : 1 - hx, y + side * hy * oy}; break;
        case Bend::Wave: if (cx && cy) q.y -= 4 * v * ox; break;
        case Bend::Flag: if (cx) q.y += 6 * v * ox; break;
        case Bend::Fisheye: if (cx && cy) q = {x + 2 * v * ox, y + 2 * v * oy}; break;
        case Bend::Inflate: if (cy) q.x += v / 3 * ox; if (cx) q.y += v / 3 * oy; break;
        case Bend::Squeeze: if (cy) q.x -= v / 3 * ox; if (cx) q.y += v / 3 * oy; break;
        case Bend::Twist: if (cx && cy) { if ((i == j) == (v < 0)) q.y += 3 * -std::abs(v) * oy; else q.x += 3 * -std::abs(v) * ox; } break;       // каждая точка идёт к соседней: по часовой или против
        case Bend::Rise: q.y += i < 2 ? 2 * v : 0; break;            // правый край стоит
        case Bend::None: break;
        }
        m.off[std::size_t(upright ? i * 4 + j : j * 4 + i)] = upright ? Spot{q.y - y, q.x - x} : Spot{q.x - x, q.y - y};
    }
    return m;
}
bool sameLines(const Mesh &a, const Mesh &b) { return a.us == b.us && a.vs == b.vs; }

}  // namespace core
