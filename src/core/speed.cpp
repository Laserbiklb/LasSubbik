#include "speed.h"
#include "join.h"
#include "mask.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <set>

namespace core {
namespace {

Speed reduced(std::int64_t a, std::int64_t b) { const std::int64_t g = std::gcd(a, b); return g ? Speed{a / g, b / g} : Speed{}; }
std::int64_t piece(const Clip &c) { return pieceEnd(c) - c.in; }
bool isVideo(const Project &p, const Clip &c) {
    const auto t = p.get<Track>(c.track);
    const auto m = p.get<Media>(c.media);
    return t && t->type == int(TrackType::Video) && m && (m->type == int(MediaType::Video) || m->type == int(MediaType::Compound));
}
bool locked(const Project &p, const Id &track) { const auto t = p.get<Track>(track); return t && t->locked; }

// За время этого клипа на другой видимой дорожке есть чужое видео
bool blocked(const Project &p, const Clip &c, std::span<const Id> chosen) {
    bool r = false;
    p.each<Clip>([&](const Clip &o) {
        if (r || o.track == c.track || o.start >= c.start + c.length || o.start + o.length <= c.start || !isVideo(p, o)) return;
        r = p.get<Track>(o.track)->visible && std::find(chosen.begin(), chosen.end(), o.id) == chosen.end();
    });
    return r;
}

// Клип был от a до b, стал длиной now
struct Stretched {
    std::int64_t a = 0, b = 0, now = 0;
    bool together = true, shift = true;            // shift — то, что позже b, сдвигается
    std::int64_t inner(std::int64_t t) const { return a + scaled(t - a, now, b - a); }
    std::int64_t after(std::int64_t t) const { return shift ? t + now - (b - a) : t; }
    std::int64_t at(std::int64_t t, bool end = false) const { return t <= a ? t : t < b || (end && t == b) ? inner(t) : after(t); }
};

// Ключи на новых местах. Попали на один кадр: у рядов с ключом на каждом кадре остаётся ближайший,
// у остальных второй уходит на следующий свободный кадр
template <class F> void moveKeys(Keys &keys, const Grid &g, std::int64_t was, std::int64_t now, F to) {
    keys.each([&](Row &r) {
        bool dense = r.keys.size() > 2;
        for (std::size_t i = 1; dense && i < r.keys.size(); ++i) dense = g.nearest(was + r.keys[i].at) - g.nearest(was + r.keys[i - 1].at) <= 1;
        std::vector<AnimKey> out;
        std::int64_t last = 0, miss = 0;
        for (AnimKey &k : r.keys) {
            const std::int64_t t = to(was + k.at);
            std::int64_t f = g.nearest(t);
            const std::int64_t d = std::abs(g.time(f) - t);
            if (!out.empty() && f <= last) {
                if (dense) { if (d >= miss) continue; out.pop_back(); f = last; }
                else f = last + 1;
            }
            last = f;
            miss = d;
            k.at = g.time(f) - now;
            out.push_back(std::move(k));
        }
        r.keys = std::move(out);
    });
}

// Кто на чьё место попал: уходит на ближайшую свободную незапертую видимую дорожку своего вида выше, нет такой — на новую
struct Settler {
    struct Item { Kind kind; Id id; std::int64_t from, to; int rank; };   // rank: 0 не двигали, 1 сам клип, 2 сдвинут
    Project &p;
    const Names &names;
    std::map<Id, std::vector<Item>> on;                                   // по дорожкам

