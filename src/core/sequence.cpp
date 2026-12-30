#include "sequence.h"
#include "frameindex.h"
#include "join.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <utility>

namespace core {

std::int64_t Grid::time(std::int64_t f) const { return shift + scaled(f, kFlicks * den, num); }
std::int64_t Grid::nearest(std::int64_t t) const { return scaled(t - shift, num, kFlicks * den); }
std::int64_t Grid::frame(std::int64_t t) const {
    const std::int64_t n = nearest(t);
    return time(n) > t ? n - 1 : n;
}

void standardFps(std::int64_t num, std::int64_t den, std::int64_t &outNum, std::int64_t &outDen) {
    static constexpr std::int64_t all[][2] = {{15, 1}, {24000, 1001}, {24, 1}, {25, 1}, {30000, 1001}, {30, 1},
                                              {48, 1}, {50, 1}, {60000, 1001}, {60, 1}, {100, 1}, {120, 1}};
    outNum = 30;
    outDen = 1;
    if (num <= 0 || den <= 0) return;
    const double fps = double(num) / double(den);
    double best = std::numeric_limits<double>::max();
    for (const auto &f : all)
        if (const double d = std::abs(double(f[0]) / double(f[1]) - fps); d < best) { best = d; outNum = f[0]; outDen = f[1]; }
}

std::int64_t projectEnd(const Project &p) {
    std::int64_t end = 0;
    p.each<Clip>([&](const Clip &c) { end = std::max(end, c.start + c.length); });
    p.each<Cue>([&](const Cue &c) { end = std::max(end, c.end); });
    p.each<Mask>([&](const Mask &m) { end = std::max(end, m.end); });
    p.each<Drawing>([&](const Drawing &m) { end = std::max(end, m.end); });
    return end;
}

std::int64_t insideFile(const Clip &c, std::int64_t time) {
    const std::int64_t passed = c.speedNum == c.speedDen ? time - c.start : scaled(time - c.start, c.speedNum, c.speedDen);
    return c.reversed ? pieceEnd(c) - passed : c.in + passed;
}
std::int64_t pieceEnd(const Clip &c) { return c.out > c.in ? c.out : c.in + (c.speedNum == c.speedDen ? c.length : scaled(c.length, c.speedNum, c.speedDen)); }

namespace {
using Member = double Clip::*;
struct Setting { const char *name; Member a, b; Limits limits; };
const Setting kSettings[] = {
    {"size", &Clip::size, nullptr, {.01, 10}}, {"turn", &Clip::turn, nullptr, {-180, 180}}, {"place", &Clip::x, &Clip::y, {-6000, 6000}},
    {"opacity", &Clip::opacity, nullptr, {0, 1}}, {"left", &Clip::left, nullptr, {0, .99}}, {"right", &Clip::right, nullptr, {0, .99}},
    {"top", &Clip::top, nullptr, {0, .99}}, {"bottom", &Clip::bottom, nullptr, {0, .99}}};
const Setting *setting(const std::string &name) { for (const Setting &s : kSettings) if (name == s.name) return &s; return nullptr; }
}  // namespace

namespace {
// Настройка эффекта: номер в стопке и место числа; −1 — цвет
bool effectSetting(const Clip &c, const std::string &name, std::size_t &at, int &n) {
    int id;
    std::string set;
    if (!splitRow(name, id, set)) return false;
    for (at = 0; at < c.effects.size() && c.effects[at].id != id; ++at) {}
    if (at == c.effects.size()) return false;
    const auto &all = effectKind(c.effects[at].type).settings;
    n = -1;
    if (set == "color") return c.effects[at].type == EffectType::Key;
    for (n = 0; n < int(all.size()); ++n) if (set == all[std::size_t(n)].name) return true;
    return false;
}
void setEffect(Effect &e, int n, const Value &v) {
    if (n >= 0) { if (v.n.size() == 1) e.v[std::size_t(n)] = v.n[0]; }
    else if (v.n.size() >= 3) for (std::size_t i = 0; i < 3; ++i) e.color[i] = v.n[i];
}
}  // namespace

Value clipValue(const Clip &c, const std::string &name) {
    if (std::size_t at; true) if (int n; effectSetting(c, name, at, n)) {
        const Effect &e = c.effects[at];
        return n < 0 ? Value{{e.color[0], e.color[1], e.color[2]}, {}} : Value{{e.v[std::size_t(n)]}, {}};
    }
    const Setting *s = setting(name);
    if (!s) return {};
    return s->b ? Value{{c.*s->a, c.*s->b}, {}} : Value{{c.*s->a}, {}};
}
void setClipValue(Clip &c, const std::string &name, const Value &v) {
    if (std::size_t at; true) if (int n; effectSetting(c, name, at, n)) return setEffect(c.effects[at], n, v);
    const Setting *s = setting(name);
    if (!s || v.n.size() != (s->b ? 2u : 1u)) return;
    c.*s->a = v.n[0];
    if (s->b) c.*s->b = v.n[1];
}
Limits clipLimits(const std::string &name) { const Setting *s = setting(name); return s ? s->limits : Limits{}; }
Limits clipLimits(const Clip &c, const std::string &name) {
    std::size_t at;
    int n;
    if (!effectSetting(c, name, at, n)) return clipLimits(name);
    if (n < 0) return {0, 255};
    const EffectSetting &s = effectKind(c.effects[at].type).settings[std::size_t(n)];
    return {s.min, s.max};
}

Effect *effectOf(Clip &c, int id) { for (Effect &e : c.effects) if (e.id == id) return &e; return nullptr; }
namespace {
int freshId(const Clip &c) { int id = 0; for (const Effect &e : c.effects) id = std::max(id, e.id); return id + 1; }
void dropKeys(Clip &c, int id) {
    int x;
    std::string set;
    for (const std::string &n : c.keys.names()) if (splitRow(n, x, set) && x == id) c.keys.set(n, {});
}
}  // namespace
int addEffect(Clip &c, EffectType type, const Id &file) {
    if (c.effects.size() >= std::size_t(kMostEffects)) return 0;
    Effect e = usualEffect(type);
    e.id = freshId(c);
    if (type == EffectType::Grain) e.seed = std::uint32_t(Id::make().a >> 16) | 1;
    if (file) e.file = file.text();
    c.effects.push_back(std::move(e));
    return c.effects.back().id;
}
void dropEffect(Clip &c, int id) { std::erase_if(c.effects, [&](const Effect &e) { return e.id == id; }); dropKeys(c, id); }
void resetEffect(Clip &c, int id) {
    Effect *e = effectOf(c, id);
    if (!e) return;
    const Effect usual = usualEffect(e->type);
    e->v = usual.v;
    e->color = usual.color;
    dropKeys(c, id);
}
bool moveEffect(Clip &c, int id, int to) {
    const auto i = std::find_if(c.effects.begin(), c.effects.end(), [&](const Effect &e) { return e.id == id; });
    if (i == c.effects.end()) return false;
    const auto k = c.effects.begin() + std::clamp(to, 0, int(c.effects.size()) - 1);
    if (i == k) return false;
    if (i < k) std::rotate(i, i + 1, k + 1); else std::rotate(k, i, i + 1);
    return true;
}
EffectCopy copyEffect(const Clip &c, int id) {
    EffectCopy r;
    int x;
    std::string set;
    for (const Effect &e : c.effects) if (e.id == id) r.effect = e;
    for (const std::string &n : c.keys.names()) if (splitRow(n, x, set) && x == id) r.keys.set(n, *c.keys.find(n));
    return r;
}
int pasteEffect(Clip &c, const EffectCopy &from) {
    if (!from.effect.id || c.effects.size() >= std::size_t(kMostEffects)) return 0;
    Effect e = from.effect;
    e.id = freshId(c);
    int x;
    std::string set;
    for (const std::string &n : from.keys.names()) if (splitRow(n, x, set)) c.keys.set(effectRow(e.id, set.c_str()), *from.keys.find(n));
    c.effects.push_back(e);
    return e.id;
}

std::vector<EffectNow> effectsAt(const Clip &c, std::int64_t time, const Grid &g) {
    std::vector<EffectNow> r;
    for (const Effect &from : c.effects) {
        if (!from.on) continue;
        EffectNow x{from, 0};
        Effect &e = x.effect;
        const EffectKind &k = effectKind(e.type);
        if (k.animated && !c.keys.empty()) {
            for (std::size_t i = 0; i < k.settings.size(); ++i)
                if (const Row *row = c.keys.find(effectRow(e.id, k.settings[i].name)))
                    if (const Value v = valueAt(*row, time - c.start); v.n.size() == 1) e.v[i] = std::clamp(v.n[0], k.settings[i].min, k.settings[i].max);   // своя кривая перелетает за ключ
            if (e.type == EffectType::Key) if (const Row *row = c.keys.find(effectRow(e.id, "color"))) {
                setEffect(e, -1, valueAt(*row, time - c.start));
                for (double &v : e.color) v = std::clamp(v, 0., 255.);
            }
        }
        bool idle = false;
        switch (e.type) {
        case EffectType::Color: idle = std::all_of(e.v.begin(), e.v.end(), [](double v) { return v == 0; }); break;
        case EffectType::Cube: idle = e.v[0] == 0 || e.file.empty(); break;
        case EffectType::Sharpen: case EffectType::Blur: case EffectType::Edges: idle = e.v[0] == 0; break;
        case EffectType::Grain: idle = e.v[0] == 0; x.frame = g.frame(time) - g.nearest(c.start); break;
        case EffectType::Key: case EffectType::Mirror: break;
        }
        if (!idle) r.push_back(std::move(x));
    }
    return r;
}

Placement placementAt(const Clip &c, std::int64_t time) {
    Placement r{c.size, c.turn, c.x, c.y, c.opacity, c.left, c.right, c.top, c.bottom};
    if (!c.keys.empty()) {
        Clip n;                                    // только место, без остального клипа
        n.size = c.size; n.turn = c.turn; n.x = c.x; n.y = c.y; n.opacity = c.opacity;
        n.left = c.left; n.right = c.right; n.top = c.top; n.bottom = c.bottom;
        for (const Setting &s : kSettings) if (const Row *k = c.keys.find(s.name)) setClipValue(n, s.name, valueAt(*k, time - c.start));
        r = {n.size, n.turn, n.x, n.y, n.opacity, n.left, n.right, n.top, n.bottom};
    }
    // Своя кривая перелетает за ключ, а обрезки идут порознь: лишнее не выворачивает картинку
    r.size = std::max(r.size, 0.);
    r.opacity = std::clamp(r.opacity, 0., 1.);
    for (const auto x : {std::pair(&r.left, &r.right), std::pair(&r.top, &r.bottom)}) {
        *x.first = std::clamp(*x.first, 0., .99);
        *x.second = std::clamp(*x.second, 0., .99 - *x.first);
    }
    return r;
}

namespace {
bool audioTrack(const Track &t) { return t.type == int(TrackType::Audio); }

// only — известно, какие клипы могут быть здесь: весь проект не перебирается
template <class F> void eachClip(const Project &p, const ClipList *only, F f) {
    if (only) for (const auto &c : *only) f(*c);
    else p.each<Clip>(f);
}
std::vector<Layer> collect(const Project &p, std::int64_t from, std::int64_t to, bool audio, bool muted = false, const ClipList *only = nullptr) {
    struct Row { double order; Layer layer; };
    std::vector<Row> rows;
    eachClip(p, only, [&](const Clip &c) {
        if (c.start >= to || c.start + c.length <= from) return;
        const auto t = p.get<Track>(c.track);
        if (!t || audioTrack(*t) != audio || (audio ? c.off || (t->muted && !muted) : !t->visible)) return;
        auto m = p.get<Media>(c.media);
        if (!m) return;
        rows.push_back({t->order, {p.get<Clip>(c.id), std::move(m), insideFile(c, std::max(from, c.start)), c.start, c.start + c.length}});
    });
    // Меньше order — выше на таймлайне, рисуется последним
    std::sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) { return a.order != b.order ? a.order > b.order : a.layer.clip->id < b.layer.clip->id; });
    std::vector<Layer> r;
    for (Row &x : rows) r.push_back(std::move(x.layer));
    return r;
}
}  // namespace

