#include "lead.h"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace core {
namespace {
constexpr double kTurn = std::numbers::pi / 180;

template <class T> void putBind(Project &p, const T &was, Json j) { T n = was; n.bind = std::move(j); p.put(std::move(n)); }
bool setBind(Project &p, const Id &id, const Bind &b) {
    if (bindOf(p, id) == b) return false;
    const Json j = toJson(b);
    if (id == kMark) { WaterMark m = markOf(p); m.bind = j; setMark(p, m); }
    else if (const auto c = p.get<Cue>(id)) putBind(p, *c, j);
    else if (const auto m = p.get<Mask>(id)) putBind(p, *m, j);
    else if (const auto d = p.get<Drawing>(id)) putBind(p, *d, j);
    else if (const auto k = p.get<Clip>(id)) putBind(p, *k, j);
    return true;
}
bool locked(const Project &p, const Id &id) {
    Id track;
    if (const auto c = p.get<Cue>(id)) track = c->track;
    else if (const auto m = p.get<Mask>(id)) track = m->track;
    else if (const auto d = p.get<Drawing>(id)) track = d->track;
    else if (const auto k = p.get<Clip>(id)) track = k->track;
    const auto t = p.get<Track>(track);
    return t && t->locked;
}
struct Life { std::int64_t from = 0, to = 0; };
Life spanOf(const Project &p, const Id &id) {
    if (const auto c = p.get<Cue>(id)) return {c->start, c->end};
    if (const auto m = p.get<Mask>(id)) return {m->start, m->end};
    if (const auto d = p.get<Drawing>(id)) return {d->start, d->end};
    if (const auto k = p.get<Clip>(id)) return {k->start, k->start + k->length};
    return {0, std::max<std::int64_t>(projectEnd(p), 1)};  // знак — весь ролик
}
struct Shape { double x = 0, y = 0, turn = 0, side = 0; };
Shape shapeOf(const Corners &c) {
    Shape s;
    for (const Spot &k : c) { s.x += k.x / 4; s.y += k.y / 4; }
    s.turn = std::atan2(c[1].y - c[0].y, c[1].x - c[0].x) / kTurn;
    s.side = std::max(1e-6, std::hypot(c[1].x - c[0].x, c[1].y - c[0].y));
    return s;
}
Plane turnedAround(double x, double y, double degrees, double size, double dx, double dy) {
    const double c = std::cos(degrees * kTurn) * size, s = std::sin(degrees * kTurn) * size;
    Plane r;
    r.m = {c, -s, x - c * x + s * y + dx, s, c, y - s * x - c * y + dy, 0, 0, 1};
    return r;
}
Strokes moved(Strokes s, const Canvas &c, double thick, const std::function<Spot(const Spot &)> &to) {
    for (Stroke &x : s) {
        x.width *= thick;
        for (Dot &d : x.dots) { const Spot q = to({d.x * c.w, d.y * c.h}); d.x = q.x / c.w; d.y = q.y / c.h; }
    }
    return s;
}
}  // namespace

Bind bindFrom(const Json &j) {
    Bind b;
    if (!j.isObject()) return b;
    const Json &c = j["corners"];
    if (!c.isArray() || c.array().size() != 8) return b;
    for (std::size_t i = 0; i < 4; ++i) {
        b.was[i] = {c.array()[i * 2].toDouble(), c.array()[i * 2 + 1].toDouble()};
        if (!std::isfinite(b.was[i].x) || !std::isfinite(b.was[i].y)) return {};
    }
    b.mask = Id::parse(j["mask"].toString());
    b.place = !j["noPlace"].toBool();
    b.turn = !j["noTurn"].toBool();
    b.size = !j["noSize"].toBool();
    b.lean = !j["noLean"].toBool();
    b.calm = int(std::clamp<std::int64_t>(j["calm"].toInt(), 0, 100));
    return b;
}
Json toJson(const Bind &b) {
    if (!b) return {};
    Json j{Json::Object()};
    j.set("mask", b.mask.text());
    Json::Array c;
    for (const Spot &s : b.was) { c.push_back(s.x); c.push_back(s.y); }
    j.set("corners", std::move(c));
    if (!b.place) j.set("noPlace", true);
    if (!b.turn) j.set("noTurn", true);
    if (!b.size) j.set("noSize", true);
    if (!b.lean) j.set("noLean", true);
    if (b.calm) j.set("calm", b.calm);
    return j;
}
Bind bindOf(const Project &p, const Id &id) {
    if (id == kMark) return bindFrom(markOf(p).bind);
    if (const auto c = p.get<Cue>(id)) return bindFrom(c->bind);
    if (const auto m = p.get<Mask>(id)) return bindFrom(m->bind);
    if (const auto d = p.get<Drawing>(id)) return bindFrom(d->bind);
    if (const auto k = p.get<Clip>(id)) return bindFrom(k->bind);
    return {};
}
bool canBind(const Project &p, const Id &id) {
    if (id == kMark || p.get<Cue>(id) || p.get<Mask>(id) || p.get<Drawing>(id)) return true;
    const auto k = p.get<Clip>(id);
    const auto t = k ? p.get<Track>(k->track) : nullptr;
    return t && t->type == int(TrackType::Image);
}

