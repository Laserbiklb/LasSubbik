#include "drawing.h"
#include "lead.h"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace core {
namespace {
double rounded(double v, int digits) { const double k = std::pow(10., digits); return std::round(v * k) / k; }
Dot rounded(const Dot &d) { return {rounded(d.x, 5), rounded(d.y, 5), rounded(d.press, 3)}; }
int freshMark(const Strokes &s) { int m = 0; for (const Stroke &x : s) m = std::max(m, x.mark); return m + 1; }
}  // namespace

double inkWidth(double width, double press, double least) { return std::max(.6, width * least / 1080 * (.25 + .75 * press)); }

Stroke strokeOf(const PenStyle &s, const Dot &first) {
    Stroke r;
    r.color = s.color;
    r.width = s.width;
    r.dots = {rounded(first)};
    return r;
}

bool addDot(Stroke &s, Dot d) {
    d = rounded(d);
    if (!s.dots.empty() && std::abs(d.x - s.dots.back().x) + std::abs(d.y - s.dots.back().y) <= .0008) return false;
    s.dots.push_back(d);
    return true;
}

Strokes figure(Pen pen, const Dot &from, const Dot &to, bool even, const PenStyle &s, const Canvas &c) {
    if (pen == Pen::Free || std::abs(to.x - from.x) + std::abs(to.y - from.y) <= .008) return {};
    const double a = c.aspect();
    double dx = (to.x - from.x) * a, dy = to.y - from.y;       // в долях высоты: круг должен быть кругом
    if (even && (pen == Pen::Rect || pen == Pen::Oval)) {
        const double side = std::max(std::abs(dx), std::abs(dy));
        dx = dx < 0 ? -side : side;
        dy = dy < 0 ? -side : side;
    } else if (even) {
        const double turn = std::round(std::atan2(dy, dx) / (std::numbers::pi / 4)) * std::numbers::pi / 4, length = std::hypot(dx, dy);
        dx = std::cos(turn) * length;
        dy = std::sin(turn) * length;
    }
    const auto at = [&](double x, double y) { return rounded(Dot{from.x + x / a, from.y + y, 1}); };
    Stroke r;
    r.color = s.color;
    r.width = s.width;
    switch (pen) {
    case Pen::Rect:
        r.fill = s.fill;
        r.sharp = true;
        r.dots = {at(0, 0), at(dx, 0), at(dx, dy), at(0, dy), at(0, 0)};
        return {r};
    case Pen::Oval:
        r.fill = s.fill;
        for (int i = 0; i <= 72; ++i) { const double t = 2 * std::numbers::pi * (i % 72) / 72; r.dots.push_back(at(dx / 2 + std::cos(t) * dx / 2, dy / 2 + std::sin(t) * dy / 2)); }
        return {r};
    default: break;
    }
    r.dots = {at(0, 0), at(dx, dy)};
    const double length = std::hypot(dx, dy) * c.h * 1080 / c.least();     // единицы
    if (pen == Pen::Line || length < .108) return {r};
    const double wing = std::min(.45 * length, std::max(32.4, s.width * 4.5)), turn = std::atan2(dy, dx), open = 28 * std::numbers::pi / 180, w = c.high(wing);
    Stroke head = r;
    const auto side = [&](double by) { return at(dx - std::cos(turn + by) * w, dy - std::sin(turn + by) * w); };
    head.dots = {side(open), at(dx, dy), side(-open)};
    r.mark = head.mark = 1;
    return {r, head};
}

double eraserRadius(double penWidth) { return std::max(10., penWidth * 1.5); }

bool erase(Strokes &all, double x, double y, double radius, const Canvas &c) {
    Strokes out;
    bool touched = false;
    const double a = c.aspect(), r = c.high(radius), step = std::max(r / 2, c.high(2.16));
    int mark = freshMark(all);
    for (Stroke &s : all) {
        const double reach = r + c.high(s.width) / 2;
        const auto inside = [&](const Dot &d) { return std::pow((d.x - x) * a, 2) + std::pow(d.y - y, 2) <= reach * reach; };
        const auto [left, right] = std::minmax_element(s.dots.begin(), s.dots.end(), [](const Dot &p, const Dot &q) { return p.x < q.x; });
        const auto [top, bottom] = std::minmax_element(s.dots.begin(), s.dots.end(), [](const Dot &p, const Dot &q) { return p.y < q.y; });
        if (s.dots.empty() || right->x < x - reach / a || left->x > x + reach / a || bottom->y < y - reach || top->y > y + reach) { out.push_back(std::move(s)); continue; }
        // Длинный отрезок дробится, иначе ластик снёс бы его целиком
        std::vector<Dot> dense{s.dots[0]};
        for (std::size_t i = 1; i < s.dots.size(); ++i) {
            const Dot &p = s.dots[i - 1], &q = s.dots[i];
            const int n = int(std::min(20000., std::hypot((q.x - p.x) * a, q.y - p.y) / step));
            for (int k = 1; k <= n; ++k) { const double t = double(k) / (n + 1); dense.push_back({p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t, p.press + (q.press - p.press) * t}); }
            dense.push_back(q);
        }
        if (std::none_of(dense.begin(), dense.end(), inside)) { out.push_back(std::move(s)); continue; }
        touched = true;
        Stroke piece = s;
        piece.fill = false;                        // от разорванной фигуры остаётся контур
        if (!piece.mark) piece.mark = mark++;      // куски — один слой: их пересечения не темнеют
        piece.dots.clear();
        const auto close = [&] { if (piece.dots.size() >= 2) out.push_back(piece); piece.dots.clear(); };
        for (const Dot &d : dense) if (inside(d)) close(); else piece.dots.push_back(rounded(d));
        close();
    }
    all = std::move(out);
    return touched;
}