std::vector<Layer> layersAt(const Project &p, std::int64_t time, const ClipList *only) {
    std::vector<Layer> r = collect(p, time, time + 1, false, false, only);
    const Grid g(p);
    const std::int64_t frame = g.frame(time);
    // Переходы: левый клип идёт дальше своего конца, правый начинается раньше
    eachClip(p, only, [&](const Clip &c) {
        if (!c.joinTo) return;
        const JoinSpan s = joinSpan(p, c);
        if (!s) return;
        const std::int64_t from = g.time(s.from), to = g.time(s.from + s.count);
        for (Layer &l : r) {                               // виден ли дольше сам клип, даже когда переход не сейчас
            if (l.clip->id == c.id) l.to = std::max(l.to, to);
            if (l.clip->id == s.right->id) l.from = std::min(l.from, from);
        }
        if (frame < s.from || frame >= s.from + s.count) return;
        const auto has = [&](const Id &id) { return std::find_if(r.begin(), r.end(), [&](const Layer &l) { return l.clip->id == id; }); };
        const bool before = has(c.id) != r.end();
        auto i = before ? has(c.id) : has(s.right->id);
        if (i == r.end()) return;                          // дорожка скрыта
        const Clip &other = before ? *s.right : c;
        auto m = p.get<Media>(other.media);
        if (!m) return;
        const Layer add{p.get<Clip>(other.id), std::move(m), insideFile(other, time), before ? from : other.start, before ? other.start + other.length : to};
        i = r.insert(before ? i + 1 : i, add);
        if (before) --i;
        i->join = c.joinType + 64 * c.joinSide;
        i->part = (double(frame - s.from) + .5) / double(s.count);
    });
    return r;
}
std::vector<Layer> soundsIn(const Project &p, std::int64_t from, std::int64_t to, bool muted) { return collect(p, from, to, true, muted); }