// ---------------------------------------------------------------- движение

std::optional<Corners> leadCorners(const Project &p, const Id &mask, std::int64_t time, double w, double h, const Hold &hold) {
    const auto m = p.get<Mask>(mask);
    if (!m) return {};
    MaskLook l = lookOf(*m);
    l.strokes.clear();
    l.points.clear();
    const Grid g(p);
    const auto t = p.get<Track>(m->track);
    std::int64_t at = std::clamp(time, m->start, std::max(m->start, g.time(g.nearest(m->end) - 1)));
    if (hold && t) at = std::clamp(hold(at, t->order), m->start, m->end);
    return maskBox(*m, l, at, w, h).at;
}

std::optional<Ride> rideOf(const Project &p, const Bind &b, std::int64_t time, double w, double h, const Hold &hold) {
    const auto m = b ? p.get<Mask>(b.mask) : nullptr;
    if (!m) return {};
    Corners now = *leadCorners(p, b.mask, time, w, h, hold), was = b.was;
    for (Spot &s : was) { s.x *= w; s.y *= h; }
    if (b.calm > 0 && !m->keys.empty()) {
        const Grid g(p);
        const std::int64_t frame = g.nearest(time);
        const int far_ = std::max(1, int(std::lround(b.calm / 100. * 8)));
        Corners sum{};
        double all = 0;
        for (int k = -far_; k <= far_; ++k) {
            const Corners c = k ? *leadCorners(p, b.mask, g.time(std::max<std::int64_t>(0, frame + k)), w, h, hold) : now;
            const double q = k / (far_ / 2. + .5), part = std::exp(-.5 * q * q);
            all += part;
            for (std::size_t i = 0; i < 4; ++i) { sum[i].x += c[i].x * part; sum[i].y += c[i].y * part; }
        }
        for (std::size_t i = 0; i < 4; ++i) now[i] = {sum[i].x / all, sum[i].y / all};
    }
    const Shape a = shapeOf(was), z = shapeOf(now);
    Ride d;
    d.from = d.to = {a.x, a.y};
    double off = 0;
    for (std::size_t i = 0; i < 4; ++i) off = std::max({off, std::abs(now[i].x - was[i].x), std::abs(now[i].y - was[i].y)});
    if (off < 1e-7) return d;                              // стоит, где стояла
    const double turn = z.turn - a.turn, size = z.side / a.side;
    d.turn = b.turn ? turn : 0;
    d.size = b.size ? size : 1;
    if (b.place) d.to = {z.x, z.y};
    d.plane = turnedAround(a.x, a.y, d.turn, d.size, d.to.x - d.from.x, d.to.y - d.from.y);
    if (!b.lean) return d;
    // Что остаётся от формы «сейчас» без сдвига, поворота и размера, — перспектива; она ставится на форму «тогда»
    const Plane home = turnedAround(a.x, a.y, turn, size, z.x - a.x, z.y - a.y).back();
    Corners rest;
    double bend = 0;
    for (std::size_t i = 0; i < 4; ++i) { rest[i] = home(now[i].x, now[i].y); bend = std::max({bend, std::abs(rest[i].x - was[i].x), std::abs(rest[i].y - was[i].y)}); }
    Plane from, to;
    if (bend < .005 || !planeOf(was, from) || !planeOf(rest, to)) return d;
    d.plane = from.back().then(to).then(d.plane);
    d.level = false;
    return d;
}
Plane Ride::simple() const { return level ? plane : turnedAround(from.x, from.y, turn, size, to.x - from.x, to.y - from.y); }
Spot Ride::back(const Spot &s) const { return still() ? s : plane.back()(s.x, s.y); }
Spot Ride::shift(const Spot &own, const Spot &by) const {
    if (still()) return by;
    const Spot seen = plane(own.x, own.y), next = back({seen.x + by.x, seen.y + by.y});
    return {next.x - own.x, next.y - own.y};
}
Ride rideNow(const Project &p, const Json &bind, std::int64_t time) {
    if (bind.isNull()) return {};
    return rideOf(p, bindFrom(bind), time, p.settings()->width, p.settings()->height).value_or(Ride());
}
MaskBox shownBox(const MaskBox &b, const Ride &d) { MaskBox r = carried(b, d); r.free = b.free; return r; }
FrameBox carried(FrameBox b, const Ride &d) {
    if (d.still()) return b;
    for (int i = 0; i < 4; ++i) { const Spot s = d.plane(b.x[i], b.y[i]); b.x[i] = s.x; b.y[i] = s.y; }
    const Spot c = d.plane(b.cx, b.cy);
    b.cx = c.x;
    b.cy = c.y;
    b.w *= d.size;
    b.h *= d.size;
    b.turn += d.turn;
    return b;
}

