#include "picturelook.h"
#include <algorithm>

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
    return (s.outline.on && s.outline.width > 0) || (s.second.on && s.second.width > 0) || (s.shadow && (s.shadowShift > 0 || s.shadowBlur > 0)) || s.box || (s.glow && s.glowPower > 0 && s.glowWidth > 0)
        || (s.volume && s.volumeDepth > 0) || s.loop == int(Around::Glow);
}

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
