#include "cuekeys.h"
#include "sequence.h"
#include "tracks.h"
#include <algorithm>
#include <map>
#include <optional>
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
namespace {
// У третьей обводки и дальше настройки те же, что у первой
const Kind_ *kindOf(const std::string &name) {
    const auto i = kinds().find(strokeOfName(name) > 1 ? "outline" + name.substr(name.find('.')) : name);
    return i == kinds().end() ? nullptr : &i->second;
}
}  // namespace
Blend cueBlend(const std::string &name) { const Kind_ *k = kindOf(name); return k ? k->blend : Blend::Step; }
Limits cueLimits(const std::string &name) { const Kind_ *k = kindOf(name); return k ? k->limits : Limits{}; }
bool canKeyCue(const std::string &name) { return kindOf(name); }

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
    Picked plain;                                  // ключей нет и не будет: меняется сам вид, по ключам раскладывать нечего
    for (const Id &id : cues) {
        const auto c = was.get<Cue>(id);
        if (!c || !open_(was, *c)) continue;
        ++all;
        if (c->keys.empty() && !(at.record && !at.whole && editAt(was, *c, at.time).inside)) { plain.insert(id); continue; }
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
            const auto old = values.find(l.name);  // только что добавленной обводки раньше не было: ключам не от чего идти
            if (old == values.end() || v == old->second || !toKeys(was, *c, l.name, at)) return;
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
    if (level == Level::Cue) return (!plain.empty() && restyle(p, level, plain, f)) || any;
    std::set<std::string> keep;
    for (const auto &[name, n] : kept) if (n == all) keep.insert(name);
    return restyle(p, level, cues, rest(keep)) || any;
}

Gradient &gradientOf(CueStyle &s, Paint what) { return what == Paint::Letters ? s.gradient : strokeOf(s, int(what) - 1).gradient; }

namespace {
constexpr std::size_t kDot = 5;                    // точка в ключе: четыре числа цвета и место
bool sameDot(const std::vector<double> &a, std::size_t i, const std::vector<double> &b, std::size_t j) {
    for (std::size_t k = 0; k < kDot; ++k) if (std::abs(a[i * kDot + k] - b[j * kDot + k]) > (k == 4 ? 1e-6 : .5)) return false;
    return true;
}
// Ключ с другим числом точек: лишние убраны, новые — на той же доле промежутка и цвета своего градиента
std::vector<double> refit(std::vector<double> k, const std::vector<double> &now, const std::vector<double> &to) {
    const std::size_t was = now.size() / kDot, will = to.size() / kDot;
    if (k.size() != now.size() || !was) return to;
    std::size_t head = 0;                          // сколько точек с начала прежние; одна правка меняет число на одну
    while (head < std::min(was, will) && sameDot(now, head, to, head)) ++head;
    const auto at = [&k](std::size_t i) { return k.begin() + std::ptrdiff_t(i * kDot); };
    if (will + 1 == was) { k.erase(at(head), at(head + 1)); return k; }
    if (will != was + 1) return to;
    const auto place = [](const std::vector<double> &v, std::size_t i) { return v[i * kDot + 4]; };
    const double a = head ? place(to, head - 1) : 0, b = head < was ? place(to, head + 1) : 1;
    const double part = b > a ? std::clamp((place(to, head) - a) / (b - a), 0., 1.) : .5;
    const std::size_t l = head ? head - 1 : 0, r = head < was ? head : was - 1;
    const double from = head ? place(k, l) : 0, till = head < was ? place(k, r) : 1;
    std::vector<double> dot(kDot);
    for (std::size_t c = 0; c < 4; ++c) dot[c] = k[l * kDot + c] + (k[r * kDot + c] - k[l * kDot + c]) * part;
    dot[4] = from + (till - from) * part;
    k.insert(at(head), dot.begin(), dot.end());
    return k;
}
}  // namespace

