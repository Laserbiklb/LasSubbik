#include "recordplace.h"
#include "sequence.h"
#include <algorithm>
#include <chrono>
#include <ctime>
#include <vector>

namespace core {
namespace {
std::int64_t nextClip(const Project &p, const Id &track, std::int64_t at, bool &busy) {
    std::int64_t r = INT64_MAX;
    busy = false;
    p.each<Clip>([&](const Clip &c) {
        if (c.track != track) return;
        if (c.start > at) r = std::min(r, c.start);
        else if (c.start + c.length > at) busy = true;
    });
    return r;
}
}  // namespace

RecordPlace recordPlace(const Project &p, std::int64_t at, const Id &current, const Id &last, const std::string &name) {
    Id main;
    p.each<Track>([&](const Track &t) { if (t.type == int(TrackType::Audio) && t.main) main = t.id; });
    for (const Id &id : {current ? current : main, last}) {
        const auto t = id ? p.get<Track>(id) : nullptr;
        if (!t || t->type != int(TrackType::Audio) || t->locked || t->muted) continue;
        bool busy;
        const std::int64_t next = nextClip(p, id, at, busy);
        if (!busy && next - at >= kFlicks) return {id, {}, next};
    }
    for (int n = 1;; ++n) {
        const std::string s = name + ' ' + std::to_string(n);
        bool taken = false;
        p.each<Track>([&](const Track &t) { taken = taken || t.name == s; });
        if (!taken) return {{}, s, INT64_MAX};
    }
}

Voiced withRecording(Project p, const RecordPlace &where, Media m, std::int64_t start, std::int64_t length) {
    Voiced r;
    r.track = where.track;
    if (const auto t = r.track ? p.get<Track>(r.track) : nullptr; !t || t->type != int(TrackType::Audio) || t->locked) r.track = {};
    if (r.track) p.each<Clip>([&](const Clip &c) { if (c.track == where.track && c.start < start + length && c.start + c.length > start) r.track = {}; });
    if (!r.track) {
        std::string name = where.name;
        for (int n = 1; name.empty(); ++n) {
            name = "Запись " + std::to_string(n);
            p.each<Track>([&](const Track &t) { if (t.name == name) name.clear(); });
        }
        r.track = addTrack(p, TrackType::Audio, name);
        Track t = *p.get<Track>(r.track);
        t.name = name;
        p.put(t);
    }
    // Слушают только выбранные — запись тоже должна быть слышна
    bool solo = false;
    p.each<Track>([&](const Track &t) { solo = solo || t.solo; });
    if (Track t = *p.get<Track>(r.track); solo && !t.solo) { t.solo = true; p.put(t); }
    m.type = int(MediaType::Audio);
    m.id = Id::make();
    p.put(m);
    Clip c;
    c.id = r.clip = Id::make();
    c.track = r.track;
    c.media = m.id;
    c.start = start;
    c.length = length;
    newFades(c);
    p.put(c);
    r.project = std::move(p);
    return r;
}

fs::path recordingsFolder(const fs::path &data) { return data / "audio" / "recordings"; }

std::string recordingName(std::int64_t ms, const fs::path &folder) {
    const std::time_t t = std::time_t(ms / 1000);
    std::tm x{};
#ifdef _WIN32
    localtime_s(&x, &t);
#else
    localtime_r(&t, &x);
#endif
    char s[40];
    std::strftime(s, sizeof s, "%Y-%m-%d %H-%M-%S", &x);
    std::string name = std::string("Запись ") + s;
    std::error_code ec;
    for (int n = 2; fs::exists(folder / fromUtf8(name + ".wav"), ec); ++n) name = std::string("Запись ") + s + " (" + std::to_string(n) + ")";
    return name + ".wav";
}

std::set<std::string> recordingsIn(const State &s) {
    static const std::string kWhere = dataName("audio/recordings/");
    std::set<std::string> r;
    const auto see = [&](const ObjectPtr &o) { if (o && o->kind() == Kind::Media) if (const auto &m = static_cast<const Media &>(*o); m.path.starts_with(kWhere)) r.insert(m.path); };
    s.project.table(Kind::Media).each(see);
    for (const StepPtr &x : s.steps) {
        if (const std::string &raw = x->stored(); !raw.empty() && raw.find(kWhere) == std::string::npos) continue;
        for (const Change &c : x->changes()) { see(c.before); see(c.after); }
    }
    return r;
}

void sweepRecordings(const fs::path &data, const std::set<std::string> &keep, std::int64_t snapshot) {
    std::error_code ec;
    std::vector<fs::path> old;
    const fs::path folder = recordingsFolder(data);
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path &f = it->path();
        std::error_code no;
        const auto age = std::chrono::duration_cast<std::chrono::milliseconds>(fs::file_time_type::clock::now() - fs::last_write_time(f, no)).count();
        if (no || nowMs() - age > snapshot) continue;
        fs::path note = f;
        note += ".json";
        if (f.extension() == ".wav" && !fs::exists(note, no) && !keep.contains(dataName("audio/recordings/" + toUtf8(f.filename())))) old.push_back(f);
    }
    for (const fs::path &f : old) fs::remove(f, ec);
}

}  // namespace core
