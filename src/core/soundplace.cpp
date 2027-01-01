#include "soundplace.h"
#include "project.h"
#include "sequence.h"
#include <algorithm>
#include <cmath>
#include <utility>

namespace core {
namespace {
constexpr const char *kPlaceNames[kPlaceKinds] = {"auto", "plain", "radio", "walkie", "phone", "megaphone", "wall", "next", "water", "helmet", "room", "hall", "church", "cave", "corridor", "mind", "past", "far", "god", "scene"};
constexpr const char *kVoiceNames[kWhose] = {"auto", "own", "monster", "giant", "demon", "child", "chipmunk", "robot", "ghost", "double", "lower", "higher", "masked"};

}  // namespace

const char *placeName(Place p) { return kPlaceNames[std::clamp(int(p), 0, kPlaceKinds - 1)]; }
const char *voiceName(Whose v) { return kVoiceNames[std::clamp(int(v), 0, kWhose - 1)]; }
bool hasNoise(Place p) { return p == Place::Radio || p == Place::Walkie || p == Place::Phone; }
bool hasAway(Place p) { return p == Place::Room || p == Place::Hall || p == Place::Church || p == Place::Cave || p == Place::Corridor; }

double placeTail(const PlaceUse &p) {
    if (p.strength <= 0) return 0;
    switch (p.kind) {
    case Place::Scene: return p.scene && p.scene->wet > 0 ? p.scene->room : 0;
    case Place::Megaphone: return .3;
    case Place::Wall: case Place::Next: return .35;
    case Place::Room: return .3;
    case Place::Corridor: return .8;
    case Place::Hall: return 1.8;
    case Place::Church: case Place::God: return 4;
    case Place::Cave: return 3;
    case Place::Mind: return 1.2;
    case Place::Past: return 2.5;
    case Place::Far: return 1;
    default: return 0;
    }
}

VoiceTune voiceSet(Whose v) {
    switch (v) {
    case Whose::Monster: return {-7, false, 0, 0, 0, 0};
    case Whose::Giant: return {-5, false, 10, 0, 0, 0};
    case Whose::Demon: return {-8, true, 0, 50, 0, 0};
    case Whose::Child: return {4, false, 0, 0, 0, 0};
    case Whose::Chipmunk: return {9, false, 0, 0, 0, 0};
    case Whose::Robot: return {0, true, 0, 0, 100, 0};
    case Whose::Ghost: return {2, true, 25, 0, 0, 0};
    case Whose::Double: return {.2, true, 0, 50, 0, 25};
    case Whose::Lower: return {-1.5, true, 0, 0, 0, 0};
    case Whose::Higher: return {1.5, true, 0, 0, 0, 0};
    case Whose::Masked: return {-3, false, 0, 0, 0, 0};
    default: return {};
    }
}
VoiceTune tuneOf(const VoiceUse &v) {
    if (!v.on) return {};
    VoiceTune t = v.changed ? v.tune : voiceSet(v.kind);
    const double k = std::clamp(v.strength, 0, 100) / 100.;
    const auto part = [&](int x) { return int(std::lround(x * k)); };
    t.pitch *= k;
    t.sway = part(t.sway);
    t.with = part(t.with);
    t.flat = part(t.flat);
    t.lag = part(t.lag);
    // Второй голос вровень с первым и такой же — это просто громче
    if (t.pitch == 0 && !t.sway && !t.flat && !t.lag) t = {};
    return t;
}
bool alters(const VoiceUse &v) { return !(tuneOf(v) == VoiceTune()); }

void tidy(PlaceUse &p) {
    p.kind = Place(std::clamp(int(p.kind), 0, kPlaceKinds - 1));
    if (p.kind == Place::Scene && !p.scene) p.kind = Place::Plain;
    if (p.kind != Place::Scene) p.scene = nullptr;
    p.strength = std::clamp(p.strength, 0, 100);
    p.noise = std::clamp(p.noise, 0, 100);
    p.away = std::clamp(p.away, 0, 100);
}
void tidy(VoiceUse &v) {
    v.kind = Whose(std::clamp(int(v.kind), 0, kWhose - 1));
    v.strength = std::clamp(v.strength, 0, 100);
    v.tune.pitch = std::isfinite(v.tune.pitch) ? std::clamp(v.tune.pitch, -12., 12.) : 0;
    for (int *x : {&v.tune.sway, &v.tune.with, &v.tune.flat}) *x = std::clamp(*x, 0, 100);
    v.tune.lag = std::clamp(v.tune.lag, 0, 40);
}

VoiceUse voiceOf(const Clip &c, const Track &t) {
    VoiceUse v = c.voice.kind != Whose::Auto ? c.voice : t.voice;
    if (v.kind == Whose::Auto) v.kind = Whose::Own;
    return v;
}
PlaceUse placeOf(const Clip &c, const Track &t) {
    PlaceUse p = c.place.kind != Place::Auto ? c.place : t.place;
    if (p.kind == Place::Auto) {
        const VoiceUse v = voiceOf(c, t);
        p = {Place::Plain, 100, 15, 30, nullptr};
        if (v.on && v.strength > 0 && v.kind == Whose::Demon) p = {Place::Room, v.strength, 15, 30, nullptr};
        if (v.on && v.strength > 0 && v.kind == Whose::Ghost) p = {Place::Past, v.strength, 15, 30, nullptr};
    }
    // Комната «Рассказчика» и зал «Трейлера» — только если другого места нет
    if (p.kind == Place::Plain && c.better && c.place.kind == Place::Auto && t.place.kind == Place::Auto) p = stylePlace(*c.better);
    if (!p.strength) p = {Place::Plain, 100, 15, 30, nullptr};      // на нуле — «Как есть»: переходить не от чего
    if (!hasNoise(p.kind)) p.noise = 15;                   // чего у места нет, то на звук не влияет
    if (!hasAway(p.kind)) p.away = 30;
    if (p.kind == Place::Plain) p.strength = 100;
    return p;
}

std::vector<PlaceJoint> placeJoints(const Project &p, const Id &track) {
    const auto t = p.get<Track>(track);
    if (!t || t->type != int(TrackType::Audio)) return {};
    std::vector<const Clip *> all;
    p.each<Clip>([&](const Clip &c) { if (c.track == track) all.push_back(&c); });
    std::sort(all.begin(), all.end(), [](const Clip *a, const Clip *b) { return a->start < b->start; });
    return placeJoints(*t, all);
}
std::vector<PlaceJoint> placeJoints(const Track &t, const std::vector<const Clip *> &clips) {
    std::vector<PlaceJoint> r;
    const Clip *left = nullptr;
    for (const Clip *next : clips) {
        if (next->off) continue;
        const Clip *was = std::exchange(left, next);
        if (!was) continue;
        const Clip &a = *was, &b = *next;
        if (a.start + a.length != b.start || placeOf(a, t) == placeOf(b, t)) continue;
        const std::int64_t most = std::min({kLongestJoint, a.length / 2, b.length / 2});
        r.push_back({a.id, b.id, b.start, std::clamp<std::int64_t>(a.placeJoint, 0, most), most});
    }
    return r;
}
SceneSound sceneFor(const VoiceHeard &scene, const VoiceHeard &own, const RoomHeard &room) {
    SceneSound r;
    r.wet = room.wet < .03 ? 0 : std::round(std::min(room.wet, .8) * 50) / 50;
    r.room = r.wet > 0 ? std::round(std::clamp(room.room, .1, 5.) * 20) / 20 : 0;
    r.bright = std::round(std::clamp(9000 - 1000 * r.room, 4500., 9000.) / 500) * 500;       // большие помещения глуше
    for (std::size_t i = 0; i < r.tone.size(); ++i) r.tone[i] = std::round(std::clamp(scene.tone[i] - own.tone[i], -18., 6.) * 2) / 2;       // прибавлять много — поднять шум
    r.gain = std::round(std::clamp(scene.lufs - own.lufs, -24., 12.) * 2) / 2;
    return r;
}
RoomWord roomWord(const SceneSound &s) {
    if (s.wet <= .02) return RoomWord::None;
    return s.room < .4 ? RoomWord::Small : s.room < .9 ? RoomWord::Room : s.room < 1.6 ? RoomWord::Hall : s.room < 2.8 ? RoomWord::Large : RoomWord::Vast;
}

std::optional<PlaceJoint> jointAt(const Project &p, const Id &left) {
    if (const auto c = p.get<Clip>(left)) for (const PlaceJoint &j : placeJoints(p, c->track)) if (j.left == left) return j;
    return {};
}
double placeShare(const PlaceJoint &j, std::int64_t at) {
    if (!j.length) return at < j.at ? 0 : 1;
    const double v = std::clamp(double(at - j.at) / double(j.length) + .5, 0., 1.);
    return v * v * (3 - 2 * v);
}
Project withJoint(Project p, const Id &left, std::int64_t length) {
    const auto c = p.get<Clip>(left);
    if (!c) return p;
    for (const PlaceJoint &j : placeJoints(p, c->track)) {
        if (!(j.left == left)) continue;
        constexpr std::int64_t step = kUsualJoint / 3;
        Clip n = *c;
        n.placeJoint = std::min(j.most, std::clamp<std::int64_t>((length + step / 2) / step * step, 0, kLongestJoint));
        if (n.placeJoint != c->placeJoint) p.put(std::move(n));
        break;
    }
    return p;
}

}  // namespace core
