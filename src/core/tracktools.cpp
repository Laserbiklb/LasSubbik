#include "tracktools.h"
#include "decor.h"
#include "arrange.h"
#include <algorithm>

namespace core {
namespace {
bool sound(const Track &t) { return t.type == int(TrackType::Audio); }

std::string cleaned(std::string s) {
    for (char &c : s) if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    const auto a = s.find_first_not_of(' '), b = s.find_last_not_of(' ');
    s = a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
    int count = 0;
    for (std::size_t i = 0; i < s.size(); ++i) if ((s[i] & 0xc0) != 0x80 && ++count > kTrackName) { s.resize(i); break; }
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
}

template <class F> void range(Project &p, F f) {
    ProjectSettings s = *p.settings();
    f(s);
    if (s.rangeIn != p.settings()->rangeIn || s.rangeOut != p.settings()->rangeOut) p.put(s);
}
}  // namespace

bool renameTrack(Project &p, const Id &id, std::string name) {
    const auto was = p.get<Track>(id);
    if (!was) return false;
    Track t = *was;
    name = cleaned(std::move(name));
    if (name.empty()) name = t.given.empty() ? t.name : t.given;
    if (name == t.name) return false;
    if (t.given.empty()) t.given = t.name;         // имя от программы запоминается при первой смене
    t.name = std::move(name);
    if (t.name == t.given) t.given.clear();
    p.put(t);
    return true;
}

Removal canRemove(const Project &p, const Id &id) {
    const auto t = p.get<Track>(id);
    if (!t) return Removal::Gone;
    if (t->locked) return Removal::Locked;
    if (t->type != int(TrackType::Video) && !sound(*t)) return Removal::Yes;
    int same = 0;
    p.each<Track>([&](const Track &x) { same += x.type == t->type; });
    return same > 1 ? Removal::Yes : Removal::Last;
}

bool removeTrack(Project &p, const Id &id) {
    if (canRemove(p, id) != Removal::Yes) return false;
    if (id == kMarkTrack) { WaterMark m = markOf(p); m.on = false; setMark(p, m); if (p.get<Track>(id)) p.erase<Track>(id); return true; }
    const Track t = *p.get<Track>(id);
    std::vector<Id> clips, cues, masks, drawings;
    p.each<Clip>([&](const Clip &c) { if (c.track == id) clips.push_back(c.id); });
    p.each<Cue>([&](const Cue &c) { if (c.track == id) cues.push_back(c.id); });
    p.each<Mask>([&](const Mask &c) { if (c.track == id) masks.push_back(c.id); });
    p.each<Drawing>([&](const Drawing &c) { if (c.track == id) drawings.push_back(c.id); });
    for (const Id &x : clips) p.erase<Clip>(x);
    for (const Id &x : cues) p.erase<Cue>(x);
    for (const Id &x : masks) p.erase<Mask>(x);
    for (const Id &x : drawings) p.erase<Drawing>(x);
    p.erase<Track>(id);
    // Кто тих под эту дорожку — больше не под кого
    std::vector<Track> under;
    p.each<Track>([&](const Track &x) { if (x.duck.under == id) under.push_back(x); });
    for (Track &x : under) { x.duck.under = {}; p.put(x); }
    if (t.main) {
        std::shared_ptr<const Track> best;
        p.each<Track>([&](const Track &x) { if (x.type == t.type && (!best || std::abs(x.order - t.order) < std::abs(best->order - t.order))) best = p.get<Track>(x.id); });
        if (best) { Track n = *best; n.main = true; p.put(n); }
    }
    return true;
}

int trackLine(const Rows &rows, const Id &id, int line) {
    int own = -1, sounds = 0;
    const int n = int(rows.rows.size());
    while (sounds < n && !sound(*rows.rows[std::size_t(sounds)]->track)) ++sounds;
    for (int i = 0; i < n; ++i) if (rows.rows[std::size_t(i)]->track->id == id) own = i;
    if (own < 0) return -1;
    line = own >= sounds ? std::clamp(line, sounds, n) : std::clamp(line, 0, sounds);
    return line == own || line == own + 1 ? -1 : line;
}

bool moveTrack(Project &p, const Rows &rows, const Id &id, int line) {
    line = trackLine(rows, id, line);
    if (line < 0) return false;
    const int n = int(rows.rows.size());
    const auto order = [&](int i) { return rows.rows[std::size_t(i)]->track->order; };
    Track t = *p.get<Track>(id);
    t.order = line == 0 ? order(0) - 1 : line == n ? order(n - 1) + 1 : (order(line - 1) + order(line)) / 2;
    p.put(t);
    // Между соседями не осталось места — номера раздаются заново
    if (line > 0 && line < n && !(order(line - 1) < t.order && t.order < order(line))) {
        std::vector<Id> list;
        for (int i = 0; i <= n; ++i) { if (i == line) list.push_back(id); if (i < n && !(rows.rows[std::size_t(i)]->track->id == id)) list.push_back(rows.rows[std::size_t(i)]->track->id); }
        for (std::size_t i = 0; i < list.size(); ++i) { Track x = *p.get<Track>(list[i]); x.order = double(i); p.put(x); }
    }
    return true;
}

void setTrackHeight(Project &p, const Id &id, int height) {
    const auto was = p.get<Track>(id);
    if (!was) return;
    Track t = *was;
    t.height = height <= 0 ? 0 : std::clamp(height, kLaneMin, kLaneMax);
    if (t.height != was->height) p.put(t);
}

void stepHeights(Project &p, const std::vector<Lane> &now, const Rows &rows, int by) {
    for (std::size_t i = 0; i < rows.rows.size() && i < now.size(); ++i) setTrackHeight(p, rows.rows[i]->track->id, std::max(kLaneMin, now[i].h + by));
}

Id addMarker(Project &p, std::int64_t at) {
    at = Grid(p).snap(std::max<std::int64_t>(0, at));
    Id there;
    p.each<Marker>([&](const Marker &m) { if (m.time == at) there = m.id; });
    if (there) return there;
    Marker m;
    m.id = Id::make();
    m.time = at;
    p.put(m);
    return m.id;
}

std::optional<Id> markerAt(const Project &p, std::int64_t from, std::int64_t to) {
    std::optional<Id> r;
    std::int64_t best = INT64_MAX;
    p.each<Marker>([&](const Marker &m) {
        const std::int64_t d = std::abs(m.time - (from + (to - from) / 2));
        if (m.time >= from && m.time <= to && d < best) { best = d; r = m.id; }
    });
    return r;
}

std::optional<Range> rangeOf(const Project &p) {
    if (!hasRange(p)) return {};
    const auto s = p.settings();
    const Range r{std::max<std::int64_t>(0, s->rangeIn), s->rangeOut < 0 ? projectEnd(p) : s->rangeOut};
    if (r.to - r.from < kShortest) return {};
    return r;
}
bool hasRange(const Project &p) { return p.settings()->rangeIn >= 0 || p.settings()->rangeOut >= 0; }
void setRangeStart(Project &p, std::int64_t at) { range(p, [&](ProjectSettings &s) { s.rangeIn = Grid(p).snap(std::max<std::int64_t>(0, at)); if (s.rangeOut >= 0 && s.rangeOut <= s.rangeIn) s.rangeOut = -1; }); }
void setRangeEnd(Project &p, std::int64_t at) { range(p, [&](ProjectSettings &s) { s.rangeOut = Grid(p).snap(std::max<std::int64_t>(0, at)); if (s.rangeIn >= s.rangeOut) s.rangeIn = -1; }); }
void clearRange(Project &p) { range(p, [](ProjectSettings &s) { s.rangeIn = s.rangeOut = -1; }); }

}  // namespace core
