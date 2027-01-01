#include "tracks.h"
#include "decor.h"
#include "files.h"
#include "mask.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace core {
namespace {
constexpr double kEase = .5;                       // сколько окон пустоты за концом ролика

Look lookOf(const Track &t, const Media *m) {
    static const std::string records = dataName("audio/recordings/");
    if (m && m->type == int(MediaType::Compound)) return Look::Compound;
    if (t.type == int(TrackType::Image) || (m && m->type == int(MediaType::Image))) return Look::Image;
    if (t.type != int(TrackType::Audio)) return Look::Video;
    if (m && m->path.rfind(records, 0) == 0) return Look::Record;
    return m && m->type == int(MediaType::Video) ? Look::Voice : Look::Music;
}

bool barOf(const Project &p, Kind k, const ObjectPtr &o, Id &track, Bar &b) {
    b.kind = k;
    b.id = o->id;
    b.what = o;
    if (k == Kind::Clip) {
        const auto &c = static_cast<const Clip &>(*o);
        const auto t = p.get<Track>(track = c.track);
        if (!t) return false;
        b.start = c.start;
        b.end = c.start + c.length;
        b.off = c.off;
        b.media = p.get<Media>(c.media);
        b.look = lookOf(*t, b.media.get());
    } else if (k == Kind::Cue) {
        const auto &c = static_cast<const Cue &>(*o);
        track = c.track; b.start = c.start; b.end = c.end; b.look = Look::Subs;
        if (const auto who = c.speaker ? p.get<Person>(c.speaker) : nullptr) b.tint = who->color;
    } else {
        const auto &c = static_cast<const Block &>(*o);
        track = c.track; b.start = c.start; b.end = c.end; b.look = k == Kind::Drawing ? Look::Drawing : Look::Mask;
    }
    return true;
}

std::string noteOf(const Project &p, const Track &t) { return t.id == kMarkTrack ? markOf(p).text : std::string(); }

bool earlier(const Bar &a, const Bar &b) { return a.start != b.start ? a.start < b.start : a.id < b.id; }

void close(TrackRow &r) {
    r.end = 0;
    for (const Bar &b : r.bars) r.end = std::max(r.end, b.end);
}

constexpr Kind kBarKinds[] = {Kind::Clip, Kind::Cue, Kind::Mask, Kind::Drawing};

// Строки этих дорожек заново; only пусто — все
std::map<Id, std::shared_ptr<TrackRow>> build(const Project &p, const std::set<Id> *only) {
    std::map<Id, std::shared_ptr<TrackRow>> r;
    p.each<Track>([&](const Track &t) {
        if (only && !only->count(t.id)) return;
        auto row = std::make_shared<TrackRow>();
        row->track = p.get<Track>(t.id);
        row->note = noteOf(p, t);
        r.emplace(t.id, std::move(row));
    });
    // Соседние клипы обычно с одной дорожки: ищем её один раз
    Id last;
    TrackRow *into = nullptr;
    for (const Kind k : kBarKinds)
        p.table(k).each([&](const ObjectPtr &o) {
            Bar b;
            Id track;
            const Id &own = k == Kind::Clip ? static_cast<const Clip &>(*o).track : k == Kind::Cue ? static_cast<const Cue &>(*o).track : static_cast<const Block &>(*o).track;
            if (!into || !(last == own)) {
                const auto i = r.find(own);
                into = i == r.end() ? nullptr : i->second.get();
                last = own;
            }
            if (into && barOf(p, k, o, track, b)) into->bars.push_back(std::move(b));
        });
    for (auto &[id, row] : r) { std::sort(row->bars.begin(), row->bars.end(), earlier); close(*row); }
    return r;
}

Rows ordered(std::vector<std::shared_ptr<const TrackRow>> v) {
    std::sort(v.begin(), v.end(), [](const auto &a, const auto &b) { return a->track->order != b->track->order ? a->track->order < b->track->order : a->track->id < b->track->id; });
    Rows r;
    r.rows = std::move(v);
    for (const auto &x : r.rows) r.end = std::max(r.end, x->end);
    return r;
}

double lengthOf(double end, double width, double scale) { return std::max(0., end - width / scale); }
}  // namespace

std::string barName(const Bar &b, const WayNames &ways) {
    std::string s;
    if (b.kind == Kind::Cue) s = static_cast<const Cue &>(*b.what).text;
    else if (b.kind == Kind::Drawing) s = static_cast<const Drawing &>(*b.what).name;
    else if (b.kind == Kind::Mask) s = ways[std::size_t(wayOf(static_cast<const Mask &>(*b.what)))];
    else if (b.media && b.media->type == int(MediaType::Compound)) s = b.media->name;
    else if (b.media) {
        s = b.media->path;
        if (const auto i = s.find_last_of("/\\"); i != std::string::npos) s.erase(0, i + 1);
    }
    for (char &c : s) if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    return s;
}

