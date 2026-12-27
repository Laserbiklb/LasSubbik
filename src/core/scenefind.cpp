#include "scenefind.h"
#include "compound.h"
#include "sequence.h"
#include <algorithm>

namespace core {
namespace {
std::string fileName(const std::string &path) { const auto i = path.find_last_of("/\\"); return i == std::string::npos ? path : path.substr(i + 1); }
SceneSource viewOf(const Clip &c, const Media &m, std::int64_t at) {
    const std::int64_t end = c.start + c.length, wide = std::min(kSceneView, c.length), from = std::clamp(at - wide / 2, c.start, end - wide);
    return {c.id, fileName(m.path), from, from + wide};
}
Project one(const Project &p, const Id &clip, const std::function<void(Clip &, Track &)> &f) {
    Project r = p;
    p.each<Clip>([&](const Clip &c) { if (c.id != clip) r.erase<Clip>(c.id); });
    if (const auto c = p.get<Clip>(clip)) if (const auto t = p.get<Track>(c->track)) {
        Clip k = *c;
        Track n = *t;
        k.off = false;
        n.muted = false;
        n.duck.under = {};
        f(k, n);
        r.put(k);
        r.put(n);
    }
    ProjectSettings s = *p.settings();
    s.volume = 1;
    s.sounds.clear();
    r.put(s);
    return r;
}
}  // namespace

std::optional<SceneSource> sceneAt(const Project &p, const std::vector<Id> &own, std::int64_t at) {
    std::set<Id> films;
    p.each<Clip>([&](const Clip &c) { if (const auto t = p.get<Track>(c.track); c.link && t && t->type == int(TrackType::Video)) films.insert(c.link); });
    std::shared_ptr<const Clip> best;
    std::int64_t least = INT64_MAX;
    p.each<Clip>([&](const Clip &c) {
        const auto t = p.get<Track>(c.track);
        const auto m = p.get<Media>(c.media);
        if (!t || !m || t->type != int(TrackType::Audio) || !c.link || !films.contains(c.link) || isCompound(*m) || c.length < kSceneLeast || std::find(own.begin(), own.end(), c.id) != own.end()) return;
        // Голос, отделённый от этого же видео, — не сцена: слушается сам звук видео
        for (const EditStep &e : c.edits) if (e.type == SoundEdit::Split && e.voice) return;
        const std::int64_t away = at < c.start ? c.start - at : at >= c.start + c.length ? at - c.start - c.length + 1 : 0;
        if (away < least || (away == least && best && c.id < best->id)) { least = away; best = p.get<Clip>(c.id); }
    });
    return best ? std::optional(viewOf(*best, *p.get<Media>(best->media), at)) : std::nullopt;
}
std::optional<SceneSource> sceneOf(const Project &p, const SceneSound &s) {
    const auto x = sceneAt(p, {}, (s.from + s.to) / 2);
    const auto c = x ? p.get<Clip>(x->clip) : nullptr;
    return c && x->name == s.name && c->start <= s.from && s.to <= c->start + c->length ? x : std::nullopt;
}

Project hearScene(const Project &p, const Id &clip) {
    return one(p, clip, [](Clip &c, Track &t) {
        std::erase_if(c.edits, [](const EditStep &e) { return e.type == SoundEdit::Split; });
        c.place = t.place = {};
        c.voice = t.voice = {};
    });
}
Project hearOwn(const Project &p, const Id &clip) {
    return one(p, clip, [](Clip &c, Track &t) { c.place = {Place::Plain, 100, 15, 30, nullptr}; t.place = {}; });
}
Project hearOnly(const Project &p, const std::vector<Id> &clips) {
    Project r = p;
    std::set<Id> tracks;
    for (const Id &id : clips) if (const auto c = p.get<Clip>(id)) tracks.insert(c->track);
    p.each<Track>([&](const Track &t) {
        if (t.type != int(TrackType::Audio)) return;
        Track n = t;
        n.muted = !tracks.contains(t.id);
        n.solo = false;
        r.put(n);
    });
    p.each<Clip>([&](const Clip &c) { if (tracks.contains(c.track) && std::find(clips.begin(), clips.end(), c.id) == clips.end()) { Clip n = c; n.off = true; r.put(n); } });
    return r;
}

}  // namespace core
