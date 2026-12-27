#include "splitting.h"
#include "frameindex.h"
#include "history.h"
#include "tracks.h"
#include <algorithm>
#include <map>

namespace core {
namespace {
constexpr std::int64_t kRate = 48000, kSample = kFlicks / kRate, kSpare = kRate * 10, kJoin = 480;
std::int64_t lengthOf(const Media &m) { return m.duration > 0 ? (m.duration + kSample - 1) / kSample : INT64_MAX / 4; }
std::size_t firstSplit(const Edits &e) { return std::size_t(std::find_if(e.begin(), e.end(), [](const EditStep &x) { return x.type == SoundEdit::Split; }) - e.begin()); }

// Одному мигу таймлайна отвечает один миг файла
bool inStep(const Clip &a, const Clip &b) {
    if (!(a.media == b.media) || a.reversed != b.reversed || a.speedNum * b.speedDen != b.speedNum * a.speedDen) return false;
    const auto zero = [](const Clip &c) { return c.reversed ? c.start + scaled(pieceEnd(c), c.speedDen, c.speedNum) : c.start - scaled(c.in, c.speedDen, c.speedNum); };
    return std::abs(zero(a) - zero(b)) <= kSample;
}
std::shared_ptr<const Clip> partner(const Project &p, const Clip &c) {
    const EditStep &s = *splitOf(c.edits);
    std::shared_ptr<const Clip> r;
    std::int64_t most = 0;
    p.each<Clip>([&](const Clip &x) {
        const EditStep *o = splitOf(x.edits);
        if (!o || x.id == c.id || o->pair != s.pair || o->voice == s.voice || !inStep(c, x)) return;
        const std::int64_t common = std::min(c.start + c.length, x.start + x.length) - std::max(c.start, x.start);
        if (common > most || (common == most && common > 0 && x.start < r->start)) { most = common; r = p.get<Clip>(x.id); }
    });
    return r;
}
bool sameSound(const Clip &a, const Clip &b) {
    return a.media == b.media && a.edits == b.edits && a.in == b.in && pieceEnd(a) == pieceEnd(b) && a.length == b.length && a.reversed == b.reversed && a.channels == b.channels && a.stream == b.stream;
}
}  // namespace

const EditStep *splitOf(const Edits &e) { const std::size_t i = firstSplit(e); return i < e.size() ? &e[i] : nullptr; }

bool coveredBySplit(const Clip &c, std::int64_t length) {
    if (c.edits.empty() || c.edits.back().type != SoundEdit::Split) return false;
    const EditStep &s = c.edits.back();
    Span h = heardOf(c);
    h.from = std::clamp<std::int64_t>(h.from, 0, length);
    h.to = std::clamp<std::int64_t>(h.to, 0, length);
    return h.from >= (s.from <= 0 ? 0 : s.from + kJoin) && h.to <= (s.to >= length ? s.to : s.to - kJoin);
}

void newPairs(Project &p, const Picked &copies) {
    std::map<std::string, std::string> fresh;
    for (const Id &id : copies) {
        const auto was = p.get<Clip>(id);
        if (!was || !splitOf(was->edits)) continue;
        Clip c = *was;
        for (EditStep &e : c.edits) if (e.type == SoundEdit::Split) { std::string &n = fresh[e.pair]; if (n.empty()) n = Id::make().text(); e.pair = n; }
        p.put(std::move(c));
    }
}

bool stretchedPast(const Project &was, const Project &now) {
    const auto past = [](const Project &p, const Clip &c) {
        const EditStep *s = splitOf(c.edits);
        const auto m = s && !s->voice ? p.get<Media>(c.media) : nullptr;
        if (!m) return false;
        const Span h = heardOf(c);
        return h.from < s->from || h.to > std::min(s->to, lengthOf(*m));
    };
    bool r = false;
    now.each<Clip>([&](const Clip &c) { if (!r && !c.edits.empty() && past(now, c)) { const auto o = was.get<Clip>(c.id); r = o && splitOf(o->edits) && !past(was, *o); } });
    return r;
}

std::string splitFolder() { return dataName("audio/separated/"); }

std::set<std::string> splitsIn(const State &s) {
    std::set<std::string> r;
    const auto see = [&](const ObjectPtr &o) { if (o && o->kind() == Kind::Clip) for (const EditStep &e : static_cast<const Clip &>(*o).edits) if (!e.file.empty()) r.insert(e.file); };
    s.project.table(Kind::Clip).each(see);
    for (const StepPtr &x : s.steps) {
        if (const std::string &raw = x->stored(); !raw.empty() && raw.find("audio/separated/") == std::string::npos) continue;
        for (const Change &c : x->changes()) { see(c.before); see(c.after); }
    }
    return r;
}

void sweepSplits(const fs::path &data, const std::set<std::string> &keep, std::int64_t snapshot) {
    std::error_code ec;
    std::vector<fs::path> old;
    for (fs::directory_iterator it(data / "audio" / "separated", ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code no;
        const auto age = std::chrono::duration_cast<std::chrono::milliseconds>(fs::file_time_type::clock::now() - fs::last_write_time(it->path(), no)).count();
        if (no || nowMs() - age > snapshot) continue;
        const bool half = it->path().extension() == ".part";       // брошенное недописанным: час — и лишнее
        if (half ? age > 3600'000 : !keep.contains(splitFolder() + toUtf8(it->path().filename()))) old.push_back(it->path());
    }
    for (const fs::path &f : old) fs::remove(f, ec);
}

SplitCan canSplit(const Project &p, const Id &clip) {
    const auto c = p.get<Clip>(clip);
    const auto t = c ? p.get<Track>(c->track) : nullptr;
    const auto m = c ? p.get<Media>(c->media) : nullptr;
    if (!t || !m || t->type != int(TrackType::Audio)) return SplitCan::Nothing;
    if (m->type != int(MediaType::Video) && m->type != int(MediaType::Audio)) return SplitCan::Compound;
    if (t->locked) return SplitCan::Locked;
    if (splitOf(c->edits)) if (const auto o = partner(p, *c)) if (const auto k = p.get<Track>(o->track); k && k->locked) return SplitCan::Locked;
    return SplitCan::Yes;
}

std::optional<SplitJob> splitJob(const Project &p, const Id &clip) {
    if (canSplit(p, clip) != SplitCan::Yes) return {};
    const Clip c = *p.get<Clip>(clip);
    SplitJob j;
    j.media = *p.get<Media>(c.media);
    j.was.push_back(c);
    j.base = c.edits;
    j.channels = c.channels;
    j.stream = c.stream;
    if (const std::size_t i = firstSplit(c.edits); i < c.edits.size()) {
        const EditStep &s = c.edits[i];
        j.base.resize(i);
        j.channels = s.channels;
        j.stream = s.stream;
        j.pair = s.pair;
        if (const auto o = partner(p, c)) j.was.push_back(*o);
    } else j.pair = Id::make().text();
    j.part = heardOf(c);
    for (const Clip &x : j.was) { const Span h = heardOf(x); j.part = {std::min(j.part.from, h.from), std::max(j.part.to, h.to)}; }
    const std::int64_t length = lengthOf(j.media);
    j.part = {std::clamp<std::int64_t>(j.part.from - kSpare, 0, length), std::clamp<std::int64_t>(j.part.to + kSpare, 0, length)};
    if (j.part.from >= j.part.to) return {};
    return j;
}

bool placeSplit(Project &p, const SplitJob &job, const SplitFiles &files, Id &track, const std::string &name) {
    std::vector<Clip> now;
    for (const Clip &w : job.was) {
        const auto c = p.get<Clip>(w.id);
        const auto t = c ? p.get<Track>(c->track) : nullptr;
        if (!t || t->locked || !sameSound(*c, w)) return false;
        now.push_back(*c);
    }
    EditStep step;
    step.type = SoundEdit::Split;
    step.whole = false;
    step.from = job.part.from;
    step.to = job.part.to;
    step.atStart = step.atEnd = false;
    step.channels = job.channels;
    step.stream = job.stream;
    step.pair = job.pair;
    const auto stepFor = [&](bool voice) { EditStep s = step; s.voice = voice; s.file = voice ? files.voice : files.back; return s; };
    bool haveVoice = false;
    std::optional<Clip> back;
    for (Clip &c : now) {
        const std::size_t i = firstSplit(c.edits);
        if (i < c.edits.size()) {                      // повторно: меняются только файлы и закрытый кусок
            c.edits[i] = stepFor(c.edits[i].voice);
            haveVoice = haveVoice || c.edits[i].voice;
        } else {
            c.edits.push_back(stepFor(false));
            c.channels = Channels::Both;
            c.stream = 0;
            c.content = SoundKind::Music;
        }
        if (!c.edits[i].voice) back = c;
        p.put(c);
    }
    if (haveVoice || !back) return true;
    if (!back->link) { back->link = Id::make(); p.put(*back); }     // сцеплены: режутся, двигаются и подрезаются вместе
    Clip v;
    v.id = Id::make();
    v.inside = back->inside;
    v.media = back->media;
    v.link = back->link;
    v.group = back->group;
    v.start = back->start;
    v.length = back->length;
    v.in = back->in;
    v.out = back->out;
    v.speedNum = back->speedNum;
    v.speedDen = back->speedDen;
    v.reversed = back->reversed;
    v.keepPitch = back->keepPitch;
    v.content = SoundKind::Voice;
    v.edits = job.base;
    v.edits.push_back(stepFor(true));
    bool busy = !track || !p.get<Track>(track);
    p.each<Clip>([&](const Clip &c) { busy = busy || (c.track == track && c.start < v.start + v.length && c.start + c.length > v.start); });
    if (busy) {
        std::string title = name;
        for (int n = 2;; ++n) {
            bool taken = false;
            p.each<Track>([&](const Track &t) { taken = taken || t.name == title; });
            if (!taken) break;
            title = name + ' ' + std::to_string(n);
        }
        // Прямо под дорожкой фона
        const double from = p.get<Track>(back->track)->order;
        double next = 1e6;
        p.each<Track>([&](const Track &t) { if (t.order > from) next = std::min(next, t.order); });
        track = addTrack(p, TrackType::Audio, title);
        Track t = *p.get<Track>(track);
        t.name = title;
        t.muted = true;
        if (next < 1e6) t.order = (from + next) / 2;
        p.put(t);
    }
    v.track = track;
    p.put(v);
    return true;
}

}  // namespace core