InkBox inkBox(const Strokes &s, const Canvas &c) {
    InkBox b{1e300, 1e300, -1e300, -1e300};
    double most = 0;
    for (const Stroke &x : s) {
        most = std::max(most, x.width);
        for (const Dot &d : x.dots) b = {std::min(b.left, d.x * c.w), std::min(b.top, d.y * c.h), std::max(b.right, d.x * c.w), std::max(b.bottom, d.y * c.h)};
    }
    if (b.left > b.right) return {};
    const double pad = c.dots(most) / 2 + 2;
    return {b.left - pad, b.top - pad, b.right + pad, b.bottom + pad};
}

void shift(Strokes &s, double dx, double dy) { for (Stroke &x : s) for (Dot &d : x.dots) { d.x += dx; d.y += dy; } }
void grow(Strokes &s, double x, double y, double k) {
    for (Stroke &z : s) {
        z.width = rounded(std::max(.5, z.width * k), 2);
        for (Dot &d : z.dots) { d.x = x + (d.x - x) * k; d.y = y + (d.y - y) * k; }
    }
}
void settle(Strokes &s) { for (Stroke &x : s) for (Dot &d : x.dots) d = rounded(d); }
Strokes reframed(Strokes s, const Canvas &from, const Canvas &to) {
    const double k = to.least() / from.least();
    for (Stroke &x : s) for (Dot &d : x.dots) { d.x = .5 + (d.x - .5) * from.w * k / to.w; d.y = .5 + (d.y - .5) * from.h * k / to.h; }
    return s;
}

// ---------------------------------------------------------------- на таймлайне

namespace {
double topVideo(const Project &p, std::int64_t time, std::shared_ptr<const Clip> *which = nullptr) {      // порядок верхнего видео под курсором
    double top = 1e300;
    p.each<Clip>([&](const Clip &c) {
        if (time < c.start || time >= c.start + c.length) return;
        const auto t = p.get<Track>(c.track);
        if (!t || t->type != int(TrackType::Video) || !t->visible || t->order >= top) return;
        top = t->order;
        if (which) *which = p.get<Clip>(c.id);
    });
    return top;
}
}  // namespace

bool drawingSeen(const Project &p, const Drawing &d, std::int64_t time) {
    if (time < d.start || time >= d.end) return false;
    const auto t = p.get<Track>(d.track);
    return t && t->visible && t->order < topVideo(p, time);
}
bool drawingOpen(const Project &p, const Drawing &d, std::int64_t time) { const auto t = p.get<Track>(d.track); return t && !t->locked && drawingSeen(p, d, time); }

std::vector<std::shared_ptr<const Drawing>> drawingsAt(const Project &p, std::int64_t time) {
    std::vector<std::pair<double, std::shared_ptr<const Drawing>>> v;
    if (!p.table(Kind::Drawing).size()) return {};
    std::optional<double> top;                             // нужен, только если на этом месте есть рисунки
    p.each<Drawing>([&](const Drawing &d) {
        if (time < d.start || time >= d.end) return;
        if (!top) top = topVideo(p, time);
        if (const auto t = p.get<Track>(d.track); t && t->visible && t->order < *top) v.push_back({t->order, p.get<Drawing>(d.id)});
    });
    std::sort(v.begin(), v.end(), [](const auto &a, const auto &b) { return a.first != b.first ? a.first < b.first : a.second->id < b.second->id; });
    std::vector<std::shared_ptr<const Drawing>> r;
    for (auto &x : v) r.push_back(std::move(x.second));
    return r;
}