namespace {
using TrackPtr = std::shared_ptr<const Track>;

std::vector<TrackPtr> tracks(const Project &p, TrackType type) {  // сверху вниз
    std::vector<TrackPtr> r;
    p.each<Track>([&](const Track &t) { if (t.type == int(type)) r.push_back(p.get<Track>(t.id)); });
    std::sort(r.begin(), r.end(), [](const TrackPtr &a, const TrackPtr &b) { return a->order < b->order; });
    return r;
}

}  // namespace

const std::string &Names::of(TrackType t) const { return t == TrackType::Video ? video : t == TrackType::Audio ? audio : t == TrackType::Subs ? subs : t == TrackType::Image ? image : t == TrackType::Drawing ? drawings : masks; }

int rankOf(int type) { static constexpr int rank[] = {5, 6, 0, 2, 4, 3, 1}; return rank[std::clamp(type, 0, 6)]; }
Id addTrack(Project &p, TrackType type, const std::string &name, bool main) {
    double above = -1e6, below = 1e6;              // между чем встать
    int number = 1;
    p.each<Track>([&](const Track &t) {
        const int a = rankOf(t.type), b = rankOf(int(type));
        if (a < b || (a == b && type == TrackType::Audio)) above = std::max(above, t.order);
        else below = std::min(below, t.order);
        if (t.type == int(type)) ++number;
    });
    Track t;
    t.id = Id::make();
    t.type = int(type);
    t.name = name + " " + std::to_string(number);
    t.order = above <= -1e6 && below >= 1e6 ? 0 : above <= -1e6 ? below - 1 : below >= 1e6 ? above + 1 : (above + below) / 2;
    t.main = main;
    p.put(t);
    return t.id;
}