bool repaint(Project &p, Level level, const Picked &cues, const KeyPlace &at, Paint what, const Gradient &to) {
    const std::string name = what == Paint::Letters ? "gradient." : strokeName(int(what) - 1) + ".gradient.";
    CueStyle s;
    gradientOf(s, what) = to;
    const std::vector<double> dots = cueValue(s, name + "dots").n;
    bool any = false;
    std::size_t open = 0;
    for (const Id &id : cues) if (const auto c = p.get<Cue>(id)) open += open_(p, *c);
    std::set<Id> settled;                          // точки в ключах уже встали: правка на этом кадре их не сдвинет
    for (const Id &id : cues) {
        const auto c = p.get<Cue>(id);
        if (!c || !open_(p, *c)) continue;
        Cue n = *c;
        bool other = false;
        for (const char *leaf : {"on", "kind", "reversed"}) if (has(n, name + leaf)) {
            Row r = *n.keys.find(name + leaf);
            for (AnimKey &k : r.keys) k.value = cueValue(s, name + leaf);
            n.keys.set(name + leaf, std::move(r));
            other = true;
        }
        if (has(n, name + "dots")) {
            const std::vector<double> now = cueValue(styleAt(p, *c, at.time), name + "dots").n;
            if (open > 1 || now.size() != dots.size()) {
                Row r = *n.keys.find(name + "dots");
                bool here = false;
                const Edit e = editAt(p, *c, at.time);
                for (AnimKey &k : r.keys) {
                    here = here || std::abs(k.at - e.at) <= e.half;
                    k.value.n = open > 1 ? dots : refit(k.value.n, now, dots);
                    k.value.word.clear();
                }
                n.keys.set(name + "dots", std::move(r));
                other = true;
                if (!here || open > 1) settled.insert(id);
            }
        }
        if (other && !(n.keys == c->keys)) { p.put(std::move(n)); any = true; }
    }
    const auto put = [&](const Picked &who, bool keep) {
        if (who.empty() && level != Level::All) return;
        // Сначала точки: без них градиент не включается. Выключатель, вид и «Обратный» ключей сами не заводят
        KeyPlace quiet = at;
        quiet.record = false;
        any = restyleAt(p, level, who, at, [&](CueStyle &x) { Gradient &g = gradientOf(x, what); g.angle = to.angle; g.scale = to.scale; if (!keep) g.dots = to.dots; }) || any;
        any = restyleAt(p, level, who, quiet, [&](CueStyle &x) { Gradient &g = gradientOf(x, what); g.on = to.on; g.kind = to.kind; g.reversed = to.reversed; }) || any;
    };
    Picked rest = cues;
    for (const Id &id : settled) rest.erase(id);
    if (!settled.empty()) put(settled, true);
    if (settled.empty() || !rest.empty()) put(rest, false);
    return any;
}

Restyle strokesArranged(const std::vector<int> &order, const Outline *add) {
    return [order, one = add ? std::optional(*add) : std::nullopt](CueStyle &s) {
        std::vector<Outline> r;
        for (const int i : order) if (const Outline *o = strokeAt(s, i)) r.push_back(*o);
        if (one && r.size() < std::size_t(kMostStrokes)) r.push_back(*one);
        s.rings.clear();
        s.outline = s.second = Outline();
        for (std::size_t i = 0; i < r.size(); ++i) strokeOf(s, int(i)) = std::move(r[i]);
    };
}
bool arrangeStrokes(Project &p, Level level, const Picked &cues, const std::vector<int> &order, const Outline *add) {
    // Чьи обводки с ключами: ключи едут вместе со своей обводкой. Реплика могла и не измениться — у неё другой вид
    std::vector<std::pair<Id, std::string>> keyed;
    p.each<Cue>([&](const Cue &c) { for (const std::string &n : c.keys.names()) if (strokeOfName(n) >= 0) { keyed.emplace_back(c.id, toJson(styleOf(p, c)).dump()); break; } });
    const Restyle f = strokesArranged(order, add);
    const bool any = restyle(p, level, cues, f);
    for (const auto &[id, was] : keyed) {
        const auto c = p.get<Cue>(id);
        if (!c || toJson(styleOf(p, *c)).dump() == was) continue;
        Cue n = *c;
        for (const std::string &name : c->keys.names()) if (strokeOfName(name) >= 0) n.keys.set(name, {});
        for (const std::string &name : c->keys.names()) if (const int at = strokeOfName(name); at >= 0)
            if (const auto to = std::find(order.begin(), order.end(), at); to != order.end()) n.keys.set(strokeName(int(to - order.begin())) + name.substr(name.find('.')), *c->keys.find(name));
        p.put(std::move(n));
    }
    return any;
}

}  // namespace core
