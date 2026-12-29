#include "cueplace.h"
#include "compound.h"
#include "cuestyle.h"
#include "montage.h"
#include "richtext.h"
#include "lead.h"
#include <algorithm>
#include <cmath>
#include <map>

namespace core {
static bool lockedTrack(const Project &p, const Id &track) { const auto t = p.get<Track>(track); return !t || t->locked; }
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

LaidCues loadCues(const Project &p, const std::vector<CueSource> &files, bool replace, const Names &names) {
    LaidCues r{p};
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
    for (const auto &[file, at] : files) {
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

Split splitCue(Project &p, const Id &id, std::size_t byte, Id *right) {
    const auto was = p.get<Cue>(id);
    if (!was || lockedTrack(p, was->track)) return Split::Short;
    const std::string &t = was->text;
    const auto space = [&](std::size_t i) { return t[i] == ' ' || t[i] == '\n' || t[i] == '\t'; };
    if (byte == kMiddle) {
        for (std::size_t i = 1; i + 1 < t.size(); ++i) if (space(i) && (byte == kMiddle || std::max(i, t.size() - i) < std::max(byte, t.size() - byte))) byte = i;
        if (byte == kMiddle) return Split::OneWord;
    }
    while (byte < t.size() && (static_cast<unsigned char>(t[byte]) & 0xC0) == 0x80) ++byte;       // не посреди буквы
    std::size_t a = std::min(byte, t.size()), b = a;
    while (a > 0 && space(a - 1)) --a;
    while (b < t.size() && space(b)) ++b;
    if (!a || b >= t.size()) return Split::OneWord;
    const Grid g(p);
    const std::int64_t first = g.nearest(was->start), last = g.nearest(was->end);
    if (last - first < 2) return Split::Short;
    const std::int64_t at = g.time(std::clamp(first + std::int64_t(std::llround(double(last - first) * double(a) / double(t.size()))), first + 1, last - 1));
    Project q = p;
    std::vector<Id> r;
    if (cutPiece(q, id, at, &r) != Cut::Done || r.empty()) return Split::Short;
    const auto all = wordsFrom(was->words, t.size());
    const auto part = [&](const Id &to, std::size_t from, std::size_t end, bool original) {
        Cue c = *q.get<Cue>(to);
        c.text = t.substr(from, end - from);
        std::vector<WordSpan> words;
        for (WordSpan w : all) { w.from = std::max(w.from, from); w.to = std::min(w.to, end); if (w.from < w.to) words.push_back({w.from - from, w.to - from, w.look}); }
        c.words = words.empty() ? Json() : toJson(words);
        if (!original) c.original.clear();
        q.put(std::move(c));
    };
    part(id, 0, a, true);
    part(r.front(), b, t.size(), false);
    if (right) *right = r.front();
    p = std::move(q);
    return Split::Done;
}

Id nextCue(const Project &p, const Id &id) {
    const auto c = p.get<Cue>(id);
    std::shared_ptr<const Cue> next;
    if (c) p.each<Cue>([&](const Cue &x) { if (x.track == c->track && !(x.id == id) && x.start >= c->end && (!next || x.start < next->start)) next = p.get<Cue>(x.id); });
    return next ? next->id : Id{};
}

bool joinCue(Project &p, const Id &id) {
    const auto a = p.get<Cue>(id);
    const auto b = a ? p.get<Cue>(nextCue(p, id)) : nullptr;
    if (!b || lockedTrack(p, a->track)) return false;
    Cue n = *a;
    const std::string gap = a->text.empty() || b->text.empty() ? "" : " ";
    n.text = a->text + gap + b->text;
    auto words = wordsFrom(a->words, a->text.size());
    for (WordSpan w : wordsFrom(b->words, b->text.size())) { w.from += a->text.size() + gap.size(); w.to += a->text.size() + gap.size(); words.push_back(w); }
    n.words = words.empty() ? Json() : toJson(words);
    if (!b->original.empty()) n.original = a->original.empty() ? b->original : a->original + " " + b->original;
    n.end = b->end;
    p.erase<Cue>(b->id);
    p.put(std::move(n));
    settleGroups(p);
    return true;
}

Id addCue(Project &p, std::int64_t at, const std::string &text, const Names &names, std::int64_t length, const Id &lane) {
    const Grid g(p);
    Cue c;
    c.id = Id::make();
    c.start = g.snap(std::max<std::int64_t>(0, at));
    c.end = std::max(g.time(g.nearest(c.start) + 1), g.snap(c.start + length));
    c.text = text;
    // Его двигают и красят отдельно от всех субтитров. Место уже занято другой надписью — встаёт рядом, а не поверх неё
    CueStyle own = generalStyle(p);
    for (int tries = 0; tries < 12; ++tries) {
        bool busy = false;
        p.each<Cue>([&](const Cue &x) {
            if (busy || x.start >= c.end || c.start >= x.end) return;
            const CueStyle s = styleOf(p, x);
            busy = s.edge == own.edge && std::abs(s.side - own.side) < 1 && std::abs(s.offset - own.offset) < own.size * .6;
        });
        if (!busy) break;
        own.offset += own.size * 1.3;
    }
    c.style = toJson(own);
    auto lanes = lanesUp(p);
    std::stable_partition(lanes.begin(), lanes.end(), [&](const auto &t) { return t->id == lane; });
    for (const auto &t : lanes) {
        if (t->locked || !t->visible || c.track) continue;
        bool free = true;
        p.each<Cue>([&](const Cue &x) { if (x.track == t->id && x.start < c.end && c.start < x.end) free = false; });
        if (free) c.track = t->id;
    }
    if (!c.track) c.track = addTrack(p, TrackType::Subs, names.of(TrackType::Subs), lanesUp(p).empty());
    p.put(c);
    return c.id;
}

std::set<Id> copyAbove(Project &p, const std::set<Id> &cues, const Names &names) {
    std::set<Id> r;
    std::map<Id, Id> copies;                       // маска скопирована вместе с привязанными — копии едут за копией
    std::map<Id, Id> lanes;                        // дорожка → новая над ней
    const auto copy = [&](const auto &c) {
        const auto t = p.get<Track>(c.track);
        if (!t || t->locked) return;
        const auto type = TrackType(t->type);
        Id &over = lanes[t->id];
        if (!over) {
            double next = -1e6;                    // ближайшая дорожка выше: порядок меньше
            p.each<Track>([&](const Track &x) { if (x.order < t->order) next = std::max(next, x.order); });
            over = addTrack(p, type, names.of(type));
            Track n = *p.get<Track>(over);
            n.order = next <= -1e6 ? t->order - 1 : (next + t->order) / 2;
            p.put(std::move(n));
        }
        auto n = c;
        n.id = Id::make();
        n.track = over;
        n.group = {};
        if constexpr (requires { n.joinTo; }) { n.joinTo = {}; n.joinLength = 0; }
        r.insert(n.id);
        copies[c.id] = n.id;
        p.put(std::move(n));
    };
    for (const Id &id : cues) {
        if (const auto c = p.get<Cue>(id)) copy(*c);
        else if (const auto m = p.get<Mask>(id)) copy(*m);
        else if (const auto d = p.get<Drawing>(id)) copy(*d);
        else if (const auto k = p.get<Clip>(id)) if (const auto t = p.get<Track>(k->track); t && t->type == int(TrackType::Image)) copy(*k);
    }
    rebind(p, copies);
    return r;
}

Retimed retime(Project &p, const Id &id, std::int64_t start, std::int64_t end) {
    const auto was = p.get<Cue>(id);
    if (!was) return Retimed::Same;
    const Grid g(p);
    start = g.snap(start);
    end = g.snap(end);
    // Соседи по дорожке
    std::int64_t left = 0, right = INT64_MAX;
    p.each<Cue>([&](const Cue &x) {
        if (!(x.track == was->track) || x.id == id) return;
        if (x.end <= was->start) left = std::max(left, x.end);
        if (x.start >= was->end) right = std::min(right, x.start);
    });
    if (start == was->start && end == was->end) return Retimed::Same;
    Cue c = *was;
    if (start - was->start == end - was->end) {
        if (start < 0) { end -= start; start = 0; }
        bool free = true;
        p.each<Cue>([&](const Cue &x) { if (x.track == was->track && !(x.id == id) && x.start < end && start < x.end) free = false; });
        if (!free) return Retimed::NoRoom;
    } else {
        start = std::max(start, left);
        end = std::min(end, right);
        if (end < g.time(g.nearest(start) + 1)) return Retimed::Short;
        // Ключи при подрезке остаются на своих кадрах
        if (const std::int64_t by = start - was->start) c.keys.each([&](Row &r) { for (AnimKey &a : r.keys) a.at -= by; });
    }
    if (start == was->start && end == was->end) return Retimed::Same;
    c.start = start;
    c.end = end;
    p.put(std::move(c));
    return Retimed::Done;
}

namespace {
struct OneCue { SavedCue cue; std::size_t lane; };
// Реплики вида и всего, что внутри видимых составных клипов, своим временем снаружи
void gather(const Project &p, std::vector<OneCue> &all, int depth) {
    const auto lanes = lanesUp(p);
    p.each<Cue>([&](const Cue &c) {
        for (std::size_t i = 0; i < lanes.size(); ++i)
            if (lanes[i]->id == c.track && lanes[i]->visible) all.push_back({{c.start, c.end, {c.text, wordsFrom(c.words, c.text.size())}}, i});
    });
    if (depth > 16) return;
    const Grid g(p);
    p.each<Clip>([&](const Clip &c) {
        const auto t = p.get<Track>(c.track);
        if (!t || !t->visible || c.off || t->type == int(TrackType::Audio) || !isCompound(p, c)) return;
        const auto in = contentOf(p, c.media);
        if (!in) return;
        std::vector<OneCue> inner;
        gather(*in, inner, depth + 1);
        for (OneCue &x : inner) {
            std::int64_t a = outside(c, x.cue.start), b = outside(c, x.cue.end);
            if (a > b) std::swap(a, b);
            a = g.snap(std::max(a, c.start));
            b = g.snap(std::min(b, c.start + c.length));
            if (a >= b) continue;
            x.cue.start = a;
            x.cue.end = b;
            all.push_back(std::move(x));
        }
    });
}
}  // namespace

std::vector<SavedCue> cuesToSave(const Project &p) {
    std::vector<OneCue> all;
    gather(p, all, 0);
    std::sort(all.begin(), all.end(), [](const OneCue &a, const OneCue &b) { return a.cue.start != b.cue.start ? a.cue.start < b.cue.start : a.lane != b.lane ? a.lane < b.lane : a.cue.end < b.cue.end; });
    std::vector<SavedCue> r;
    for (OneCue &x : all) r.push_back(std::move(x.cue));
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
