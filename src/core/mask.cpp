#include "formline.h"
#include "lead.h"
#include <algorithm>
#include <cmath>

namespace core {
namespace {
constexpr double kPi = 3.14159265358979323846, kSmall = .01;
double real(const Json &j, double def, double lo, double hi) { const double v = j.isNull() ? def : j.toDouble(); return std::isfinite(v) ? std::clamp(v, lo, hi) : def; }
double tidy6(double v) { return std::round(v * 1e6) / 1e6 + 0.; }
Spot turned(const Spot &s, double degrees) { const double a = degrees * kPi / 180, c = std::cos(a), q = std::sin(a); return {s.x * c - s.y * q, s.x * q + s.y * c}; }
Json spots(const std::vector<Spot> &v) { Json::Array a; for (const Spot &s : v) { a.push_back(tidy6(s.x)); a.push_back(tidy6(s.y)); } return a; }
std::vector<Spot> spotsOf(const Json &j) {
    std::vector<Spot> r;
    if (j.isArray()) for (std::size_t i = 0; i + 1 < j.array().size(); i += 2) r.push_back({real(j.array()[i], 0, -100, 100), real(j.array()[i + 1], 0, -100, 100)});
    return r;
}
double length(const Spot &a, const Spot &b) { return std::hypot(a.x - b.x, a.y - b.y); }
bool open(const Project &p, const Mask &m) { const auto t = p.get<Track>(m.track); return t && !t->locked; }
bool colorOk(const std::string &s) { return (s.size() == 7 || s.size() == 9) && s[0] == '#' && s.find_first_not_of("0123456789abcdefABCDEF", 1) == std::string::npos; }
}  // namespace

// ---------------------------------------------------------------- запись

MaskWay wayOf(const Mask &m) {
    const std::string way = m.fill["way"].toString();
    return way == "erase" ? MaskWay::Erase : way == "color" ? MaskWay::Color : way == "lead" ? MaskWay::Lead : MaskWay::Blur;
}
MaskLook titleOf(const Mask &m) {
    MaskLook l;
    const Json &f = m.fill;
    l.way = wayOf(m);
    l.on = f["on"].isNull() || f["on"].toBool();
    l.text = f["text"].toString();
    l.number = int(real(f["number"], 0, 0, 1e6));
    return l;
}
MaskLook lookOf(const Mask &m) {
    MaskLook l = titleOf(m);
    const Json &s = m.shape, &f = m.fill;
    const std::string form = s["form"].toString();
    l.points = spotsOf(s["points"]);
    l.form = form == "oval" ? MaskForm::Oval : form == "poly" && l.points.size() >= 3 ? MaskForm::Poly : MaskForm::Rect;
    l.middle = {real(s["x"], .5, -20, 20), real(s["y"], .5, -20, 20)};
    l.size = {real(s["w"], .2, kSmall, 50), real(s["h"], .2, kSmall, 50)};
    l.turn = real(s["turn"], 0, -1e6, 1e6);
    if (const auto c = spotsOf(s["corners"]); c.size() == 4) l.corners = Corners{c[0], c[1], c[2], c[3]};
    if (s["strokes"].isArray()) for (const Json &x : s["strokes"].array()) {
        MaskStroke k{x["cut"].toBool(), real(x["rx"], 0, 0, 100), real(x["ry"], 0, 0, 100), spotsOf(x["dots"])};
        if (!k.dots.empty() && k.rx > 0 && k.ry > 0) l.strokes.push_back(std::move(k));
    }
    l.mesh = Mesh(s["mesh"]);
    l.strength = real(f["strength"], 30, 1, 400);
    l.soft = real(f["soft"], 0, 0, 200);
    if (colorOk(f["color"].toString())) l.color = f["color"].toString();
    l.quality = int(real(f["quality"], 0, 0, 2));
    l.hides = f["hides"].isNull() || f["hides"].toBool();
    l.tracked = f["tracked"].toBool();
    if (const Json &h = f["hints"]; h.isObject()) {
        Hints x;
        x.at = h["at"].toInt();
        if (const auto b = spotsOf(h["box"]); b.size() == 2) { x.from = b[0]; x.to = b[1]; }
        for (const auto &[name, yes] : {std::pair("yes", true), std::pair("no", false)}) for (const Spot &d : spotsOf(h[name])) x.dots.push_back({d.x, d.y, yes});
        if (!x.dots.empty()) l.hints = std::move(x);
    }
    return l;
}

void setLook(Mask &m, const MaskLook &l) {
    Json s{Json::Object{}}, f{Json::Object{}};
    s.set("form", l.form == MaskForm::Oval ? "oval" : l.form == MaskForm::Poly ? "poly" : "rect");
    if (l.form == MaskForm::Poly) s.set("points", spots(l.points));
    s.set("x", tidy6(l.middle.x));
    s.set("y", tidy6(l.middle.y));
    s.set("w", tidy6(l.size.x));
    s.set("h", tidy6(l.size.y));
    if (l.turn != 0) s.set("turn", std::round(l.turn * 1000) / 1000 + 0.);
    if (l.corners) s.set("corners", spots({l.corners->begin(), l.corners->end()}));
    if (!l.strokes.empty()) {
        Json::Array a;
        for (const MaskStroke &k : l.strokes) {
            Json o{Json::Object{}};
            if (k.cut) o.set("cut", true);
            o.set("rx", tidy6(k.rx));
            o.set("ry", tidy6(k.ry));
            o.set("dots", spots(k.dots));
            a.push_back(std::move(o));
        }
        s.set("strokes", std::move(a));
    }
    if (const Json j = l.mesh.json(); !j.isNull()) s.set("mesh", j);
    f.set("way", l.way == MaskWay::Erase ? "erase" : l.way == MaskWay::Color ? "color" : l.way == MaskWay::Lead ? "lead" : "blur");
    f.set("strength", l.strength);
    f.set("soft", l.soft);
    f.set("color", l.color);
    f.set("quality", l.quality);
    if (!l.on) f.set("on", false);
    if (!l.hides) f.set("hides", false);
    if (!l.text.empty()) f.set("text", l.text);
    if (l.number) f.set("number", l.number);
    if (l.tracked) f.set("tracked", true);
    if (l.hints && !l.hints->dots.empty()) {
        Json h{Json::Object{}};
        h.set("at", l.hints->at);
        h.set("box", spots({l.hints->from, l.hints->to}));
        for (const bool yes : {true, false}) { std::vector<Spot> v; for (const HintDot &d : l.hints->dots) if (d.yes == yes) v.push_back({d.x, d.y}); if (!v.empty()) h.set(yes ? "yes" : "no", spots(v)); }
        f.set("hints", std::move(h));
    }
    m.shape = std::move(s);
    m.fill = std::move(f);
}

std::map<Id, int> maskNumbers(const Project &p) {
    struct One { Id id; std::int64_t start; int number; };
    std::map<std::string, std::vector<One>> all;           // у одинаковых имён номера разные
    p.each<Mask>([&](const Mask &m) { const MaskLook l = titleOf(m); all[l.text.empty() ? std::string(1, char(1 + int(l.way))) : l.text].push_back({m.id, m.start, l.number}); });
    std::map<Id, int> r;
    for (auto &[name, v] : all) {
        std::sort(v.begin(), v.end(), [](const One &a, const One &b) { return a.start != b.start ? a.start < b.start : a.id < b.id; });
        std::set<int> taken;
        std::vector<Id> rest;
        // Свой номер остаётся у первой; у копий и у масок без номера — наименьший свободный
        for (const One &x : v) if (x.number > 0 && taken.insert(x.number).second) r[x.id] = x.number; else rest.push_back(x.id);
        int next = 0;
        for (const Id &id : rest) { while (taken.contains(next)) ++next; taken.insert(next); r[id] = next; }
    }
    return r;
}

// ---------------------------------------------------------------- настройки с ключами

Limits maskLimits(const std::string &n) { return n == "size" ? Limits{kSmall, 50} : n == "turn" ? Limits{-1e6, 1e6} : Limits{-20, 20}; }
Value maskValue(const MaskLook &l, const std::string &n) {
    if (n == "place") return {{l.middle.x, l.middle.y}, {}};
    if (n == "size") return {{l.size.x, l.size.y}, {}};
    if (n == "turn") return {{l.turn}, {}};
    Value v;
    if (n == "form" && l.form == MaskForm::Poly) v.word = packForm(l.points);
    if (n == "corners" && l.corners) for (const Spot &s : *l.corners) { v.n.push_back(s.x); v.n.push_back(s.y); }
    return v;
}
void setMaskValue(MaskLook &l, const std::string &n, const Value &v) {
    if (n == "form") { if (auto s = unpackForm(v.word); !s.empty()) { l.form = MaskForm::Poly; l.points = std::move(s); } return; }
    const Limits m = maskLimits(n);
    const auto at = [&](std::size_t i) { return std::clamp(v.n[i], m.min, m.max); };
    if (n == "place" && v.n.size() == 2) l.middle = {at(0), at(1)};
    else if (n == "size" && v.n.size() == 2) l.size = {at(0), at(1)};
    else if (n == "turn" && v.n.size() == 1) l.turn = at(0);
    else if (n == "corners" && v.n.size() == 8) { Corners c; for (std::size_t i = 0; i < 4; ++i) c[i] = {at(i * 2), at(i * 2 + 1)}; l.corners = c; }
}
Edit editAt(const Project &p, const Mask &m, std::int64_t time, bool record) {
    const Grid g(p);
    const std::int64_t at = g.snap(time);
    return {at - m.start, g.time(1) / 2, at >= m.start && at <= m.end, record};
}

bool tracked(const Mask &m) { return formed(m) || (!m.keys.empty() && m.fill["tracked"].toBool()); }
bool formed(const Mask &m) { const Row *r = m.keys.find("form"); return r && !r->keys.empty(); }
void formAt(const Mask &m, MaskLook &l, std::int64_t time) {
    const Row *r = m.keys.find("form");
    if (!r || r->keys.empty()) return;
    const std::int64_t at = time - m.start;
    auto b = std::upper_bound(r->keys.begin(), r->keys.end(), at, [](std::int64_t t, const AnimKey &k) { return t < k.at; });
    if (b == r->keys.end()) --b;
    else if (b != r->keys.begin()) if (const auto a = b - 1; easing(double(at - a->at) / double(b->at - a->at), a->ease, a->curve) < .5) b = a;       // половина — по доле пути
    setMaskValue(l, "form", b->value);
}
MaskLook lookAt(const Mask &m, std::int64_t time) { MaskLook l = lookOf(m); formAt(m, l, time); return l; }

namespace {
MaskLook keyed(const Mask &m, MaskLook l, std::int64_t time) {
    formAt(m, l, time);
    for (const char *n : {"place", "size", "turn", "corners"}) if (const Row *r = m.keys.find(n); r && !r->keys.empty()) if ((std::string(n) == "corners") == bool(l.corners)) setMaskValue(l, n, valueAt(*r, time - m.start));
    return l;
}
MaskBox boxOf(const MaskLook &l, double w, double h) {
    MaskBox b;
    if (l.corners) {
        b.free = true;
        for (std::size_t i = 0; i < 4; ++i) { b.at[i] = {(*l.corners)[i].x * w, (*l.corners)[i].y * h}; b.cx += b.at[i].x / 4; b.cy += b.at[i].y / 4; }
        b.w = (length(b.at[0], b.at[1]) + length(b.at[3], b.at[2])) / 2;
        b.h = (length(b.at[0], b.at[3]) + length(b.at[1], b.at[2])) / 2;
        b.turn = std::atan2(b.at[1].y - b.at[0].y, b.at[1].x - b.at[0].x) * 180 / kPi;
        return b;
    }
    b.cx = l.middle.x * w;
    b.cy = l.middle.y * h;
    b.w = l.size.x * w;
    b.h = l.size.y * h;
    b.turn = l.turn;
    const Spot half[]{{-b.w / 2, -b.h / 2}, {b.w / 2, -b.h / 2}, {b.w / 2, b.h / 2}, {-b.w / 2, b.h / 2}};
    for (std::size_t i = 0; i < 4; ++i) { const Spot s = turned(half[i], b.turn); b.at[i] = {b.cx + s.x, b.cy + s.y}; }
    return b;
}
}  // namespace
bool planeOf(const Corners &c, Plane &r) {                 // доли рамки → точки кадра. Сторона единичной рамки мала для planeTo — считаем от тысячи
    Plane big, unit;
    if (!planeTo({0, 0, 1000, 1000}, c, big)) {
        Corners back{c[1], c[0], c[3], c[2]};              // вывернутая рамка: зеркало
        if (!planeTo({0, 0, 1000, 1000}, back, big)) return false;
        unit.m = {-1000, 0, 1000, 0, 1000, 0, 0, 0, 1};
    } else unit.m = {1000, 0, 0, 0, 1000, 0, 0, 0, 1};
    r = unit.then(big);
    return true;
}
namespace {
// Вогнутые углы плоскостью не описать: место внутри — по двум сторонам
struct Bend4 {
    Corners c;
    Plane plane;
    bool flat = false, good = false;
    explicit Bend4(const Corners &k) : c(k) { good = planeOf(k, plane); }
    Spot operator()(double u, double v) const {
        if (good && plane.depth(u, v) > 1e-6) return plane(u, v);
        const auto mix = [](const Spot &a, const Spot &b, double k) { return Spot{a.x + (b.x - a.x) * k, a.y + (b.y - a.y) * k}; };
        return mix(mix(c[0], c[1], u), mix(c[3], c[2], u), v);
    }
};
}  // namespace

MaskBox maskBox(const Mask &m, const MaskLook &l, std::int64_t time, double w, double h) { return boxOf(m.keys.empty() ? l : keyed(m, l, time), w, h); }

FrameBox frameOf(const MaskBox &b) {
    FrameBox r;
    for (int i = 0; i < 4; ++i) { r.x[i] = b.at[std::size_t(i)].x; r.y[i] = b.at[std::size_t(i)].y; }
    r.cx = b.cx; r.cy = b.cy; r.w = b.w; r.h = b.h; r.turn = b.turn;
    return r;
}
Spot onMask(const MaskBox &b, const Mesh &mesh, double u, double v) {
    const Spot s = mesh.bent() ? mesh.at(u, v) : Spot{u, v};
    return Bend4(b.at)(s.x, s.y);
}
bool inMask(const MaskBox &b, const Mesh &mesh, const Spot &at, double &u, double &v) {
    Plane p;
    if (!planeOf(b.at, p)) return false;
    const Plane q = p.back();
    if (!(q.depth(at.x, at.y) * q.depth(b.at[0].x, b.at[0].y) > 0)) return false;       // за горизонтом рамки
    const Spot s = q(at.x, at.y);
    if (!std::isfinite(s.x) || !std::isfinite(s.y)) return false;
    u = s.x;
    v = s.y;
    return !mesh.bent() || mesh.inverse(s, u, v);
}

// ---------------------------------------------------------------- прозрачность

namespace {
// Точная площадь: каждая сторона фигуры добавляет в свою строку, сколько от точки лежит справа от неё
class Area {
public:
    Area(int w, int h) : m_w(w), m_h(h), m_a(std::size_t(w + 2) * std::size_t(h)) {}
    void side(Spot a, Spot b) {
        if (a.y == b.y) return;
        const float sign = a.y < b.y ? 1.f : -1.f;
        if (a.y > b.y) std::swap(a, b);
        if (b.y <= 0 || a.y >= m_h) return;
        const double k = (b.x - a.x) / (b.y - a.y);
        const int last = std::min(m_h, int(std::ceil(b.y)));
        for (int y = std::max(0, int(std::floor(a.y))); y < last; ++y) {
            const double from = std::max(a.y, double(y)), to = std::min(b.y, double(y + 1));
            if (to > from) line(y, a.x + (from - a.y) * k, a.x + (to - a.y) * k, to - from, sign);
        }
    }
    void loop(const std::vector<Spot> &v) { for (std::size_t i = 0; i < v.size(); ++i) side(v[i], v[(i + 1) % v.size()]); }
    std::vector<float> done() const {
        std::vector<float> r(std::size_t(m_w) * std::size_t(m_h));
        for (int y = 0; y < m_h; ++y) {
            float sum = 0;
            const float *in = &m_a[std::size_t(y) * std::size_t(m_w + 2)];
            float *out = &r[std::size_t(y) * std::size_t(m_w)];
            for (int x = 0; x < m_w; ++x) {
                if (in[x] == 0 && x) { out[x] = out[x - 1]; continue; }        // внутри и снаружи — почти всё
                sum += in[x];
                const float v = std::min(1.f, std::abs(sum));
                out[x] = v < 1e-5f ? 0 : v;
            }
        }
        return r;
    }

private:
    void line(int y, double x0, double x1, double high, float sign) {
        if (x0 > x1) std::swap(x0, x1);
        const double W = m_w;
        if (x0 < 0 && x1 > 0) { const double part = -x0 / (x1 - x0); put(y, 0, 0, high * part, sign); high *= 1 - part; x0 = 0; }
        if (x1 <= 0) x0 = x1 = 0;
        if (x0 >= W) return;
        if (x1 > W) { high *= (W - x0) / (x1 - x0); x1 = W; }
        put(y, x0, x1, high, sign);
    }
    void put(int y, double x0, double x1, double high, float sign) {
        float *r = &m_a[std::size_t(y) * std::size_t(m_w + 2)];
        const int i = int(std::floor(x0)), n = int(std::ceil(x1));
        const double d = high * sign;
        if (n <= i + 1) { const double m = (x0 + x1) / 2 - i; r[i] += float(d * (1 - m)); r[i + 1] += float(d * m); return; }
        // Наклонная через несколько точек: площадь — трапециями
        double done = 0;
        for (int x = i; x < n; ++x) {
            const double a = std::max(x0, double(x)), b = std::min(x1, double(x + 1)), share = (b - a) / (x1 - x0);
            const double full = done + share * (x + 1 - (a + b) / 2);      // сколько закрыто в этой точке
            r[x] += float(d * full);
            r[x + 1] += float(-d * full);
            done += share;
        }
        r[n] += float(d);
    }
    int m_w, m_h;
    std::vector<float> m_a;
};

std::vector<Spot> outline(const MaskLook &l, double least) {       // доли рамки
    if (l.form == MaskForm::Poly) return l.points;
    if (l.form == MaskForm::Rect) return {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    const int n = std::clamp(int(std::ceil(kPi * std::sqrt(least / .06))), 24, 720);       // отклонение меньше 0,03 точки
    std::vector<Spot> r;
    for (int i = 0; i < n; ++i) { const double a = 2 * kPi * i / n; r.push_back({.5 + std::cos(a) / 2, .5 + std::sin(a) / 2}); }
    return r;
}
std::vector<std::vector<Spot>> strokeLoops(const MaskStroke &s, double least) {      // куски штриха: каждый — выпуклый, обход один
    const int n = std::clamp(int(std::ceil(kPi * std::sqrt(least / .06))), 12, 180) / 2 * 2;
    std::vector<std::vector<Spot>> r;
    const auto cap = [&](std::vector<Spot> &v, const Spot &c, double from, int count) { for (int i = 0; i <= count; ++i) { const double a = from + 2 * kPi * i / n; v.push_back({c.x + std::cos(a) * s.rx, c.y + std::sin(a) * s.ry}); } };
    if (s.dots.size() == 1) { r.emplace_back(); cap(r.back(), s.dots[0], 0, n - 1); }
    for (std::size_t i = 1; i < s.dots.size(); ++i) {
        const Spot &a = s.dots[i - 1], &b = s.dots[i];
        const double way = std::atan2((b.y - a.y) / s.ry, (b.x - a.x) / s.rx);
        r.emplace_back();
        cap(r.back(), b, way - kPi / 2, n / 2);
        cap(r.back(), a, way + kPi / 2, n / 2);
    }
    return r;
}
// Рисует форму и штрихи; to — доля рамки → точка картинки
template <class F> std::vector<float> painted(const MaskLook &l, int w, int h, double least, const F &to) {
    const bool bent = l.mesh.bent();
    const auto placed = [&](const std::vector<Spot> &v) {
        std::vector<Spot> r;
        for (std::size_t i = 0; i < v.size(); ++i) {
            const Spot &a = v[i], &b = v[(i + 1) % v.size()];
            if (!bent) { r.push_back(to(a.x, a.y)); continue; }
            const int n = std::clamp(int(std::ceil(length(a, b) * least / 4)), 1, 200);     // на сетке прямая гнётся
            for (int k = 0; k < n; ++k) { const Spot s = l.mesh.at(a.x + (b.x - a.x) * k / n, a.y + (b.y - a.y) * k / n); r.push_back(to(s.x, s.y)); }
        }
        return r;
    };
    Area base(w, h);
    base.loop(placed(outline(l, least)));
    std::vector<float> a = base.done();
    if (l.strokes.empty()) return a;
    // Каждый штрих — только на своём месте: у долгой правки их сотни
    const auto over = [&](std::vector<std::vector<Spot>> loops, const auto &mix) {
        double x0 = w, y0 = h, x1 = 0, y1 = 0;
        for (const auto &v : loops) for (const Spot &s : v) { x0 = std::min(x0, s.x); y0 = std::min(y0, s.y); x1 = std::max(x1, s.x); y1 = std::max(y1, s.y); }
        const int left = std::max(0, int(std::floor(x0))), top = std::max(0, int(std::floor(y0))), right = std::min(w, int(std::ceil(x1))), bottom = std::min(h, int(std::ceil(y1)));
        if (left >= right || top >= bottom) return;
        Area k(right - left, bottom - top);
        for (auto &v : loops) { for (Spot &s : v) s = {s.x - left, s.y - top}; k.loop(v); }
        const std::vector<float> c = k.done();
        std::size_t i = 0;
        for (int y = top; y < bottom; ++y) for (int x = left; x < right; ++x, ++i) mix(a[std::size_t(y) * std::size_t(w) + std::size_t(x)], c[i]);
    };
    bool out = false;
    for (const MaskStroke &s : l.strokes) {
        std::vector<std::vector<Spot>> loops;
        for (const auto &v : strokeLoops(s, std::max(s.rx, s.ry) * least)) loops.push_back(placed(v));
        over(std::move(loops), [cut = s.cut](float &to, float c) { to = cut ? to * (1 - c) : 1 - (1 - to) * (1 - c); });
        if (!s.cut) for (const Spot &d : s.dots) out = out || d.x < s.rx || d.y < s.ry || d.x > 1 - s.rx || d.y > 1 - s.ry;
    }
    if (out) {                                             // карандаш не выходит за рамку
        Area k(w, h);
        k.loop(placed({{0, 0}, {1, 0}, {1, 1}, {0, 1}}));
        const std::vector<float> c = k.done();
        for (std::size_t i = 0; i < a.size(); ++i) a[i] *= c[i];
    }
    return a;
}
// Среднее по окну 2r + 1, три прохода; r бывает дробным, за краем — крайняя точка
void smooth(std::vector<float> &a, int w, int h, double r) {
    const int whole = int(std::floor(r));
    const double part = r - whole, share = 1 / (2 * r + 1);
    const auto row = [&](const float *in, float *out) {
        const auto at = [&](int i) { return double(in[std::clamp(i, 0, w - 1)]); };
        double sum = 0;
        for (int i = -whole; i <= whole; ++i) sum += at(i);
        for (int i = 0; i < w; ++i) { out[i] = float((sum + part * (at(i - whole - 1) + at(i + whole + 1))) * share); sum += at(i + whole + 1) - at(i - whole); }
    };
    std::vector<float> b(a.size());
    std::vector<double> sums(static_cast<std::size_t>(w));
    for (int k = 0; k < 3; ++k) {
        for (int y = 0; y < h; ++y) row(&a[std::size_t(y) * std::size_t(w)], &b[std::size_t(y) * std::size_t(w)]);
        // Вдоль столбцов — сразу всей строкой: память читается подряд
        const auto line = [&](int y) { return &b[std::size_t(std::clamp(y, 0, h - 1)) * std::size_t(w)]; };
        std::fill(sums.begin(), sums.end(), 0.);
        for (int y = -whole; y <= whole; ++y) { const float *in = line(y); for (int x = 0; x < w; ++x) sums[std::size_t(x)] += in[x]; }
        for (int y = 0; y < h; ++y) {
            const float *up = line(y - whole - 1), *down = line(y + whole + 1), *old = line(y - whole);
            float *out = &a[std::size_t(y) * std::size_t(w)];
            for (int x = 0; x < w; ++x) { double &q = sums[std::size_t(x)]; out[x] = float((q + part * (up[x] + down[x])) * share); q += down[x] - old[x]; }
        }
    }
}
void store(MaskCover &c, const std::vector<float> &a) { c.a.resize(a.size()); for (std::size_t i = 0; i < a.size(); ++i) c.a[i] = std::uint16_t(int(a[i] * 65535.f + .5f)); }
}  // namespace

double softDots(const MaskLook &l, double w, double h) { return l.soft * std::min(w, h) / 1080; }
double blurDots(const MaskLook &l, double w, double h) { const double k = std::min(w, h) / 1080; return std::max(k < 1 ? k : 1., (l.way == MaskWay::Erase ? 45 : l.strength) * k); }

double MaskCover::at(double px, double py) const {
    const Spot s = turned({px - x, py - y}, -turn);
    const double u = s.x / step - .5, v = s.y / step - .5;
    const int i = int(std::floor(u)), j = int(std::floor(v));
    const auto dot = [&](int a_, int b) { return a_ < 0 || b < 0 || a_ >= w || b >= h ? 0. : a[std::size_t(b) * std::size_t(w) + std::size_t(a_)] / 65535.; };
    const double fx = u - i, fy = v - j;
    return (dot(i, j) * (1 - fx) + dot(i + 1, j) * fx) * (1 - fy) + (dot(i, j + 1) * (1 - fx) + dot(i + 1, j + 1) * fx) * fy;
}

MaskCover coverOf(const MaskLook &l, const MaskBox &b, int w, int h, bool soft) {
    MaskCover c;
    const double s = soft ? softDots(l, w, h) : 0;
    double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
    for (const Spot &k : b.at) { x0 = std::min(x0, k.x); y0 = std::min(y0, k.y); x1 = std::max(x1, k.x); y1 = std::max(y1, k.y); }
    if (l.mesh.bent()) for (int i = 0; i < l.mesh.cols() * l.mesh.rows(); ++i) { const Spot m = l.mesh.point(i), k = Bend4(b.at)(m.x, m.y); x0 = std::min(x0, k.x); y0 = std::min(y0, k.y); x1 = std::max(x1, k.x); y1 = std::max(y1, k.y); }
    if (!(x1 > 0 && y1 > 0 && x0 < w && y0 < h)) return c;
    const Bend4 bend(b.at);
    if (s <= 1e-6) {                                       // чёткий край: точка картинки — точка кадра
        const int left = std::max(0, int(std::floor(x0))), top = std::max(0, int(std::floor(y0)));
        c.x = left;
        c.y = top;
        c.w = std::min(w, int(std::ceil(x1))) - left;
        c.h = std::min(h, int(std::ceil(y1))) - top;
        store(c, painted(l, c.w, c.h, std::max(b.w, b.h) / 2, [&](double u, double v) { const Spot k = bend(u, v); return Spot{k.x - left, k.y - top}; }));
        return c;
    }
    // Мягкий: форма вписана в рамку поменьше и размыта внутри неё; у отдельных углов и у вытянутой за рамку — описанная
    const bool around = b.free || spills(l.mesh);
    const double W = around ? x1 - x0 : b.w, H = around ? y1 - y0 : b.h;
    const double inset = std::clamp(s, 0., std::max(0., std::floor(std::min(W, H) / 2) - 1)), radius = std::max(std::min(1., std::min(w, h) / 1080.), s / 2);
    c.step = std::max({1., radius / 8, W / 4096, H / 4096});       // широкое размытие мелких подробностей не хранит
    c.w = std::max(1, int(std::ceil(W / c.step - 1e-9)));
    c.h = std::max(1, int(std::ceil(H / c.step - 1e-9)));
    const Spot corner = around ? Spot{x0, y0} : b.at[0];
    c.x = corner.x;
    c.y = corner.y;
    c.turn = around ? 0 : b.turn;
    const double kx = (W - 2 * inset) / W, ky = (H - 2 * inset) / H;
    std::vector<float> a = painted(l, c.w, c.h, std::max(W, H) / 2 / c.step, [&](double u, double v) {
        Spot k{u * W, v * H};
        if (around) { k = bend(u, v); k = {k.x - x0, k.y - y0}; }
        return Spot{(inset + k.x * kx) / c.step, (inset + k.y * ky) / c.step};
    });
    smooth(a, c.w, c.h, radius / c.step);
    store(c, a);
    return c;
}

// ---------------------------------------------------------------- какие видны

std::vector<MaskNow> masksAt(const Project &p, std::int64_t time, bool off) {
    std::vector<MaskNow> r;
    if (!p.table(Kind::Mask).size()) return r;
    p.each<Mask>([&](const Mask &m) {
        if (time < m.start || time >= m.end) return;
        const auto t = p.get<Track>(m.track);
        if (!t || !t->visible) return;
        MaskNow n{p.get<Mask>(m.id), lookAt(m, time), t->order};
        if (off || covers(n)) r.push_back(std::move(n));
    });
    std::sort(r.begin(), r.end(), [](const MaskNow &a, const MaskNow &b) { return a.order != b.order ? a.order > b.order : a.mask->start != b.mask->start ? a.mask->start < b.mask->start : a.mask->id < b.mask->id; });
    return r;
}
bool covers(const MaskNow &m) { return m.look.on && (m.look.way != MaskWay::Lead || m.look.hides); }

// ---------------------------------------------------------------- новая маска и правка

Id addMask(Project &p, const NewMask &n, std::int64_t time, const Names &names) {
    MaskLook l;
    l.form = n.form;
    double x0 = std::min(n.from.x, n.to.x), y0 = std::min(n.from.y, n.to.y), x1 = std::max(n.from.x, n.to.x), y1 = std::max(n.from.y, n.to.y);
    if (n.form == MaskForm::Poly) {
        if (n.points.size() < 3) return {};
        x0 = y0 = 1e9;
        x1 = y1 = -1e9;
        for (const Spot &s : n.points) { x0 = std::min(x0, s.x); y0 = std::min(y0, s.y); x1 = std::max(x1, s.x); y1 = std::max(y1, s.y); }
        const auto wide = [](double &a, double &b) { if (b - a < kSmall) { const double m = (a + b) / 2; a = m - kSmall / 2; b = m + kSmall / 2; } };
        wide(x0, x1);
        wide(y0, y1);
        for (const Spot &s : n.points) l.points.push_back({(s.x - x0) / (x1 - x0), (s.y - y0) / (y1 - y0)});
    } else if (x1 - x0 < kSmall || y1 - y0 < kSmall) return {};
    l.middle = {(x0 + x1) / 2, (y0 + y1) / 2};
    l.size = {x1 - x0, y1 - y0};
    const Grid g(p);
    Mask m;
    m.id = Id::make();
    m.start = g.time(g.frame(std::max<std::int64_t>(0, time)));
    std::int64_t left = projectEnd(p) - m.start;
    double top = 1e300;
    p.each<Clip>([&](const Clip &c) {
        const auto t = p.get<Track>(c.track);
        if (!t || t->type != int(TrackType::Video) || !t->visible || t->order >= top || m.start < c.start || m.start >= c.start + c.length) return;
        top = t->order;
        left = c.start + c.length - m.start;
    });
    const std::int64_t usual = kFlicks * 3;
    m.end = std::max(g.snap(m.start + (left >= kFlicks / 2 ? std::min(left, usual) : usual)), g.time(g.nearest(m.start) + 1));
    std::set<Id> busy;
    p.each<Mask>([&](const Mask &x) { if (x.start < m.end && x.end > m.start) busy.insert(x.track); });
    double best = -1e300;
    p.each<Track>([&](const Track &t) { if (t.type == int(TrackType::Mask) && !t.locked && t.visible && !busy.contains(t.id) && t.order > best && t.order < top) { best = t.order; m.track = t.id; } });
    if (!m.track) {
        m.track = addTrack(p, TrackType::Mask, names.of(TrackType::Mask));
        // Дорожки могли переставить: новая маска должна лежать на видео
        if (Track t = *p.get<Track>(m.track); t.order >= top) { double above = top - 2; p.each<Track>([&](const Track &x) { if (x.order < top) above = std::max(above, x.order); }); t.order = (above + top) / 2; p.put(t); }
    }
    setLook(m, l);
    const Id id = m.id;
    p.put(m);
    if (const int number = maskNumbers(p)[id]) { l.number = number; setLook(m, l); p.put(std::move(m)); }
    return id;
}

void changeMask(Project &p, const Id &id, const std::function<void(MaskLook &)> &f) {
    const auto was = p.get<Mask>(id);
    if (!was || !open(p, *was)) return;
    MaskLook l = lookOf(*was);
    const MaskWay way = l.way;
    const std::string text = l.text;
    f(l);
    const bool named = l.way != way || l.text != text;
    if (named) l.number = 0;
    Mask m = *was;
    setLook(m, l);
    p.put(m);
    if (named) if (const int n = maskNumbers(p)[id]) { l.number = n; setLook(m, l); p.put(std::move(m)); }
}

void placeMask(Project &p, const Id &id, const std::string &name, const Value &v, std::int64_t time, bool record) {
    const auto was = p.get<Mask>(id);
    if (!was || !open(p, *was)) return;
    MaskLook l = lookOf(*was);
    if ((name == "corners") != bool(l.corners)) return;
    Mask m = *was;
    Value base = maskValue(l, name);
    change(m.keys, name, Blend::Number, base, v, editAt(p, m, time, record), maskLimits(name));
    setMaskValue(l, name, base);
    setLook(m, l);
    p.put(std::move(m));
}

void turnMask(Project &p, const Id &id, double degrees, std::int64_t time, bool record) {
    const auto m = p.get<Mask>(id);
    if (!m) return;
    const double w = p.settings()->width, h = p.settings()->height;
    const MaskBox b = maskBox(*m, lookOf(*m), time, w, h);
    const double by = std::remainder(degrees - b.turn, 360);           // полные обороты, что накручены ключами, остаются
    if (!b.free) return placeMask(p, id, "turn", {{b.turn + by}, {}}, time, record);
    Value v;
    for (const Spot &s : b.at) { const Spot k = turned({s.x - b.cx, s.y - b.cy}, by); v.n.push_back((b.cx + k.x) / w); v.n.push_back((b.cy + k.y) / h); }
    placeMask(p, id, "corners", v, time, record);
}

void dropMaskKeys(Project &p, const Id &id, std::int64_t time) {
    const auto was = p.get<Mask>(id);
    if (!was || !open(p, *was) || was->keys.empty()) return;
    Mask m = *was;
    MaskLook l = keyed(m, lookOf(m), std::clamp(time, m.start, m.end));
    l.tracked = false;
    setLook(m, l);
    m.keys = {};
    p.put(std::move(m));
}

namespace {
constexpr const char *kFlat[] = {"place", "size", "turn"};
// Плавность нового общего ряда — та, что стояла на этом кадре у первой настройки с ключом
AnimKey easedLike(const Keys &k, std::int64_t at) {
    AnimKey r;
    r.at = at;
    for (const char *n : kFlat) if (const Row *row = k.find(n)) if (const int i = keyAt(*row, at, 0); i >= 0) { r.ease = row->keys[std::size_t(i)].ease; r.curve = row->keys[std::size_t(i)].curve; return r; }
    for (const char *n : kFlat) if (const Row *row = k.find(n)) if (const int i = segmentAt(*row, at, 0); i >= 0) { r.ease = row->keys[std::size_t(i)].ease; r.curve = row->keys[std::size_t(i)].curve; return r; }
    return r;
}
}  // namespace

void freeCorners(Project &p, const Id &id) {
    const auto was = p.get<Mask>(id);
    if (!was || !open(p, *was)) return;
    MaskLook l = lookOf(*was);
    if (l.corners || formed(*was)) return;                 // у формы от нейросети углов нет
    const double w = p.settings()->width, h = p.settings()->height;
    const auto corners = [&](const MaskLook &x) { Corners c = boxOf(x, w, h).at; for (Spot &s : c) s = {s.x / w, s.y / h}; return c; };
    Mask m = *was;
    Row row;
    for (const std::int64_t at : was->keys.frames()) {
        AnimKey k = easedLike(was->keys, at);
        MaskLook x = keyed(*was, l, was->start + at);
        x.corners = corners(x);
        k.value = maskValue(x, "corners");
        row.keys.push_back(std::move(k));
    }
    l.corners = corners(l);
    l.turn = 0;
    m.keys = {};
    if (!row.keys.empty()) m.keys.set("corners", std::move(row));
    setLook(m, l);
    p.put(std::move(m));
}

bool sameShape(const MaskLook &a, const MaskLook &b) {
    return a.form == b.form && a.points == b.points && a.strokes == b.strokes && a.mesh == b.mesh && a.size == b.size && a.turn == b.turn && !a.corners && !b.corners;
}
bool dressMask(Project &p, const Id &id, const MaskLook &from, bool shape) {
    const auto was = p.get<Mask>(id);
    if (!was || !open(p, *was)) return false;
    if (shape) straighten(p, id);                          // отдельные углы — в обычную рамку с тем же движением
    changeMask(p, id, [&](MaskLook &l) {
        l.way = from.way; l.strength = from.strength; l.soft = from.soft; l.color = from.color; l.quality = from.quality; l.hides = from.hides;
        if (!shape) return;
        l.form = from.form; l.points = from.points; l.strokes = from.strokes; l.mesh = from.mesh; l.size = from.size; l.turn = from.turn;
        l.hints.reset();                                   // точки «это он» — про прежнюю форму
    });
    if (shape) {
        Mask m = *p.get<Mask>(id);
        for (const char *n : {"size", "turn", "form"}) m.keys.set(n, {});
        if (from.corners) {                                // свои углы — вокруг своего места, и в каждой точке движения
            Spot c;
            for (const Spot &s : *from.corners) { c.x += s.x / 4; c.y += s.y / 4; }
            MaskLook l = lookOf(m);
            const auto around = [&](const Spot &at) { Corners r = *from.corners; for (Spot &s : r) s = {s.x + at.x - c.x, s.y + at.y - c.y}; return r; };
            if (const Row *place = m.keys.find("place")) {
                Row to = *place;
                for (AnimKey &k : to.keys) { MaskLook x = l; setMaskValue(x, "place", k.value); x.corners = around(x.middle); k.value = maskValue(x, "corners"); }
                m.keys.set("place", {});
                m.keys.set("corners", std::move(to));
            }
            l.corners = around(l.middle);
            setLook(m, l);
        }
        p.put(std::move(m));
    }
    return p.get<Mask>(id)->json().dump() != was->json().dump();
}

void straighten(Project &p, const Id &id) {
    const auto was = p.get<Mask>(id);
    if (!was || !open(p, *was)) return;
    MaskLook l = lookOf(*was);
    Mask m = *was;
    l.mesh = {};
    if (l.corners) {
        const auto box = [](const Corners &c, Spot &middle, Spot &size) {
            const auto [x0, x1] = std::minmax({c[0].x, c[1].x, c[2].x, c[3].x});
            const auto [y0, y1] = std::minmax({c[0].y, c[1].y, c[2].y, c[3].y});
            middle = {(x0 + x1) / 2, (y0 + y1) / 2};
            size = {std::max(kSmall, x1 - x0), std::max(kSmall, y1 - y0)};
        };
        Row place, size;
        if (const Row *r = m.keys.find("corners")) for (const AnimKey &k : r->keys) {
            MaskLook x = l;
            setMaskValue(x, "corners", k.value);
            box(*x.corners, x.middle, x.size);
            AnimKey a = k, b = k;
            a.value = maskValue(x, "place");
            b.value = maskValue(x, "size");
            place.keys.push_back(std::move(a));
            size.keys.push_back(std::move(b));
        }
        box(*l.corners, l.middle, l.size);
        l.corners.reset();
        l.turn = 0;
        m.keys = {};
        if (!place.keys.empty()) { m.keys.set("place", std::move(place)); m.keys.set("size", std::move(size)); }
    }
    setLook(m, l);
    p.put(std::move(m));
}

// ---------------------------------------------------------------- карандаш

namespace {
// Рамка становится участком [x0…x1] × [y0…y1] прежней; всё, что на ней, остаётся на месте кадра
void widen(Mask &m, MaskLook &l, double x0, double y0, double x1, double y1, double w, double h) {
    const auto local = [&](const Spot &s) { return Spot{(s.x - x0) / (x1 - x0), (s.y - y0) / (y1 - y0)}; };
    const auto grown = [&](MaskLook x) {                   // место рамки этого вида
        if (x.corners) {
            const Bend4 b(boxOf(x, w, h).at);
            x.corners = Corners{b(x0, y0), b(x1, y0), b(x1, y1), b(x0, y1)};
            for (Spot &s : *x.corners) s = {s.x / w, s.y / h};
            return x;
        }
        const Spot by = turned({((x0 + x1) / 2 - .5) * x.size.x * w, ((y0 + y1) / 2 - .5) * x.size.y * h}, x.turn);
        x.middle = {x.middle.x + by.x / w, x.middle.y + by.y / h};
        x.size = {x.size.x * (x1 - x0), x.size.y * (y1 - y0)};
        return x;
    };
    if (l.form != MaskForm::Poly) {
        MaskLook round = l;
        if (l.form == MaskForm::Oval) { round.points.clear(); for (int i = 0; i < 72; ++i) { const double a = 2 * kPi * i / 72; round.points.push_back({.5 + std::cos(a) / 2, .5 + std::sin(a) / 2}); } }
        else round.points = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
        l.points = round.points;
        l.form = MaskForm::Poly;
    }
    const Keys was = m.keys;
    const MaskLook old = l;
    const auto look = [&](std::int64_t at) { return keyed(m, old, m.start + at); };
    if (l.corners) {
        if (const Row *r = was.find("corners")) { Row to = *r; for (AnimKey &k : to.keys) k.value = maskValue(grown(look(k.at)), "corners"); m.keys.set("corners", std::move(to)); }
    } else {
        // Сдвиг середины зависит от размера и поворота на том же кадре
        if (!was.empty()) {
            Row to;
            for (const std::int64_t at : was.frames()) { AnimKey k = easedLike(was, at); k.value = maskValue(grown(look(at)), "place"); to.keys.push_back(std::move(k)); }
            Mask next = m;
            next.keys.set("place", std::move(to));
            if (const Row *r = was.find("size")) { Row s = *r; for (AnimKey &k : s.keys) { k.value.n[0] *= x1 - x0; k.value.n[1] *= y1 - y0; } next.keys.set("size", std::move(s)); }
            m.keys = next.keys;
        }
    }
    l = grown(l);
    for (Spot &s : l.points) s = local(s);
    if (const Row *r = was.find("form")) { Row to = *r; for (AnimKey &k : to.keys) { auto v = unpackForm(k.value.word); for (Spot &s : v) s = local(s); k.value.word = packForm(v); } m.keys.set("form", std::move(to)); }
    for (MaskStroke &k : l.strokes) { k.rx /= x1 - x0; k.ry /= y1 - y0; for (Spot &s : k.dots) s = local(s); }
    // Сетка здесь ровная: остаются только добавленные линии
    Mesh next;
    const auto lines = [](const std::vector<double> &was_, std::vector<double> &to, double a, double b) { to = {0}; for (std::size_t i = 1; i + 1 < was_.size(); ++i) to.push_back((was_[i] - a) / (b - a)); to.push_back(1); };
    lines(l.mesh.us, next.us, x0, x1);
    lines(l.mesh.vs, next.vs, y0, y1);
    next.off.assign(std::size_t(next.cols() * next.rows()), {});
    l.mesh = std::move(next);
}
}  // namespace

void veilMask(Project &p, const Id &id) {
    const auto was = p.get<Mask>(id);
    if (!was) return;
    MaskLook l = lookOf(*was);
    if (l.way != MaskWay::Erase && l.way != MaskWay::Lead) return;         // размытие и цвет видно и так
    Mask m = *was;
    l.way = MaskWay::Color;
    l.color = kVeil;
    setLook(m, l);
    p.put(std::move(m));
}

Penned penMask(Project &p, const Id &id, std::int64_t time, const std::vector<Spot> &dots, double radius, bool cut) {
    const auto was = p.get<Mask>(id);
    if (!was || !open(p, *was) || dots.empty()) return Penned::No;
    const Canvas c(p);
    MaskLook l = lookOf(*was);
    const MaskBox b = carried(maskBox(*was, l, time, c.w, c.h), rideNow(p, was->bind, time));
    const double r = c.dots(radius);
    MaskStroke s{cut, r / std::max(1e-6, b.w), r / std::max(1e-6, b.h), {}};
    for (const Spot &d : dots) { double u, v; if (inMask(b, l.mesh, d, u, v)) s.dots.push_back({u, v}); }
    if (s.dots.empty()) return Penned::No;
    double x0 = 0, y0 = 0, x1 = 1, y1 = 1;
    for (const Spot &d : s.dots) { x0 = std::min(x0, d.x - s.rx); y0 = std::min(y0, d.y - s.ry); x1 = std::max(x1, d.x + s.rx); y1 = std::max(y1, d.y + s.ry); }
    const bool out = !cut && (x0 < -1e-4 || y0 < -1e-4 || x1 > 1.0001 || y1 > 1.0001);
    Mask m = *was;
    l.strokes.push_back(std::move(s));
    const bool led = out && !ridersOf(p, id).empty(), stays = out && (led || l.mesh.bent());      // рамка выросла бы — и за ней уехали бы остальные
    if (out && !stays) widen(m, l, x0, y0, x1, y1, c.w, c.h);
    setLook(m, l);
    p.put(std::move(m));
    return !stays ? Penned::Yes : l.mesh.bent() ? Penned::Clipped : Penned::Led;
}

// ---------------------------------------------------------------- мышь

Spot turnSpot(const MaskBox &b, double far_) {
    const Spot top{(b.at[0].x + b.at[1].x) / 2, (b.at[0].y + b.at[1].y) / 2};
    double dx = top.x - b.cx, dy = top.y - b.cy;
    const double n = std::hypot(dx, dy);
    if (n < 1e-6) { dx = std::sin(b.turn * kPi / 180); dy = -std::cos(b.turn * kPi / 180); } else { dx /= n; dy /= n; }
    return {top.x + dx * far_, top.y + dy * far_};
}

MaskHit hitMask(const MaskBox &b, double x, double y, const MaskReach &r, bool free, bool grips) {
    using H = MaskHit;
    const Spot q{x, y};
    const auto body = [&](double more) {
        bool in = true;
        const double area = [&] { double s = 0; for (std::size_t i = 0; i < 4; ++i) { const Spot &a = b.at[i], &c = b.at[(i + 1) % 4]; s += a.x * c.y - a.y * c.x; } return s; }();
        for (std::size_t i = 0; i < 4; ++i) {
            const Spot &a = b.at[i], &c = b.at[(i + 1) % 4];
            const double n = std::max(1e-6, length(a, c));
            in = in && ((c.x - a.x) * (y - a.y) - (c.y - a.y) * (x - a.x)) / n * (area < 0 ? -1 : 1) >= -more;
        }
        return in;
    };
    if (grips) {
        if (!free) {
            Spot t = turnSpot(b, r.turnFar);
            if (r.w > 0 && (t.x < 0 || t.y < 0 || t.x > r.w || t.y > r.h)) t = turnSpot(b, -r.turnFar);      // за кадром — внутрь
            if (length(t, q) <= r.grab) return {H::Turn, -1};
        }
        const double least = std::min(b.w, b.h), corner = least < 4 * r.grab ? std::min(r.grab, std::max(.3 * least, .3 * r.grab)) : r.grab;
        if (least < 4 * r.grab) {                          // у маленькой середина — всегда перенос
            const Spot d = turned({x - b.cx, y - b.cy}, -b.turn);
            const double half = std::max(.25 * least, .6 * r.grab) / 2;
            if (std::abs(d.x) <= half && std::abs(d.y) <= half) return {H::Body, -1};
        }
        int best = -1;
        double near_ = corner;
        for (int i = 0; i < 4; ++i) if (const double d = length(b.at[std::size_t(i)], q); d <= near_) { near_ = d; best = i; }
        if (best >= 0) return {free || b.free ? H::Lean : H::Corner, best};
        for (int i = 0; i < 4; ++i) {
            const Spot &a = b.at[std::size_t(i)], &c = b.at[std::size_t(i + 1) % 4];
            const double n = std::max(1e-6, length(a, c)), along = ((x - a.x) * (c.x - a.x) + (y - a.y) * (c.y - a.y)) / n, off = std::abs((c.x - a.x) * (y - a.y) - (c.y - a.y) * (x - a.x)) / n;
            if (along >= 0 && along <= n && off <= .6 * corner) return {H::Side, i};
        }
    }
    return {body(r.grab / 2) ? H::Body : H::None, -1};
}

int hitPin(const MaskBox &b, const Mesh &m, double x, double y, double reach) {
    int best = -1;
    const Bend4 bend(b.at);
    for (int i = 0; i < m.cols() * m.rows(); ++i) { const Spot s = m.point(i); if (const double d = length(bend(s.x, s.y), {x, y}); d <= reach) { reach = d; best = i; } }
    return best;
}

MaskDrag::MaskDrag(const Project &p, const Picked &picked, const Id &mask, const MaskHit &hit, double x, double y, std::int64_t time, bool record)
    : m_base(p), m_hit(hit), m_x(x), m_y(y), m_time(time), m_record(record), m_w(p.settings()->width), m_h(p.settings()->height), m_now(p) {
    const auto add = [&](const Id &id) { if (const auto m = p.get<Mask>(id); m && open(p, *m)) if (const Ride d = rideNow(p, m->bind, time); !d.flat()) m_all.push_back({id, maskBox(*m, lookOf(*m), time, m_w, m_h), std::make_shared<const Ride>(d)}); };
    add(mask);
    if (m_all.empty()) return;
    // Сторона, угол перспективы и угол маски с отдельными углами — только у взятой
    const bool alone = hit.what == MaskHit::Side || hit.what == MaskHit::Lean || hit.what == MaskHit::Pin;
    if (!alone) for (const Id &id : picked) if (!(id == mask)) add(id);
}

const Project &MaskDrag::to(const Where &w) {
    m_now = m_base;
    m_lineX.reset();
    m_lineY.reset();
    if (m_all.empty()) return m_now;
    const MaskBox &b = m_all[0].box;
    const Ride &ride = *m_all[0].ride;
    using H = MaskHit;
    // Тянут там, где рамку видно; считается в её собственных координатах
    Spot from{m_x, m_y}, now{w.x, w.y};
    if (m_hit.what != H::Body) { from = ride.back(from); now = ride.back(now); }
    double dx = now.x - from.x, dy = now.y - from.y;
    const auto corners = [&](const Id &id, const Corners &c) { std::vector<double> v; for (const Spot &s : c) { v.push_back(s.x / m_w); v.push_back(s.y / m_h); } put(id, "corners", std::move(v)); };
    if (m_hit.what == H::Body) {
        if (w.straight) (std::abs(dx) >= std::abs(dy) ? dy : dx) = 0;
        if (w.magnet && ride.still()) {                    // у привязанной своя середина — не та, что видна
            double x = b.cx, y = b.cy;
            if (b.free) {
                const auto [x0, x1] = std::minmax({b.at[0].x, b.at[1].x, b.at[2].x, b.at[3].x});
                const auto [y0, y1] = std::minmax({b.at[0].y, b.at[1].y, b.at[2].y, b.at[3].y});
                x = (x0 + x1) / 2;
                y = (y0 + y1) / 2;
            }
            if (!(w.straight && dx == 0) && std::abs(x + dx - m_w / 2) < .012 * m_w) { dx = m_w / 2 - x; m_lineX = m_w / 2; }
            if (!(w.straight && dy == 0) && std::abs(y + dy - m_h / 2) < .02 * m_h) { dy = m_h / 2 - y; m_lineY = m_h / 2; }
        }
        for (const One &o : m_all) {
            const Spot by = o.ride->shift(&o == &m_all[0] ? ride.back(from) : Spot{o.box.cx, o.box.cy}, {dx, dy});
            if (o.box.free) { Corners c = o.box.at; for (Spot &s : c) s = {s.x + by.x, s.y + by.y}; corners(o.id, c); }
            else put(o.id, "place", {(o.box.cx + by.x) / m_w, (o.box.cy + by.y) / m_h});
        }
    } else if (m_hit.what == H::Turn) {
        double by = (std::atan2(now.y - b.cy, now.x - b.cx) - std::atan2(from.y - b.cy, from.x - b.cx)) * 180 / kPi;
        by = std::remainder(by, 360);
        if (w.straight) by = std::round((b.turn + by) / 15) * 15 - b.turn;
        for (const One &o : m_all) {
            if (o.box.free) { Corners c = o.box.at; for (Spot &s : c) { const Spot k = turned({s.x - o.box.cx, s.y - o.box.cy}, by); s = {o.box.cx + k.x, o.box.cy + k.y}; } corners(o.id, c); }
            else put(o.id, "turn", {o.box.turn + by});
        }
    } else if (m_hit.what == H::Lean || (m_hit.what == H::Side && b.free)) {
        if (dx == 0 && dy == 0) return m_now;
        freeCorners(m_now, m_all[0].id);                   // только когда угол и правда сдвинут
        Corners c = b.at;
        const auto i = std::size_t(std::max(0, m_hit.corner));
        if (w.even && m_hit.what == H::Lean) {              // сосед идёт навстречу, как у надписи
            const Spot by = turned({dx, dy}, -b.turn);
            const bool wide = std::abs(by.x) >= std::abs(by.y);
            const Spot go = turned(wide ? Spot{by.x, 0} : Spot{0, by.y}, b.turn);
            const std::size_t k = wide ? i ^ 1 : 3 - i;
            c[i] = {c[i].x + go.x, c[i].y + go.y};
            c[k] = {c[k].x - go.x, c[k].y - go.y};
        } else c[i] = {c[i].x + dx, c[i].y + dy};
        if (m_hit.what == H::Side) { const std::size_t k = (i + 1) % 4; c[k] = {c[k].x + dx, c[k].y + dy}; }
        corners(m_all[0].id, c);
    } else if (m_hit.what == H::Corner || m_hit.what == H::Side) {
        // По осям рамки; противоположный угол или сторона стоит на месте
        const Spot by = turned({dx, dy}, -b.turn);
        const bool side = m_hit.what == H::Side;
        const int i = m_hit.corner;
        const double sx = side ? (i == 1 ? 1 : i == 3 ? -1 : 0) : i == 1 || i == 2 ? 1 : -1, sy = side ? (i == 2 ? 1 : i == 0 ? -1 : 0) : i >= 2 ? 1 : -1;
        const double W = std::max(kSmall * m_w, b.w + by.x * sx), H_ = std::max(kSmall * m_h, b.h + by.y * sy);
        const Spot move = turned({(W - b.w) / 2 * sx, (H_ - b.h) / 2 * sy}, b.turn);
        put(m_all[0].id, "size", {W / m_w, H_ / m_h});
        put(m_all[0].id, "place", {(b.cx + move.x) / m_w, (b.cy + move.y) / m_h});
        const double kx = W / b.w, ky = H_ / b.h;
        for (std::size_t n = 1; n < m_all.size(); ++n) {   // остальные — вокруг своей середины
            const One &o = m_all[n];
            if (!o.box.free) { put(o.id, "size", {std::max(kSmall, o.box.w * kx / m_w), std::max(kSmall, o.box.h * ky / m_h)}); continue; }
            Corners c = o.box.at;
            const auto [x0, x1] = std::minmax({c[0].x, c[1].x, c[2].x, c[3].x});
            const auto [y0, y1] = std::minmax({c[0].y, c[1].y, c[2].y, c[3].y});
            const double x = (x0 + x1) / 2, y = (y0 + y1) / 2, qx = std::max(kx, kSmall * m_w / std::max(1e-6, x1 - x0)), qy = std::max(ky, kSmall * m_h / std::max(1e-6, y1 - y0));
            for (Spot &s : c) s = {x + (s.x - x) * qx, y + (s.y - y) * qy};
            corners(o.id, c);
        }
    }
    return m_now;
}

namespace {
// Лист нигде не складывается: площадь каждого места, как бы его ни тянули, остаётся с той же стороны
bool whole(const Mesh &m) {
    constexpr int kSteps = 6;
    static const auto table = [] {
        std::array<std::array<double, 8>, kSteps + 1> r{};
        for (int i = 0; i <= kSteps; ++i) { const double t = double(i) / kSteps, s = 1 - t; r[std::size_t(i)] = {s * s * s, 3 * s * s * t, 3 * s * t * t, t * t * t, -3 * s * s, 3 * s * s - 6 * s * t, 6 * s * t - 3 * t * t, 3 * t * t}; }
        return r;
    }();
    const int cols = m.cols();
    for (int pv = 0; pv + 1 < int(m.vs.size()); ++pv) for (int pu = 0; pu + 1 < int(m.us.size()); ++pu) {
        std::array<Spot, 16> q;
        for (int y = 0; y < 4; ++y) for (int x = 0; x < 4; ++x) q[std::size_t(y * 4 + x)] = m.point((pv * 3 + y) * cols + pu * 3 + x);
        const double flat = (m.us[std::size_t(pu) + 1] - m.us[std::size_t(pu)]) * (m.vs[std::size_t(pv) + 1] - m.vs[std::size_t(pv)]);
        for (const auto &v : table) for (const auto &u : table) {
            Spot a, b;
            for (std::size_t y = 0; y < 4; ++y) for (std::size_t x = 0; x < 4; ++x) { const Spot &k = q[y * 4 + x]; const double du = u[4 + x] * v[y], dv = u[x] * v[4 + y]; a.x += k.x * du; a.y += k.y * du; b.x += k.x * dv; b.y += k.y * dv; }
            if (a.x * b.y - a.y * b.x < .03 * flat) return false;
        }
    }
    return true;
}
// Дальше, чем лист выдержит, не тянется: стоит на последнем хорошем месте
template <class F> void stretch(Mesh &m, const F &place) {
    const Mesh was = m;
    m = place(1);
    if (whole(m) || !whole(was)) return;
    double lo = 0, hi = 1;
    for (int i = 0; i < 18; ++i) { const double k = (lo + hi) / 2; (whole(place(k)) ? lo : hi) = k; }
    m = place(lo);
}
constexpr double kFarOut = 6;      // дальше стольких рамок от края не тянется
}  // namespace

void pullPin(Mesh &m, int index, double u, double v) {
    const Mesh was = m;
    const Spot at = was.point(index), by{std::clamp(u, -kFarOut, 1 + kFarOut) - at.x, std::clamp(v, -kFarOut, 1 + kFarOut) - at.y};
    const std::vector<int> group = was.moved(index);
    stretch(m, [&](double k) { Mesh r = was; for (const int i : group) { r.off[std::size_t(i)].x += by.x * k; r.off[std::size_t(i)].y += by.y * k; } return r; });
}
void pullLeaf(Mesh &m, double u, double v, const Spot &by) {
    const Mesh was = m;
    const Spot to{std::clamp(by.x, -kFarOut, kFarOut), std::clamp(by.y, -kFarOut, kFarOut)};
    stretch(m, [&](double k) { Mesh r = was; r.pull(u, v, {to.x * k, to.y * k}); return r; });
}
bool spills(const Mesh &m) {
    if (m.bent()) for (int i = 0; i < m.cols() * m.rows(); ++i) if (const Spot s = m.point(i); s.x < -1e-6 || s.y < -1e-6 || s.x > 1 + 1e-6 || s.y > 1 + 1e-6) return true;
    return false;
}

bool nudgeMasks(Project &p, const Picked &picked, std::int64_t time, double dx, double dy, bool record) {
    const Canvas c(p);
    bool any = false;
    for (const Id &id : picked) {
        const auto m = p.get<Mask>(id);
        if (!m || !open(p, *m)) continue;
        const MaskLook l = keyed(*m, lookOf(*m), time);
        const Ride d = rideNow(p, m->bind, time);
        if (d.flat()) continue;
        const Spot by = d.shift({l.middle.x * c.w, l.middle.y * c.h}, {c.dots(dx), c.dots(dy)});
        const double x = by.x / c.w, y = by.y / c.h;
        if (l.corners) { MaskLook n = l; for (Spot &s : *n.corners) s = {s.x + x, s.y + y}; placeMask(p, id, "corners", maskValue(n, "corners"), time, record); }
        else placeMask(p, id, "place", {{l.middle.x + x, l.middle.y + y}, {}}, time, record);
        any = true;
    }
    return any;
}

void shiftHints(Mask &m, std::int64_t by) {
    if (!by || m.fill["hints"].isNull()) return;
    MaskLook l = lookOf(m);
    if (l.hints) l.hints->at -= by;
    setLook(m, l);
}
void shareHints(Project &p, const Id &left, const Id &right) {
    const auto a = p.get<Mask>(left), b = p.get<Mask>(right);
    if (!a || !b || a->fill["hints"].isNull()) return;
    const MaskLook l = lookOf(*a);
    Mask m = l.hints && a->start + l.hints->at < a->end ? *b : *a;
    MaskLook x = lookOf(m);
    x.hints.reset();
    setLook(m, x);
    p.put(std::move(m));
}

Mask reframed(Mask m, const Canvas &from, const Canvas &to) {
    const double s = to.least() / from.least();
    const auto x = [&](double v) { return .5 + (v - .5) * from.w * s / to.w; };
    const auto y = [&](double v) { return .5 + (v - .5) * from.h * s / to.h; };
    const double kx = from.w * s / to.w, ky = from.h * s / to.h;
    MaskLook l = lookOf(m);
    l.middle = {x(l.middle.x), y(l.middle.y)};
    l.size = {l.size.x * kx, l.size.y * ky};
    if (l.corners) for (Spot &c : *l.corners) c = {x(c.x), y(c.y)};
    if (l.hints) { for (Spot *e : {&l.hints->from, &l.hints->to}) *e = {x(e->x), y(e->y)}; for (HintDot &d : l.hints->dots) { d.x = x(d.x); d.y = y(d.y); } }
    setLook(m, l);
    for (const char *n : {"place", "size", "corners"}) if (const Row *r = m.keys.find(n)) {
        Row row = *r;
        for (AnimKey &k : row.keys) for (std::size_t i = 0; i < k.value.n.size(); ++i) { double &v = k.value.n[i]; v = std::string(n) == "size" ? v * (i ? ky : kx) : i % 2 ? y(v) : x(v); }
        m.keys.set(n, std::move(row));
    }
    return m;
}

}  // namespace core
