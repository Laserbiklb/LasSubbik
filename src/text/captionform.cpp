#include "captionform.h"
#include <algorithm>
#include <cmath>
#include <map>

namespace letters {
using namespace core;

Mesh bendOf(const Laid &l, const CueStyle &s) {
    const double w = l.frame.right - l.frame.left, h = l.frame.bottom - l.frame.top;
    return s.bend && w >= 1 && h >= 1 ? bendMesh(Bend(std::clamp(s.bend, 0, kBends - 1)), s.bendPower, s.bendUpright, w / h) : Mesh();
}
Bounds bentFrame(const Laid &l, const CueStyle &s) {
    const Mesh m = bendOf(l, s);
    const Bounds &f = l.frame;
    if (!m.bent()) return f;
    Bounds r{1e300, 1e300, -1e300, -1e300};
    constexpr int n = 32;                          // внутри лист бывает дальше края: у «Рыбьего глаза» и «Волны»
    for (int j = 0; j <= n; ++j) for (int i = 0; i <= n; ++i) {
        const Spot q = m.at(double(i) / n, double(j) / n);
        const double x = f.left + q.x * (f.right - f.left), y = f.top + q.y * (f.bottom - f.top);
        r = {std::min(r.left, x), std::min(r.top, y), std::max(r.right, x), std::max(r.bottom, y)};
    }
    return r;
}

Form::Form(const Laid &l, const CueStyle &s) : m_frame{l.frame.left, l.frame.top, l.frame.right, l.frame.bottom}, m_mesh(s.bend ? bendOf(l, s) : Mesh(s.mesh)) { settle(s, l.scale, {(m_frame.left + m_frame.right) / 2, (m_frame.top + m_frame.bottom) / 2}); }
Form::Form(const Frame &f, const CueStyle &s, double unit, const Spot &pivot) : m_frame(f), m_mesh(s.bend ? bendMesh(Bend(std::clamp(s.bend, 0, kBends - 1)), s.bendPower, s.bendUpright, f.wide() / std::max(1e-3, f.high())) : Mesh(s.mesh)) { settle(s, unit, pivot); }
void Form::settle(const CueStyle &s, double unit, const Spot &pivot) {
    m_kx = std::max(.05, s.wide / 100);
    m_ky = std::max(.05, s.high / 100);
    m_cx = pivot.x;
    m_cy = pivot.y;
    m_turn = s.turn;
    const double a = s.turn * 3.14159265358979323846 / 180;
    m_co = std::cos(a);
    m_si = std::sin(a);
    m_leans = perspective(m_frame, s.corners, unit, m_lean);
    if (m_leans) m_back = m_lean.back();
}
Point Form::out(double x, double y) const {
    const double dx = (x - m_cx) * m_kx, dy = m_frame.bottom + (y - m_frame.bottom) * m_ky - m_cy;
    return {m_cx + dx * m_co - dy * m_si, m_cy + dx * m_si + dy * m_co};
}
Point Form::on(const Spot &q) const {
    double x = m_frame.left + q.x * m_frame.wide(), y = m_frame.top + q.y * m_frame.high();
    if (m_leans) {                                 // за спиной — просто очень далеко
        const auto &a = m_lean.m;
        const double w = std::max(1e-3, m_lean.depth(x, y)), px = (a[0] * x + a[1] * y + a[2]) / w;
        y = (a[3] * x + a[4] * y + a[5]) / w;
        x = px;
    }
    return out(x, y);
}
Spot Form::plain(double x, double y) const {
    const double dx = x - m_cx, dy = y - m_cy, rx = dx * m_co + dy * m_si, ry = m_cy - dx * m_si + dy * m_co;
    return {m_cx + rx / m_kx, m_frame.bottom + (ry - m_frame.bottom) / m_ky};
}
Spot Form::under(double x, double y) const {
    Spot q = plain(x, y);
    if (m_leans) {
        const double w = m_back.depth(q.x, q.y);
        const Spot far_ = q;
        q = m_back(q.x, q.y);
        // За горизонтом листа нет: место остаётся там, где мышь
        if (!(w > 1e-9) || !std::isfinite(q.x) || !std::isfinite(q.y)) q = far_;
    }
    return {(q.x - m_frame.left) / std::max(1., m_frame.wide()), (q.y - m_frame.top) / std::max(1., m_frame.high())};
}
bool Form::at(double x, double y, double &u, double &v) const { return m_mesh.inverse(under(x, y), u, v); }

bool Form::hugs(std::array<Spot, 4> &q) const {
    const Spot at_[]{m_mesh.at(0, 0), m_mesh.at(1, 0), m_mesh.at(1, 1), m_mesh.at(0, 1)};
    for (std::size_t i = 0; i < 4; ++i) q[i] = {m_frame.left + at_[i].x * m_frame.wide(), m_frame.top + at_[i].y * m_frame.high()};
    for (std::size_t i = 0; i < 4; ++i) {
        const Spot &a = q[i], &b = q[(i + 1) % 4], &c = q[(i + 2) % 4];
        if ((b.x - a.x) * (c.y - b.y) - (b.y - a.y) * (c.x - b.x) < .08 * m_frame.wide() * m_frame.high()) return false;
    }
    return true;
}
std::array<Spot, 4> Form::held() const {
    std::array<Spot, 4> q{Spot{m_frame.left, m_frame.top}, {m_frame.right, m_frame.top}, {m_frame.right, m_frame.bottom}, {m_frame.left, m_frame.bottom}};
    if (!bent() || hugs(q)) return q;
    // Концы сошлись или перекрутились — прямоугольник вокруг согнутого листа
    double l = 1e300, t = 1e300, r = -1e300, b = -1e300;
    constexpr int n = 24;
    for (int j = 0; j <= n; ++j) for (int i = 0; i <= n; ++i) { const Spot s = m_mesh.at(double(i) / n, double(j) / n); l = std::min(l, s.x); r = std::max(r, s.x); t = std::min(t, s.y); b = std::max(b, s.y); }
    const auto put = [&](double x, double y) { return Spot{m_frame.left + x * m_frame.wide(), m_frame.top + y * m_frame.high()}; };
    return {put(l, t), put(r, t), put(r, b), put(l, b)};
}
std::vector<std::vector<Point>> Form::edge() const {
    std::array<Spot, 4> q;
    if (!bent() || !hugs(q)) return {};
    std::vector<std::vector<Point>> r(4);
    for (int i = 0; i <= 48; ++i) {
        const double k = i / 48.;
        r[0].push_back(on(m_mesh.at(k, 0)));
        r[1].push_back(on(m_mesh.at(1, k)));
        r[2].push_back(on(m_mesh.at(1 - k, 1)));
        r[3].push_back(on(m_mesh.at(0, 1 - k)));
    }
    return r;
}
std::array<Spot, 4> Form::leant(double unit) const {
    const auto own = held();
    const auto now = corners();
    std::array<Spot, 4> r;
    for (std::size_t i = 0; i < 4; ++i) { const Spot q = plain(now[i].x, now[i].y); r[i] = {(q.x - own[i].x) / unit, (q.y - own[i].y) / unit}; }
    return r;
}
std::optional<Json> Form::lean(const std::array<Spot, 4> &by, double unit) const {
    Plane q;
    if (!bent()) { const Json j = cornersJson(by); return j.isNull() || perspective(m_frame, j, unit, q) ? std::optional(j) : std::nullopt; }
    // Записаны углы ровного листа: куда их уводит то же преобразование, что ведёт углы согнутого
    const auto own = held();
    auto to = own;
    for (std::size_t i = 0; i < 4; ++i) { to[i].x += by[i].x * unit; to[i].y += by[i].y * unit; }
    Plane from, there;
    if (!planeTo(m_frame, own, from) || !planeTo(m_frame, to, there)) return {};
    const Plane n = from.back().then(there);
    const double side = n.depth(own[0].x, own[0].y);
    const Spot flat[]{{m_frame.left, m_frame.top}, {m_frame.right, m_frame.top}, {m_frame.right, m_frame.bottom}, {m_frame.left, m_frame.bottom}};
    std::array<Spot, 4> r;
    for (std::size_t i = 0; i < 4; ++i) {
        if (n.depth(flat[i].x, flat[i].y) / side < .02) return {};         // угол листа ушёл за горизонт
        const Spot p = n(flat[i].x, flat[i].y);
        r[i] = {(p.x - flat[i].x) / unit, (p.y - flat[i].y) / unit};
        if (!(std::abs(r[i].x) < 1e5 && std::abs(r[i].y) < 1e5)) return {};
    }
    const Json j = cornersJson(r);
    return j.isNull() || perspective(m_frame, j, unit, q) ? std::optional(j) : std::nullopt;
}

std::array<Point, 4> Form::corners(double pad) const {
    const auto own = held();
    std::array<Point, 4> q;
    for (std::size_t i = 0; i < 4; ++i) q[i] = on({(own[i].x - m_frame.left) / std::max(1., m_frame.wide()), (own[i].y - m_frame.top) / std::max(1., m_frame.high())});
    std::array<Point, 4> r = q;
    if (pad <= 0) return r;
    // Каждая сторона отходит наружу на поле, угол — где сошлись соседние
    const auto away = [&](std::size_t i) { const Point &a = q[i], &b = q[(i + 1) % 4]; const double x = b.x - a.x, y = b.y - a.y, n = std::max(1e-9, std::hypot(x, y)); return Point{y / n, -x / n}; };
    for (std::size_t i = 0; i < 4; ++i) {
        const Point a = away((i + 3) % 4), b = away(i);
        const double k = pad / std::max(.3, 1 + a.x * b.x + a.y * b.y);
        r[i] = {q[i].x + (a.x + b.x) * k, q[i].y + (a.y + b.y) * k};
    }
    return r;
}
FrameBox Form::straight(double pad) const {
    const double w = m_frame.wide() * m_kx, h = m_frame.high() * m_ky;
    const double l = m_cx + (m_frame.left - m_cx) * m_kx - pad, r = m_cx + (m_frame.right - m_cx) * m_kx + pad, b = m_frame.bottom + pad, t = m_frame.bottom - h - pad;
    const auto turned = [&](double x, double y) { return Point{m_cx + (x - m_cx) * m_co - (y - m_cy) * m_si, m_cy + (x - m_cx) * m_si + (y - m_cy) * m_co}; };
    FrameBox o;
    const Point at[]{turned(l, t), turned(r, t), turned(r, b), turned(l, b)};
    for (int i = 0; i < 4; ++i) { o.x[i] = at[i].x; o.y[i] = at[i].y; }
    o.cx = (o.x[0] + o.x[2]) / 2;
    o.cy = (o.y[0] + o.y[2]) / 2;
    o.w = w + 2 * pad;
    o.h = h + 2 * pad;
    o.turn = m_turn;
    return o;
}
FrameBox Form::box(double pad) const {
    FrameBox o = straight(pad);
    if (!bent() && !m_leans) return o;
    if (!bent()) {
        const auto q = corners(pad);
        for (std::size_t i = 0; i < 4; ++i) { o.x[i] = q[i].x; o.y[i] = q[i].y; }
        return o;                                  // крутится вокруг прежней середины
    }
    // Край листа: в осях надписи — прямоугольник вокруг него
    double l = 1e300, t = 1e300, r = -1e300, b = -1e300;
    constexpr int n = 32;
    for (int i = 0; i < n * 4; ++i) {
        const double k = double(i % n) / n;
        const Spot at_ = i < n ? m_mesh.at(k, 0) : i < 2 * n ? m_mesh.at(1, k) : i < 3 * n ? m_mesh.at(1 - k, 1) : m_mesh.at(0, 1 - k);
        const Point p = on(at_);
        const double dx = p.x - m_cx, dy = p.y - m_cy, x = dx * m_co + dy * m_si, y = -dx * m_si + dy * m_co;
        l = std::min(l, x); r = std::max(r, x); t = std::min(t, y); b = std::max(b, y);
    }
    l -= pad; t -= pad; r += pad; b += pad;
    const double xs[]{l, r, r, l}, ys[]{t, t, b, b};
    for (int i = 0; i < 4; ++i) { o.x[i] = m_cx + xs[i] * m_co - ys[i] * m_si; o.y[i] = m_cy + xs[i] * m_si + ys[i] * m_co; }
    o.cx = (o.x[0] + o.x[2]) / 2;
    o.cy = (o.y[0] + o.y[2]) / 2;
    o.w = r - l;
    o.h = b - t;
    return o;
}
std::vector<Point> Form::pins() const {
    std::vector<Point> r;
    for (int i = 0; i < int(m_mesh.off.size()); ++i) r.push_back(on(m_mesh.point(i)));
    return r;
}
std::vector<std::vector<Point>> Form::lines() const {
    std::vector<std::vector<Point>> r;
    const auto run = [&](bool along, double t) {
        std::vector<Point> l;
        for (int i = 0; i <= 48; ++i) l.push_back(on(along ? m_mesh.at(i / 48., t) : m_mesh.at(t, i / 48.)));
        r.push_back(std::move(l));
    };
    for (int i = 0; i < m_mesh.rows(); ++i) run(true, m_mesh.flat(i * m_mesh.cols()).y);
    for (int i = 0; i < m_mesh.cols(); ++i) run(false, m_mesh.flat(i).x);
    return r;
}

// ---------------------------------------------------------------- вся реплика сразу

namespace {
bool ever(const Project &p, const Id &cue, const char *name) {
    const auto c = p.get<Cue>(cue);
    if (!c) return false;
    const CueStyle s = styleOf(p, *c);
    const bool mesh = std::string_view(name) == "mesh";
    if (mesh ? !s.mesh.isNull() || s.bend : !s.corners.isNull()) return true;
    if (mesh) if (const core::Row *r = c->keys.find("bend")) for (const AnimKey &k : r->keys) if ((!k.value.n.empty() && k.value.n[0] != 0) || (!k.value.word.empty() && k.value.word != "0")) return true;
    return c->keys.find(name) != nullptr;
}
Mesh meshFrom(const Value &v) {
    Json::Array a;
    for (const double x : v.n) a.push_back(x);
    return Mesh(Json(std::move(a)));
}
constexpr const char *kBend[]{"bend", "bendPower", "bendUpright"};
// Записать сетку числами: у ровной без линий — нули
Value valueOf(const Mesh &m) {
    CueStyle s;
    s.mesh = m.json();
    return cueValue(s, "mesh");
}
// change меняет устройство сетки; там, где так же нельзя, — ровный лист с теми же линиями
bool rebuild(Project &p, const Id &cue, std::int64_t time, const std::function<bool(Mesh &)> &change) {
    const auto c = p.get<Cue>(cue);
    if (!c) return false;
    Mesh now(styleAt(p, *c, time).mesh);
    if (!change(now)) return false;
    Mesh flat = now;
    std::fill(flat.off.begin(), flat.off.end(), Spot{});
    const auto same_ = [&](Mesh m) { return change(m) && sameLines(m, now) ? m : flat; };
    const Mesh base = same_(Mesh(styleOf(p, *c).mesh));
    if (const core::Row *old = c->keys.find("mesh")) {
        core::Row r = *old;
        for (AnimKey &k : r.keys) k.value = valueOf(same_(meshFrom(k.value)));
        Cue n = *c;
        n.keys.set("mesh", std::move(r));
        p.put(n);
    }
    restyle(p, Level::Cue, {cue}, [&](CueStyle &s) { s.mesh = base.json(); });
    return true;
}
}  // namespace

bool leansEver(const Project &p, const Id &cue) { return ever(p, cue, "corners"); }
bool bentEver(const Project &p, const Id &cue) { return ever(p, cue, "mesh"); }
bool straighten(Project &p, const Id &cue, bool mesh) {
    if (!(mesh ? bentEver(p, cue) : leansEver(p, cue))) return false;
    Cue n = *p.get<Cue>(cue);
    n.keys.set(mesh ? "mesh" : "corners", {});
    if (mesh) for (const char *name : kBend) n.keys.set(name, {});
    p.put(n);
    restyle(p, Level::Cue, {cue}, [&](CueStyle &s) { (mesh ? s.mesh : s.corners) = Json(); if (mesh) s.bend = 0; });
    return true;
}
bool unbend(Project &p, const Id &cue, Fonts &fonts) {
    const auto c = p.get<Cue>(cue);
    if (!c) return false;
    const CueStyle own = styleOf(p, *c);
    std::map<std::int64_t, AnimKey> at;            // кривая — от ключа силы: она одна меняется плавно
    for (const char *name : {"bend", "bendUpright", "bendPower"}) if (const core::Row *r = c->keys.find(name)) for (const AnimKey &k : r->keys) at[k.at] = k;
    const auto z = p.settings();
    bool any = false;
    const auto mesh = [&](const CueStyle &s) {
        any = any || s.bend;
        return s.bend ? bendOf(lay({c->text, wordsFrom(c->words, c->text.size())}, s, z->width, z->height, fonts), s) : Mesh();
    };
    const Mesh base = mesh(own);
    core::Row row;
    row.blend = cueBlend("mesh");
    for (auto &[t, k] : at) { k.value = valueOf(mesh(withKeys(own, *c, c->start + t))); row.keys.push_back(k); }
    if (!any) return false;
    Cue n = *c;
    for (const char *name : kBend) n.keys.set(name, {});
    n.keys.set("mesh", std::move(row));
    p.put(n);
    restyle(p, Level::Cue, {cue}, [&](CueStyle &s) { s.bend = 0; s.mesh = base.json(); });
    return true;
}
bool dropMesh(Project &p, Level level, const Picked &cues) {
    bool had = false;
    for (const Id &id : cues) if (const auto c = p.get<Cue>(id); c && c->keys.find("mesh")) {
        const auto t = p.get<Track>(c->track);
        if (!t || t->locked) continue;
        Cue n = *c;
        n.keys.set("mesh", {});
        p.put(n);
        had = true;
    }
    restyle(p, level, cues, [&](CueStyle &s) { had = had || !s.mesh.isNull(); s.mesh = Json(); });
    return had;
}
bool chooseBend(Project &p, Level level, const Picked &cues, const KeyPlace &at, int shape, bool *replaced) {
    const Project was = p;
    const bool had = shape && dropMesh(p, level, cues);
    restyleAt(p, level, cues, at, [&](CueStyle &s) { if (shape && !s.bend) s.bendPower = 50; s.bend = shape; });
    if (replaced) *replaced = had;
    return !same(was, p);
}
bool splitMesh(Project &p, const Id &cue, std::int64_t time, double u, double v) { return rebuild(p, cue, time, [=](Mesh &m) { return m.split(u, v); }); }
bool dropLine(Project &p, const Id &cue, std::int64_t time, int pin) { return rebuild(p, cue, time, [=](Mesh &m) { return m.drop(pin); }); }

}  // namespace letters
