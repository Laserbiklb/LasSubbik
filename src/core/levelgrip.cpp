#include "levelgrip.h"
#include "cross.h"
#include "frameindex.h"
#include "sequence.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace core {
namespace {
constexpr std::int64_t kSample = kFlicks / 48000;
constexpr double kNone = -std::numeric_limits<double>::infinity();
// Отсчёт файла в начале клипа и на сколько он растёт за флик таймлайна
double firstSample(const Clip &c) { return c.reversed ? double(pieceEnd(c)) / double(kSample) - 1 : double(c.in) / double(kSample); }
double stepOf(const Clip &c) { return (c.reversed ? -1. : 1.) * double(c.speedNum) / double(c.speedDen) / double(kSample); }
double pointDb(const Clip &c, int i) { return decibels(c.volume) + c.levels[std::size_t(i)].db; }
}  // namespace

double levelY(double db, const ClipBox &b) { return b.y + b.h * (1 - sliderPlace(db)); }
double levelAt(double y, const ClipBox &b) { return sliderDb(std::clamp(1 - (y - b.y) / b.h, 0., 1.)); }
std::int64_t timeOfSample(const Clip &c, std::int64_t at) { return c.start + std::int64_t(std::llround((double(at) - firstSample(c)) / stepOf(c))); }
std::int64_t sampleOfTime(const Clip &c, std::int64_t time) { return std::int64_t(std::llround(firstSample(c) + double(time - c.start) * stepOf(c))); }
double lineDb(const Clip &c, std::int64_t time) { return decibels(ClipLevel(c).line(firstSample(c) + double(time - c.start) * stepOf(c))); }

bool fadeSeen(const Clip &c, bool out) { const Fades f = fadesOf(c); return (out ? f.out : f.in) > kFlicks / 50; }
void putFade(Clip &c, bool out, Fade shape) {
    if (!fadeSeen(c, out)) {
        const Fades f = fadesOf(c);
        const std::int64_t n = std::min({kFlicks, c.length / 2, c.length - (out ? f.in : f.out)});
        (out ? c.fadeOut : c.fadeIn) = std::max<std::int64_t>(n, 0);
    }
    (out ? c.fadeOutShape : c.fadeInShape) = shape;
}
void dropFade(Clip &c, bool out) { newFades(c, !out, out); (out ? c.fadeOutShape : c.fadeInShape) = Fade::Smooth; }
double fadePart(const Clip &c, std::int64_t time) {
    const Fades f = fadesOf(c);
    double k = 1;
    if (f.in > 0) k *= fadeGain(double(time - c.start) / double(f.in), c.fadeInShape);
    if (f.out > 0) k *= fadeGain(double(c.start + c.length - time) / double(f.out), c.fadeOutShape);
    return k;
}
double seenY(const Clip &c, std::int64_t time, const ClipBox &b) { const double low = b.y + b.h; return low - (low - levelY(lineDb(c, time), b)) * fadePart(c, time); }

std::vector<LevelDot> levelDots(const Clip &c, const ClipBox &b) {
    std::vector<LevelDot> r;
    if (b.h < kLineHeight || c.length <= 0 || !(c.volume > 0)) return r;
    for (int i = 0; i < int(c.levels.size()); ++i) {
        const std::int64_t t = timeOfSample(c, c.levels[std::size_t(i)].at);
        if (t < c.start || t > c.start + c.length) continue;       // за краем после подрезки: не видно и не схватить
        r.push_back({i, b.x + double(t - c.start) / double(c.length) * b.w, b.y + b.h - (b.y + b.h - levelY(pointDb(c, i), b)) * fadePart(c, t)});
    }
    return r;
}

double cornerX(const Clip &c, const ClipBox &b, bool out) {
    const Fades f = fadesOf(c);
    const double at = c.length > 0 ? double(out ? f.out : f.in) / double(c.length) * b.w : 0, off = std::clamp(at, 10., std::max(10., b.w - 10));
    return out ? b.x + b.w - off : b.x + off;
}

LevelHit levelHit(const Clip &c, const ClipBox &b, double x, double y, double edge, bool line) {
    if (b.h < kLineHeight || x < b.x || x > b.x + b.w || y < b.y || y > b.y + b.h) return {};
    LevelHit r;
    double best = 1e9;
    if (line) for (const LevelDot &d : levelDots(c, b))              // точки рядом — ближайшая
        if (const double far_ = std::max(std::abs(x - d.x), std::abs(y - d.y)); far_ <= 4 && far_ < best) { best = far_; r = {LevelHit::Point, d.index}; }
    if (r.what) return r;
    if (b.w > kCornerWidth) {
        const auto far_ = [&](bool out) { return fadeSeen(c, out) ? std::abs(x - cornerX(c, b, out)) : 1e9; };
        const double in = far_(false), out = far_(true);
        if (std::min(in, out) <= 5) return {in <= out ? LevelHit::In : LevelHit::Out, -1};
    }
    if (!line) return {};
    if (x - b.x < edge || b.x + b.w - x < edge) return {};
    const std::int64_t t = c.start + std::int64_t((x - b.x) / b.w * double(c.length));
    // На крутом отрезке — расстояние до самой линии, а не по вертикали
    const double dt = double(c.length) / b.w, up = seenY(c, t, b) - y;
    const double lean = (seenY(c, t + std::int64_t(dt), b) - seenY(c, t - std::int64_t(dt), b)) / 2;
    if (std::abs(up) / std::sqrt(1 + lean * lean) <= 4) return {LevelHit::Line, -1};
    return {};
}

