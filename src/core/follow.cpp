#include "follow.h"
#include "formline.h"
#include "keyrules.h"
#include "erasing.h"
#include "placing.h"
#include "sequence.h"
#include "files.h"
#include <algorithm>
#include <cmath>

namespace core {
namespace {
constexpr double kNear = .015, kAround = .03;              // щелчок по точке; запас рамки вокруг «это он»
constexpr std::int64_t kStart = kFlicks / 25;              // 40 мс
bool open(const Project &p, const Mask &m) { const auto t = p.get<Track>(m.track); return t && !t->locked; }
std::pair<Spot, Spot> around(const std::vector<Spot> &v) {
    Spot a{1e9, 1e9}, b{-1e9, -1e9};
    for (const Spot &s : v) { a = {std::min(a.x, s.x), std::min(a.y, s.y)}; b = {std::max(b.x, s.x), std::max(b.y, s.y)}; }
    return {a, b};
}
Spot inside(const Spot &s) { return {std::clamp(s.x, 0., 1.), std::clamp(s.y, 0., 1.)}; }
// Где маску видно на этом кадре, доли кадра
std::pair<Spot, Spot> seen(const Project &p, const Mask &m, std::int64_t time) {
    const double w = p.settings()->width, h = p.settings()->height;
    std::vector<Spot> v;
    for (const Spot &s : carried(maskBox(m, lookOf(m), time, w, h), rideNow(p, m.bind, time)).at) v.push_back({s.x / w, s.y / h});
    const auto [a, b] = around(v);
    return {inside(a), inside(b)};
}
// Прямоугольник и овал — тоже ломаной: рядом с найденным контуром форма у всех ключей одного вида
void asLine(MaskLook &l) {
    if (l.form == MaskForm::Rect) l.points = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    if (l.form == MaskForm::Oval) { l.points.clear(); for (int i = 0; i < 72; ++i) { const double a = 2 * 3.14159265358979323846 * i / 72; l.points.push_back({.5 + std::cos(a) / 2, .5 + std::sin(a) / 2}); } }
    l.form = MaskForm::Poly;
}
// Контур с экрана → своя рамка маски на этом кадре
void takeLine(const Project &p, const Mask &m, MaskLook &l, const std::vector<Spot> &line, std::int64_t time) {
    const double w = p.settings()->width, h = p.settings()->height;
    const auto [a, b] = around(line);
    const Spot size{std::max(.01, b.x - a.x), std::max(.01, b.y - a.y)}, middle{(a.x + b.x) / 2, (a.y + b.y) / 2};
    l.form = MaskForm::Poly;
    l.points.clear();
    for (const Spot &s : line) l.points.push_back({std::clamp((s.x - middle.x) / size.x + .5, 0., 1.), std::clamp((s.y - middle.y) / size.y + .5, 0., 1.)});
    const Ride d = rideNow(p, m.bind, time);
    const double grown = d.flat() ? 1 : d.size;
    const Spot own = d.flat() ? Spot{middle.x * w, middle.y * h} : d.back({middle.x * w, middle.y * h});
    l.middle = {own.x / w, own.y / h};
    l.size = {size.x / grown, size.y / grown};
    l.turn = d.turn ? -d.turn : 0;
}
void levelled(Project &p, const Id &id) {                  // углы по отдельности с формой не живут; сетка остаётся
    const Mesh mesh = lookOf(*p.get<Mask>(id)).mesh;
    straighten(p, id);
    changeMask(p, id, [&](MaskLook &l) { l.mesh = mesh; });
}
}  // namespace

bool hintsHere(const Project &p, const Mask &m, const Hints &h, std::int64_t time) { return std::llabs(m.start + h.at - time) <= Grid(p).time(1) / 2; }

void putHint(Project &p, const Id &mask, std::int64_t time, double x, double y, bool yes) {
    const auto m = p.get<Mask>(mask);
    if (!m) return;
    time = Grid(p).snap(time);
    changeMask(p, mask, [&](MaskLook &l) {
        if (!l.hints || !hintsHere(p, *m, *l.hints, time)) {
            const auto [a, b] = seen(p, *m, time);
            l.hints = Hints{time - m->start, a, b, {}};
        }
        auto &v = l.hints->dots;
        const auto was = std::find_if(v.begin(), v.end(), [&](const HintDot &d) { return std::abs(d.x - x) < kNear && std::abs(d.y - y) < kNear * 16 / 9; });
        if (was != v.end()) v.erase(was); else v.push_back({x, y, yes});
        if (v.empty()) l.hints.reset();
    });
}
void dropHints(Project &p, const Id &mask) { changeMask(p, mask, [](MaskLook &l) { l.hints.reset(); }); }

std::optional<FollowStart> followStart(const Project &p, const Id &mask, std::int64_t time) {
    const auto m = p.get<Mask>(mask);
    if (!m) return {};
    FollowStart r;
    std::tie(r.from, r.to) = seen(p, *m, time);
    if (const MaskLook l = lookOf(*m); l.hints && hintsHere(p, *m, *l.hints, time)) {
        r = {l.hints->from, l.hints->to, l.hints->dots};
        for (const HintDot &d : r.dots) if (d.yes) {
            r.from = inside({std::min(r.from.x, d.x - kAround), std::min(r.from.y, d.y - kAround)});
            r.to = inside({std::max(r.to.x, d.x + kAround), std::max(r.to.y, d.y + kAround)});
        }
    }
    if (r.to.x - r.from.x < .002 || r.to.y - r.from.y < .002) return {};
    return r;
}

std::shared_ptr<const Clip> clipUnder(const Project &p, std::int64_t time, double order, Spot from, Spot to, const std::function<double(const Id &media)> &shape) {
    const auto s = p.settings();
    const double w = s->width, h = s->height;
    const std::vector<Spot> want{{from.x * w, from.y * h}, {to.x * w, from.y * h}, {to.x * w, to.y * h}, {from.x * w, to.y * h}};
    std::shared_ptr<const Clip> best;
    double top = 1e300;
    for (const Layer &l : layersAt(p, time)) {
        const auto t = p.get<Track>(l.clip->track);
        if (!t || t->type != int(TrackType::Video) || t->order <= order || t->order >= top) continue;
        const double k = shape(l.clip->media);
        if (!(k > 0)) continue;
        const FrameBox b = carried(frameBox(*s, placementAt(*l.clip, time), k), rideNow(p, l.clip->bind, time));
        const std::vector<Spot> has{{b.x[0], b.y[0]}, {b.x[1], b.y[1]}, {b.x[2], b.y[2]}, {b.x[3], b.y[3]}};
        // Есть прямая, по разные стороны которой они лежат, — не задевают
        bool apart = false;
        for (const auto *v : {&want, &has}) for (std::size_t i = 0; i < 4 && !apart; ++i) {
            const Spot &a = (*v)[i], &c = (*v)[(i + 1) % 4];
            const Spot n{c.y - a.y, a.x - c.x};
            if (std::hypot(n.x, n.y) < 1e-9) continue;
            const auto range = [&](const std::vector<Spot> &u) { double lo = 1e300, hi = -1e300; for (const Spot &q : u) { const double d = q.x * n.x + q.y * n.y; lo = std::min(lo, d); hi = std::max(hi, d); } return std::pair(lo, hi); };
            const auto [a0, a1] = range(want);
            const auto [b0, b1] = range(has);
            apart = a1 < b0 || b1 < a0;
        }
        if (!apart) { best = l.clip; top = t->order; }
    }
    return best;
}

FollowWay followWay(const Project &p, const Mask &m, const Clip &under, std::int64_t time, bool back) {
    const Grid g(p);
    const std::int64_t a = std::max(m.start, under.start), b = std::min(m.end, under.start + under.length), here = g.frame(time);
    if (back) return {here, std::min(here, g.nearest(a))};
    return {here, std::max(here, g.nearest(b) - 1)};
}

Project followStage(const Project &p, double order, int most) {
    Project r = videoUnder(p, order);
    ProjectSettings s = *p.settings();
    const double k = double(most) / std::max(s.width, s.height);
    s.width = std::max(2, int(std::lround(s.width * k)));
    s.height = std::max(2, int(std::lround(s.height * k)));
    r.put(std::move(s));
    return r;
}

int putForms(Project &p, const Id &mask, const std::vector<FormAt> &found, std::int64_t begin) {
    const auto was = p.get<Mask>(mask);
    if (!was || !open(p, *was)) return 0;
    const Grid g(p);
    std::map<std::int64_t, const FormAt *> all;            // время от начала маски → контур
    for (const FormAt &f : found) if (const std::int64_t t = g.time(f.frame); f.line.size() >= 3 && t >= was->start && t <= was->end) all[t - was->start] = &f;
    if (all.empty()) return 0;
    if (lookOf(*was).corners) levelled(p, mask);
    Mask m = *p.get<Mask>(mask);
    MaskLook old = lookOf(m);
    asLine(old);
    const std::int64_t half = g.time(1) / 2, first = all.begin()->first, last = all.rbegin()->first;
    std::vector<std::int64_t> rest;                        // прежние ключи, которых проход не коснулся
    for (const std::int64_t at : m.keys.frames()) if (at < first - half || at > last + half) rest.push_back(at);
    if (m.keys.empty() && g.time(begin) - m.start > kStart && first > half) rest.push_back(0);
    std::vector<std::pair<std::int64_t, MaskLook>> now;
    bool turned = m.keys.find("turn") || (old.turn != 0 && !rest.empty());
    for (const auto &[at, f] : all) {
        MaskLook l = old;
        takeLine(p, m, l, f->line, m.start + at);
        turned = turned || l.turn != 0;
        now.push_back({at, std::move(l)});
    }
    for (const char *n : {"place", "size", "turn", "form"}) {
        const std::string name = n;
        if (name == "turn" && !turned) continue;
        Row to;
        to.blend = name == "form" ? Blend::Step : Blend::Number;
        if (const Row *r = m.keys.find(name)) { for (const AnimKey &k : r->keys) if (k.at < first - half || k.at > last + half) to.keys.push_back(k); }
        else for (const std::int64_t at : rest) { AnimKey k; k.at = at; k.value = maskValue(old, name); to.keys.push_back(std::move(k)); }
        for (const auto &[at, l] : now) { AnimKey k; k.at = at; k.value = maskValue(l, name); to.keys.push_back(std::move(k)); }
        std::sort(to.keys.begin(), to.keys.end(), [](const AnimKey &a, const AnimKey &b) { return a.at < b.at; });
        m.keys.set(name, std::move(to));
    }
    MaskLook base = now.front().second;
    base.hints = old.hints;
    base.tracked = true;
    setLook(m, base);
    p.put(std::move(m));
    return int(all.size());
}

bool putForm(Project &p, const Id &mask, const FormAt &found) {
    const auto was = p.get<Mask>(mask);
    if (!was || !open(p, *was) || found.line.size() < 3) return false;
    if (!was->keys.empty()) return putForms(p, mask, {found}, found.frame) > 0;
    if (lookOf(*was).corners) levelled(p, mask);
    Mask m = *p.get<Mask>(mask);
    MaskLook l = lookOf(m);
    takeLine(p, m, l, found.line, Grid(p).time(found.frame));
    setLook(m, l);
    p.put(std::move(m));
    return true;
}

std::string followCode(const Project &p, const Id &mask) {
    const auto m = p.get<Mask>(mask);
    if (!m) return {};
    std::string s;
    std::set<Id> met;
    const auto add = [&](const Mask &x) { s += x.id.text() + ' ' + std::to_string(x.start) + ' ' + std::to_string(x.end) + x.shape.dump() + x.keys.json().dump() + x.bind.dump(); };
    // Размер кадра мог смениться вместе с проектом: места масок пересчитаны, найденное — нет
    const auto z = p.settings();
    s += std::to_string(z->width) + 'x' + std::to_string(z->height) + ' ' + std::to_string(z->fpsNum) + '/' + std::to_string(z->fpsDen);
    for (std::shared_ptr<const Mask> x = m; x && met.insert(x->id).second;) { add(*x); const Id next = bindFrom(x->bind).mask; x = next ? p.get<Mask>(next) : nullptr; }
    p.each<Clip>([&](const Clip &c) {
        const auto t = p.get<Track>(c.track);
        if (t && t->type == int(TrackType::Video) && t->visible && c.start < m->end && c.start + c.length > m->start) s += c.json().dump() + std::to_string(t->order);
    });
    return quickHash(s);
}

}  // namespace core
