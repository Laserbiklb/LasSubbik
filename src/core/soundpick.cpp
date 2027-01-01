#include "soundpick.h"
#include "files.h"
#include "sequence.h"
#include "splitting.h"
#include "tracks.h"
#include <algorithm>
#include <map>
#include <optional>
#include <set>

namespace core {
namespace {
std::shared_ptr<const Track> soundTrack(const Project &p, const Id &id) { const auto t = p.get<Track>(id); return t && t->type == int(TrackType::Audio) ? t : nullptr; }
}  // namespace

std::vector<Id> soundsOf(const Project &p, const Picked &picked, const Id &clicked) {
    std::vector<Id> r;
    std::set<Id> have;
    const auto add = [&](const Id &id) { if (have.insert(id).second) r.push_back(id); };
    // Звук, сцепленный с видео: один перебор на всё выделение. Отделённый голос — последним: у видео настраивается его фон
    std::map<Id, std::vector<Id>> linked;
    bool listed = false;
    const auto list = [&] {
        listed = true;
        for (const bool voice : {false, true}) p.each<Clip>([&](const Clip &o) {
            if (!o.link || !soundTrack(p, o.track)) return;
            const EditStep *s = splitOf(o.edits);
            if ((s && s->voice) == voice) linked[o.link].push_back(o.id);
        });
    };
    const auto take = [&](const Id &id) {
        const auto c = p.get<Clip>(id);
        if (!c) return;
        if (soundTrack(p, c->track)) return add(id);
        if (!c->link) return;
        if (!listed) list();
        if (const auto i = linked.find(c->link); i != linked.end()) for (const Id &o : i->second) add(o);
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

namespace {
bool recorded(const Media &m) { static const std::string records = dataName("audio/recordings/"); return m.path.rfind(records, 0) == 0; }
}  // namespace

SoundKind contentOf(const Project &p, const Clip &c, const ShareOf &share) {
    if (c.content != SoundKind::Auto) return c.content;
    const auto m = p.get<Media>(c.media);
    if (!m || m->type != int(MediaType::Audio)) return SoundKind::Mix;
    if (recorded(*m)) return SoundKind::Voice;
    if (const auto s = share ? share(*m, c.stream) : std::nullopt; s && *s >= kSpeech) return SoundKind::Voice;
    return (m->duration > 0 ? m->duration : c.length) < kShort ? SoundKind::Sounds : SoundKind::Music;
}

std::optional<SoundKind> contentOf(const Project &p, const std::vector<Id> &clips, const ShareOf &share) {
    std::optional<SoundKind> r;
    for (const Id &id : clips) if (const auto c = p.get<Clip>(id)) { const SoundKind k = contentOf(p, *c, share); if (r && *r != k) return {}; r = k; }
    return r;
}

SoundKind trackContent(const Project &p, const Id &track, const ShareOf &share) {
    std::int64_t length[int(SoundKind::Mix) + 1]{};
    std::map<std::pair<Id, int>, std::optional<double>> heard;     // файл спрашиваем один раз, а не у каждого куска
    const ShareOf once = share ? ShareOf([&](const Media &m, int stream) { const auto [i, fresh] = heard.try_emplace({m.id, stream}); if (fresh) i->second = share(m, stream); return i->second; }) : ShareOf();
    p.each<Clip>([&](const Clip &c) { if (c.track == track) length[int(contentOf(p, c, once))] += c.length; });
    int best = int(SoundKind::Sounds);                     // пустая — где кнопок меньше всего
    for (int k = int(SoundKind::Voice); k <= int(SoundKind::Mix); ++k) if (length[k] > length[best]) best = k;
    return SoundKind(best);
}

std::vector<Unheard> unheard(const Project &p) {
    std::vector<Unheard> r;
    std::map<Id, std::shared_ptr<const Media>> files;
    p.each<Media>([&](const Media &m) { if (m.type == int(MediaType::Audio) && !recorded(m) && m.duration > 0) files.emplace(m.id, nullptr); });
    if (files.empty()) return r;
    std::set<std::pair<Id, int>> seen;
    p.each<Clip>([&](const Clip &c) {
        if (c.content != SoundKind::Auto || !files.contains(c.media) || !seen.insert({c.media, c.stream}).second) return;
        r.push_back({p.get<Media>(c.media), c.stream});
    });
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
            c.channels == was->channels && c.stream == was->stream && c.off == was->off && c.content == was->content && c.place == was->place && c.voice == was->voice && c.placeJoint == was->placeJoint && c.better == was->better && c.edits == was->edits) continue;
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

bool duckUnderFirst(Project &p, const Id &track, const ShareOf &share) {
    const auto was = soundTrack(p, track);
    if (!was) return false;
    if (leadOf(p, *was)) return true;                      // уже тихнет
    const auto can = leadsFor(p, track);
    if (can.empty()) return false;
    const auto first = [&](auto good) { for (const Id &id : can) if (!soundsOn(p, id).empty() && good(id)) return id; return Id{}; };
    Id under = first([&](const Id &id) { return trackContent(p, id, share) == SoundKind::Voice; });
    if (!under) under = first([](const Id &) { return true; });
    if (!under) under = can.front();
    Track t = *was;
    t.duck.under = under;
    p.put(std::move(t));
    return true;
}

}  // namespace core
