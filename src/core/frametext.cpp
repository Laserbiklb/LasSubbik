#include "frametext.h"
#include "cuestyle.h"
#include "reading.h"
#include <algorithm>
#include <cmath>

namespace core {

std::shared_ptr<const Clip> clipOnTop(const Project &p, std::int64_t time) {
    std::shared_ptr<const Clip> r;
    for (const Layer &l : layersAt(p, time)) {             // снизу вверх
        const auto t = p.get<Track>(l.clip->track);
        if (t && t->type == int(TrackType::Video) && time >= l.clip->start && time < l.clip->start + l.clip->length) r = l.clip;
    }
    return r;
}

namespace {
void bare(Project &p, const Clip &c) {                     // без эффектов и прозрачности
    Clip one = c;
    for (const Effect &e : std::vector<Effect>(one.effects)) dropEffect(one, e.id);        // вместе с ключами
    one.keys.set("opacity", {});
    one.opacity = 1;
    p.put(std::move(one));
}
}  // namespace

Project withoutOver(const Project &p) {
    Project r = p;
    const auto drop = [&]<class T>(const T *) {
        std::vector<Id> all;
        p.each<T>([&](const T &x) { all.push_back(x.id); });
        for (const Id &id : all) r.erase<T>(id);
    };
    drop(static_cast<const Cue *>(nullptr));
    drop(static_cast<const Mask *>(nullptr));
    drop(static_cast<const Drawing *>(nullptr));
    p.each<Clip>([&](const Clip &c) {
        const auto t = p.get<Track>(c.track);
        if (t && t->type == int(TrackType::Image)) r.erase<Clip>(c.id);
        else if (t && t->type == int(TrackType::Video)) bare(r, c);
    });
    return r;
}

Project clipAlone(const Project &p, const Id &clip, double scale) {
    Project r = withoutOver(p);
    if (const auto c = r.get<Clip>(clip)) {
        p.each<Clip>([&](const Clip &x) { if (x.inside == c->inside && !(x.id == clip)) r.erase<Clip>(x.id); });
        Clip one = *c;
        one.joinTo = {};
        one.joinType = 0;
        one.joinLength = 0;
        r.put(std::move(one));
    }
    ProjectSettings s = *r.settings();
    s.width = std::max(2, int(std::lround(s.width * scale)));
    s.height = std::max(2, int(std::lround(s.height * scale)));
    r.put(std::move(s));
    return r;
}

double shotScale(const Project &p, const Part &b) {
    const auto s = p.settings();
    const double want = readingScale(std::max(1, int((b.x1 - b.x0) * s->width)), std::max(1, int((b.y1 - b.y0) * s->height)));
    return std::max(1., std::min(want, 3840. / std::max(s->width, s->height)));
}

Json placeLike(const Project &p, const Part &b) {
    const double mid = (b.x0 + b.x1) / 2;
    if (std::abs(mid - .5) < .08 && b.y1 > .72) return {};
    const auto s = p.settings();
    const double k = 1080. / std::min(s->width, s->height);
    const auto tenth = [](double v) { return std::round(v * 10) / 10; };
    return Json::Object{{"edge", int(CueStyle::Bottom)}, {"offset", tenth((1 - b.y1) * s->height * k)}, {"side", tenth((mid - .5) * s->width * k)}};
}

Id addRead(Project &p, std::int64_t time, const std::string &text, const Part &box, const Names &names) {
    const Grid g(p);
    const std::int64_t from = g.time(g.frame(std::max<std::int64_t>(0, time)));
    const auto c = clipOnTop(p, from);
    const std::int64_t left = (c ? c->start + c->length : projectEnd(p)) - from, usual = 3 * kFlicks;
    const Id id = addCue(p, from, text, names, left >= kFlicks / 2 ? std::min(usual, left) : usual);
    if (const Json own = placeLike(p, box); !own.isNull()) { Cue q = *p.get<Cue>(id); q.style = own; p.put(std::move(q)); }
    return id;
}

}  // namespace core