std::string barSpeed(const Bar &b) {
    if (b.kind != Kind::Clip) return {};
    const auto &c = static_cast<const Clip &>(*b.what);
    if (c.speedNum == c.speedDen && !c.reversed) return {};
    // До двух знаков, лишние нули не нужны
    const long long v = std::llround(double(c.speedNum) / double(c.speedDen) * 100);
    std::string s = std::to_string(v / 100);
    if (v % 100) { s += ','; s += char('0' + v % 100 / 10); if (v % 10) s += char('0' + v % 10); }
    return s + "×" + (c.reversed ? " назад" : "");
}

int barKeys(const Bar &b) {
    const Keys &k = b.kind == Kind::Clip ? static_cast<const Clip &>(*b.what).keys : b.kind == Kind::Cue ? static_cast<const Cue &>(*b.what).keys : static_cast<const Block &>(*b.what).keys;
    return int(k.frames().size());
}

std::size_t TrackRow::from(std::int64_t time) const {
    std::size_t i = std::size_t(std::upper_bound(bars.begin(), bars.end(), time, [](std::int64_t t, const Bar &b) { return t < b.start; }) - bars.begin());
    while (i > 0 && bars[i - 1].end > time) --i;
    return i;
}

const Bar *TrackRow::at(std::int64_t time) const {
    const auto i = from(time);
    return i < bars.size() && bars[i].start <= time ? &bars[i] : nullptr;
}

Rows rowsOf(const Project &p) {
    std::vector<std::shared_ptr<const TrackRow>> v;
    for (auto &[id, row] : build(p, nullptr)) v.push_back(std::move(row));
    return ordered(std::move(v));
}

Rows rowsOf(const Project &p, const Project &was, const Rows &before) {
    struct Patch { std::vector<const Change *> out, in; };
    const std::vector<Change> all = diff(was, p, false);
    std::map<Id, Patch> touched;
    std::set<Id> heads;                            // менялась сама дорожка
    const auto trackOf = [](const ObjectPtr &o) { return o->kind() == Kind::Clip ? static_cast<const Clip &>(*o).track : o->kind() == Kind::Cue ? static_cast<const Cue &>(*o).track : static_cast<const Block &>(*o).track; };
    for (const Change &c : all) {
        if (c.kind == Kind::Media || c.kind == Kind::Person) return rowsOf(p);
        if (c.kind == Kind::Settings && p.get<Track>(kMarkTrack)) heads.insert(kMarkTrack);      // сменился текст
        if (c.kind == Kind::Track) heads.insert(c.after ? c.after->id : c.before->id);
        if (c.kind != Kind::Clip && c.kind != Kind::Cue && c.kind != Kind::Mask && c.kind != Kind::Drawing) continue;
        if (c.before) touched[trackOf(c.before)].out.push_back(&c);
        if (c.after) touched[trackOf(c.after)].in.push_back(&c);
    }
    if (touched.empty() && heads.empty()) return before;
    std::map<Id, std::shared_ptr<const TrackRow>> now;
    for (const auto &r : before.rows) now.emplace(r->track->id, r);
    std::set<Id> anew;
    for (const Id &id : heads) {
        const auto t = p.get<Track>(id);
        if (!t) { now.erase(id); continue; }
        const auto i = now.find(id);
        if (i == now.end() || i->second->track->type != t->type) { anew.insert(id); continue; }
        auto r = std::make_shared<TrackRow>(*i->second);
        r->track = t;
        r->note = noteOf(p, *t);
        i->second = std::move(r);
    }
    for (auto &[id, c] : touched) {
        const auto i = now.find(id);
        if (!p.get<Track>(id) || anew.count(id)) continue;
        if (i == now.end() || c.out.size() + c.in.size() > 64) { anew.insert(id); continue; }
        auto r = std::make_shared<TrackRow>(*i->second);
        for (const Change *x : c.out) {
            Bar b;
            Id track;
            b.id = x->before->id;
            b.start = x->kind == Kind::Clip ? static_cast<const Clip &>(*x->before).start : x->kind == Kind::Cue ? static_cast<const Cue &>(*x->before).start : static_cast<const Block &>(*x->before).start;
            const auto at = std::lower_bound(r->bars.begin(), r->bars.end(), b, earlier);
            if (at != r->bars.end() && at->id == b.id) r->bars.erase(at);
        }
        for (const Change *x : c.in) {
            Bar b;
            Id track;
            if (barOf(p, x->kind, x->after, track, b)) r->bars.insert(std::lower_bound(r->bars.begin(), r->bars.end(), b, earlier), std::move(b));
        }
        close(*r);
        i->second = std::move(r);
    }
    if (!anew.empty()) for (auto &[id, row] : build(p, &anew)) now[id] = std::move(row);
    std::vector<std::shared_ptr<const TrackRow>> v;
    for (auto &[id, row] : now) v.push_back(std::move(row));
    return ordered(std::move(v));
}