Id currentDrawing(const Project &p, const Id &main, std::int64_t time) {
    if (const auto d = p.get<Drawing>(main); d && drawingOpen(p, *d, time)) return main;
    for (const auto &d : drawingsAt(p, time)) if (const auto t = p.get<Track>(d->track); !t->locked) return d->id;
    return {};
}

void changeStrokes(Project &p, const Id &id, const std::function<void(Strokes &)> &f) {
    const auto was = p.get<Drawing>(id);
    if (!was) return;
    auto s = std::make_shared<Strokes>(*was->strokes);
    f(*s);
    if (s->empty()) { p.erase<Drawing>(id); return; }
    Drawing d = *was;
    d.strokes = std::move(s);
    p.put(std::move(d));
}

bool timeDrawing(Project &p, const Id &id, std::int64_t start, std::int64_t length, const Names &names) {
    const auto was = p.get<Drawing>(id);
    if (!was) return false;
    const Grid g(p);
    Drawing d = *was;
    d.start = g.time(g.nearest(std::max<std::int64_t>(0, start)));
    d.end = std::max(g.snap(d.start + length), g.time(g.nearest(d.start) + 1));
    if (d.start == was->start && d.end == was->end) return false;
    std::set<Id> busy;
    p.each<Drawing>([&](const Drawing &x) { if (!(x.id == id) && x.start < d.end && x.end > d.start) busy.insert(x.track); });
    if (busy.contains(d.track)) {
        std::vector<std::shared_ptr<const Track>> tracks;
        p.each<Track>([&](const Track &t) { if (t.type == int(TrackType::Drawing) && !t.locked && t.visible && !busy.contains(t.id)) tracks.push_back(p.get<Track>(t.id)); });
        std::sort(tracks.begin(), tracks.end(), [](const auto &a, const auto &b) { return a->order > b->order; });
        d.track = tracks.empty() ? addTrack(p, TrackType::Drawing, names.of(TrackType::Drawing), false) : tracks.front()->id;
    }
    p.put(std::move(d));
    return true;
}

Inked addStrokes(Project &p, const Strokes &s, const Id &main, std::int64_t time, const Names &names, const std::string &name) {
    if (s.empty()) return {};
    if (const Id to = currentDrawing(p, main, time)) {
        const Ride d = rideNow(p, p.get<Drawing>(to)->bind, time);
        if (d.flat()) return {};
        const Strokes own = d.still() ? s : brought(s, d, Canvas(p));      // нарисовано там, где видно
        changeStrokes(p, to, [&](Strokes &all) {
            const int by = freshMark(all) - 1;
            for (Stroke x : own) { if (x.mark) x.mark += by; all.push_back(std::move(x)); }
        });
        return {to, false};
    }
    const Grid g(p);
    Drawing d;
    d.id = Id::make();
    d.start = g.time(g.frame(std::max<std::int64_t>(0, time)));
    std::shared_ptr<const Clip> under;
    topVideo(p, d.start, &under);
    const std::int64_t left = (under ? under->start + under->length : projectEnd(p)) - d.start, usual = kFlicks * 3;
    d.end = std::max(g.snap(d.start + (left >= kFlicks / 2 ? std::min(left, usual) : usual)), g.time(g.nearest(d.start) + 1));
    std::set<std::string> taken;
    std::vector<std::shared_ptr<const Track>> tracks;
    std::set<Id> busy;
    p.each<Drawing>([&](const Drawing &x) { taken.insert(x.name); if (x.start < d.end && x.end > d.start) busy.insert(x.track); });
    int n = 1;
    while (taken.contains(name + " " + std::to_string(n))) ++n;
    d.name = name + " " + std::to_string(n);
    p.each<Track>([&](const Track &t) { if (t.type == int(TrackType::Drawing)) tracks.push_back(p.get<Track>(t.id)); });
    std::sort(tracks.begin(), tracks.end(), [](const auto &a, const auto &b) { return a->order > b->order; });
    const double video = topVideo(p, d.start);
    for (const auto &t : tracks) if (!d.track && !t->locked && t->visible && t->order < video && !busy.contains(t->id)) d.track = t->id;
    if (!d.track) {
        d.track = addTrack(p, TrackType::Drawing, names.of(TrackType::Drawing), tracks.empty());
        // Группу дорожек могли переставить: новый рисунок должен быть виден
        if (Track t = *p.get<Track>(d.track); t.order >= video) { double above = video - 2; p.each<Track>([&](const Track &x) { if (x.order < video) above = std::max(above, x.order); }); t.order = (above + video) / 2; p.put(t); }
    }
    d.strokes = std::make_shared<const Strokes>(s);
    const Id id = d.id;
    p.put(std::move(d));
    return {id, true};
}

