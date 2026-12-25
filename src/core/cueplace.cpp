#include "cueplace.h"
#include <algorithm>

namespace core {
namespace {
// Дорожки субтитров снизу вверх
std::vector<std::shared_ptr<const Track>> lanesUp(const Project &p) {
    std::vector<std::shared_ptr<const Track>> v;
    p.each<Track>([&](const Track &t) { if (t.type == int(TrackType::Subs)) v.push_back(p.get<Track>(t.id)); });
    std::sort(v.begin(), v.end(), [](const auto &a, const auto &b) { return a->order > b->order; });
    return v;
}
char32_t folded(char32_t c) { return (c >= 'A' && c <= 'Z') || (c >= 0x410 && c <= 0x42F) ? c + 32 : c >= 0x400 && c <= 0x40F ? c + 80 : c; }
}  // namespace

bool hasCues(const Project &p) { bool r = false; p.each<Cue>([&](const Cue &) { r = true; }); return r; }

Loaded loadCues(const Project &p, const std::vector<std::vector<FileCue>> &files, bool replace, std::int64_t at, const Names &names) {
    Loaded r{p};
    Project &q = r.project;
    const Grid grid(p);
    const bool empty = !hasCues(p);
    std::vector<Id> free;                          // куда можно класть, снизу вверх
    if (replace || empty) {
        std::vector<Id> gone;
        for (const auto &t : lanesUp(p)) if (t->visible && !t->locked) free.push_back(t->id);
        p.each<Cue>([&](const Cue &c) { if (std::find(free.begin(), free.end(), c.track) != free.end()) gone.push_back(c.id); });
        for (const Id &id : gone) q.erase<Cue>(id);
    }
    const auto next = [&] {
        ++r.tracks;
        if (std::size_t(r.tracks) <= free.size()) return free[std::size_t(r.tracks - 1)];
        return addTrack(q, TrackType::Subs, names.of(TrackType::Subs), lanesUp(q).empty());
    };
    for (const auto &file : files) {
        std::vector<Id> lanes;
        for (const LaidCue &l : layCues(file, grid)) {
            while (int(lanes.size()) <= l.lane) lanes.push_back(next());
            const FileCue &f = file[l.cue];
            Cue c;
            c.id = Id::make();
            c.track = lanes[std::size_t(l.lane)];
            c.start = at ? grid.snap(at + l.start) : l.start;
            c.end = at ? grid.snap(at + l.end) : l.end;
            c.text = f.text.text;
            c.words = toJson(f.text.words);
            q.put(std::move(c));
            ++r.cues;
        }
    }
    // Лишние опустевшие; основная остаётся
    for (std::size_t i = std::size_t(r.tracks); i < free.size(); ++i) if (const auto t = q.get<Track>(free[i]); t && !t->main) q.erase<Track>(t->id);
    return r;
}

std::vector<SavedCue> cuesToSave(const Project &p) {
    struct One { SavedCue cue; std::size_t lane; };
    std::vector<One> all;
    const auto lanes = lanesUp(p);
    p.each<Cue>([&](const Cue &c) {
        for (std::size_t i = 0; i < lanes.size(); ++i)
            if (lanes[i]->id == c.track && lanes[i]->visible) all.push_back({{c.start, c.end, {c.text, wordsFrom(c.words, c.text.size())}}, i});
    });
    std::sort(all.begin(), all.end(), [](const One &a, const One &b) { return a.cue.start != b.cue.start ? a.cue.start < b.cue.start : a.lane != b.lane ? a.lane < b.lane : a.cue.end < b.cue.end; });
    std::vector<SavedCue> r;
    for (One &x : all) r.push_back(std::move(x.cue));
    return r;
}

bool nameBefore(std::string_view a, std::string_view b) {
    const std::u32string x = decode(a), y = decode(b);
    const auto digit = [](char32_t c) { return c >= '0' && c <= '9'; };
    std::size_t i = 0, k = 0;
    while (i < x.size() && k < y.size()) {
        if (digit(x[i]) && digit(y[k])) {
            const auto run = [&](const std::u32string &s, std::size_t &n) { while (n < s.size() && s[n] == '0') ++n; const std::size_t from = n; while (n < s.size() && digit(s[n])) ++n; return std::u32string_view(s).substr(from, n - from); };
            const auto m = run(x, i), n = run(y, k);
            if (m.size() != n.size()) return m.size() < n.size();
            if (m != n) return m < n;
            continue;
        }
        const char32_t c = folded(x[i++]), d = folded(y[k++]);
        if (c != d) return c < d;
    }
    if ((i < x.size()) != (k < y.size())) return k < y.size();
    return a < b;
}

}  // namespace core