MaskBox carried(const MaskBox &b, const Ride &d) {
    if (d.still()) return b;
    MaskBox r = b;
    if (d.level && !b.free) {                              // осталась рамкой с углом
        const Spot c = d.plane(b.cx, b.cy);
        r.cx = c.x;
        r.cy = c.y;
        r.w *= d.size;
        r.h *= d.size;
        r.turn += d.turn;
        for (Spot &s : r.at) s = d.plane(s.x, s.y);
        return r;
    }
    r.free = true;
    r.cx = r.cy = 0;
    for (Spot &s : r.at) { s = d.plane(s.x, s.y); r.cx += s.x / 4; r.cy += s.y / 4; }
    const auto far_ = [&](std::size_t i, std::size_t k) { return std::hypot(r.at[k].x - r.at[i].x, r.at[k].y - r.at[i].y); };
    r.w = (far_(0, 1) + far_(3, 2)) / 2;
    r.h = (far_(0, 3) + far_(1, 2)) / 2;
    r.turn = std::atan2(r.at[1].y - r.at[0].y, r.at[1].x - r.at[0].x) / kTurn;
    return r;
}
Placement carried(Placement at, const Ride &d, const Canvas &c) {
    if (d.still()) return at;
    const double u = c.least() / 1080;
    const Spot q = d.simple()(c.w / 2. + at.x * u, c.h / 2. + at.y * u);
    at.x = (q.x - c.w / 2.) / u;
    at.y = (q.y - c.h / 2.) / u;
    at.size *= d.size;
    at.turn += d.turn;
    return at;
}
Strokes carried(Strokes s, const Ride &d, const Canvas &c) {
    return d.still() ? std::move(s) : moved(std::move(s), c, d.size, [&](const Spot &q) { return d.plane(q.x, q.y); });
}
Strokes brought(Strokes s, const Ride &d, const Canvas &c) {
    if (d.still() || d.flat()) return s;
    const Plane home = d.plane.back();
    s = moved(std::move(s), c, 1 / d.size, [&](const Spot &q) { return home(q.x, q.y); });
    for (Stroke &x : s) x.width = std::max(.5, std::round(x.width * 100) / 100);
    return s;
}

// ---------------------------------------------------------------- кто за кем

namespace {
template <class F> void bound(const Project &p, const F &f) {      // все, у кого записана привязка
    const auto see = [&](const auto &x) { if (!x.bind.isNull()) if (const Bind b = bindFrom(x.bind)) f(x.id, b); };
    p.each<Cue>(see);
    p.each<Mask>(see);
    p.each<Drawing>(see);
    p.each<Clip>(see);
    if (const Bind b = bindOf(p, kMark)) f(kMark, b);
}
}  // namespace

std::vector<Id> ridersOf(const Project &p, const Id &mask) {
    std::vector<Id> r;
    bound(p, [&](const Id &id, const Bind &b) { if (b.mask == mask) r.push_back(id); });
    std::sort(r.begin(), r.end(), [&](const Id &a, const Id &b) {
        if ((a == kMark) != (b == kMark)) return b == kMark;
        const Life x = spanOf(p, a), y = spanOf(p, b);
        return x.from != y.from ? x.from < y.from : a < b;
    });
    return r;
}
std::map<Id, int> riderCounts(const Project &p) {
    std::map<Id, int> r;
    bound(p, [&](const Id &, const Bind &b) { ++r[b.mask]; });
    return r;
}
std::set<Id> led(const Project &p) {
    std::set<Id> r;
    bound(p, [&](const Id &id, const Bind &b) { if (p.get<Mask>(b.mask)) r.insert(id); });
    return r;
}
bool markRides(const Project &p, const WaterMark &m, std::int64_t time) {
    if (m.corners || m.bind.isNull()) return false;        // «Из угла в угол» за маской не едет
    const auto k = p.get<Mask>(bindFrom(m.bind).mask);
    return k && time >= k->start && time < k->end;
}
std::vector<Id> leadsFor(const Project &p, const std::vector<Id> &ids) {
    const std::set<Id> chosen(ids.begin(), ids.end());
    std::map<Id, Id> after;                                // маска → за кем едет
    p.each<Mask>([&](const Mask &m) { if (const Bind b = bindFrom(m.bind)) after[m.id] = b.mask; });
    std::vector<std::shared_ptr<const Mask>> all;
    p.each<Mask>([&](const Mask &m) {
        Id at = m.id;                                      // идём от маски по цепочке: встретили кого-то из выбранных — нельзя
        for (std::size_t n = 0; n <= after.size() + 1; ++n) {
            if (chosen.contains(at)) return;
            const auto next = after.find(at);
            if (next == after.end()) break;
            at = next->second;
        }
        all.push_back(p.get<Mask>(m.id));
    });
    std::sort(all.begin(), all.end(), [](const auto &a, const auto &b) { return a->start != b->start ? a->start < b->start : a->id < b->id; });
    std::vector<Id> r;
    for (const auto &m : all) r.push_back(m->id);
    return r;
}