namespace {
bool freeAt(const Project &p, const Id &track, std::int64_t from, std::int64_t to) {
    bool r = true;
    p.each<Clip>([&](const Clip &c) { if (c.track == track && c.start < to && c.start + c.length > from) r = false; });
    return r;
}

// Первая незапертая свободная дорожка; нет — новая
Id place(Project &p, TrackType type, const std::string &name, std::int64_t from, std::int64_t to) {
    auto all = tracks(p, type);
    if (type != TrackType::Audio) std::reverse(all.begin(), all.end());
    for (const TrackPtr &t : all) if (!t->locked && freeAt(p, t->id, from, to)) return t->id;
    return addTrack(p, type, name);
}
}  // namespace

static Added added(Project p, std::span<const NewFile> files, std::int64_t cursor, const Names &names, const DropAt *drop) {
    Added r;
    bool bare = true;                                      // водяной знак могли включить и до первого файла
    p.each<Track>([&](const Track &t) { bare = bare && t.type == int(TrackType::Mark); });
    if (bare) {
        addTrack(p, TrackType::Video, names.video, true);      // остальные появятся, когда понадобятся
        addTrack(p, TrackType::Audio, names.audio, true);
    }
    bool video = false;
    p.each<Media>([&](const Media &m) { video |= m.type == int(MediaType::Video); });
    if (!video)
        for (const NewFile &f : files)
            if (f.media.type == int(MediaType::Video)) {
                std::int64_t num, den;
                standardFps(f.fpsNum, f.fpsDen, num, den);
                if (!p.settings()->rated) p = withFps(std::move(p), num, den);
                if (!p.settings()->sized && f.width > 0 && f.height > 0) {
                    const int w = (f.width + 1) / 2 * 2, h = (f.height + 1) / 2 * 2;
                    if (names.frame) p = names.frame(std::move(p), w, h);
                    ProjectSettings s = *p.settings();
                    s.width = w;
                    s.height = h;
                    p.put(s);
                }
                break;
            }
    const Grid grid(p);
    const std::int64_t frame = grid.time(1);
    auto longEnough = [&](std::int64_t from, std::int64_t length) { return std::max(grid.snap(from + length) - from, frame); };
    const auto fps = p.settings();
    const std::int64_t num = fps->fpsNum, den = fps->fpsDen;
    const auto lasts = [&](const NewFile &f) { return f.frames ? scaled(f.media.duration, f.fpsNum * den, f.fpsDen * num) : f.media.duration; };
    const auto even = [&](const Id &id, const NewFile &f) {        // одна картинка — один кадр проекта: разница уходит в скорость
        const std::int64_t a = num * f.fpsDen, b = den * f.fpsNum, g = std::gcd(a, b);
        if (!f.frames || a == b) return;
        Clip n = *p.get<Clip>(id);
        n.speedNum = a / g;
        n.speedDen = b / g;
        n.out = f.media.duration;
        p.put(n);
    };
    auto media = [&](const NewFile &f) {           // тот же файл второй раз — та же запись
        Id same;
        p.each<Media>([&](const Media &m) { if (!f.media.path.empty() && m.path == f.media.path && m.size == f.media.size && m.print == f.media.print) same = m.id; });
        if (same) return same;
        Media m = f.media;
        m.id = Id::make();
        p.put(m);
        return m.id;
    };
    auto put = [&](const Id &track, const Id &m, std::int64_t start, std::int64_t length, Id link = {}, bool sound = false) {
        Clip c;
        c.id = Id::make();
        c.track = track;
        c.media = m;
        c.link = link;
        c.start = start;
        c.length = length;
        if (sound) newFades(c);
        p.put(c);
        return c.id;
    };
    const auto half = [&](const Id &id, const NewFile &f) {        // картинка — не больше половины кадра и не крупнее, чем есть
        if (f.width <= 0 || f.height <= 0) return;
        const auto s = p.settings();
        const double fit = std::min(double(s->width) / f.width, double(s->height) / f.height);
        Clip n = *p.get<Clip>(id);
        n.size = std::min(.5, 1 / fit);
        p.put(n);
    };
    // Лист встаёт целиком в кадр, каждый слой — на свою дорожку и своё место; скрытый — на выключенную
    const auto layer = [&](const NewFile &f, std::int64_t at, std::int64_t length) {
        const Id track = addTrack(p, TrackType::Image, names.image);
        Track t = *p.get<Track>(track);
        t.given = std::exchange(t.name, f.sheet.name);     // сотрут имя — вернётся обычное
        t.visible = !f.sheet.hidden;
        p.put(t);
        const Id id = put(track, media(f), at, length);
        const auto s = p.settings();
        const double all = std::min(double(s->width) / f.sheet.width, double(s->height) / f.sheet.height);     // точек кадра в точке листа
        const double fit = std::min(double(s->width) / f.width, double(s->height) / f.height), k = std::min(s->width, s->height) / 1080.;
        Clip c = *p.get<Clip>(id);
        c.size = all / fit;
        c.x = (f.sheet.left + f.width / 2. - f.sheet.width / 2.) * all / k;
        c.y = (f.sheet.top + f.height / 2. - f.sheet.height / 2.) * all / k;
        c.opacity = f.sheet.opacity;
        p.put(c);
        r.clips.push_back(id);
    };
    int sheet = 0;                                 // чьи слои сейчас ставятся
    std::int64_t sheetAt = 0, sheetLength = 0;
    if (drop) {
        std::int64_t at = std::max<std::int64_t>(0, drop->at);
        const auto on = [&](TrackType type, std::int64_t from, std::int64_t to) {
            const auto t = p.get<Track>(drop->track);
            if (t && t->type == int(type) && !t->locked && freeAt(p, t->id, from, to)) return t->id;
            return place(p, type, names.of(type), from, to);
        };
        for (const NewFile &f : files) {
            const auto type = MediaType(f.media.type);
            if (type == MediaType::Cube) continue;
            if (f.sheet.number) {
                if (std::exchange(sheet, f.sheet.number) != f.sheet.number) { sheetAt = grid.snap(at); sheetLength = longEnough(sheetAt, 5 * kFlicks); at = sheetAt + sheetLength; }
                layer(f, sheetAt, sheetLength);
                continue;
            }
            if (type != MediaType::Audio) at = grid.snap(at);      // одиночный звук — точно туда, куда бросили
            const std::int64_t length = type == MediaType::Audio ? std::max<std::int64_t>(f.media.duration, 1) : longEnough(at, type == MediaType::Image ? 5 * kFlicks : lasts(f));
            const Id m = media(f), link = type == MediaType::Video && f.sound ? Id::make() : Id{};
            const TrackType kind = type == MediaType::Video ? TrackType::Video : type == MediaType::Audio ? TrackType::Audio : TrackType::Image;
            const Id c = put(on(kind, at, at + length), m, at, length, link, type == MediaType::Audio);
            if (link) put(on(TrackType::Audio, at, at + length), m, at, length, link, true);
            if (type == MediaType::Image) half(c, f);
            even(c, f);
            r.clips.push_back(c);
            at += length;
        }
        if (!r.clips.empty()) r.start = p.get<Clip>(r.clips.front())->start;
        r.project = std::move(p);
        return r;
    }
    // Сначала видео: по его концу встают картинки
    for (const NewFile &f : files) {
        if (f.media.type != int(MediaType::Video)) continue;
        Id track;
        const auto all = tracks(p, TrackType::Video);
        for (auto it = all.rbegin(); it != all.rend() && !track; ++it) if (!(*it)->locked) track = (*it)->id;
        if (!track) track = addTrack(p, TrackType::Video, names.video);
        std::int64_t start = 0;
        p.each<Clip>([&](const Clip &c) { if (c.track == track) start = std::max(start, c.start + c.length); });
        start = grid.snap(start);
        const std::int64_t length = longEnough(start, lasts(f));
        const Id m = media(f), link = f.sound ? Id::make() : Id{};
        r.clips.push_back(put(track, m, start, length, link));
        even(r.clips.back(), f);
        if (f.sound) put(place(p, TrackType::Audio, names.audio, start, start + length), m, start, length, link, true);
    }
    std::int64_t videoEnd = 0;
    p.each<Clip>([&](const Clip &c) { if (const auto t = p.get<Track>(c.track); t && t->type == int(TrackType::Video)) videoEnd = std::max(videoEnd, c.start + c.length); });
    std::int64_t soundAt = grid.snap(cursor), imageAt = soundAt;
    for (const NewFile &f : files) {
        if (f.media.type == int(MediaType::Audio)) {
            const std::int64_t length = std::max<std::int64_t>(f.media.duration, 1);  // одиночный звук — по своему отсчёту
            r.clips.push_back(put(place(p, TrackType::Audio, names.audio, soundAt, soundAt + length), media(f), soundAt, length, {}, true));
            soundAt += length;
        } else if (f.media.type == int(MediaType::Image)) {
            if (f.sheet.number && f.sheet.number == sheet) { layer(f, sheetAt, sheetLength); continue; }
            const std::int64_t left = videoEnd - imageAt, five = 5 * kFlicks;
            const std::int64_t length = longEnough(imageAt, left >= kFlicks ? std::min(left, five) : five);
            if (f.sheet.number) { sheet = f.sheet.number; sheetAt = imageAt; sheetLength = length; layer(f, imageAt, length); imageAt += length; continue; }
            const Id c = put(place(p, TrackType::Image, names.image, imageAt, imageAt + length), media(f), imageAt, length);
            half(c, f);
            r.clips.push_back(c);
            imageAt += length;
        }
    }
    if (!r.clips.empty()) r.start = p.get<Clip>(r.clips.front())->start;
    r.project = std::move(p);
    return r;
}
Added addFiles(Project p, std::span<const NewFile> files, std::int64_t cursor, const Names &names) { return added(std::move(p), files, cursor, names, nullptr); }
Added addFilesAt(Project p, std::span<const NewFile> files, const DropAt &where, const Names &names) { return added(std::move(p), files, where.at, names, &where); }

}  // namespace core
