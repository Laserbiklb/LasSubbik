#include "cuekeys.h"
#include "sequence.h"
#include "tracks.h"
#include <algorithm>
#include <map>
#include <set>

namespace core {
namespace {
struct Kind_ { Blend blend; Limits limits; };
const std::map<std::string, Kind_> &kinds() {
    static const std::map<std::string, Kind_> all = [] { std::map<std::string, Kind_> r; CueStyle s; eachLeaf(s, [&](const CueLeaf &l) { r[l.name] = {l.blend, l.limits}; }); return r; }();
    return all;
}
bool open_(const Project &p, const Cue &c) { const auto t = p.get<Track>(c.track); return t && !t->locked; }
bool has(const Cue &c, const std::string &name) { const Row *r = c.keys.find(name); return r && !r->keys.empty(); }
}  // namespace

Value cueValue(const CueStyle &s, const std::string &name) { CueStyle c = s; Value v; eachLeaf(c, [&](const CueLeaf &l) { if (l.name == name) v = l.get(); }); return v; }
void setCueValue(CueStyle &s, const std::string &name, const Value &v) { eachLeaf(s, [&](const CueLeaf &l) { if (l.name == name) l.set(v); }); }
Blend cueBlend(const std::string &name) { const auto i = kinds().find(name); return i == kinds().end() ? Blend::Step : i->second.blend; }
Limits cueLimits(const std::string &name) { const auto i = kinds().find(name); return i == kinds().end() ? Limits{} : i->second.limits; }
bool canKeyCue(const std::string &name) { return kinds().contains(name); }

CueStyle withKeys(CueStyle s, const Cue &c, std::int64_t time) {
    if (!c.keys.empty()) eachLeaf(s, [&](const CueLeaf &l) { if (const Row *r = c.keys.find(l.name); r && !r->keys.empty()) l.set(valueAt(*r, time - c.start)); });
    return s;
}
CueStyle styleAt(const Project &p, const Cue &c, std::int64_t time) { return withKeys(styleOf(p, c), c, time); }

Edit editAt(const Project &p, const Cue &c, std::int64_t time, bool record) {
    const Grid g(p);
    const std::int64_t at = g.snap(time);
    return {at - c.start, g.time(1) / 2, at >= c.start && at <= c.end, record};
}

bool toKeys(const Project &p, const Cue &c, const std::string &name, const KeyPlace &at) { return canKeyCue(name) && (has(c, name) || (at.record && !at.whole && editAt(p, c, at.time).inside)); }

bool restyleAt(Project &p, Level level, const Picked &cues, const KeyPlace &at, const Restyle &change_) {
    // Размер другой — углы перспективы растут вместе с буквами
    const Restyle f = [&change_](CueStyle &s) {
        const double size = s.size;
        const std::string corners = s.corners.dump();
        change_(s);
        if (s.size != size && s.corners.dump() == corners) s.corners = grownCorners(s.corners, size, s.size);
    };
    const Project was = p;
    // Поля, которые остаются при своих: в них правка уже ушла ключами
    const auto rest = [&f](const std::set<std::string> &keep) -> Restyle {
        return [&f, keep](CueStyle &s) {
            const CueStyle before = s;
            f(s);
            for (const std::string &n : keep) setCueValue(s, n, cueValue(before, n));
        };
    };
    std::map<std::string, int> kept;
    int all = 0;
    bool any = false;
    for (const Id &id : cues) {
        const auto c = was.get<Cue>(id);
        if (!c || !open_(was, *c)) continue;
        ++all;
        CueStyle now = styleAt(was, *c, at.time), next = now;
        f(next);
        std::map<std::string, Value> values;
        eachLeaf(now, [&](const CueLeaf &l) { values[l.name] = l.get(); });
        Edit e = editAt(was, *c, at.time, at.record);
        e.inside = e.inside && !at.whole;
        Cue n = *c;
        std::set<std::string> mine;
        for (const std::string &name : c->keys.names()) mine.insert(name);
        bool keyed = false;
        eachLeaf(next, [&](const CueLeaf &l) {
            const Value v = l.get();
            if (v == values[l.name] || !toKeys(was, *c, l.name, at)) return;
            if (l.name == "corners" && next.size != now.size && has(*c, l.name)) { mine.insert(l.name); keyed = true; return; }       // ниже: у каждого ключа — по своему размеру
            Value base = values[l.name];
            change(n.keys, l.name, l.blend, base, v, e, l.limits);
            mine.insert(l.name);
            keyed = true;
        });
        if (keyed && next.size != now.size && has(*c, "corners")) {
            CueStyle base = styleOf(was, *c), to = base;
            if (!has(n, "size")) to.size = next.size;
            Row r = *c->keys.find("corners");
            for (AnimKey &k : r.keys) {
                const double a = withKeys(base, *c, c->start + k.at).size, b = withKeys(to, n, c->start + k.at).size;
                if (a > 0) for (double &x : k.value.n) x *= b / a;
            }
            n.keys.set("corners", std::move(r));
        }
        if (keyed) { p.put(n); any = true; }
        for (const std::string &name : mine) ++kept[name];
        if (level == Level::Cue) any = restyle(p, level, {id}, rest(mine)) || any;
    }
    if (level == Level::Cue) return any;
    std::set<std::string> keep;
    for (const auto &[name, n] : kept) if (n == all) keep.insert(name);
    return restyle(p, level, cues, rest(keep)) || any;
}

}  // namespace core