LevelDrag::LevelDrag(const Project &p, const Id &clip, const LevelHit &hit, const Picked &picked, std::int64_t time, bool whole) : m_base(p), m_id(clip), m_hit(hit), m_all{clip}, m_time(time), m_now(p) {
    const Clip c = *p.get<Clip>(clip);
    const bool curve = hit.what == LevelHit::Point || (hit.what == LevelHit::Line && !whole && !c.levels.empty() && c.volume > 0);
    m_step = hit.what == LevelHit::In ? Step::In : hit.what == LevelHit::Out ? Step::Out : curve ? Step::Curve : Step::Volume;
    if (hit.what == LevelHit::Line && curve) {
        const double at = firstSample(c) + double(time - c.start) * stepOf(c);
        const int n = int(c.levels.size()), after = int(std::upper_bound(c.levels.begin(), c.levels.end(), at, [](double x, const LevelPoint &l) { return x < double(l.at); }) - c.levels.begin());
        m_first = std::max(0, after - 1);
        m_last = std::min(n - 1, after);
    }
    if (!curve && picked.contains(clip))
        for (const Id &id : prune(p, picked)) {
            const auto o = p.get<Clip>(id);
            const auto t = o ? p.get<Track>(o->track) : nullptr;
            if (t && t->type == int(TrackType::Audio) && !(id == clip)) m_all.push_back(id);
        }
    // Клип под мышью молчит: тяга поднимает только его
    if (m_step == Step::Volume && !(c.volume > 0)) m_all.resize(1);
    m_db = hit.what == LevelHit::Point ? pointDb(c, hit.index) : lineDb(c, time);
    m_length = hit.what == LevelHit::Out ? fadesOf(c).out : fadesOf(c).in;
}

const Project &LevelDrag::to(const Where &w) {
    m_now = m_base;
    m_caught.reset();
    Clip c = *m_base.get<Clip>(m_id);
    if (m_step == Step::In || m_step == Step::Out) {
        const bool out = m_step == Step::Out;
        if (const auto x = crossAt(m_base, c, out)) {          // перекрёстное затухание: край тянут — растёт в обе стороны
            setCross(m_now, x->left, 2 * (x->length / 2 + (out ? -w.by : w.by)));
            if (const auto l = m_now.get<Clip>(x->left)) if (const auto n = crossOf(m_now, *l)) m_length = n->length;
            return m_now;
        }
        const Fades f = fadesOf(c);
        const std::int64_t want = ((out ? f.out - w.by : f.in + w.by) + kSample / 2) / kSample * kSample;
        const std::int64_t most = std::max<std::int64_t>(0, c.length - (out ? f.in : f.out));
        m_length = std::clamp<std::int64_t>(want, 0, most);
        for (const Id &id : m_all) {
            Clip n = *m_base.get<Clip>(id);
            const Fades g = fadesOf(n);
            n.fadeIn = out ? g.in : std::min(m_length, std::max<std::int64_t>(0, n.length - g.out));
            n.fadeOut = out ? std::min(m_length, std::max<std::int64_t>(0, n.length - g.in)) : g.out;
            m_now.put(n);
        }
        return m_now;
    }
    if (m_hit.what == LevelHit::Point) {
        const double was = pointDb(c, m_hit.index);
        const std::int64_t at = c.levels[std::size_t(m_hit.index)].at, place = timeOfSample(c, at);
        std::int64_t to = at;
        if (!w.hold) {
            std::int64_t t = place + w.by;
            if (w.magnet && w.reach > 0) if (const auto n = w.magnet->near_(t, w.reach)) t = *n;
            to = at + std::int64_t(std::llround(double(t - place) * stepOf(c)));
        }
        movePoint(c, m_hit.index, to, w.up == 0 ? was : sliderDb(std::clamp(sliderPlace(was) + w.up, 0., 1.)));
        m_db = pointDb(c, m_hit.index);
        // Линия магнита — только если точка и правда туда дошла
        if (const std::int64_t t = timeOfSample(c, c.levels[std::size_t(m_hit.index)].at); !w.hold && w.magnet && w.reach > 0) if (const auto n = w.magnet->near_(t, kSample)) m_caught = *n;
        m_now.put(c);
        return m_now;
    }
    // Линия: считаем, на сколько децибел уехала она под мышью
    double was = lineDb(c, m_time);
    if (m_step == Step::Curve && !std::isfinite(was)) was = std::max(pointDb(c, m_first), pointDb(c, m_last));
    const double want = w.up == 0 ? was : sliderDb(std::clamp(sliderPlace(was) + w.up, 0., 1.));
    if (!std::isfinite(was)) {                             // стояла внизу — ставим туда, куда тянут
        if (std::isfinite(want)) {
            if (m_step == Step::Volume) {
                // Внизу лежит и клип с громкостью, но с точкой на −∞: у него поднять нечего
                if (!(c.volume > 0)) {
                    c.volume = 1;
                    const double own = lineDb(c, m_time);  // добавка точек в этом месте
                    c.volume = gainOf(raised(want - (std::isfinite(own) ? own : 0), 0));
                }
            } else for (int i = m_first; i <= m_last; ++i) c.levels[std::size_t(i)].db = want - decibels(c.volume);
            m_now.put(c);
        }
        m_db = lineDb(c, m_time);
        return m_now;
    }
    const double by = std::isfinite(want) ? want - was : kNone;
    if (m_step == Step::Curve) { raisePoints(c, m_first, m_last, by); m_now.put(c); }
    else for (const Id &id : m_all) { Clip n = *m_base.get<Clip>(id); raiseClip(n, by); m_now.put(n); }
    m_db = lineDb(*m_now.get<Clip>(m_id), m_time);
    return m_now;
}

}  // namespace core
