#include "fitmark.h"
#include "sequence.h"

namespace core {
namespace {
std::shared_ptr<const Track> soundTrack(const Project &p, const Clip &c) { const auto t = p.get<Track>(c.track); return t && t->type == int(TrackType::Audio) ? t : nullptr; }
}  // namespace

Project withFitMark(Project now, const Project &before, const Id &import) {
    std::vector<Clip> fresh;
    now.each<Clip>([&](const Clip &c) { if (soundTrack(now, c) && !before.get<Clip>(c.id)) fresh.push_back(c); });
    for (Clip &c : fresh) { c.fit = import; now.put(std::move(c)); }
    return now;
}

Project withoutTouched(const Project &before, Project now) {
    std::vector<Clip> own;
    Table::diff(before.table(Kind::Clip), now.table(Kind::Clip), [&](const ObjectPtr &a, const ObjectPtr &b) {      // нетронутые не смотрим
        if (!a || !b || !static_cast<const Clip &>(*b).fit) return;
        const Clip &c = static_cast<const Clip &>(*b), *o = static_cast<const Clip *>(a.get());
        if ((o->volume != c.volume || o->levels != c.levels || !(o->sounds == c.sounds) || o->channels != c.channels || o->stream != c.stream || o->edits != c.edits || !(o->media == c.media))) own.push_back(c);
    });
    for (Clip &c : own) { c.fit = {}; now.put(std::move(c)); }
    return now;
}

FitWait fitWaiting(const Project &p) {
    FitWait r;
    p.each<Clip>([&](const Clip &c) {
        if (!c.fit) return;
        const auto t = soundTrack(p, c);
        if (!t || t->locked) return;
        r.imports.insert(c.fit);
        r.media[c.fit].insert(c.media);
    });
    return r;
}

Project withoutFit(Project p, const Id &import) {
    std::vector<Clip> all;
    p.each<Clip>([&](const Clip &c) { if (c.fit == import) all.push_back(c); });
    for (Clip &c : all) { c.fit = {}; p.put(std::move(c)); }
    return p;
}

Project withFit(Project p, const Id &import, const std::map<Id, std::optional<FitSound>> &files) {
    std::vector<Clip> all;
    p.each<Clip>([&](const Clip &c) {
        const auto t = c.fit == import ? soundTrack(p, c) : nullptr;
        if (t && files.contains(c.media)) all.push_back(c);
    });
    for (Clip &c : all) {
        c.fit = {};
        if (const auto &f = files.at(c.media); f && !p.get<Track>(c.track)->locked) {
            if (c.better && c.better->fix.loud) { p.put(std::move(c)); continue; }      // громкость уже поставило «Улучшить голос»
            c.volume = c.fitted = f->volume;
            c.sounds = f->sounds;
        }
        p.put(std::move(c));
    }
    return p;
}

}  // namespace core
