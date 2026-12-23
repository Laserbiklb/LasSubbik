#include "sequence.h"
#include "frameindex.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace core {

std::int64_t Grid::time(std::int64_t f) const { return scaled(f, kFlicks * den, num); }
std::int64_t Grid::nearest(std::int64_t t) const { return scaled(t, num, kFlicks * den); }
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

Value clipValue(const Clip &c, const std::string &name) {
    const Setting *s = setting(name);
    if (!s) return {};
    return s->b ? Value{{c.*s->a, c.*s->b}, {}} : Value{{c.*s->a}, {}};
}
void setClipValue(Clip &c, const std::string &name, const Value &v) {
    const Setting *s = setting(name);
    if (!s || v.n.size() != (s->b ? 2u : 1u)) return;
    c.*s->a = v.n[0];
    if (s->b) c.*s->b = v.n[1];
}
Limits clipLimits(const std::string &name) { const Setting *s = setting(name); return s ? s->limits : Limits{}; }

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

std::vector<Layer> collect(const Project &p, std::int64_t from, std::int64_t to, bool audio) {
    struct Row { double order; Layer layer; };
    std::vector<Row> rows;
    p.each<Clip>([&](const Clip &c) {
        if (c.start >= to || c.start + c.length <= from) return;
        const auto t = p.get<Track>(c.track);
        if (!t || audioTrack(*t) != audio || (audio ? t->muted : !t->visible)) return;
        auto m = p.get<Media>(c.media);
        if (!m) return;
        rows.push_back({t->order, {p.get<Clip>(c.id), std::move(m), insideFile(c, std::max(from, c.start))}});
    });
    // Меньше order — выше на таймлайне, рисуется последним
    std::sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) { return a.order != b.order ? a.order > b.order : a.layer.clip->id < b.layer.clip->id; });
    std::vector<Layer> r;
    for (Row &x : rows) r.push_back(std::move(x.layer));
    return r;
}
}  // namespace

std::vector<Layer> layersAt(const Project &p, std::int64_t time) { return collect(p, time, time + 1, false); }
std::vector<Layer> soundsIn(const Project &p, std::int64_t from, std::int64_t to) { return collect(p, from, to, true); }

namespace {
using TrackPtr = std::shared_ptr<const Track>;

std::vector<TrackPtr> tracks(const Project &p, TrackType type) {  // сверху вниз
    std::vector<TrackPtr> r;
    p.each<Track>([&](const Track &t) { if (t.type == int(type)) r.push_back(p.get<Track>(t.id)); });
    std::sort(r.begin(), r.end(), [](const TrackPtr &a, const TrackPtr &b) { return a->order < b->order; });
    return r;
}

}  // namespace

const std::string &Names::of(TrackType t) const { return t == TrackType::Video ? video : t == TrackType::Audio ? audio : t == TrackType::Subs ? subs : t == TrackType::Image ? image : masks; }

// Группы сверху вниз: субтитры, картинки, маски, видео, звук
Id addTrack(Project &p, TrackType type, const std::string &name, bool main) {
    static constexpr int rank[] = {3, 4, 0, 1, 2};
    double above = -1e6, below = 1e6;              // между чем встать
    int number = 1;
    p.each<Track>([&](const Track &t) {
        const int a = rank[std::clamp(t.type, 0, 4)], b = rank[int(type)];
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

Added addFiles(Project p, std::span<const NewFile> files, std::int64_t cursor, const Names &names) {
    Added r;
    if (!p.table(Kind::Track).size()) {
        addTrack(p, TrackType::Video, names.video, true);
        addTrack(p, TrackType::Video, names.video);
        addTrack(p, TrackType::Audio, names.audio, true);
        addTrack(p, TrackType::Audio, names.audio);
    }
    bool video = false;
    p.each<Media>([&](const Media &m) { video |= m.type == int(MediaType::Video); });
    if (!video)
        for (const NewFile &f : files)
            if (f.media.type == int(MediaType::Video)) {
                std::int64_t num, den;
                standardFps(f.fpsNum, f.fpsDen, num, den);
                p = withFps(std::move(p), num, den);
                ProjectSettings s = *p.settings();
                if (f.width > 0 && f.height > 0) { s.width = (f.width + 1) / 2 * 2; s.height = (f.height + 1) / 2 * 2; }
                p.put(s);
                break;
            }
    const Grid grid(p);
    const std::int64_t frame = grid.time(1);
    auto longEnough = [&](std::int64_t from, std::int64_t length) { return std::max(grid.snap(from + length) - from, frame); };
    auto media = [&](const NewFile &f) {           // тот же файл второй раз — та же запись
        Id same;
        p.each<Media>([&](const Media &m) { if (!f.media.path.empty() && m.path == f.media.path && m.size == f.media.size && m.print == f.media.print) same = m.id; });
        if (same) return same;
        Media m = f.media;
        m.id = Id::make();
        p.put(m);
        return m.id;
    };
    auto put = [&](const Id &track, const Id &m, std::int64_t start, std::int64_t length, Id link = {}) {
        Clip c;
        c.id = Id::make();
        c.track = track;
        c.media = m;
        c.link = link;
        c.start = start;
        c.length = length;
        p.put(c);
        return c.id;
    };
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
        const std::int64_t length = longEnough(start, f.media.duration);
        const Id m = media(f), link = f.sound ? Id::make() : Id{};
        r.clips.push_back(put(track, m, start, length, link));
        if (f.sound) put(place(p, TrackType::Audio, names.audio, start, start + length), m, start, length, link);
    }
    std::int64_t videoEnd = 0;
    p.each<Clip>([&](const Clip &c) { if (const auto t = p.get<Track>(c.track); t && t->type == int(TrackType::Video)) videoEnd = std::max(videoEnd, c.start + c.length); });
    std::int64_t soundAt = grid.snap(cursor), imageAt = soundAt;
    for (const NewFile &f : files) {
        if (f.media.type == int(MediaType::Audio)) {
            const std::int64_t length = std::max<std::int64_t>(f.media.duration, 1);  // одиночный звук — по своему отсчёту
            r.clips.push_back(put(place(p, TrackType::Audio, names.audio, soundAt, soundAt + length), media(f), soundAt, length));
            soundAt += length;
        } else if (f.media.type == int(MediaType::Image)) {
            const std::int64_t left = videoEnd - imageAt, five = 5 * kFlicks;
            const std::int64_t length = longEnough(imageAt, left >= kFlicks ? std::min(left, five) : five);
            const Id c = put(place(p, TrackType::Image, names.image, imageAt, imageAt + length), media(f), imageAt, length);
            if (f.width > 0 && f.height > 0) {     // не больше половины кадра и не крупнее, чем есть
                const auto s = p.settings();
                const double fit = std::min(double(s->width) / f.width, double(s->height) / f.height);
                Clip n = *p.get<Clip>(c);
                n.size = std::min(.5, 1 / fit);
                p.put(n);
            }
            r.clips.push_back(c);
            imageAt += length;
        }
    }
    if (!r.clips.empty()) r.start = p.get<Clip>(r.clips.front())->start;
    r.project = std::move(p);
    return r;
}

}  // namespace core
