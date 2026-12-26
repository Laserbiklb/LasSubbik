#include "burned.h"
#include "richtext.h"
#include "spell.h"
#include "tracktools.h"
#include <algorithm>
#include <cmath>
#include <iterator>
#include <tuple>

namespace core {

namespace {
std::size_t common(std::u32string_view a, std::u32string_view b) {
    if (a.empty() || b.empty()) return 0;
    std::size_t best = 0, ia = 0, ib = 0;                  // самый длинный общий кусок, при равных — самый левый
    std::vector<std::size_t> was(b.size() + 1), now(b.size() + 1);
    for (std::size_t i = 0; i < a.size(); ++i) {
        for (std::size_t k = 0; k < b.size(); ++k) {
            now[k + 1] = a[i] == b[k] ? was[k] + 1 : 0;
            if (now[k + 1] > best) { best = now[k + 1]; ia = i + 1 - best; ib = k + 1 - best; }
        }
        std::swap(was, now);
    }
    return best ? best + common(a.substr(0, ia), b.substr(0, ib)) + common(a.substr(ia + best), b.substr(ib + best)) : 0;
}

double midX(const Part &p) { return (p.x0 + p.x1) / 2; }
double midY(const Part &p) { return (p.y0 + p.y1) / 2; }
Part both(const Part &a, const Part &b) { return {std::min(a.x0, b.x0), std::min(a.y0, b.y0), std::max(a.x1, b.x1), std::max(a.y1, b.y1)}; }
bool cross(const Part &a, const Part &b) { return std::min(a.x1, b.x1) > std::max(a.x0, b.x0) && std::min(a.y1, b.y1) > std::max(a.y0, b.y0); }
bool nearby(const Part &a, const Part &b) {
    const double k = (b.y1 - b.y0) / std::max(1e-6, a.y1 - a.y0);
    return k > .6 && k < 1.6 && std::abs(midX(a) - midX(b)) < .4 && std::abs(midY(a) - midY(b)) < .4;
}
Part between(const std::vector<BurnedAt> &t, std::int64_t frame) {
    if (frame <= t.front().frame) return t.front().box;
    for (std::size_t i = 1; i < t.size(); ++i) if (frame <= t[i].frame) {
        const double k = double(frame - t[i - 1].frame) / double(std::max<std::int64_t>(1, t[i].frame - t[i - 1].frame));
        const Part &a = t[i - 1].box, &b = t[i].box;
        return {a.x0 + (b.x0 - a.x0) * k, a.y0 + (b.y0 - a.y0) * k, a.x1 + (b.x1 - a.x1) * k, a.y1 + (b.y1 - a.y1) * k};
    }
    return t.back().box;
}
}  // namespace

double alike(std::string_view a, std::string_view b) {
    const std::u32string x = decode(lowered(a)), y = decode(lowered(b));
    return x.empty() && y.empty() ? 1 : 2. * double(common(x, y)) / double(x.size() + y.size());
}

void BurnedSearch::see(std::int64_t frame, const std::vector<SeenText> &now) {
    std::vector<Burning> still;
    for (const SeenText &t : now) {
        const auto find = [&](const auto &fits) { return std::find_if(m_open.begin(), m_open.end(), [&](const Burning &o) { return fits(o) && alike(o.texts.back(), t.text) >= .7; }); };
        auto i = find([&](const Burning &o) { return cross(o.box, t.box); });
        if (i == m_open.end()) i = find([&](const Burning &o) { return nearby(o.track.back().box, t.box); });      // уехала из прежней рамки
        if (i == m_open.end()) { still.push_back({{t.text}, {{frame, t.box}}, t.box}); continue; }
        i->texts.push_back(t.text);
        i->track.push_back({frame, t.box});
        i->box = both(i->box, t.box);
        still.push_back(std::move(*i));
        m_open.erase(i);
    }
    std::move(m_open.begin(), m_open.end(), std::back_inserter(m_gone));
    m_open = std::move(still);
}

std::vector<Burning> BurnedSearch::done(double fps, std::int64_t step) const {
    std::vector<Burning> r = m_gone;
    r.insert(r.end(), m_open.begin(), m_open.end());
    std::erase_if(r, [&](const Burning &b) { return double(b.track.back().frame - b.track.front().frame + step) / fps < .35; });
    std::stable_sort(r.begin(), r.end(), [](const Burning &a, const Burning &b) { return a.track.front().frame < b.track.front().frame; });
    return r;
}

Part searchField(const Part &b, double margin) {
    const double w = b.x1 - b.x0, h = b.y1 - b.y0, x = w * margin + h * .6, y = h * (.6 + margin);
    return {std::max(0., b.x0 - x), std::max(0., b.y0 - y), std::min(1., b.x1 + x), std::min(1., b.y1 + y)};
}

std::optional<Part> sameNear(const std::vector<Part> &lines, const Part &box) {
    const double h = box.y1 - box.y0;
    std::optional<Part> r;
    for (const Part &l : lines) if (l.y1 - l.y0 > h * .2 && l.y1 - l.y0 < h * 1.6) r = r ? both(*r, l) : l;
    return r;
}

namespace {
// Как прочитано чаще всего, при равных — что встретилось раньше
std::string usual(const Burning &b) {
    std::map<std::string, int> times;
    int most = 0;
    for (const std::string &t : b.texts) most = std::max(most, ++times[t]);
    return *std::find_if(b.texts.begin(), b.texts.end(), [&](const std::string &t) { return times[t] == most; });
}
}  // namespace

Burned refined(const std::vector<Burning> &all, std::size_t which, std::int64_t begin, std::int64_t end, std::int64_t step, const LinesNear &lines, const TextsNear &texts) {
    const Burning &b = all[which];
    const auto at = [&](std::int64_t frame, const Part &where, double margin) { return sameNear(lines(frame, searchField(where, margin)), where); };
    Burned r;
    r.box = b.box;
    r.text = usual(b);
    const BurnedAt &first = b.track.front(), &last = b.track.back();
    // Есть ли надпись на кадре: from…to — где ищется край, place — её место у этого края
    const auto seen = [&](std::int64_t from, std::int64_t to, const Part &place) {
        const Part field = searchField(place, .5);
        std::vector<std::string> others;
        for (std::size_t i = 0; i < all.size(); ++i) {
            if (i == which || all[i].track.front().frame > to || all[i].track.back().frame < from) continue;
            if (cross(field, all[i].box)) others.push_back(usual(all[i]));
        }
        return [&, field, place, others = std::move(others)](std::int64_t frame) {
            if (others.empty()) return at(frame, place, .5).has_value();
            for (const SeenText &t : texts(frame, field)) {
                const double mine = alike(t.text, r.text);
                if (mine >= .5 && std::none_of(others.begin(), others.end(), [&](const std::string &o) { return alike(t.text, o) > mine; })) return true;
            }
            return false;
        };
    };
    std::int64_t lo = std::max(begin, first.frame - step), hi = first.frame;       // на hi надпись точно есть
    const auto starts = seen(lo, hi, first.box);
    while (lo < hi) { const std::int64_t m = (lo + hi) / 2; if (starts(m)) hi = m; else lo = m + 1; }
    r.from = hi;
    lo = last.frame;                               // на lo надпись точно есть
    hi = std::min(end - 1, last.frame + step);
    const auto ends = seen(lo, hi, last.box);
    while (lo < hi) { const std::int64_t m = (lo + hi + 1) / 2; if (ends(m)) lo = m; else hi = m - 1; }
    r.to = std::min(end, lo + 1);
    // Едет ли — по кадрам, где прочиталась целиком: потерянное слово сдвигает середину и у стоящей
    std::vector<const BurnedAt *> sure;
    for (std::size_t i = 0; i < b.track.size(); ++i) if (b.texts[i] == r.text) sure.push_back(&b.track[i]);
    if (sure.size() < 3) { sure.clear(); for (const BurnedAt &t : b.track) sure.push_back(&t); }
    double moved = 0;
    for (const BurnedAt *t : sure) moved = std::max({moved, std::abs(midX(t->box) - midX(sure[0]->box)), std::abs(midY(t->box) - midY(sure[0]->box))});
    if (moved < .01) return r;
    // Едет: рядом с прошлым местом, со сдвигом по прошлой скорости
    Part was = first.box;
    double vx = 0, vy = 0;
    for (std::int64_t f = r.from; f < r.to; ++f) {
        const Part guess{was.x0 + vx, was.y0 + vy, was.x1 + vx, was.y1 + vy};
        const Part now = at(f, guess, .35).value_or(between(b.track, f));
        if (!r.keys.empty()) { vx = midX(now) - midX(was); vy = midY(now) - midY(was); }
        r.keys.push_back({f, now});
        r.box = f == r.from ? now : both(r.box, now);
        was = now;
    }
    return r;
}

// ---------------------------------------------------------------- таймлайн

Project burnedStage(const Project &p, int width) {
    const auto s = p.settings();
    Project r = withoutOver(p);
    ProjectSettings z = *s;
    z.width = width;
    z.height = std::max(2, int(std::lround(double(width) * s->height / s->width)));
    r.put(std::move(z));
    return r;
}

std::vector<BurnedSpan> burnedWhere(const Project &p) {
    const Grid g(p);
    const auto range = rangeOf(p);
    std::vector<BurnedSpan> all, r;
    p.each<Clip>([&](const Clip &c) {
        const auto t = p.get<Track>(c.track);
        if (!t || t->type != int(TrackType::Video) || !t->visible) return;
        std::int64_t a = c.start, b = c.start + c.length;
        if (range) { a = std::max(a, range->from); b = std::min(b, range->to); }
        const BurnedSpan x{g.nearest(a), g.nearest(b)};
        if (x.to > x.from) all.push_back(x);
    });
    std::sort(all.begin(), all.end(), [](const BurnedSpan &a, const BurnedSpan &b) { return a.from < b.from; });
    for (const BurnedSpan &x : all) if (r.empty() || x.from > r.back().to) r.push_back(x); else r.back().to = std::max(r.back().to, x.to);
    return r;
}

bool sameUnder(const Project &was, const Project &now, std::int64_t time) {
    const auto a = clipOnTop(was, time), b = clipOnTop(now, time);
    if (!a || !b || !(a->id == b->id)) return !a && !b;
    return a->media == b->media && a->start == b->start && a->length == b->length && a->in == b->in && a->out == b->out && a->reversed == b->reversed && placementAt(*a, time) == placementAt(*b, time)
        && was.settings()->width == now.settings()->width && was.settings()->height == now.settings()->height;
}

namespace {
// Дорожки одного вида снизу вверх и что на них занято: реплик у фильма тысячи
class Lanes {
public:
    Lanes(Project &p, TrackType type, const Names &names) : m_p(p), m_type(type), m_names(names) {
        p.each<Track>([&](const Track &t) { if (t.type == int(TrackType::Video) && t.visible) m_top = std::min(m_top, t.order); });
        std::vector<Track> all;
        p.each<Track>([&](const Track &t) { if (t.type == int(type) && t.visible && !t.locked && (type != TrackType::Mask || t.order < m_top)) all.push_back(t); });
        std::sort(all.begin(), all.end(), [](const Track &a, const Track &b) { return a.order > b.order; });
        for (const Track &t : all) m_lanes.push_back({t.id, {}});
        const auto fill = [&](const auto &x) { for (Lane &l : m_lanes) if (l.id == x.track) l.busy.push_back({x.start, x.end}); };
        if (type == TrackType::Mask) p.each<Mask>(fill); else p.each<Cue>(fill);
    }
    Id take(std::int64_t from, std::int64_t to) {
        for (Lane &l : m_lanes) if (std::none_of(l.busy.begin(), l.busy.end(), [&](const auto &b) { return b.first < to && b.second > from; })) { l.busy.push_back({from, to}); return l.id; }
        const Id id = addTrack(m_p, m_type, m_names.of(m_type), m_type == TrackType::Subs && m_lanes.empty());
        if (Track t = *m_p.get<Track>(id); m_type == TrackType::Mask && t.order >= m_top) {        // дорожки переставляли: маска должна лежать на видео
            double above = m_top - 2;
            m_p.each<Track>([&](const Track &x) { if (x.order < m_top) above = std::max(above, x.order); });
            t.order = (above + m_top) / 2;
            m_p.put(std::move(t));
        }
        m_lanes.push_back({id, {{from, to}}});
        return id;
    }

private:
    struct Lane { Id id; std::vector<std::pair<std::int64_t, std::int64_t>> busy; };
    Project &m_p;
    const TrackType m_type;
    const Names &m_names;
    double m_top = 1e300;
    std::vector<Lane> m_lanes;
};

struct Spread { Spot middle, size; };
double apart(const Spread &a, const Spread &b) { return std::max({std::abs(a.middle.x - b.middle.x), std::abs(a.middle.y - b.middle.y), std::abs(a.size.x - b.size.x), std::abs(a.size.y - b.size.y)}); }
// Ключи, без которых путь уйдёт больше чем на by
void keep(const std::vector<Spread> &all, std::size_t a, std::size_t b, double by, std::vector<char> &on) {
    std::vector<std::pair<std::size_t, std::size_t>> todo{{a, b}};
    on[a] = on[b] = 1;
    while (!todo.empty()) {
        std::tie(a, b) = todo.back();
        todo.pop_back();
        double most = by;
        std::size_t at = 0;
        for (std::size_t i = a + 1; i < b; ++i) {
            const double k = double(i - a) / double(b - a);
            const auto mix = [&](const Spot &x, const Spot &y) { return Spot{x.x + (y.x - x.x) * k, x.y + (y.y - x.y) * k}; };
            if (const double d = apart(all[i], {mix(all[a].middle, all[b].middle), mix(all[a].size, all[b].size)}); d > most) { most = d; at = i; }
        }
        if (at) { on[at] = 1; todo.push_back({a, at}); todo.push_back({at, b}); }
    }
}
}  // namespace

PlacedBurned placeBurned(const Project &p, const std::vector<Burned> &all, const BurnedLook &look, const Names &names) {
    PlacedBurned r{p, 0};
    Project &q = r.project;
    const Grid g(p);
    const auto s = p.settings();
    const double tall = double(s->height) / s->width;
    const auto padded = [&](const Part &b) {
        const double h = b.y1 - b.y0;
        return Spread{{midX(b), midY(b)}, {std::min(1., b.x1 - b.x0 + h * tall), std::min(1., h * 1.5)}};
    };
    Lanes masks(q, TrackType::Mask, names);
    std::optional<Lanes> cues;
    if (look.cues) cues.emplace(q, TrackType::Subs, names);
    const std::int64_t least = std::int64_t(std::ceil(.2 * double(g.num) / double(g.den) - 1e-9));
    for (const Burned &b : all) {
        const std::int64_t from = g.time(b.from), to = g.time(std::max(b.to, b.from + least));
        MaskLook l;
        l.way = look.way;
        l.strength = look.strength;
        l.color = look.color;
        l.text = b.text;
        std::vector<Spread> way;
        for (const BurnedAt &k : b.keys) way.push_back(padded(k.box));
        const Spread still = way.empty() ? padded(b.box) : way.front();
        l.middle = still.middle;
        l.size = still.size;
        Mask m;
        m.id = Id::make();
        m.start = from;
        m.end = to;
        m.track = masks.take(from, to);
        if (way.size() > 1) {
            std::vector<char> on(way.size());
            keep(way, 0, way.size() - 1, .0015, on);
            Row place, size;
            for (std::size_t i = 0; i < way.size(); ++i) if (on[i]) {
                MaskLook k = l;
                k.middle = way[i].middle;
                k.size = way[i].size;
                const std::int64_t at = g.time(b.keys[i].frame) - from;
                place.keys.push_back({at, maskValue(k, "place")});
                size.keys.push_back({at, maskValue(k, "size")});
            }
            m.keys.set("place", std::move(place));
            m.keys.set("size", std::move(size));
        }
        setLook(m, l);
        q.put(std::move(m));
        if (cues) {
            Cue c;
            c.id = Id::make();
            c.start = from;
            c.end = to;
            c.text = b.text;
            c.track = cues->take(from, to);
            c.style = placeLike(p, b.box);
            q.put(std::move(c));
        }
        ++r.count;
    }
    for (const auto &[id, n] : maskNumbers(q)) if (const auto m = q.get<Mask>(id); m && n) if (MaskLook l = lookOf(*m); l.number != n) { l.number = n; Mask x = *m; setLook(x, l); q.put(std::move(x)); }
    return r;
}

}  // namespace core