bool bindTo(Project &p, const std::vector<Id> &ids, const Id &mask, std::int64_t time) {
    const std::vector<Id> can = leadsFor(p, ids);
    if (std::find(can.begin(), can.end(), mask) == can.end()) return false;
    // Углы хранятся в долях кадра, а считаются в его размере: поворот в квадрате был бы другим
    const double w = p.settings()->width, h = p.settings()->height;
    Corners now = *leadCorners(p, mask, time, w, h);
    for (Spot &s : now) { s.x /= w; s.y /= h; }
    bool r = false;
    for (const Id &id : ids) {
        if (!canBind(p, id) || locked(p, id)) continue;
        Bind b = bindOf(p, id);
        if (b.mask == mask) continue;
        b.mask = mask;                                     // «Что повторять» и «Дрожание» остаются
        b.was = now;
        r = setBind(p, id, b) || r;
    }
    return r;
}
bool unbind(Project &p, const std::vector<Id> &ids) {
    bool r = false;
    for (const Id &id : ids) if (!locked(p, id)) r = setBind(p, id, {}) || r;
    return r;
}
bool changeBind(Project &p, const std::vector<Id> &ids, const std::function<void(Bind &)> &f) {
    bool r = false;
    for (const Id &id : ids) {
        Bind b = bindOf(p, id);
        if (!b || locked(p, id)) continue;
        const Id was = b.mask;
        f(b);
        b.mask = was;
        r = setBind(p, id, b) || r;
    }
    return r;
}

void shareRiders(Project &p, const Id &left, const Id &right) {
    const auto a = p.get<Mask>(left), b = p.get<Mask>(right);
    if (!a || !b) return;
    std::vector<std::pair<Id, Bind>> to;
    bound(p, [&](const Id &id, const Bind &was) {
        if (!(was.mask == left) && !(was.mask == right)) return;
        const Life s = spanOf(p, id);
        const auto common = [&](const Mask &m) { return std::max<std::int64_t>(0, std::min(s.to, m.end) - std::max(s.from, m.start)); };
        const auto away = [&](const Mask &m) { return std::max({std::int64_t(0), m.start - s.to, s.from - m.end}); };
        const std::int64_t x = common(*a), y = common(*b);
        const bool second = x != y ? y > x : !x && away(*b) < away(*a);
        Bind n = was;
        n.mask = second ? right : left;
        to.push_back({id, n});
    });
    for (const auto &[id, n] : to) setBind(p, id, n);      // и у запертых: маска теперь другая
}
void rebind(Json &bind, const std::map<Id, Id> &ids) {
    if (bind.isNull()) return;
    Bind b = bindFrom(bind);
    if (const auto i = ids.find(b.mask); b && i != ids.end()) { b.mask = i->second; bind = toJson(b); }
}
void rebind(Project &p, const std::map<Id, Id> &ids) {
    for (const auto &[from, id] : ids) {
        Json j = toJson(bindOf(p, id));
        const Json was = j;
        rebind(j, ids);
        if (j.dump() != was.dump()) setBind(p, id, bindFrom(j));
    }
}
Json reframedBind(const Json &bind, const Canvas &from, const Canvas &to) {
    Bind b = bindFrom(bind);
    if (!b) return bind;
    const double s = to.least() / from.least();
    for (Spot &q : b.was) q = {.5 + (q.x - .5) * from.w * s / to.w, .5 + (q.y - .5) * from.h * s / to.h};
    return toJson(b);
}

}  // namespace core
