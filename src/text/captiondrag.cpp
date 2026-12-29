#include "captiondrag.h"
#include <algorithm>
#include <cmath>

namespace letters {
using namespace core;
namespace {
constexpr double kPi = 3.14159265358979323846, kCatch = 14, kNarrow = 30, kLow = 20;
Point turned_(const Point &p, double cx, double cy, double angle) {
    const double a = angle * kPi / 180, co = std::cos(a), si = std::sin(a);
    return {cx + (p.x - cx) * co - (p.y - cy) * si, cy + (p.x - cx) * si + (p.y - cy) * co};
}
FrameBox boxOf(const Laid &l, const CueStyle &s, double pad) {
    return Form(l, s).straight(pad);
}
Point middle(const FrameBox &b, int side) { const int k = (side + 1) % 4; return {(b.x[side] + b.x[k]) / 2, (b.y[side] + b.y[k]) / 2}; }
// Сдвиг в точках кадра: у каждого края отступ считается в свою сторону
void move(CueStyle &s, double dx, double dy, double unit) {
    s.side = std::clamp(s.side + dx / unit, -6000., 6000.);
    s.offset = std::clamp(s.offset + (s.edge == CueStyle::Top ? dy : -dy) / unit, -2000., 4000.);
}
bool sameLook(const Project &p, const Cue &a, const Cue &b) { return levelOf(p, a) == levelOf(p, b) && (levelOf(p, a) == Level::All || a.speaker == b.speaker); }
}  // namespace

FrameBox captionBox(const Shown &s, int w, int h, Fonts &fonts, double pad) {
    const Ride d = s.ride.value_or(Ride());
    return carried(Form(lay(s.text, s.style, w, h, fonts), s.style).box(d.flat() ? 0 : pad / d.size), d);
}

CaptionHit captionHit(const FrameBox &b, double w, double h, double x, double y, double reach, double far_, const FrameBox *sides) {
    double tx, ty;
    turnGrip(b, w, h, far_, tx, ty);
    const auto close = [&](double px, double py) { return std::max(std::abs(x - px), std::abs(y - py)); };
    if (close(tx, ty) <= reach) return {CaptionHit::Turn, -1};
    int best = -1;
    double least = reach;
    for (int i = 0; i < 4; ++i) if (const double d = close(b.x[i], b.y[i]); d <= least) { least = d; best = i; }
    if (best >= 0) return {CaptionHit::Corner, best};
    least = reach * .6;
    bool in = true;
    for (int i = 0; i < 4; ++i) {
        const FrameBox &s = sides ? *sides : b;
        const int k = (i + 1) % 4;
        const double ex = s.x[k] - s.x[i], ey = s.y[k] - s.y[i], n = std::max(1e-6, std::hypot(ex, ey));
        const double along = ((x - s.x[i]) * ex + (y - s.y[i]) * ey) / n, off = (ex * (y - s.y[i]) - ey * (x - s.x[i])) / n;
        in = in && off >= 0;
        if (along >= 0 && along <= n && std::abs(off) <= least) { least = std::abs(off); best = i; }
    }
    if (best >= 0) return {CaptionHit::Side, best};
    if (in) return {CaptionHit::Body, -1};
    if (far_ <= 0) return {CaptionHit::None, -1};          // ручки поворота нет — нет и полосы к ней
    // Полоса от верха рамки до ручки поворота — тоже надпись: рамка не гаснет, пока мышь идёт к ручке
    const Point m = middle(b, 0);
    const double ex = tx - m.x, ey = ty - m.y, n = std::max(1e-6, std::hypot(ex, ey)), along = ((x - m.x) * ex + (y - m.y) * ey) / n, off = std::abs((ex * (y - m.y) - ey * (x - m.x)) / n);
    return {along >= 0 && along <= n && off <= reach ? CaptionHit::Body : CaptionHit::None, -1};
}

namespace {
Project straightened(Project p, const Id &cue, const CaptionHit &hit, Fonts &fonts) { if (hit.what == CaptionHit::Pin || hit.what == CaptionHit::Leaf) unbend(p, cue, fonts); return p; }
}  // namespace
CaptionDrag::CaptionDrag(const Project &from, const Picked &picked, const Id &cue, const CaptionHit &hit, bool shift, double x, double y, std::int64_t time, std::shared_ptr<Fonts> fonts, bool record, const std::optional<Ride> &ride)
    : m_base(straightened(from, cue, hit, *fonts)), m_hit(hit), m_shift(shift), m_x(x), m_y(y), m_at{time, record && (hit.what != CaptionHit::Side || shift), hit.what == CaptionHit::Side && !shift}, m_fonts(std::move(fonts)), m_w(from.settings()->width), m_h(from.settings()->height), m_now(from) {
    const Project &p = m_base;
    const auto all = shownAt(p, cuesAt(p, time), time, *m_fonts);
    int mine = 0;
    for (const Shown &s : all) mine += picked.contains(s.cue->id) || s.cue->id == cue;
    // Стороны и Shift + угол — только взятая
    const bool lone = mine < 2 || hit.shape() || hit.what == CaptionHit::Side || (hit.what == CaptionHit::Corner && shift);
    for (const Shown &s : all) {
        const auto t = p.get<Track>(s.cue->track);
        const bool grabbed = s.cue->id == cue;
        if (!t || t->locked || (!grabbed && (lone || !picked.contains(s.cue->id)))) continue;
        One o{s, lay(s.text, s.style, m_w, m_h, *m_fonts), lone && mine < 2 && !hit.shape() ? levelOf(p, *s.cue) : Level::Cue};       // форма листа — всегда своя, не общая
        // Стояла вместе с другими на том же виде — дальше двигается одна
        if (grabbed && o.level != Level::Cue && !toKeys(p, *s.cue, "place", m_at)) for (const Shown &z : all) if (!(z.cue->id == cue) && sameLook(p, *z.cue, *s.cue)) { o.level = Level::Cue; m_parted = true; }
        if (grabbed && ride) o.shown.ride = ride;
        if (o.laid.empty() || (o.shown.ride && o.shown.ride->flat())) continue;
        m_all.insert(grabbed ? m_all.begin() : m_all.end(), std::move(o));
    }
    if (!m_all.empty() && !(m_all[0].shown.cue->id == cue)) m_all.clear();         // взятую не потянуть
}

CueStyle reshaped(const Form &f, const Frame &flat, CueStyle s, const CaptionHit &hit, const FormPull &w, double unit) {
    switch (hit.what) {
    case CaptionHit::Lean: {
        const Spot a = f.plain(w.from.x, w.from.y), b = f.plain(w.to.x, w.to.y);
        const double by[]{(b.x - a.x) / unit, (b.y - a.y) / unit};
        const auto was = cornersOf(s.corners);
        const std::size_t i = std::size_t(hit.corner);
        const auto put = [&](double k) {
            auto c = was;
            if (!w.even) { c[i].x += by[0] * k; c[i].y += by[1] * k; }
            else if (std::abs(by[0]) >= std::abs(by[1])) { c[i].x += by[0] * k; c[i ^ 1].x -= by[0] * k; }       // сосед по верхней или нижней стороне — навстречу
            else { c[i].y += by[1] * k; c[3 - i].y -= by[1] * k; }
            return cornersJson(c);
        };
        const auto good = [&](const Json &c) { Plane q; return c.isNull() || perspective(flat, c, unit, q); };
        Json to_ = put(1);
        if (!good(to_)) {                          // лист не выворачивается: угол доходит до края и стоит
            double lo = 0, hi = 1;
            for (int n = 0; n < 24; ++n) { const double k = (lo + hi) / 2; (good(put(k)) ? lo : hi) = k; }
            to_ = lo > 0 ? put(lo * .98) : s.corners;
        }
        s.corners = to_;
        break;
    }
    case CaptionHit::Pin: case CaptionHit::Leaf: {
        const Spot a = f.under(w.from.x, w.from.y), b = f.under(w.to.x, w.to.y), by{b.x - a.x, b.y - a.y};
        Mesh m = f.mesh();
        if (hit.what == CaptionHit::Leaf) m.pull(hit.u, hit.v, by);
        else if (hit.corner < int(m.off.size())) for (const int i : m.moved(hit.corner)) { m.off[std::size_t(i)].x += by.x; m.off[std::size_t(i)].y += by.y; }
        s.mesh = m.json();
        break;
    }
    default: break;
    }
    return s;
}

CueStyle CaptionDrag::turned(const One &o, const Spot &from_, const Where &w, bool grabbed) {
    CueStyle s = o.shown.style;
    const double unit = o.laid.scale;
    const FrameBox box = boxOf(o.laid, s, 0), first = boxOf(m_all.front().laid, m_all.front().shown.style, 0);
    double dx = w.x - from_.x, dy = w.y - from_.y;
    // Мышь и нажатие — в осях надписи
    const auto local = [&](double x, double y) { const Point q = turned_({x, y}, box.cx, box.cy, -s.turn); return Point{q.x - box.cx, q.y - box.cy}; };
    const Point from = local(from_.x, from_.y), to = local(w.x, w.y);
    // Поменяли размер — это место рамки остаётся, где было
    const auto hold = [&](const Point &was, int side) {
        const Point now = middle(boxOf(lay(o.shown.text, s, m_w, m_h, *m_fonts), s, 0), side);
        move(s, was.x - now.x, was.y - now.y, unit);
    };
    switch (m_hit.what) {
    case CaptionHit::Body: {
        if (w.straight) (std::abs(dx) >= std::abs(dy) ? dy : dx) = 0;
        if (grabbed && w.magnet && (dx || dy)) {
            CueStyle t = s;
            move(t, dx, dy, unit);
            const double middle_ = s.edge == CueStyle::Center ? 0 : (m_h - (o.laid.frame.bottom - o.laid.frame.top)) / 2 / unit;
            const bool sideways = !w.straight || dx, updown = !w.straight || dy;
            if (sideways && std::abs(t.side) <= kCatch) { dx = -s.side * unit; m_lineX = m_w / 2.; }
            if (updown && std::abs(t.offset - middle_) <= kCatch) { dy = (s.edge == CueStyle::Top ? middle_ - s.offset : s.offset - middle_) * unit; m_lineY = m_h / 2.; }
        }
        move(s, dx, dy, unit);
        break;
    }
    case CaptionHit::Corner: {
        if (!m_shift) {
            const Form taken(m_all.front().laid, m_all.front().shown.style);
            const FrameBox mid = taken.bent() ? taken.box() : first;
            const double was = std::hypot(from_.x - mid.cx, from_.y - mid.cy), k = was > 1 ? std::hypot(w.x - mid.cx, w.y - mid.cy) / was : 1;
            CueStyle n = s;
            n.size = std::clamp(s.size * k, .1, 2000.);
            const double real = n.size / s.size;   // своя рамка растёт вместе с буквами: переносы те же
            n.frameWide = s.frameWide * real;
            n.frameHigh = s.frameHigh * real;
            const CueStyle d = dressed(s, n);
            s = n;
            s.corners = d.corners;
            if (const Form was_(o.laid, o.shown.style); was_.bent()) {       // изогнутая растёт от середины своей рамки
                const FrameBox a = was_.box(), b = Form(lay(o.shown.text, s, m_w, m_h, *m_fonts), s).box();
                move(s, a.cx - b.cx, a.cy - b.cy, unit);
            }
            break;
        }
        // От середины противоположной стороны: вбок — в обе стороны, вверх — от низа, вниз — от верха
        const bool low = m_hit.corner >= 2;
        const double base = low ? -box.h / 2 : box.h / 2, wasX = std::abs(from.x), wasY = std::abs(from.y - base);
        const Point keep = middle(box, low ? 0 : 2);
        if (wasX > 1) s.wide = std::clamp(s.wide * std::abs(to.x) / wasX, 5., 1000.);
        if (wasY > 1) s.high = std::clamp(s.high * std::abs(to.y - base) / wasY, 5., 1000.);
        hold(keep, low ? 0 : 2);
        break;
    }
    case CaptionHit::Side: {
        const bool sideways = m_hit.corner % 2;
        const double by = m_hit.corner == 1 ? to.x - from.x : m_hit.corner == 3 ? from.x - to.x : m_hit.corner == 2 ? to.y - from.y : from.y - to.y;
        const Point keep = middle(box, (m_hit.corner + 2) % 4);
        const double was = sideways ? box.w : box.h, k = std::max(.05, (sideways ? s.wide : s.high) / 100);
        if (m_shift) { double &v = sideways ? s.wide : s.high; v = std::clamp(v * std::max(.01, was + by) / std::max(1., was), 5., 1000.); }
        else if (by != 0) (sideways ? s.frameWide : s.frameHigh) = std::max((sideways ? kNarrow : kLow) * unit * k, was + by) / k / unit;
        hold(keep, (m_hit.corner + 2) % 4);
        break;
    }
    case CaptionHit::Turn: {
        // Все крутятся на столько же, на сколько взятая
        const CueStyle &f = m_all.front().shown.style;
        const double by = (std::atan2(w.y - first.cy, w.x - first.cx) - std::atan2(from_.y - first.cy, from_.x - first.cx)) * 180 / kPi;
        double v = std::fmod(std::fmod(f.turn + by + 180, 360) + 360, 360) - 180;
        if (w.straight) v = std::nearbyint(v / 15) * 15;
        else if (std::abs(v) < 3) v = 0;
        s.turn = grabbed ? v : std::fmod(std::fmod(s.turn + v - f.turn + 180, 360) + 360, 360) - 180;
        break;
    }
    case CaptionHit::Lean: case CaptionHit::Pin: case CaptionHit::Leaf:
        s = reshaped(Form(o.laid, s), {o.laid.frame.left, o.laid.frame.top, o.laid.frame.right, o.laid.frame.bottom}, s, m_hit, {from_, {w.x, w.y}, w.even}, unit);
        break;
    default: break;
    }
    return s;
}

const Project &CaptionDrag::to(const Where &w) {
    m_now = m_base;
    m_lineX.reset();
    m_lineY.reset();
    if (m_all.empty()) return m_now;
    // Тянут там, где надпись видно; у едущей за маской всё считается в её собственных координатах
    const Ride ride = m_all[0].shown.ride.value_or(Ride());
    const Spot from = ride.back({m_x, m_y});
    const bool body = m_hit.what == CaptionHit::Body;
    Where at = w;
    Spot by{w.x - m_x, w.y - m_y};
    if (!ride.still()) {
        if (body && w.straight) (std::abs(by.x) >= std::abs(by.y) ? by.y : by.x) = 0;
        const Spot k = ride.shift(from, by), to = body ? Spot{from.x + k.x, from.y + k.y} : ride.back({w.x, w.y});
        at = {to.x, to.y, w.straight && !body, false, w.even};      // магнита нет: своя середина — не та, что видна
    }
    for (std::size_t i = 0; i < m_all.size(); ++i) {
        const One &o = m_all[i];
        if (i && body) {                                       // остальные едут на экране ровно на столько же
            const FrameBox b = boxOf(o.laid, o.shown.style, 0);
            const Spot k = o.shown.ride.value_or(Ride()).shift({b.cx, b.cy}, by);
            at = {from.x + k.x, from.y + k.y, false, false, false};
        }
        const CueStyle s = turned(o, from, at, !i);
        if (!i && body && ride.still()) {                      // вместе с прилипанием взятой
            const CueStyle &was = m_all[0].shown.style;
            const double k = m_all[0].laid.scale;
            by = {(s.side - was.side) * k, (s.edge == CueStyle::Top ? s.offset - was.offset : was.offset - s.offset) * k};
        }
        restyleAt(m_now, m_all[i].level, {m_all[i].shown.cue->id}, m_at, [&](CueStyle &x) { x = s; });
    }
    return m_now;
}

const Project &CaptionDrag::by(double dx, double dy) {
    if (m_all.empty()) return m_now;
    const FrameBox b = boxOf(m_all[0].laid, m_all[0].shown.style, 0);
    const Spot at = m_all[0].shown.ride.value_or(Ride()).plane(b.cx, b.cy);
    m_x = at.x;
    m_y = at.y;
    return to({at.x + dx, at.y + dy, false, false});
}

bool nudge(Project &p, const Picked &picked, const Id &cue, std::int64_t time, double dx, double dy, std::shared_ptr<Fonts> fonts, bool record) {
    CaptionDrag d(p, picked, cue, {CaptionHit::Body, -1}, false, 0, 0, time, std::move(fonts), record);
    const double k = std::min(p.settings()->width, p.settings()->height) / 1080.;
    const Project now = d.by(dx * k, dy * k);
    if (same(p, now)) return false;
    p = now;
    return true;
}

bool putAt(Project &p, Level level, const Picked &cues, CueStyle::Edge e, const KeyPlace &at, Fonts &fonts) {
    const int w = p.settings()->width, h = p.settings()->height;
    bool any = false, keyed = false;
    for (const Id &id : cues) {
        const auto c = p.get<Cue>(id);
        const auto t = c ? p.get<Track>(c->track) : nullptr;
        if (!t || t->locked || !toKeys(p, *c, "place", at)) { if (level == Level::Cue && t) any = restyle(p, level, {id}, [e](CueStyle &s) { placeAt(s, e); }) || any; continue; }
        keyed = true;
        CueStyle s = styleAt(p, *c, at.time), to = s;
        placeAt(to, e);
        const Laid was = lay({c->text, wordsFrom(c->words, c->text.size())}, s, w, h, fonts), now = lay({c->text, wordsFrom(c->words, c->text.size())}, to, w, h, fonts);
        if (was.empty()) continue;
        move(s, now.frame.left - was.frame.left, now.frame.top - was.frame.top, was.scale);
        any = restyleAt(p, Level::Cue, {id}, at, [&](CueStyle &x) { x.side = s.side; x.offset = s.offset; }) || any;
    }
    if (level != Level::Cue && !keyed) any = restyle(p, level, cues, [e](CueStyle &s) { placeAt(s, e); });
    return any;
}

bool resetSide(Project &p, const Id &cue, bool sideways) {
    const auto c = p.get<Cue>(cue);
    if (!c) return false;
    const CueStyle s = styleOf(p, *c);
    if ((sideways ? s.frameWide : s.frameHigh) <= 0) return false;
    return restyle(p, levelOf(p, *c), {cue}, [&](CueStyle &x) { (sideways ? x.frameWide : x.frameHigh) = 0; });
}

}  // namespace letters