// ---------------------------------------------------------------- высота дорожек

std::vector<Lane> lanes(const Rows &r, int height) {
    int left = height, free = 0;
    for (const auto &x : r.rows) if (x->track->height > 0) left -= std::clamp(x->track->height, kLaneMin, kLaneMax); else ++free;
    std::vector<Lane> l;
    int y = 0;
    for (const auto &x : r.rows) {
        int h = std::clamp(x->track->height, kLaneMin, kLaneMax);
        if (x->track->height <= 0) {
            h = std::clamp(left / free, x->track->type == int(TrackType::Audio) ? kLaneSound : kLaneLow, kLaneHigh);    // остаток от деления достаётся нижним: пустой полоски нет
            left -= h;
            --free;
        }
        l.push_back({y, h});
        y += h;
    }
    return l;
}

void openCurve(std::vector<Lane> &l, int row) {
    if (row < 0 || row >= int(l.size())) return;
    l[std::size_t(row)].below = kCurveHeight;
    for (std::size_t i = std::size_t(row) + 1; i < l.size(); ++i) l[i].y += kCurveHeight;
}

int lanesHeight(const std::vector<Lane> &l) { return l.empty() ? 0 : l.back().y + l.back().h + l.back().below; }

int lineAt(const std::vector<Lane> &l, int y) {
    int n = 0;
    while (n < int(l.size()) && y > l[std::size_t(n)].y + l[std::size_t(n)].h / 2) ++n;
    return n;
}

int laneAt(const std::vector<Lane> &l, int y) {
    if (y < 0) return -1;
    const auto i = std::upper_bound(l.begin(), l.end(), y, [](int v, const Lane &x) { return v < x.y + x.h; });
    return i == l.end() || y < i->y ? -1 : int(i - l.begin());
}

// ---------------------------------------------------------------- масштаб и прокрутка

double lowestScale(double end, double width) { return std::min(TimeView::kMin, fitView(end, width).scale); }

TimeView fitView(double end, double width) {
    if (end <= 0 || width <= 0) return {};
    return {0, std::min(TimeView::kMax, width * .96 / end)};
}

TimeView boundView(TimeView v, double end, double width) {
    v.scale = std::clamp(v.scale, lowestScale(end, width), TimeView::kMax);
    v.start = std::clamp(v.start, 0., std::max(0., end - width / v.scale * (1 - kEase)));
    return v;
}

TimeView zoomView(const TimeView &v, double scale, double px, double end, double width) {
    TimeView r = v;
    r.scale = std::clamp(scale, lowestScale(end, width), TimeView::kMax);
    r.start = v.at(px) - px / r.scale;
    return boundView(r, end, width);
}

TimeView centerView(TimeView v, double line, double end, double width) {
    v.start = std::clamp(line - width / 2 / v.scale, 0., lengthOf(end, width, v.scale));
    return v;
}

TimeView followView(TimeView v, double line, double end, double width) {
    const double x = v.x(line);
    return x >= 0 && x <= width / 2 ? v : centerView(v, line, end, width);
}

TimeView between(const TimeView &a, const TimeView &b, double k) {
    if (k <= 0) return a;
    if (k >= 1) return b;
    TimeView r;
    r.scale = a.scale * std::pow(b.scale / a.scale, k);
    // Время под неподвижной точкой одно и то же, если начало меняется вместе с шириной точки
    const double from = 1 / a.scale, to = 1 / b.scale;
    const double part = std::abs(from - to) < 1e-9 * from ? 1 - k : (1 / r.scale - to) / (from - to);
    r.start = b.start + (a.start - b.start) * part;
    return r;
}

double scaleToSlider(double scale, double lowest) { return std::clamp(std::log(scale / lowest) / std::log(TimeView::kMax / lowest), 0., 1.); }
double sliderToScale(double part, double lowest) { return lowest * std::pow(TimeView::kMax / lowest, std::clamp(part, 0., 1.)); }

}  // namespace core
