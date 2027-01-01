#include "cuestyle.h"
#include "compound.h"
#include "cuekeys.h"
#include "richtext.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstdint>
#include <set>
#include <cmath>
#include <map>
#include <optional>

namespace core {
namespace {
bool isColor(const std::string &s) { return (s.size() == 7 || s.size() == 9) && s[0] == '#' && std::all_of(s.begin() + 1, s.end(), [](unsigned char c) { return std::isxdigit(c); }); }

// Одно описание полей: для записи и для чтения
struct Out {
    Json j;
    void operator()(const char *n, bool &v) { j.set(n, v); }
    void operator()(const char *n, int &v, int, int) { j.set(n, v); }
    void operator()(const char *n, double &v, double, double) { j.set(n, v); }
    void operator()(const char *n, std::string &v, bool) { j.set(n, v); }
    void operator()(const char *n, Json &v) { if (!v.isNull()) j.set(n, v); }
    void operator()(const char *n, Gradient &g);
    void operator()(const char *n, Outline &o);
};
struct In {
    const Json &j;
    void operator()(const char *n, bool &v) { v = j[n].toBool(v); }
    void operator()(const char *n, int &v, int a, int b) { v = int(std::clamp<std::int64_t>(j[n].toInt(v), a, b)); }
    void operator()(const char *n, double &v, double a, double b) { const double x = j[n].toDouble(v); v = std::isfinite(x) ? std::clamp(x, a, b) : v; }
    void operator()(const char *n, std::string &v, bool color) { if (const std::string &s = j[n].toString(); !s.empty() && (!color || isColor(s))) v = s; }
    void operator()(const char *n, Json &v) { v = j[n]; }
    void operator()(const char *n, Gradient &g);
    void operator()(const char *n, Outline &o);
};

template <class F> void fields(F &f, Gradient &g) { f("on", g.on); f("reversed", g.reversed); f("kind", g.kind, 0, 4); f("angle", g.angle, 0, 360); f("scale", g.scale, 10, 200); }
template <class F> void fields(F &f, Outline &o) { f("on", o.on); f("place", o.place, 0, 2); f("width", o.width, 0, 300); f("color", o.color, true); f("gradient", o.gradient); }
template <class F> void fields(F &f, CueStyle &s) {
    f("face", s.face, false); f("color", s.color, true); f("size", s.size, .1, 2000); f("bold", s.bold); f("italic", s.italic); f("column", s.column);
    f("high", s.high, 5, 1000); f("wide", s.wide, 5, 1000); f("letters", s.letters, -50, 500); f("lines", s.lines, 10, 500); f("gradient", s.gradient);
    f("outline", s.outline); f("second", s.second);
    f("shadow", s.shadow); f("shadowShift", s.shadowShift, 0, 300); f("shadowBlur", s.shadowBlur, 0, 300); f("shadowAngle", s.shadowAngle, 0, 360); f("shadowSpread", s.shadowSpread, 0, 100); f("shadowColor", s.shadowColor, true);
    f("box", s.box); f("boxOpacity", s.boxOpacity, 0, 100); f("boxPad", s.boxPad, 0, 600); f("boxRadius", s.boxRadius, 0, 600); f("boxColor", s.boxColor, true);
    f("glow", s.glow); f("glowPower", s.glowPower, 0, 100); f("glowWidth", s.glowWidth, 0, 500); f("glowSpread", s.glowSpread, 0, 100); f("glowColor", s.glowColor, true);
    f("edge", s.edge, 0, 2); f("offset", s.offset, -2000, 4000); f("side", s.side, -6000, 6000); f("turn", s.turn, -180, 180); f("opacity", s.opacity, 0, 100);
    f("frameWide", s.frameWide, 0, 12000); f("frameHigh", s.frameHigh, 0, 12000); f("corners", s.corners); f("mesh", s.mesh);
    f("bend", s.bend, 0, 10); f("bendPower", s.bendPower, -100, 100); f("bendUpright", s.bendUpright);
    f("blend", s.blend, 0, 4); f("wear", s.wear, 0, 100); f("wearSeed", s.wearSeed, 0, INT32_MAX);
    f("innerGlow", s.innerGlow); f("innerGlowPower", s.innerGlowPower, 0, 100); f("innerGlowWidth", s.innerGlowWidth, 0, 500); f("innerGlowChoke", s.innerGlowChoke, 0, 100); f("innerGlowCenter", s.innerGlowCenter); f("innerGlowColor", s.innerGlowColor, true);
    f("innerShadow", s.innerShadow); f("innerShadowShift", s.innerShadowShift, 0, 300); f("innerShadowBlur", s.innerShadowBlur, 0, 300); f("innerShadowChoke", s.innerShadowChoke, 0, 100); f("innerShadowOwn", s.innerShadowOwn); f("innerShadowAngle", s.innerShadowAngle, 0, 360); f("innerShadowColor", s.innerShadowColor, true);
    f("bevel", s.bevel); f("bevelSize", s.bevelSize, 0, 250); f("bevelDepth", s.bevelDepth, 1, 1000); f("bevelSoft", s.bevelSoft, 0, 50); f("bevelHigh", s.bevelHigh, 0, 90); f("bevelDown", s.bevelDown); f("bevelLight", s.bevelLight, true); f("bevelDark", s.bevelDark, true);
    f("volume", s.volume); f("volumeDepth", s.volumeDepth, 0, 300); f("volumeColor", s.volumeColor, true); f("light", s.light, 0, 360);
    f("in", s.in, 0, 1000); f("out", s.out, 0, 1000); f("loop", s.loop, 0, 1000); f("inMs", s.inMs, 0, 60000); f("outMs", s.outMs, 0, 60000); f("loopSpeed", s.loopSpeed, 1, 1000);
}

void Out::operator()(const char *n, Gradient &g) {
    if (g == Gradient()) return;
    Out o;
    fields(o, g);
    Json::Array dots;
    for (const GradientDot &d : g.dots) { Json x; x.set("color", d.color); x.set("at", d.at); dots.push_back(std::move(x)); }
    o.j.set("dots", std::move(dots));
    j.set(n, std::move(o.j));
}
void Out::operator()(const char *n, Outline &v) { Out o; fields(o, v); if (v.kept) o.j.set("kept", true); j.set(n, std::move(o.j)); }
void In::operator()(const char *n, Gradient &g) {
    In i{j[n]};
    fields(i, g);
    g.dots.clear();
    for (const Json &d : i.j["dots"].array()) if (isColor(d["color"].toString()) && g.dots.size() < 10) g.dots.push_back({d["color"].toString(), std::clamp(d["at"].toDouble(), 0., 1.)});
    std::stable_sort(g.dots.begin(), g.dots.end(), [](const GradientDot &a, const GradientDot &b) { return a.at < b.at; });
    if (g.dots.size() < 2) { g.dots.clear(); g.on = false; }
}
void In::operator()(const char *n, Outline &o) { In i{j[n]}; fields(i, o); o.kept = i.j["kept"].toBool(false); }

// Каждое поле — настройкой, у которой бывают ключи
struct Leaves {
    const std::function<void(const CueLeaf &)> &f;
    std::string at;
    static bool skipped(const std::string &n) {
        static const std::set<std::string> no{"edge", "offset", "side", "frameWide", "frameHigh", "in", "out", "loop", "inMs", "outMs", "loopSpeed"};
        return no.contains(n);
    }
    void leaf(const char *n, Blend b, Limits l, std::function<Value()> get, std::function<void(const Value &)> set) { if (at.size() || !skipped(n)) f({at + n, b, l, std::move(get), std::move(set)}); }
    void operator()(const char *n, bool &v) { leaf(n, Blend::Step, {}, [&v] { return Value{{}, v ? "1" : "0"}; }, [&v](const Value &x) { v = x.word == "1"; }); }
    void operator()(const char *n, int &v, int a, int b) { leaf(n, Blend::Step, {}, [&v] { return Value{{}, std::to_string(v)}; }, [&v, a, b](const Value &x) { v = std::clamp(std::atoi(x.word.c_str()), a, b); }); }
    void operator()(const char *n, double &v, double a, double b) { leaf(n, Blend::Number, {a, b}, [&v] { return Value{{v}, {}}; }, [&v, a, b](const Value &x) { if (x.n.size() == 1) v = std::clamp(x.n[0], a, b); }); }
    void operator()(const char *n, std::string &v, bool color) {
        if (color) leaf(n, Blend::Color, {0, 255}, [&v] { return Value{numbers(v), {}}; }, [&v](const Value &x) { if (x.n.size() == 4) v = colorFrom(x.n, 0); });
        else leaf(n, Blend::Step, {}, [&v] { return Value{{}, v}; }, [&v](const Value &x) { if (!x.word.empty()) v = x.word; });
    }
    // Перспектива и сетка: числа едут плавно. Ровной формы как бы нет, но значение у неё есть — нули
    void operator()(const char *n, Json &v) {
        const bool mesh = std::string_view(n) == "mesh";
        leaf(n, Blend::Number, mesh ? Limits{-1000, 1000} : Limits{-20000, 20000}, [&v, mesh] {
            Value r;
            for (const Json &x : v.array()) r.n.push_back(x.toDouble());
            if (r.n.empty()) r.n.assign(mesh ? 32 : 8, 0);
            return r;
        }, [&v](const Value &x) {
            Json::Array a;
            bool any = false;
            for (const double d : x.n) { a.push_back(d); any = any || std::abs(d) > 1e-9; }
            v = any ? Json(std::move(a)) : Json();
        });
    }
    void operator()(const char *n, Gradient &g) {
        Leaves in{f, at + n + "."};
        fields(in, g);
        // Точек поровну — цвета и места едут плавно, иначе меняются на ключе
        in.leaf("dots", Blend::Color, {0, 255}, [&g] {
            Value v;
            for (const GradientDot &d : g.dots) { for (const double x : numbers(d.color)) v.n.push_back(x); v.n.push_back(d.at); }
            if (v.n.empty()) v.word = "-";         // точек нет, но значение есть
            return v;
        }, [&g](const Value &x) {
            g.dots.clear();
            for (std::size_t i = 0; i + 5 <= x.n.size(); i += 5) g.dots.push_back({colorFrom(x.n, i), std::clamp(x.n[i + 4], 0., 1.)});
        });
    }
    void operator()(const char *n, Outline &o) { Leaves in{f, at + n + "."}; fields(in, o); }
    static std::vector<double> numbers(const std::string &c) {
        std::vector<double> r{0, 0, 0, 255};
        for (std::size_t i = 0; i < 4 && 2 * i + 3 <= c.size(); ++i) r[i] = double(std::strtol(c.substr(1 + 2 * i, 2).c_str(), nullptr, 16));
        return r;
    }
    static std::string colorFrom(const std::vector<double> &n, std::size_t from) {
        std::string r = "#";
        for (std::size_t i = 0; i < 4; ++i) {
            const int v = int(std::lround(std::clamp(n[from + i], 0., 255.)));
            if (i == 3 && v == 255) break;
            for (const int d : {v / 16, v % 16}) r += "0123456789abcdef"[d];
        }
        return r;
    }
};

const Json &generalJson(const Project &p) { return p.settings()->subs; }
const Json &shownJson(const Project &p, const Cue &c) {             // живёт, пока жив объект в проекте
    if (!c.style.isNull()) return c.style;
    if (const auto who = speakerOf(p, c); who && !who->style.isNull()) return who->style;
    return generalJson(p);
}
bool lockedOn(const Project &p, const Cue &c) { const auto t = p.get<Track>(c.track); return t && t->locked; }

// Уровень меняется — запертые реплики, что на нём держались, получают копию прежнего вида. Реплики есть и внутри составных
template <class Uses> void freeze(Project &p, const Uses &uses) {
    std::vector<Cue> keep;
    p.each<Cue>([&](const Cue &c) { if (c.style.isNull() && uses(c) && lockedOn(p, c)) keep.push_back(c); });
    for (Cue &c : keep) { c.style = toJson(styleFrom(shownJson(p, c))); p.put(std::move(c)); }
}
std::set<Id> speakers(const Project &p, const Picked &cues) {
    std::set<Id> r;
    for (const Id &id : cues) if (const auto c = p.get<Cue>(id)) if (speakerOf(p, *c)) r.insert(c->speaker);
    return r;
}
}  // namespace

void eachLeaf(CueStyle &s, const std::function<void(const CueLeaf &)> &f) {
    Leaves l{f, {}};
    fields(l, s);
    for (std::size_t i = 0; i < s.rings.size(); ++i) l(strokeName(int(i) + 2).c_str(), s.rings[i]);
    f({"place", Blend::Number, {-6000, 6000}, [&s] { return Value{{s.side, s.offset}, {}}; }, [&s](const Value &v) { if (v.n.size() == 2) { s.side = std::clamp(v.n[0], -6000., 6000.); s.offset = std::clamp(v.n[1], -2000., 4000.); } }});
}

bool CueStyle::operator==(const CueStyle &o) const { return toJson(*this).dump() == toJson(o).dump(); }
Json toJson(const CueStyle &s) {
    Out o;
    CueStyle c = s;
    fields(o, c);
    // Пишется, только когда есть: у прежних проектов запись прежняя
    if (!c.rings.empty()) { Json::Array a; for (Outline &r : c.rings) { Out x; x("r", r); a.push_back(x.j["r"]); } o.j.set("rings", std::move(a)); }
    if (!c.kept.empty()) { Json::Array a; for (const std::string &k : c.kept) a.push_back(k); o.j.set("kept", std::move(a)); }
    return std::move(o.j);
}
CueStyle styleFrom(const Json &j) {
    CueStyle s;
    if (!j.isObject()) return s;
    In i{j};
    fields(i, s);
    for (const Json &x : j["rings"].array()) if (x.isObject() && s.rings.size() + 2 < std::size_t(kMostStrokes)) { Json one; one.set("r", x); Outline r; In{one}("r", r); s.rings.push_back(std::move(r)); }
    for (const Json &x : j["kept"].array()) if (const std::string &k = x.toString(); !k.empty() && k.size() < 40 && s.kept.size() < 40) s.kept.insert(k);
    return s;
}

int strokeCount(const CueStyle &s) { return 2 + int(s.rings.size()); }
Outline &strokeOf(CueStyle &s, int i) {
    i = std::clamp(i, 0, kMostStrokes - 1);
    if (i < 2) return i ? s.second : s.outline;
    if (s.rings.size() < std::size_t(i - 1)) s.rings.resize(std::size_t(i - 1));
    return s.rings[std::size_t(i - 2)];
}
const Outline *strokeAt(const CueStyle &s, int i) { return i < 0 || i >= strokeCount(s) ? nullptr : i == 0 ? &s.outline : i == 1 ? &s.second : &s.rings[std::size_t(i - 2)]; }
bool drawn(const Outline &o) { return o.on && o.width > 0; }
double strokesWide(const CueStyle &s) { double r = 0; for (int i = 0; i < strokeCount(s); ++i) if (const Outline &o = *strokeAt(s, i); drawn(o)) r += o.width; return r; }
std::string strokeName(int i) { return i == 0 ? "outline" : i == 1 ? "second" : "outline" + std::to_string(i + 1); }
int strokeOfName(const std::string &row) {
    const std::string head = row.substr(0, row.find('.'));
    if (head == row) return -1;
    if (head == "outline") return 0;
    if (head == "second") return 1;
    if (!head.starts_with("outline") || head.size() > 9 || !std::all_of(head.begin() + 7, head.end(), [](unsigned char x) { return std::isdigit(x); })) return -1;
    const int n = std::atoi(head.c_str() + 7);
    return n >= 3 && n <= kMostStrokes ? n - 1 : -1;
}

void turnOn(Gradient &g, const std::string &from, const std::string &to) {
    if (g.dots.size() < 2) g.dots = {{from, 0}, {to, 1}};
    g.on = true;
}

void placeAt(CueStyle &s, CueStyle::Edge e) { s.edge = e; s.side = 0; s.offset = e == CueStyle::Center ? 0 : 60; }
bool placedAt(const CueStyle &s, CueStyle::Edge e) { CueStyle x; placeAt(x, e); return s.edge == e && std::abs(s.side) < .05 && std::abs(s.offset - x.offset) < .05; }

CueStyle dressed(const CueStyle &was, const CueStyle &look) {
    CueStyle r = look;
    r.edge = was.edge; r.offset = was.offset; r.side = was.side; r.turn = was.turn; r.frameWide = was.frameWide; r.frameHigh = was.frameHigh;
    r.mesh = look.bend ? Json() : was.mesh;        // изгиб и сетка вместе не бывают
    r.corners = grownCorners(was.corners, was.size, look.size);
    return r;
}
void resize(CueStyle &s, double size) {
    if (size <= 0 || s.size <= 0) return;
    const double k = size / s.size;
    s.corners = grownCorners(s.corners, s.size, size);
    s.frameWide = std::min(12000., s.frameWide * k);
    s.frameHigh = std::min(12000., s.frameHigh * k);
    s.size = size;
}
CueStyle painted(const CueStyle &was, const CueStyle &look) {
    CueStyle r = was;
    r.color = look.color; r.gradient = look.gradient; r.outline = look.outline; r.second = look.second; r.rings = look.rings; r.kept = look.kept;
    r.shadow = look.shadow; r.shadowShift = look.shadowShift; r.shadowBlur = look.shadowBlur; r.shadowAngle = look.shadowAngle; r.shadowSpread = look.shadowSpread; r.shadowColor = look.shadowColor;
    r.box = look.box; r.boxOpacity = look.boxOpacity; r.boxPad = look.boxPad; r.boxRadius = look.boxRadius; r.boxColor = look.boxColor;
    r.glow = look.glow; r.glowPower = look.glowPower; r.glowWidth = look.glowWidth; r.glowSpread = look.glowSpread; r.glowColor = look.glowColor;
    return r;
}
Json grownCorners(const Json &c, double from, double to) {
    if (!c.isArray() || from <= 0 || from == to) return c;
    Json::Array a;
    for (const Json &x : c.array()) a.push_back(x.toDouble() * to / from);
    return a;
}

// ---------------------------------------------------------------- уровни

CueStyle generalStyle(const Project &p) { return styleFrom(generalJson(p)); }
CueStyle styleOf(const Project &p, const Cue &c) { return styleFrom(shownJson(p, c)); }
Level levelOf(const Project &p, const Cue &c) {
    if (!c.style.isNull()) return Level::Cue;
    const auto who = speakerOf(p, c);
    return who && !who->style.isNull() ? Level::Person : Level::All;
}

namespace {
bool changes(const Restyle &f, const Json &was, CueStyle &s) {
    const CueStyle before = styleFrom(was);
    s = before;
    f(s);
    return !(s == before);
}
void freezeAll(Project &p) { freeze(p, [&p](const Cue &c) { return levelOf(p, c) == Level::All; }); }
void freezeOf(Project &p, const Id &who) { freeze(p, [who](const Cue &c) { return c.speaker == who; }); }
}  // namespace

bool restyle(Project &p, Level level, const Picked &cues, const Restyle &f) {
    if (level == Level::All) {
        CueStyle s;
        if (!changes(f, generalJson(p), s)) return false;
        freezeAll(p);
        ProjectSettings n = *p.settings();
        n.subs = toJson(s);
        p.put(std::move(n));
        return true;
    }
    bool any = false;
    if (level == Level::Person) return restylePeople(p, speakers(p, cues), f);
    // У выделенных вид обычно один на всех: одинаковый считается один раз
    std::vector<std::optional<Json>> made;                 // новый вид; пусто — не меняется
    std::map<const Json *, std::size_t> shared;            // общий и персонажа: узнаётся по месту, пока меняются одни реплики
    std::map<std::string, std::size_t> own;                // свой — по содержанию
    Json last;                                             // подряд обычно идут одинаковые: их сравнить быстрее, чем записать в текст
    std::size_t lastAt = SIZE_MAX;
    for (const Id &id : cues) {
        const auto c = p.get<Cue>(id);
        if (!c || lockedOn(p, *c)) continue;
        const Json &was = shownJson(p, *c);
        const auto count = [&] { CueStyle s; made.push_back(changes(f, was, s) ? std::optional(toJson(s)) : std::nullopt); return made.size() - 1; };
        std::size_t at = 0;
        if (c->style.isNull()) {
            const auto [i, fresh] = shared.try_emplace(&was, 0);
            if (fresh) i->second = count();
            at = i->second;
        } else if (lastAt != SIZE_MAX && last.identical(was)) at = lastAt;
        else {
            const auto [i, fresh] = own.try_emplace(was.dump(), 0);
            if (fresh) i->second = count();
            at = lastAt = i->second;
            last = was;
        }
        if (!made[at]) continue;
        Cue n = *c;
        n.style = *made[at];
        p.put(std::move(n));
        any = true;
    }
    return any;
}

bool restylePeople(Project &p, const std::set<Id> &who, const Restyle &f) {
    bool any = false;
    for (const Id &id : who) {
        const auto was = p.get<Person>(id);
        CueStyle s;
        if (!was || !changes(f, was->style.isNull() ? generalJson(p) : was->style, s)) continue;
        Person n = *was;
        freezeOf(p, id);
        n.style = toJson(s);
        p.put(std::move(n));
        any = true;
    }
    return any;
}

bool canReturn(const Project &p, Level level, const Picked &cues) {
    if (level == Level::Cue) return std::any_of(cues.begin(), cues.end(), [&](const Id &id) { const auto c = p.get<Cue>(id); return c && !c->style.isNull() && !lockedOn(p, *c); });
    if (level == Level::Person) for (const Id &id : speakers(p, cues)) if (!p.get<Person>(id)->style.isNull()) return true;
    return false;
}

bool giveBack(Project &p, Level level, const Picked &cues) {
    if (!canReturn(p, level, cues)) return false;
    if (level == Level::Cue) {
        for (const Id &id : cues) if (const auto c = p.get<Cue>(id); c && !c->style.isNull() && !lockedOn(p, *c)) { Cue n = *c; n.style = {}; p.put(std::move(n)); }
        return true;
    }
    for (const Id &id : speakers(p, cues)) {
        Person n = *p.get<Person>(id);
        if (n.style.isNull()) continue;
        freezeOf(p, id);
        n.style = {};
        p.put(std::move(n));
    }
    return true;
}

// ---------------------------------------------------------------- готовые и свои

namespace {
std::vector<NamedStyle> madeReady() {
    std::vector<NamedStyle> r(4);
    r[0].name = "plain"; r[1].name = "yellow"; r[2].name = "plate"; r[3].name = "neon";
    r[1].style.color = "#ffd54a";
    CueStyle &plate = r[2].style, &neon = r[3].style;
    plate.outline.on = false;
    plate.shadow = false;
    neon.outline.on = false;
    neon.shadow = false;
    plate.box = true;
    plate.boxColor = "#2b6fe8";
    plate.boxOpacity = 100;
    neon.color = "#9ff3ff";
    neon.glow = true;
    neon.glowColor = "#21c8e6";
    neon.glowPower = 100;
    neon.glowWidth = 24;
    return r;
}
}  // namespace

const std::vector<NamedStyle> &readyStyles() { static const std::vector<NamedStyle> all = madeReady(); return all; }

std::vector<NamedStyle> stylesFrom(const Json &j) {
    std::vector<NamedStyle> r;
    for (const Json &x : j.array()) keepStyle(r, x["name"].toString(), styleFrom(x["style"]));
    return r;
}
Json toJson(const std::vector<NamedStyle> &own) {
    Json::Array a;
    for (const NamedStyle &s : own) { Json x; x.set("name", s.name); x.set("style", toJson(s.style)); a.push_back(std::move(x)); }
    return a;
}
bool keepStyle(std::vector<NamedStyle> &own, const std::string &name, const CueStyle &s) {
    std::u32string u = decode(name);
    while (!u.empty() && isSpace(u.back())) u.pop_back();
    while (!u.empty() && isSpace(u.front())) u.erase(u.begin());
    if (u.empty()) return false;
    std::string n;
    for (const char32_t c : u) append(n, c);
    const auto at = std::lower_bound(own.begin(), own.end(), n, [](const NamedStyle &a, const std::string &b) { return a.name < b; });
    if (at != own.end() && at->name == n) at->style = s; else own.insert(at, {n, s});
    return true;
}
int indexOf(const std::vector<NamedStyle> &all, const CueStyle &s) { for (std::size_t i = 0; i < all.size(); ++i) if (all[i].style == s) return int(i); return -1; }

}  // namespace core
