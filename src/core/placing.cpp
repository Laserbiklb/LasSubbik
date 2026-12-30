#include "placing.h"
#include "lead.h"
#include "level.h"
#include "splitting.h"
#include "frameindex.h"
#include <algorithm>
#include <cmath>

namespace core {
namespace {
constexpr double kPi = 3.14159265358979323846, kCatch = 14;       // магнит, единицы: меньшая сторона кадра — 1080
double unit(const ProjectSettings &s) { return std::min(s.width, s.height) / 1080.; }
// Картинка «Целиком», без размера; щели тоньше двух точек нет — как в сборке кадра
void whole(const ProjectSettings &s, double shape, double &w, double &h) {
    w = s.width;
    h = s.height;
    if (shape * h < w) { w = shape * h; if (s.width - w < 2) w = s.width; }
    else { h = w / shape; if (s.height - h < 2) h = s.height; }
}
}  // namespace

FrameBox frameBox(const ProjectSettings &s, const Placement &p, double shape) {
    FrameBox b;
    whole(s, shape, b.w, b.h);
    b.w *= p.size;
    b.h *= p.size;
    b.turn = p.turn;
    b.cx = s.width / 2. + p.x * unit(s);
    b.cy = s.height / 2. + p.y * unit(s);
    const double co = std::cos(p.turn * kPi / 180), si = std::sin(p.turn * kPi / 180);
    const double l = (p.left - .5) * b.w, r = (.5 - p.right) * b.w, t = (p.top - .5) * b.h, d = (.5 - p.bottom) * b.h;
    const double px[]{l, r, r, l}, py[]{t, t, d, d};
    for (int i = 0; i < 4; ++i) { b.x[i] = b.cx + px[i] * co - py[i] * si; b.y[i] = b.cy + px[i] * si + py[i] * co; }
    return b;
}

FrameBox boxInView(FrameBox b, const ProjectSettings &s, const Rect &view, int w, int h, double inset) {
    const double kx = double(view.w) / s.width, ky = double(view.h) / s.height;
    const bool level = std::abs(std::remainder(b.turn, 90)) < .01;
    const double dx = std::min(inset, w / 2.), dy = std::min(inset, h / 2.);
    for (int i = 0; i < 4; ++i) {
        b.x[i] = view.x + b.x[i] * kx;
        b.y[i] = view.y + b.y[i] * ky;
        if (level) { b.x[i] = std::clamp(b.x[i], dx, w - dx); b.y[i] = std::clamp(b.y[i], dy, h - dy); }
    }
    b.cx = view.x + b.cx * kx;
    b.cy = view.y + b.cy * ky;
    b.w *= kx;
    b.h *= ky;
    return b;
}

double fillSize(const ProjectSettings &s, double shape) {
    double w, h;
    whole(s, shape, w, h);
    return std::max(s.width / w, s.height / h);
}

Fit fitOf(const ProjectSettings &s, const Placement &p, double shape) {
    if (std::abs(p.turn) > .05 || std::abs(p.x) > .5 || std::abs(p.y) > .5) return Fit::Own;
    if (std::abs(p.size - 1) < .0005) return Fit::Whole;
    return std::abs(p.size - fillSize(s, shape)) < .0015 ? Fit::Fill : Fit::Own;
}

Edit editAt(const Project &p, const Clip &c, std::int64_t time, bool record) {
    const Grid g(p);
    const std::int64_t at = g.snap(time);
    return {at - c.start, g.time(1) / 2, at >= c.start && at < c.start + c.length, record};
}

void changePlace(Project &p, const Id &clip, const std::string &name, const Value &v, std::int64_t time, bool record) {
    const auto was = p.get<Clip>(clip);
    if (!was) return;
    Clip c = *was;
    Value base = clipValue(c, name);
    int id;
    std::string part;
    Edit e = editAt(p, c, time, record);
    if (splitRow(name, id, part)) if (const Effect *x = effectOf(c, id); x && !effectKind(x->type).animated) e.record = false;      // у «Отразить» ключей нет
    change(c.keys, name, part == "color" ? Blend::Color : Blend::Number, base, v, e, clipLimits(c, name));
    setClipValue(c, name, base);
    p.put(std::move(c));
}

void changeFit(Project &p, const Id &clip, Fit f, double shape, std::int64_t time, bool record) {
    if (f == Fit::Own) return;
    changePlace(p, clip, "size", {{f == Fit::Whole ? 1 : fillSize(*p.settings(), shape)}, {}}, time, record);
    changePlace(p, clip, "turn", {{0}, {}}, time, record);
    changePlace(p, clip, "place", {{0, 0}, {}}, time, record);
}

void turnGrip(const FrameBox &b, double w, double h, double far_, double &x, double &y) {
    const double mx = (b.x[0] + b.x[1]) / 2, my = (b.y[0] + b.y[1]) / 2, a = (b.turn - 90) * kPi / 180;
    x = mx + std::cos(a) * far_;
    y = my + std::sin(a) * far_;
    if (x < 0 || y < 0 || x > w || y > h) { x = mx - std::cos(a) * far_; y = my - std::sin(a) * far_; }
}

Way cornerWay(const std::array<double, 4> &x, const std::array<double, 4> &y, int corner) {
    Way w;
    for (const int k : {(corner + 1) % 4, (corner + 3) % 4}) {
        const double dx = x[std::size_t(corner)] - x[std::size_t(k)], dy = y[std::size_t(corner)] - y[std::size_t(k)], n = std::max(1e-9, std::hypot(dx, dy));
        w.x += dx / n;
        w.y += dy / n;
    }
    return w;
}

GripHit gripHit(const FrameBox &b, double w, double h, double x, double y, double reach, double far_) {
    double tx, ty;
    turnGrip(b, w, h, far_, tx, ty);
    if (std::hypot(x - tx, y - ty) <= reach) return {GripHit::Turn, -1};
    int best = -1;
    double near_ = reach;
    for (int i = 0; i < 4; ++i) if (const double d = std::hypot(x - b.x[i], y - b.y[i]); d <= near_) { near_ = d; best = i; }
    if (best >= 0) return {GripHit::Corner, best};
    bool in = true;                                        // внутри четырёхугольника: с одной стороны от всех сторон
    for (int i = 0; i < 4; ++i) { const int k = (i + 1) % 4; in = in && (b.x[k] - b.x[i]) * (y - b.y[i]) - (b.y[k] - b.y[i]) * (x - b.x[i]) >= 0; }
    return {in ? GripHit::Body : GripHit::None, -1};
}

PlaceDrag::PlaceDrag(const Project &p, const Id &clip, const GripHit &hit, double shape, double x, double y, std::int64_t time, bool record, std::vector<Id> with)
    : m_base(p), m_id(clip), m_with(std::move(with)), m_hit(hit), m_shape(shape), m_x(x), m_y(y), m_time(time), m_record(record), m_now(p) {
    m_was = placementAt(*p.get<Clip>(clip), Grid(p).snap(time));
    m_box = frameBox(*p.settings(), m_was, shape);
    m_ride = std::make_shared<const Ride>(rideNow(p, p.get<Clip>(clip)->bind, time));
}

const Project &PlaceDrag::to(const Where &w) {
    m_now = m_base;
    m_lineX.reset();
    m_lineY.reset();
    const ProjectSettings &s = *m_base.settings();
    const double k = unit(s);
    if (m_ride->flat()) return m_now;
    const Spot was = m_ride->back({m_x, m_y}), now = m_ride->back({w.x, w.y});       // в собственных координатах картинки
    if (m_hit.what == GripHit::Corner) {
        const double from = std::hypot(was.x - m_box.cx, was.y - m_box.cy), to = std::hypot(now.x - m_box.cx, now.y - m_box.cy);
        double size = from > 1 ? m_was.size * to / from : m_was.size;
        // Цепляется за «Целиком» и «Заполнить»
        if (w.magnet) for (const double z : {1., fillSize(s, m_shape)}) if (std::abs(size / z - 1) < .015) size = z;
        changePlace(m_now, m_id, "size", {{std::clamp(size, .01, 10.)}, {}}, m_time, m_record);
    } else if (m_hit.what == GripHit::Turn) {
        double turn = m_was.turn + (std::atan2(now.y - m_box.cy, now.x - m_box.cx) - std::atan2(was.y - m_box.cy, was.x - m_box.cx)) * 180 / kPi;
        turn = std::remainder(turn, 360);
        if (w.straight) turn = std::round(turn / 15) * 15;
        else if (w.magnet) if (const double q = std::round(turn / 45) * 45; std::abs(turn - q) < 2) turn = q;
        if (turn <= -180) turn += 360;
        changePlace(m_now, m_id, "turn", {{turn}, {}}, m_time, m_record);
    } else if (m_hit.what == GripHit::Body) {
        double dx = w.x - m_x, dy = w.y - m_y;
        if (w.straight) (std::abs(dx) >= std::abs(dy) ? dy : dx) = 0;
        if (w.magnet && m_ride->still()) {
            // Середина — к середине, края картинки — к краям кадра; ближайшее
            const auto pull = [&](double middle, double low, double high, double side, double &d, std::optional<double> &line) {
                double best = kCatch * k;
                const double move = d;
                for (const auto &[at, to] : {std::pair(middle, side / 2), {low, 0.}, {high, side}})
                    if (const double need = to - at; std::abs(need - move) < best) { best = std::abs(need - move); d = need; line = to; }
            };
            const auto [x0, x1] = std::minmax_element(m_box.x, m_box.x + 4);
            const auto [y0, y1] = std::minmax_element(m_box.y, m_box.y + 4);
            if (!(w.straight && dx == 0)) pull(m_box.cx, *x0, *x1, s.width, dx, m_lineX);
            if (!(w.straight && dy == 0)) pull(m_box.cy, *y0, *y1, s.height, dy, m_lineY);
        }
        const Limits l = clipLimits("place");
        const Spot by = m_ride->shift(was, {dx, dy});
        changePlace(m_now, m_id, "place", {{std::clamp(m_was.x + by.x / k, l.min, l.max), std::clamp(m_was.y + by.y / k, l.min, l.max)}, {}}, m_time, m_record);
        for (const Id &id : m_with) {              // каждая — на столько же точек кадра, даже если едет за своей маской
            const auto c = m_base.get<Clip>(id);
            if (!c || id == m_id) continue;
            const Ride ride = rideNow(m_base, c->bind, m_time);
            if (ride.flat()) continue;
            const Placement at = placementAt(*c, Grid(m_base).snap(m_time));
            const Spot step = ride.shift(ride.back({m_x, m_y}), {dx, dy});
            changePlace(m_now, id, "place", {{std::clamp(at.x + step.x / k, l.min, l.max), std::clamp(at.y + step.y / k, l.min, l.max)}, {}}, m_time, m_record);
        }
    }
    return m_now;
}

bool replaceFile(Project &p, const Id &clip, const NewFile &f, std::map<Id, Edits> *redo) {
    const auto was = p.get<Clip>(clip);
    const auto old = was ? p.get<Media>(was->media) : nullptr;
    if (!old || old->type != f.media.type) return false;
    Media m = f.media;
    bool there = false;
    p.each<Media>([&](const Media &x) { if (x.path == m.path && x.size == m.size && x.print == m.print) { m.id = x.id; there = true; } });
    if (!there) { m.id = Id::make(); p.put(m); }
    const Grid g(p);
    const bool still = m.type == int(MediaType::Image);
    const auto put = [&](Clip c) {
        c.media = m.id;
        if (!still && m.duration > 0) {
            // Начало в файле — прежнее; дальше конца файла — с нуля
            const std::int64_t piece = pieceEnd(c) - c.in, in = c.in < m.duration ? c.in : 0, end = std::min(in + piece, m.duration);
            if (c.speedNum == c.speedDen && !c.reversed && end - in == piece) { c.in = in; if (c.out > 0) c.out = in + piece; }
            else {
                const std::int64_t length = std::min(c.length, std::max(g.time(1), g.time(g.nearest(scaled(end - in, c.speedDen, c.speedNum)))));
                c.in = in;
                c.out = c.speedNum == c.speedDen && !c.reversed ? 0 : end;
                c.length = length;
                fitFades(c);
            }
        }
        p.put(std::move(c));
    };
    const auto renew = [&](Clip &c) {
        c.stream = 0;                                      // дорожки внутри нового файла другие
        if (c.edits.empty()) return;
        c.channels = c.edits.front().channels;
        std::erase_if(c.edits, [](const EditStep &e) { return e.type == SoundEdit::Split || e.type == SoundEdit::Clean; });      // фон был от прежнего файла
        if (redo && !c.edits.empty()) (*redo)[c.id] = c.edits;
        c.edits.clear();                                   // величины этих шагов посчитаны по прежнему звуку
    };
    std::vector<Clip> sounds;
    if (was->link) p.each<Clip>([&](const Clip &c) { if (c.link == was->link && !(c.id == clip)) sounds.push_back(c); });
    Clip c = *was;
    const bool sound = m.type == int(MediaType::Audio);
    bool apart = false;
    for (Clip &o : sounds) {
        const auto t = p.get<Track>(o.track);
        if (!f.sound || (t && t->locked)) { o.link = {}; p.put(o); apart = true; continue; }
        if (const EditStep *s = splitOf(o.edits); s && s->voice) { p.erase<Clip>(o.id); continue; }       // голос был из прежнего файла
        renew(o);
        put(o);
    }
    if (apart) c.link = {};
    if (sound) renew(c);
    put(c);
    return true;
}

EditStep refit(const Clip &c, EditStep e) {
    const Span all = heardOf(c);
    if (e.whole) { e.from = all.from; e.to = all.to; }
    else { e.from = std::clamp(e.from, all.from, all.to); e.to = std::clamp(e.to, e.from, all.to); }
    e.atStart = e.from == all.from;
    e.atEnd = e.to == all.to;
    e.back = c.reversed;
    e.channels = c.channels;
    e.stream = c.stream;
    return e;
}

EdgePace::EdgePace(const Project &p, const Id &clip, std::int64_t cursor)
    : m_base(p), m_clip(*p.get<Clip>(clip)), m_magnet(p, together(p, {clip}), cursor), m_now(p), m_speed{m_clip.speedNum, m_clip.speedDen}, m_length(m_clip.length) {}

void EdgePace::to(std::int64_t end, std::int64_t reach) {
    m_caught = reach > 0 ? m_magnet.near_(end, reach) : std::nullopt;
    const std::int64_t want = std::max<std::int64_t>(1, (m_caught ? *m_caught : end) - m_clip.start);
    m_speed = speedFor(m_base, m_clip, want);
    m_length = lengthAt(m_base, m_clip, m_speed);
    if (m_caught && std::abs(edge() - *m_caught) > Grid(m_base).time(1)) m_caught.reset();      // предел скорости не пустил
    m_now = m_base;
    if (!changed()) return;
    Pace x = paceOf(m_clip);
    x.speed = m_speed;
    const Paced full = setPace(m_base, std::span(&m_clip.id, 1), x);
    m_base.each<Clip>([&](const Clip &c) {
        if (!(c.id == m_clip.id) && !(c.link && c.link == m_clip.link)) return;
        if (const auto n = full.project.get<Clip>(c.id)) { Clip k = *n; k.track = c.track; m_now.put(k); }
    });
}

}  // namespace core