bool eraseAt(Project &p, double x, double y, double radius, std::int64_t time) {
    bool r = false;
    const Canvas c(p);
    for (const auto &d : drawingsAt(p, time)) {
        if (p.get<Track>(d->track)->locked) continue;
        Strokes s = *d->strokes;
        const Ride ride = rideNow(p, d->bind, time);
        if (ride.flat()) continue;
        const Spot at = ride.back({x * c.w, y * c.h});
        if (!erase(s, at.x / c.w, at.y / c.h, radius / ride.size, c)) continue;
        r = true;
        changeStrokes(p, d->id, [&](Strokes &to) { to = std::move(s); });
    }
    return r;
}

bool anyDrawing(const Project &p) { return p.table(Kind::Drawing).size() > 0; }

Dot cornerOf(const InkBox &b, int corner) { return {corner & 1 ? b.right : b.left, corner & 2 ? b.bottom : b.top, 1}; }

bool moveDrawings(Project &p, const Picked &picked, const Id &main, std::int64_t time, double x, double y, double dx, double dy) {
    const Canvas c(p);
    bool any = false;
    for (const auto &d : drawingsAt(p, time)) {
        if (!picked.contains(d->id) || p.get<Track>(d->track)->locked || !d->strokes) continue;
        const Ride ride = rideNow(p, d->bind, time);
        if (ride.flat()) continue;
        const InkBox b = inkBox(*d->strokes, c);
        const Spot by = ride.shift(d->id == main ? ride.back({x, y}) : Spot{(b.left + b.right) / 2, (b.top + b.bottom) / 2}, {dx, dy});
        changeStrokes(p, d->id, [&](Strokes &s) { shift(s, by.x / c.w, by.y / c.h); settle(s); });
        any = true;
    }
    return any;
}

InkBox shownInk(const Project &p, const Drawing &d, std::int64_t time) {
    const Canvas c(p);
    const Ride ride = rideNow(p, d.bind, time);
    return ride.still() ? inkBox(*d.strokes, c) : inkBox(carried(*d.strokes, ride, c), c);
}

bool growDrawings(Project &p, const Picked &picked, const Id &id, int corner, std::int64_t time, double x, double y, double toX, double toY) {
    const auto main = p.get<Drawing>(id);
    if (!main || !main->strokes) return false;
    const Canvas c(p);
    const InkBox b = shownInk(p, *main, time);
    const Dot stay = cornerOf(b, 3 - corner), held = cornerOf(b, corner);
    // Насколько мышь ушла вдоль диагонали рамки
    const double vx = held.x - stay.x, vy = held.y - stay.y, len = vx * vx + vy * vy;
    const double by = std::clamp(len > 0 ? 1 + ((toX - x) * vx + (toY - y) * vy) / len : 1, .05, 50.);
    bool any = false;
    for (const auto &d : drawingsAt(p, time)) {            // остальные — на столько же, каждый от своего угла
        if ((!picked.contains(d->id) && !(d->id == id)) || p.get<Track>(d->track)->locked || !d->strokes) continue;
        const Ride ride = rideNow(p, d->bind, time);
        if (ride.flat()) continue;
        const Dot k = cornerOf(shownInk(p, *d, time), 3 - corner);
        const Spot at = ride.back({k.x, k.y});
        changeStrokes(p, d->id, [&](Strokes &s) { grow(s, at.x / c.w, at.y / c.h, by); settle(s); });
        any = true;
    }
    return any;
}

InkHit hitDrawing(const Project &p, const Picked &picked, const Id &main, std::int64_t time, double x, double y, double grab) {
    auto all = drawingsAt(p, time);
    std::erase_if(all, [&](const auto &d) { return p.get<Track>(d->track)->locked; });
    const auto rank = [&](const Id &id) { return id == main ? 0 : picked.contains(id) ? 1 : 2; };
    std::stable_sort(all.begin(), all.end(), [&](const auto &a, const auto &b) { return rank(a->id) < rank(b->id); });
    const Canvas c(p);
    for (const auto &d : all) {
        if (rideNow(p, d->bind, time).flat()) continue;
        const InkBox b = shownInk(p, *d, time);
        // У маленького рисунка уголки сошлись бы в середине: там он переносится
        const double inX = (b.right - b.left) / 4, inY = (b.bottom - b.top) / 4;
        if (x > b.left + inX && x < b.right - inX && y > b.top + inY && y < b.bottom - inY) return {d->id, -1};
        if (rank(d->id) < 2) for (int i = 0; i < 4; ++i) if (const Dot k = cornerOf(b, i); std::abs(x - k.x) <= grab && std::abs(y - k.y) <= grab) return {d->id, i};
        if (b.holds(x, y, c.dots(6))) return {d->id, -1};
    }
    return {};
}

}  // namespace core