    void run(const std::set<Id> &own, const std::set<Id> &moved) {
        std::vector<Id> all;
        const auto add = [&](Kind k, const Object &o, const Id &track, std::int64_t from, std::int64_t to) {
            on[track].push_back({k, o.id, from, to, own.count(o.id) ? 1 : moved.count(o.id) ? 2 : 0});
        };
        p.each<Clip>([&](const Clip &c) { add(Kind::Clip, c, c.track, c.start, c.start + c.length); });
        p.each<Cue>([&](const Cue &c) { add(Kind::Cue, c, c.track, c.start, c.end); });
        p.each<Mask>([&](const Mask &c) { add(Kind::Mask, c, c.track, c.start, c.end); });
        p.each<Drawing>([&](const Drawing &c) { add(Kind::Drawing, c, c.track, c.start, c.end); });
        p.each<Track>([&](const Track &t) { all.push_back(t.id); });
        const auto before = [](const Item &x, const Item &y) { return x.from != y.from ? x.from < y.from : x.rank < y.rank; };
        for (const Id &track : all) {
            auto &list = on[track];
            std::sort(list.begin(), list.end(), before);
            std::vector<Item> stay, go;
            for (const Item &x : list) {
                while (!stay.empty() && stay.back().to > x.from) {         // пересеклись: уходит сдвинутый, из двух — более поздний
                    if (x.rank >= stay.back().rank || !stay.back().rank) break;
                    go.push_back(stay.back());
                    stay.pop_back();
                }
                if (!stay.empty() && stay.back().to > x.from && x.rank) go.push_back(x);
                else stay.push_back(x);
            }
            list = std::move(stay);
            std::sort(go.begin(), go.end(), before);
            for (const Item &x : go) lift(track, x);
        }
    }
    void lift(const Id &from, const Item &x) {
        const Track was = *p.get<Track>(from);
        std::vector<std::shared_ptr<const Track>> above;
        p.each<Track>([&](const Track &t) { if (t.type == was.type && !t.locked && t.visible && t.order < was.order) above.push_back(p.get<Track>(t.id)); });
        std::sort(above.begin(), above.end(), [](const auto &a, const auto &b) { return a->order > b->order; });
        Id to;
        for (const auto &t : above) {
            const auto &list = on[t->id];
            if (std::none_of(list.begin(), list.end(), [&](const Item &y) { return y.from < x.to && y.to > x.from; })) { to = t->id; break; }
        }
        if (!to) to = addTrack(p, TrackType(was.type), names.of(TrackType(was.type)));
        auto &list = on[to];
        list.push_back(x);
        std::sort(list.begin(), list.end(), [](const Item &a, const Item &b) { return a.from < b.from; });
        if (x.kind == Kind::Clip) { Clip c = *p.get<Clip>(x.id); c.track = to; p.put(c); }
        else if (x.kind == Kind::Cue) { Cue c = *p.get<Cue>(x.id); c.track = to; p.put(c); }
        else if (x.kind == Kind::Drawing) { Drawing c = *p.get<Drawing>(x.id); c.track = to; p.put(c); }
        else { Mask c = *p.get<Mask>(x.id); c.track = to; p.put(c); }
    }
};

// Клип с новой скоростью. start — его новое начало
Clip paced(const Project &p, const Clip &c, const Pace &pace, std::int64_t start) {
    Clip n = c;
    const Grid g(p);
    Speed s = pace.speed;
    const std::int64_t length = lengthAt(p, c, s);
    n.out = pieceEnd(c);
    n.start = start;
    n.length = length;
    n.speedNum = s.num;
    n.speedDen = s.den;
    n.reversed = pace.reversed;
    n.keepPitch = pace.keepPitch;
    moveKeys(n.keys, g, c.start, start, [&](std::int64_t t) { return start + scaled(t - c.start, length, c.length); });
    return n;
}

// Сцеплённый звук: стоит там, где у видео тот же миг файла
Clip follow(const Project &p, const Clip &a, const Clip &was, const Clip &now) {
    Clip n = a;
    const Grid g(p);
    const bool same = a.speedNum == was.speedNum && a.speedDen == was.speedDen && a.reversed == was.reversed;
    n.out = pieceEnd(a);
    n.speedNum = now.speedNum;
    n.speedDen = now.speedDen;
    n.reversed = now.reversed;
    n.keepPitch = now.keepPitch;
    // Края совпадали с краями видео — и дальше совпадают
    std::int64_t from = a.start, to = a.start + a.length;
    const std::int64_t end = was.start + was.length;
    if (was.reversed != now.reversed) { const std::int64_t f = was.start + end - to; to = was.start + end - from; from = f; }
    const auto place = [&](std::int64_t t) { return t == was.start ? now.start : t == end ? now.start + now.length : g.snap(now.start + scaled(t - was.start, now.length, was.length)); };
    const bool exactFrom = from == was.start, exactTo = to == end;
    n.start = place(from);
    std::int64_t last = std::max(place(to), n.start + g.time(1));
    if (n.start < 0) n.start = 0;                  // отражённое начало ушло за ноль: лишнее обрезается
    last = std::max(last, n.start + g.time(1));
    n.length = last - n.start;
    if (!same) {                                   // раньше шёл иначе (дорожка была заперта): остаётся весь свой кусок
        const std::int64_t whole = scaled(n.out - n.in, n.speedDen, n.speedNum);
        n.length = std::max(g.snap(n.start + whole) - n.start, g.time(1));
    }
    if (same && !(exactFrom && exactTo)) {
        // Край не у видео: место в файле — то же, что у картинки в этот миг
        const std::int64_t shift = insideFile(a, was.start) - insideFile(was, was.start);
        const std::int64_t x = insideFile(now, n.start) + shift, y = insideFile(now, last) + shift;
        n.in = std::min(x, y);
        n.out = std::max(x, y);
    }
    return n;
}

}  // namespace

std::int64_t lengthAt(const Project &p, const Clip &c, Speed &s) {
    const Grid g(p);
    const std::int64_t whole = piece(c), first = g.nearest(c.start);
    const Speed old{c.speedNum, c.speedDen};
    if (s.num <= 0 || s.den <= 0) s = old;
    if (s.value() < kSlowest) s = {1, 10};
    if (s.value() > kFastest) s = {10, 1};
    s = reduced(s.num, s.den);
    const std::int64_t least = (g.num + 10 * g.den - 1) / (10 * g.den);    // 0,1 с, вверх до кадра
    std::int64_t n = g.nearest(c.start + scaled(whole, s.den, s.num)) - first;
    if (n < least) {
        const std::int64_t have = std::max<std::int64_t>(1, g.nearest(c.start + c.length) - first);
        if (have <= least && s.value() >= old.value()) { n = have; s = old; }   // уже короче предела: быстрее некуда
        else { n = least; if (const Speed most = reduced(whole, g.time(first + least) - g.time(first)); most.value() < s.value()) s = most; }
    }
    return g.time(first + n) - g.time(first);
}

Speed speedFor(const Project &p, const Clip &c, std::int64_t length) {
    const Grid g(p);
    const std::int64_t whole = piece(c), first = g.nearest(c.start);
    const std::int64_t least = (g.num + 10 * g.den - 1) / (10 * g.den);
    const auto time = [&](std::int64_t n) { return g.time(first + n) - g.time(first); };
    std::int64_t n = std::max(least, g.nearest(c.start + length) - first);
    while (n > least && double(whole) / double(time(n)) < kSlowest) n = std::min(n - 1, g.nearest(c.start + whole * 10) - first);
    while (double(whole) / double(time(n)) > kFastest) n = std::max(n + 1, g.nearest(c.start + whole / 10) - first);
    return reduced(whole, time(n));
}

bool onlyItself(const Project &p, std::span<const Id> clips) {
    return std::any_of(clips.begin(), clips.end(), [&](const Id &id) { const auto c = p.get<Clip>(id); return c && blocked(p, *c, clips); });
}

Pace paceOf(const Clip &c) { return {{c.speedNum, c.speedDen}, c.reversed, c.keepPitch}; }

Paced repace(Project p, std::span<const Id> clips, const std::function<void(Pace &)> &change, const PaceRules &rules, const Names &names) {
    std::vector<std::pair<Clip, Pace>> all;
    for (const Id &id : clips) if (const auto c = p.get<Clip>(id)) { Pace x = paceOf(*c); change(x); all.push_back({*c, x}); }
    const auto same = [](const Pace &a, const Pace &b) { return a.speed.num * b.speed.den == b.speed.num * a.speed.den && a.reversed == b.reversed && a.keepPitch == b.keepPitch; };
    if (std::all_of(all.begin(), all.end(), [&](const auto &x) { return same(x.second, all.front().second); })) return all.empty() ? Paced{std::move(p), {}} : setPace(std::move(p), clips, all.front().second, rules, names);
    // Скорости разные: слева направо, каждый со своей
    std::sort(all.begin(), all.end(), [](const auto &a, const auto &b) { return a.first.start != b.first.start ? a.first.start < b.first.start : a.first.id < b.first.id; });
    Paced r{std::move(p), {}};
    for (const auto &[c, pace] : all) {
        Paced one = setPace(std::move(r.project), std::span(&c.id, 1), pace, rules, names);
        r.project = std::move(one.project);
        for (auto &f : one.steps) r.steps.push_back(std::move(f));
    }
    return r;
}

Paced setPace(Project p, std::span<const Id> clips, const Pace &pace, const PaceRules &rules, const Names &names) {
    Paced r;
    const Grid g(p);
    const std::int64_t frame = g.time(1);
    std::vector<Clip> todo;
    for (const Id &id : clips)
        if (const auto c = p.get<Clip>(id); c && isVideo(p, *c) && !locked(p, c->track) && c->length > 0) todo.push_back(*c);
    std::sort(todo.begin(), todo.end(), [](const Clip &a, const Clip &b) { return a.start != b.start ? a.start < b.start : a.id < b.id; });
    todo.erase(std::unique(todo.begin(), todo.end(), [](const Clip &a, const Clip &b) { return a.id == b.id; }), todo.end());
    std::vector<Id> chosen;
    for (const Clip &c : todo) chosen.push_back(c.id);
    // Слева направо; пересекающиеся по времени — одна группа
    std::vector<std::vector<Id>> groups;
    std::int64_t reach = 0;
    for (const Clip &c : todo) {
        if (groups.empty() || c.start >= reach) groups.emplace_back();
        groups.back().push_back(c.id);
        reach = std::max(reach, c.start + c.length);
    }
    for (const auto &group : groups) {
        const Project was = p;
        std::vector<Clip> own;
        for (const Id &id : group) own.push_back(*was.get<Clip>(id));
        const Clip lead = *std::max_element(own.begin(), own.end(), [&](const Clip &a, const Clip &b) { return was.get<Track>(a.track)->order < was.get<Track>(b.track)->order; });
        Speed s = pace.speed;
        const std::int64_t length = lengthAt(was, lead, s);
        const bool alone = blocked(was, lead, chosen);
        const Stretched f{lead.start, lead.start + lead.length, length, rules.together && !alone, !alone && (rules.closeGaps || length > lead.length)};
        std::set<Id> mine, moved;
        for (const Clip &c : own) {
            const Clip n = paced(was, c, pace, c.start <= lead.start ? c.start : g.snap(f.at(c.start)));
            p.put(n);
            mine.insert(c.id);
            if (c.link)
                was.each<Clip>([&](const Clip &a) {
                    if (a.link != c.link || a.id == c.id || isVideo(was, a) || locked(was, a.track)) return;
                    p.put(follow(was, a, c, n));
                    mine.insert(a.id);
                });
        }
        if (!alone) {
            // Реплики, маски и картинки
            const auto spanOf = [&](std::int64_t &from, std::int64_t &to, Keys &keys) {
                const std::int64_t start = from;
                if (!f.together) {
                    if (from < f.b || !f.shift || f.now == f.b - f.a) return false;
                    from = f.after(from);
                    to = f.after(to);
                    return true;
                }
                if (to <= f.a) return false;
                const bool later = start >= f.b;
                if (later) { if (f.after(from) == from) return false; from = f.after(from); to = f.after(to); return true; }   // целиком позже: сдвиг на целые кадры
                from = g.snap(f.at(from));
                to = std::max(g.snap(f.at(to, true)), from + frame);
                moveKeys(keys, g, start, from, [&](std::int64_t t) { return f.at(t, true); });
                return true;
            };
            was.each<Cue>([&](const Cue &c) { if (locked(was, c.track)) return; Cue n = c; if (spanOf(n.start, n.end, n.keys)) { p.put(n); moved.insert(c.id); } });
            was.each<Mask>([&](const Mask &c) { if (locked(was, c.track)) return; Mask n = c; if (spanOf(n.start, n.end, n.keys)) { if (const MaskLook l = lookOf(c); l.hints) shiftHints(n, l.hints->at - std::clamp<std::int64_t>(g.snap(f.at(c.start + l.hints->at)) - n.start, 0, n.end - n.start)); p.put(n); moved.insert(c.id); } });
            was.each<Drawing>([&](const Drawing &c) { if (locked(was, c.track)) return; Drawing n = c; if (spanOf(n.start, n.end, n.keys)) { p.put(n); moved.insert(c.id); } });
            was.each<Marker>([&](const Marker &m) {
                const std::int64_t t = f.together || m.time >= f.b ? g.snap(f.at(m.time)) : m.time;
                if (t != m.time) { Marker n = m; n.time = t; p.put(n); }
            });
            ProjectSettings set = *p.settings();
            for (std::int64_t *t : {&set.rangeIn, &set.rangeOut}) if (*t >= 0 && (f.together || *t >= f.b)) *t = g.snap(f.at(*t));
            if (set.rangeIn != was.settings()->rangeIn || set.rangeOut != was.settings()->rangeOut) p.put(set);
            // Другие видео и звук: меняется только начало, сцеплённые едут вместе со своим видео
            std::map<Id, Clip> leaders;
            was.each<Clip>([&](const Clip &c) { if (c.link && isVideo(was, c)) leaders.emplace(c.link, c); });
            was.each<Clip>([&](const Clip &c) {
                if (mine.count(c.id) || locked(was, c.track)) return;
                const auto t = was.get<Track>(c.track);
                Clip n = c;
                if (t && t->type == int(TrackType::Image)) {
                    std::int64_t end = c.start + c.length;
                    if (!spanOf(n.start, end, n.keys)) return;
                    n.length = end - n.start;
                } else {
                    const auto l = leaders.find(c.link);
                    const Clip &head = l == leaders.end() ? c : l->second;
                    if (mine.count(head.id) || locked(was, head.track) || head.start < f.a || (!f.together && head.start < f.b)) return;
                    const std::int64_t to = head.start >= f.b ? f.after(head.start) : g.snap(f.at(head.start));
                    if (to == head.start) return;
                    n.start = std::max<std::int64_t>(0, c.start + to - head.start);
                }
                p.put(n);
                moved.insert(c.id);
            });
        }
        Settler{p, names, {}}.run(mine, moved);
        r.steps.push_back([f, g](std::int64_t t) { return std::max<std::int64_t>(0, g.snap(f.at(t))); });
    }
    settleJoins(p);
    r.project = std::move(p);
    return r;
}

int shownFrame(const Clip &c, const FrameIndex &x, std::int64_t time) { const std::int64_t t = insideFile(c, time); return c.reversed ? x.before(t) : x.at(t); }

std::int64_t liveTime(const Clip &c, const FrameIndex &x, std::int64_t time) {
    const std::int64_t end = c.start + c.length;
    if (time >= c.start && time < end) return time;
    if (x.size() < 2) return std::clamp(time, c.start, end - 1);   // картинка
    // Миг таймлайна, на который приходится это место файла
    const auto when = [&](std::int64_t t) { return c.start + scaled(c.reversed ? pieceEnd(c) - t : t - c.in, c.speedDen, c.speedNum); };
    const std::int64_t a = when(x.time(0)), b = when(x.duration());
    return time < c.start ? std::max(time, std::min(std::min(a, b), c.start)) : std::min(time, std::max(std::max(a, b), end) - 1);
}

std::int64_t firstShown(const Clip &c, const FrameIndex &x, const Grid &g, std::int64_t time) {
    if (c.speedNum >= c.speedDen) return time;
    const int now = shownFrame(c, x, time);
    std::int64_t lo = g.nearest(c.start), hi = std::max(lo, g.frame(time));   // номера кадров файла идут в одну сторону
    if (shownFrame(c, x, g.time(hi)) != now) return time;
    while (lo < hi) { const std::int64_t m = lo + (hi - lo) / 2; if (shownFrame(c, x, g.time(m)) == now) hi = m; else lo = m + 1; }
    return g.time(lo);
}

}  // namespace core
