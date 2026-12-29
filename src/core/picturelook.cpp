#include "picturelook.h"
#include "tracks.h"
#include <algorithm>
#include <map>
#include <set>

namespace core {

CueStyle pictureStyle() {
    CueStyle s;
    s.outline.on = false;
    s.shadow = false;
    return s;
}
CueStyle lookOf(const Clip &c) { return c.look.isObject() ? styleFrom(c.look) : pictureStyle(); }
void setLook(Clip &c, const CueStyle &s) { c.look = s == pictureStyle() ? Json() : toJson(s); }

bool dressed(const CueStyle &s) {
    return strokesWide(s) > 0 || (s.shadow && (s.shadowShift > 0 || s.shadowBlur > 0)) || s.box || (s.glow && s.glowPower > 0 && s.glowWidth > 0)
        || (s.volume && s.volumeDepth > 0) || s.loop == int(Around::Glow);
}

bool painted(const CueStyle &s) {
    return (s.innerGlow && s.innerGlowPower > 0 && s.innerGlowWidth > 0) || (s.innerShadow && (s.innerShadowShift > 0 || s.innerShadowBlur > 0)) || (s.bevel && s.bevelSize > 0);
}

namespace {
const std::vector<std::string> &rows() {
    static const std::vector<std::string> all = [] {
        static const std::set<std::string> own{"face", "color", "size", "bold", "italic", "column", "high", "wide", "letters", "lines", "place", "turn", "opacity"};
        std::vector<std::string> r;
        CueStyle s;
        eachLeaf(s, [&](const CueLeaf &l) { if (!own.contains(l.name) && !l.name.starts_with("gradient.")) r.push_back(std::string(kLook) + l.name); });
        return r;
    }();
    return all;
}
}  // namespace

bool isLook(const std::string &row) {
    if (!row.starts_with(kLook)) return false;
    const std::string own = row.substr(kLook.size());
    return std::find(rows().begin(), rows().end(), strokeOfName(own) > 1 ? std::string(kLook) + "outline" + own.substr(own.find('.')) : row) != rows().end();
}
std::vector<std::string> lookRows(const Clip &c) {
    std::vector<std::string> r;
    if (!c.keys.empty()) for (const std::string &n : rows()) if (const Row *k = c.keys.find(n); k && !k->keys.empty()) r.push_back(n);
    if (!c.keys.empty()) for (const std::string &n : c.keys.names()) if (n.starts_with(kLook) && strokeOfName(n.substr(kLook.size())) > 1 && isLook(n)) if (const Row *k = c.keys.find(n); k && !k->keys.empty()) r.push_back(n);
    return r;
}
// Правила ключей у картинки те же, что у реплики: она на время становится репликой с этим видом и этими ключами
bool editAsCues(Project &p, const std::vector<Id> &clips, const std::function<bool(Project &, const Picked &)> &f) {
    Project q = p;
    Track t;
    t.id = Id::make();
    t.type = int(TrackType::Subs);
    q.put(t);
    const std::int64_t frame = Grid(p).time(1);
    std::map<Id, Id> of;
    Picked all;
    for (const Id &id : clips) {
        const auto c = p.get<Clip>(id);
        const auto lane = c ? p.get<Track>(c->track) : nullptr;
        if (!lane || lane->locked) continue;
        Cue u;
        u.id = Id::make();
        u.track = t.id;
        u.start = c->start;
        u.end = std::max(c->start, Grid(p).snap(c->start + c->length) - frame);        // у реплики кадр конца входит
        u.style = toJson(lookOf(*c));
        for (const std::string &n : lookRows(*c)) u.keys.set(n.substr(kLook.size()), *c->keys.find(n));
        of[u.id] = id;
        all.insert(u.id);
        q.put(u);
    }
    if (all.empty() || !f(q, all)) return false;
    bool any = false;
    for (const auto &[from, to] : of) {
        const auto u = q.get<Cue>(from);
        const auto was = p.get<Clip>(to);
        Clip c = *was;
        setLook(c, styleFrom(u->style));
        for (const std::string &n : lookRows(*was)) c.keys.set(n, {});
        for (const std::string &n : u->keys.names()) c.keys.set(std::string(kLook) + n, *u->keys.find(n));
        if (c.look.dump() == was->look.dump() && c.keys == was->keys) continue;
        p.put(std::move(c));
        any = true;
    }
    return any;
}
Restyle sharedOnly(const Restyle &f) {
    return [f](CueStyle &s) {
        CueStyle n = s;
        f(n);
        s.outline = n.outline; s.second = n.second; s.rings = n.rings; s.kept = n.kept;
        s.shadow = n.shadow; s.shadowShift = n.shadowShift; s.shadowBlur = n.shadowBlur; s.shadowAngle = n.shadowAngle; s.shadowSpread = n.shadowSpread; s.shadowColor = n.shadowColor;
        s.box = n.box; s.boxOpacity = n.boxOpacity; s.boxPad = n.boxPad; s.boxRadius = n.boxRadius; s.boxColor = n.boxColor;
        s.glow = n.glow; s.glowPower = n.glowPower; s.glowWidth = n.glowWidth; s.glowSpread = n.glowSpread; s.glowColor = n.glowColor;
        s.bend = n.bend; s.bendPower = n.bendPower; s.bendUpright = n.bendUpright;
        s.blend = n.blend; s.wear = n.wear; s.wearSeed = n.wearSeed; s.light = n.light;
        s.innerGlow = n.innerGlow; s.innerGlowPower = n.innerGlowPower; s.innerGlowWidth = n.innerGlowWidth; s.innerGlowChoke = n.innerGlowChoke; s.innerGlowCenter = n.innerGlowCenter; s.innerGlowColor = n.innerGlowColor;
        s.innerShadow = n.innerShadow; s.innerShadowShift = n.innerShadowShift; s.innerShadowBlur = n.innerShadowBlur; s.innerShadowChoke = n.innerShadowChoke; s.innerShadowOwn = n.innerShadowOwn; s.innerShadowAngle = n.innerShadowAngle; s.innerShadowColor = n.innerShadowColor;
        s.bevel = n.bevel; s.bevelSize = n.bevelSize; s.bevelDepth = n.bevelDepth; s.bevelSoft = n.bevelSoft; s.bevelHigh = n.bevelHigh; s.bevelDown = n.bevelDown; s.bevelLight = n.bevelLight; s.bevelDark = n.bevelDark;
        s.volume = n.volume; s.volumeDepth = n.volumeDepth; s.volumeColor = n.volumeColor;
    };
}
CueStyle lookAt(const Clip &c, std::int64_t time) {
    CueStyle s = lookOf(c);
    for (const std::string &n : lookRows(c)) setCueValue(s, n.substr(kLook.size()), valueAt(*c.keys.find(n), time - c.start));
    return s;
}
bool decorated(const Clip &c) { return !c.look.isNull() || !lookRows(c).empty(); }
bool restyleLook(Project &p, const std::vector<Id> &clips, const KeyPlace &at, const Restyle &f) { return editAsCues(p, clips, [&](Project &q, const Picked &all) { return restyleAt(q, Level::Cue, all, at, f); }); }
bool repaintLook(Project &p, const std::vector<Id> &clips, const KeyPlace &at, Paint what, const Gradient &to) { return editAsCues(p, clips, [&](Project &q, const Picked &all) { return repaint(q, Level::Cue, all, at, what, to); }); }

const std::vector<int> &pictureAnims(AnimPart part) {
    const auto pick = [](AnimPart a) {
        std::vector<int> r;
        for (const int k : animKinds(a)) {
            CueStyle s = pictureStyle();
            animOf(s, a) = k;
            bool letters = false;
            const Timing t = timingOf(s, 4000);
            for (double at = 0; at < 4000; at += 50) letters = letters || motionAt(s, t, at).spell != Spell::None;
            if (!letters) r.push_back(k);
        }
        return r;
    };
    static const std::vector<int> in = pick(AnimPart::In), out = pick(AnimPart::Out), loop = pick(AnimPart::Loop);
    return part == AnimPart::In ? in : part == AnimPart::Out ? out : loop;
}

Motion pictureMotion(const Clip &c, const CueStyle &s, std::int64_t time) {
    if (!animated(s)) return {};
    const auto ms = [](std::int64_t t) { return double(t) * 1000 / double(kFlicks); };
    Motion m = motionAt(s, timingOf(s, ms(c.length)), std::clamp(ms(time - c.start), 0., ms(c.length)));
    m.spell = Spell::None;
    m.value = 0;
    return m;
}

namespace {
Timing demoTiming(const Clip &c, const CueStyle &s, int parts, double still) {
    Timing t = timingOf(s, double(c.length) * 1000 / double(kFlicks));
    t.length = std::max(200., (parts & kIn && s.in ? t.in : 0) + still + (parts & kOut && s.out ? t.out : 0));
    return t;
}
}  // namespace
double demoLength(const Clip &c, const CueStyle &s, int parts, double still) { return demoTiming(c, s, parts, still).length; }
Motion demoMotion(const Clip &c, const CueStyle &s, int parts, double ms, double still) {
    const Timing t = demoTiming(c, s, parts, still);
    Motion m = animated(s) && ms < t.length ? motionAt(s, t, ms, parts) : Motion();
    m.spell = Spell::None;
    m.value = 0;
    return m;
}

Placement movedBy(Placement p, const Motion &m) {
    p.size *= m.scale;
    p.x += m.dx;
    p.y += m.dy;
    p.turn += m.turn;
    return p;
}

}  // namespace core
