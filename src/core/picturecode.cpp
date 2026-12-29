#include "picturecode.h"
#include "beforerender.h"
#include "compound.h"
#include "cueanim.h"
#include "cuekeys.h"
#include "decor.h"
#include "drawing.h"
#include "files.h"
#include "join.h"
#include "lead.h"
#include "mask.h"
#include "paintgroups.h"
#include "richtext.h"
#include "picturelook.h"
#include <algorithm>
#include <type_traits>

namespace core {
namespace {
struct Pack {
    std::string s;
    template <class T> void operator()(const T &v) {
        static_assert(std::is_arithmetic_v<T> || std::is_enum_v<T>);
        T x = v;
        if constexpr (std::is_floating_point_v<T>) if (x == 0) x = 0;      // −0 и 0 — одно и то же
        s.append(reinterpret_cast<const char *>(&x), sizeof x);
    }
    void operator()(const std::string &t) { (*this)(std::int64_t(t.size())); s += t; }
};
// Рисунок стоит много кадров подряд, а точек в нём тысячи: короткий код считается один раз
const std::string &inkCode(const std::shared_ptr<const Strokes> &s) {
    thread_local std::vector<std::pair<std::shared_ptr<const Strokes>, std::string>> known;
    for (const auto &x : known) if (x.first == s) return x.second;
    Pack k;
    for (const Stroke &x : *s) {
        k(x.color);
        for (const double v : {x.width, double(x.fill), double(x.sharp), double(x.mark), double(x.dots.size())}) k(v);
        for (const Dot &d : x.dots) for (const double v : {d.x, d.y, d.press}) k(v);
    }
    if (known.size() >= 8) known.erase(known.begin());
    known.push_back({s, quickHash(k.s)});
    return known.back().second;
}
// За маской: важно, куда она привела в этот миг. Над замедленным видео она стоит, пока стоит кадр, — тогда важны все её ключи
void ride(Pack &k, const Project &p, const Json &bind, std::int64_t t) {
    const Bind b = bindFrom(bind);
    const auto d = rideOf(p, b, t, 1000, 1000);
    if (!d) return;
    k(std::string("за маской"));
    for (const double v : d->plane.m) k(v);
    const auto m = p.get<Mask>(b.mask);
    if (m->keys.empty()) return;
    bool slow = false;
    for (const Layer &l : layersAt(p, t)) slow = slow || l.clip->speedNum < l.clip->speedDen;
    if (slow) { k(m->json().dump()); k(t); }
}
// Надписи, которые видны в этот миг: на дорожках ниже этой
void cues(Pack &k, const Project &p, std::int64_t t, const Stamp &stamp, double under = -1e300) {
    std::optional<std::vector<double>> tops;               // дорожки картинок, рисунков и масок: сколько их над надписью
    p.each<Cue>([&](const Cue &q) {
        const auto lane = p.get<Track>(q.track);
        if (q.start > t || q.end <= t || !lane || !lane->visible || lane->order <= under) return;
        k(q.text);
        k(q.words.dump());
        const CueStyle s = styleAt(p, q, t);
        k(toJson(s).dump());
        if (animated(s)) { k(t - q.start); k(q.end - q.start); }
        k(int(levelOf(p, q)));
        k(lane->order);
        if (!tops) {
            tops.emplace();
            const auto add = [&](const Id &track) { if (const auto x = p.get<Track>(track)) tops->push_back(x->order); };
            for (const Layer &l : layersAt(p, t)) add(l.clip->track);
            for (const auto &d : drawingsAt(p, t)) add(d->track);
            for (const MaskNow &m : masksAt(p, t)) add(m.mask->track);
        }
        k(int(std::count_if(tops->begin(), tops->end(), [&](double o) { return o < lane->order; })));
        k(stamp(kFontStamp + s.face));
        for (const auto &w : wordsFrom(q.words, q.text.size())) if (!w.look.face.empty()) k(stamp(kFontStamp + w.look.face));
        ride(k, p, q.bind, t);
    });
}
}  // namespace

namespace {
// under — только видео ниже этой дорожки
std::string codeOf(const Project &p, std::int64_t frame, const Grid &g, const Stamp &stamp, std::optional<double> under, PaintPlans *paint) {
    const std::int64_t time = g.time(frame);
    std::vector<Layer> layers = layersAt(p, time);
    if (under) std::erase_if(layers, [&](const Layer &l) { const auto t = p.get<Track>(l.clip->track); return !t || t->type != int(TrackType::Video) || t->order <= *under; });
    const auto drawings = under ? decltype(drawingsAt(p, time)){} : drawingsAt(p, time);
    const auto masks = under ? std::vector<MaskNow>{} : masksAt(p, time);
    if (layers.empty() && drawings.empty() && masks.empty()) return {};
    const auto set = p.settings();
    Pack k;
    k(kPictureVersion);
    k(set->width);
    k(set->height);
    bool pair = false;                                     // второй клип перехода
    for (const Layer &l : layers) {
        const Clip &c = *l.clip;
        if (isCompound(*l.media)) {                        // что внутри на этом кадре
            const auto in = contentOf(p, l.media->id);
            if (!in) return {};
            const std::int64_t f = innerFrame(c, *in, g, time);
            const std::string code = pictureCode(*in, f, g, stamp, paint);
            if (code.empty() && !layersAt(*in, g.time(f)).empty()) return {};      // файла нет
            k(std::string("составной"));
            k(code);
            // Надписи внутри попадают на его холст
            cues(k, *in, g.time(f), stamp);
        } else {
            const std::string file = stamp(l.media->path);
            if (file.empty()) return {};
            k(l.media->path);
            k(file);
            k(l.at);
            k(c.reversed);
        }
        k(l.join);
        k(l.part);
        const Placement a = placementAt(c, time);
        for (const double v : {a.size, a.turn, a.x, a.y, a.opacity, a.left, a.right, a.top, a.bottom}) k(v);
        if (l.media->type == int(MediaType::Image) && decorated(c)) {
            const CueStyle look = lookAt(c, time);
            k(toJson(look).dump());
            if (animated(look)) { k(time - c.start); k(c.length); }
        }
        ride(k, p, c.bind, time);
        const auto effects = effectsAt(c, time, g);
        k(std::int64_t(effects.size()));
        for (const EffectNow &x : effects) {
            k(x.effect.type);
            for (const double v : x.effect.v) k(v);
            for (const double v : x.effect.color) k(v);
            if (x.effect.type == EffectType::Grain) { k(x.effect.seed); k(x.frame); }
            if (x.effect.type == EffectType::Cube) {
                const auto m = p.get<Media>(Id::parse(x.effect.file));
                const std::string cube = m ? stamp(m->path) : std::string();
                if (cube.empty()) return {};
                k(m->path);
                k(cube);
            }
        }
        // Файл может кончиться раньше клипа: тогда стоит крайний кадр вместе со своими ключами, и важен клип целиком
        const bool out = time < c.start || time >= c.start + c.length;
        const bool ends = l.media->duration <= 0 || l.at < kFlicks || l.at > l.media->duration - kFlicks;
        if (pair || l.join >= 0 || out || (ends && !c.keys.empty())) { k(c.json().dump()); k(time); }
        pair = l.join >= 0;
    }
    for (const auto &d : drawings) {
        const double order = p.get<Track>(d->track)->order;
        k(std::string("рисунок"));
        k(std::count_if(layers.begin(), layers.end(), [&](const Layer &l) { return p.get<Track>(l.clip->track)->order > order; }));      // между какими клипами
        k(inkCode(d->strokes));
        ride(k, p, d->bind, time);
    }
    for (const MaskNow &m : masks) {
        k(std::string("маска"));
        k(std::count_if(layers.begin(), layers.end(), [&](const Layer &l) { return p.get<Track>(l.clip->track)->order > m.order; }));
        k(std::count_if(drawings.begin(), drawings.end(), [&](const auto &d) { return p.get<Track>(d->track)->order > m.order; }));
        k(m.mask->shape.dump());
        if (formed(*m.mask)) for (const Spot &s : m.look.points) { k(s.x); k(s.y); }
        k(int(m.look.way));
        k(m.look.soft);
        if (m.look.way == MaskWay::Color) k(m.look.color);
        else if (m.look.way == MaskWay::Erase) {
            k(std::string("нейросеть 1"));                 // кадр берётся в кэш, только когда заливка готова
            if (m.look.quality >= 1) {
                // Кусок «Хорошо» зависит и от соседних кадров
                k(std::string("хорошо"));
                const auto plan = paint ? paint->of(p) : nullptr;
                if (const auto at = plan ? plan->at(m.mask->id, frame) : std::nullopt) if (k(std::string(plan->groups()[std::size_t(at->group)].best ? "максимум" : "")); true) for (const auto &x : at->parts) { k(plan->code(at->group, x.part)); k(x.share); }
            }
        }
        else k(m.look.strength);
        const MaskBox b = maskBox(*m.mask, m.look, time, 1, 1);
        for (const Spot &s : b.at) { k(s.x); k(s.y); }
        ride(k, p, m.mask->bind, time);
        // На замедленном видео маска стоит, пока стоит кадр: место зависит от всех её ключей
        if (!m.mask->keys.empty()) for (auto l = layers.rbegin(); l != layers.rend(); ++l) {
            const auto lane = p.get<Track>(l->clip->track);
            if (lane->type != int(TrackType::Video) || lane->order <= m.order) continue;
            if (l->clip->speedNum < l->clip->speedDen) { k(m.mask->json().dump()); k(l->clip->json().dump()); k(time); }
            break;
        }
    }
    // Надписи, над которыми что-то есть, лежат уже на кадре, остальные — поверх него. Обычно субтитры выше всех: реплики тогда и не перебираются
    if (!under) {
        const double top = topCover(p, time);
        bool below = false;
        p.each<Track>([&](const Track &t) { below = below || (t.type == int(TrackType::Subs) && t.visible && t.order > top); });
        if (below) cues(k, p, time, stamp, top);
        // Водяной знак, над которым что-то есть, — тоже
        if (const WaterMark mark = markOf(p); mark.seen()) if (const double lane = markLane(p); lane >= top) {
            k(std::string("знак"));
            k(mark.text);
            k(toJson(mark.style).dump());
            k(stamp(kFontStamp + mark.style.face));
            k(lane);
            for (const Layer &l : layers) k(p.get<Track>(l.clip->track)->order > lane);
            for (const auto &d : drawings) k(p.get<Track>(d->track)->order > lane);
            for (const MaskNow &m : masks) k(m.order > lane);
            const MarkSlot slot = markSlot(mark, time, projectEnd(p));
            k(slot.corner);
            if (animated(mark.style)) { k(slot.at); k(slot.length); }
            if (markRides(p, mark, time)) ride(k, p, mark.bind, time);
        }
    }
    return quickHash(k.s);
}
}  // namespace

double topCover(const Project &p, std::int64_t time) {
    double r = 1e300;
    for (const Layer &l : layersAt(p, time)) if (const auto t = p.get<Track>(l.clip->track)) r = std::min(r, t->order);
    for (const auto &d : drawingsAt(p, time)) if (const auto t = p.get<Track>(d->track)) r = std::min(r, t->order);
    for (const MaskNow &m : masksAt(p, time)) r = std::min(r, m.order);
    return r;
}
std::string pictureCode(const Project &p, std::int64_t frame, const Grid &g, const Stamp &stamp, PaintPlans *paint) { return codeOf(p, frame, g, stamp, {}, paint); }
std::string videoCode(const Project &p, std::int64_t frame, const Grid &g, const Stamp &stamp, double order, PaintPlans *paint) { return codeOf(p, frame, g, stamp, order, paint); }

std::string pieceCode(const Project &p, const RenderSetup &s, const RenderClock &c, std::int64_t from, std::int64_t count, const Stamp &stamp, const Stamp &face) {
    std::int64_t first = 0;
    const Grid grid = renderGrid(c, first);
    const auto set = p.settings();
    const RenderFrame frame = renderFrame(s, set->width, set->height);
    Pack k;
    k(kPictureVersion);
    for (const int v : {frame.w, frame.h, frame.x, frame.y, frame.picW, frame.picH}) k(v);
    k(c.num);
    k(c.den);
    k(count);
    k(s.clear);
    // Другой файл шрифта — другие буквы. Чего на компьютере нет, рисуется заменой; поставят — код сменится
    const std::int64_t a = grid.time(first + from), b = grid.time(first + from + count);
    for (const std::string &f : renderNeeds(p, a, b, s.subs, false).fonts) { k(f); k(face(f)); }
    const WaterMark mark = markOf(p);
    const std::int64_t end = projectEnd(p);
    if (mark.seen()) {
        k(std::string("знак"));
        k(mark.text);
        k(toJson(mark.style).dump());
        k(mark.corners);
        k(mark.seconds);
        if (const double lane = markLane(p); lane > kOnTop) k(lane);
    }
    PaintPlans paint(grid, stamp);
    for (std::int64_t n = first + from; n < first + from + count; ++n) {
        const std::int64_t time = grid.time(n);
        std::string code = pictureCode(p, n, grid, stamp, &paint);
        if (code.empty()) {
            if (!layersAt(p, time).empty() || !drawingsAt(p, time).empty() || !masksAt(p, time).empty()) return {};
            code = "пусто";
        }
        k(code);
        if (s.subs) cues(k, p, time, stamp);
        if (!mark.seen()) continue;
        // Стоит на месте — от времени не зависит, и чужая правка в конце ролика участок не портит
        const MarkSlot slot = markSlot(mark, time, end);
        k(slot.corner);
        if (animated(mark.style)) { k(slot.at); k(slot.length); }
        if (markRides(p, mark, time)) ride(k, p, mark.bind, time);
    }
    return quickHash(k.s);
}

std::vector<Stretch> stretches(const Project &p) {
    const Grid g(p);
    std::vector<std::int64_t> cuts;
    // Клип нужен с начала до конца, а в переходе — оба соседа весь переход
    struct Span { std::int64_t from, to; std::shared_ptr<const Clip> clip; };
    std::vector<Span> spans;
    p.each<Clip>([&](const Clip &c) {
        cuts.push_back(g.nearest(c.start));
        cuts.push_back(g.nearest(c.start + c.length));
        const auto me = p.get<Clip>(c.id);
        spans.push_back({cuts[cuts.size() - 2], cuts.back() + 1, me});      // время кадра и край клипа округляются по-разному
        if (!c.joinTo) return;
        if (const JoinSpan s = joinSpan(p, c)) {
            cuts.push_back(s.from);
            cuts.push_back(s.from + s.count);
            spans.push_back({s.from, s.from + s.count, me});
            spans.push_back({s.from, s.from + s.count, p.get<Clip>(s.right->id)});
        }
    });
    std::sort(spans.begin(), spans.end(), [](const Span &a, const Span &b) { return a.from < b.from; });
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
    std::vector<Stretch> r;
    std::vector<const Span *> here;                        // что может быть на экране: идём слева направо
    std::size_t next = 0;
    for (std::size_t i = 0; i + 1 < cuts.size(); ++i) {
        Stretch s{std::max<std::int64_t>(0, cuts[i]), cuts[i + 1], {}};
        if (s.from >= s.to) continue;
        for (; next < spans.size() && spans[next].from <= s.from; ++next) here.push_back(&spans[next]);
        std::erase_if(here, [&](const Span *x) { return x->to <= s.from; });
        ClipList only;
        for (const Span *x : here) if (std::none_of(only.begin(), only.end(), [&](const auto &c) { return c->id == x->clip->id; })) only.push_back(x->clip);
        for (const Layer &l : layersAt(p, g.time(s.from), &only)) s.clips.push_back(l.clip->id);
        if (s.clips.empty()) continue;
        if (!r.empty() && r.back().to == s.from && r.back().clips == s.clips) r.back().to = s.to;   // стык внутри перехода
        else r.push_back(std::move(s));
    }
    return r;
}

}  // namespace core
