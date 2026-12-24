#include "soundpick.h"
#include "sequence.h"
#include "tracks.h"
#include <algorithm>

namespace core {
namespace {
std::shared_ptr<const Track> soundTrack(const Project &p, const Id &id) { const auto t = p.get<Track>(id); return t && t->type == int(TrackType::Audio) ? t : nullptr; }
}  // namespace

std::vector<Id> soundsOf(const Project &p, const Picked &picked, const Id &clicked) {
    std::vector<Id> r;
    const auto add = [&](const Id &id) { if (std::find(r.begin(), r.end(), id) == r.end()) r.push_back(id); };
    const auto take = [&](const Id &id) {
        const auto c = p.get<Clip>(id);
        if (!c) return;
        if (soundTrack(p, c->track)) return add(id);
        if (c->link) p.each<Clip>([&](const Clip &o) { if (o.link == c->link && !(o.id == id) && soundTrack(p, o.track)) add(o.id); });
    };
    const bool one = !clicked ? picked.size() == 1 : picked.contains(clicked) && together(p, {clicked}) == picked;
    if (clicked && picked.contains(clicked)) take(clicked);
    if (one && !r.empty()) { r.resize(1); return r; }
    for (const Id &id : picked) take(id);
    if (one && !r.empty()) r.resize(1);
    return r;
}

bool hasSounds(const Project &p) {
    std::set<Id> tracks;
    p.each<Track>([&](const Track &t) { if (t.type == int(TrackType::Audio)) tracks.insert(t.id); });
    bool r = false;
    p.each<Clip>([&](const Clip &c) { r = r || tracks.contains(c.track); });
    return r;
}

std::vector<Id> soundsOn(const Project &p, const Id &track) {
    std::vector<std::pair<std::int64_t, Id>> all;
    p.each<Clip>([&](const Clip &c) { if (c.track == track) all.push_back({c.start, c.id}); });
    std::sort(all.begin(), all.end());
    std::vector<Id> r;
    for (const auto &x : all) r.push_back(x.second);
    return r;
}

std::shared_ptr<const Track> mainSound(const Project &p) {
    std::shared_ptr<const Track> r;
    p.each<Track>([&](const Track &t) { if (t.type == int(TrackType::Audio) && (!r || (t.main && !r->main) || (t.main == r->main && t.order < r->order))) r = std::make_shared<const Track>(t); });
    return r;
}

bool changeClips(Project &p, const std::vector<Id> &clips, const std::function<void(Clip &)> &f) {
    bool changed = false;
    for (const Id &id : clips) {
        const auto was = p.get<Clip>(id);
        const auto t = was ? soundTrack(p, was->track) : nullptr;
        if (!t || t->locked) continue;
        Clip c = *was;
        f(c);
        if (c.volume == was->volume && c.levels == was->levels && c.sounds == was->sounds && c.fadeIn == was->fadeIn && c.fadeOut == was->fadeOut && c.fadeInShape == was->fadeInShape && c.fadeOutShape == was->fadeOutShape &&
            c.channels == was->channels && c.stream == was->stream && c.off == was->off) continue;
        p.put(std::move(c));
        changed = true;
    }
    return changed;
}

void setFadeLength(Clip &c, bool out, std::int64_t length) {
    const Fades f = fadesOf(c);
    c.fadeIn = f.in;
    c.fadeOut = f.out;
    (out ? c.fadeOut : c.fadeIn) = std::clamp<std::int64_t>(length, 0, std::max<std::int64_t>(0, c.length - (out ? f.in : f.out)));
}

void setSolo(Project &p, const Id &track, bool only, bool clear) {
    std::vector<Track> all;
    p.each<Track>([&](const Track &t) {
        if (t.type != int(TrackType::Audio)) return;
        const bool on = clear ? false : only ? t.id == track : t.id == track ? !t.solo : t.solo;
        if (on != t.solo) { Track n = t; n.solo = on; all.push_back(n); }
    });
    for (Track &t : all) p.put(std::move(t));
}

bool duckUnderFirst(Project &p, const Id &track) {
    const auto was = soundTrack(p, track);
    if (!was) return false;
    if (leadOf(p, *was)) return true;                      // уже тихнет
    const auto can = leadsFor(p, track);
    if (can.empty()) return false;
    // Лучше та, на которой что-то есть
    Id under = can.front();
    for (const Id &id : can) if (!soundsOn(p, id).empty()) { under = id; break; }
    Track t = *was;
    t.duck.under = under;
    p.put(std::move(t));
    return true;
}

}  // namespace core
