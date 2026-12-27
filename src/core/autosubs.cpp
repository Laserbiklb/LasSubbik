#include "autosubs.h"
#include "frameindex.h"
#include "richtext.h"
#include "splitting.h"
#include <algorithm>

namespace core {
namespace {
constexpr std::int64_t kMs = kFlicks / 1000, kPause = 700 * kMs, kLongestCue = 6000 * kMs, kBrief = 700 * kMs, kTail = 150 * kMs, kLeast = 100 * kMs, kAfterLast = 2000 * kMs, kStray = 300 * kMs, kSoundSample = kFlicks / 48000;
constexpr std::size_t kLetters = 84, kDepth = 16;      // две строки по 42 знака

void look(const Project &p, const Clip *outer, const std::vector<Id> &way, std::int64_t from, std::int64_t to, ToHear &r) {
    if (way.size() > kDepth) return;
    p.each<Clip>([&](const Clip &c) {
        const auto t = p.get<Track>(c.track);
        const auto m = p.get<Media>(c.media);
        if (!t || !m) return;
        const auto in = contentOf(p, m->id);        // составной — один клип и на картинку, и на звук
        if (!in && t->type != int(TrackType::Audio)) return;
        const Clip mine = outer ? carried(c, *outer) : c;
        const std::int64_t a = std::max(from, mine.start), b = std::min(to, mine.start + mine.length);
        if (a >= b) return;
        std::vector<Id> next = way;
        next.push_back(c.id);
        if (in) return look(*in, &mine, next, a, b, r);
        if (m->type != int(MediaType::Video)) return;
        if (mine.reversed) { r.backwards = true; return; }
        const EditStep *s = splitOf(c.edits);
        if (!s) return r.clips.push_back({std::move(next), mine, *m, a, b});
        // Разделённый звук: вместо фона слушается голос, а где голоса нет — звук видео, как он был
        const auto hear = [&](const EditStep &e, const Clip &of, std::int64_t from_, std::int64_t to_) {
            HeardClip h{next, of, *m, from_, to_};
            h.media.path = e.file;
            h.media.print = e.file;
            h.media.duration = (e.to - e.from) * kSoundSample;
            h.clip.in -= e.from * kSoundSample;
            if (h.clip.out > 0) h.clip.out -= e.from * kSoundSample;
            h.clip.stream = 0;
            h.clip.edits.clear();
            r.clips.push_back(std::move(h));
        };
        // Где на таймлайне лежит разделённое у этого клипа
        const auto span = [&](const EditStep &e, const Clip &of) {
            const auto place = [&](std::int64_t sample) { return of.start + scaled(sample * kSoundSample - of.in, of.speedDen, of.speedNum); };
            return std::pair{std::max(a, place(e.from)), std::min(b, place(e.to))};
        };
        const auto pairOf = [&](const Clip &x) { const EditStep *o = splitOf(x.edits); return o && o->pair == s->pair && o->voice != s->voice && x.media == c.media && !x.reversed && x.speedNum * c.speedDen == c.speedNum * x.speedDen && std::abs((x.start - scaled(x.in, x.speedDen, x.speedNum)) - (c.start - scaled(c.in, c.speedDen, c.speedNum))) <= kSoundSample ? o : nullptr; };
        std::vector<std::pair<std::int64_t, std::int64_t>> voiced;     // что закрыто парой
        p.each<Clip>([&](const Clip &x) {
            const EditStep *o = x.id == c.id ? nullptr : pairOf(x);
            if (!o) return;
            const Clip other = outer ? carried(x, *outer) : x;
            const EditStep &e = s->voice ? *s : *o;
            auto [from_, to_] = span(e, mine);
            from_ = std::max(from_, other.start);
            to_ = std::min(to_, other.start + other.length);
            if (from_ < to_) voiced.push_back({from_, to_});
            if (from_ < to_ && !s->voice) hear(e, mine, from_, to_);
        });
        if (s->voice) {                                    // голос без фона на том же месте — сам по себе
            if (const auto [from_, to_] = span(*s, mine); voiced.empty() && from_ < to_) hear(*s, mine, from_, to_);
            return;
        }
        std::sort(voiced.begin(), voiced.end());
        std::int64_t at = a;
        voiced.push_back({b, b});
        for (const auto &[from_, to_] : voiced) {
            if (from_ - at > kLeast) r.clips.push_back({next, mine, *m, at, std::min(from_, b)});
            at = std::max(at, to_);
        }
    });
}
bool ends(const std::string &s, std::initializer_list<const char *> with) { return std::any_of(with.begin(), with.end(), [&](const char *w) { return s.ends_with(w); }); }
}  // namespace

std::int64_t HeardClip::inFile(std::int64_t time) const { return clip.in + scaled(time - clip.start, clip.speedNum, clip.speedDen); }
std::int64_t HeardClip::outside(std::int64_t file) const { return clip.start + scaled(file - clip.in, clip.speedDen, clip.speedNum); }

ToHear toHear(const Project &view, const std::optional<Range> &range) {
    ToHear r;
    look(view, nullptr, {}, range ? range->from : 0, range ? range->to : INT64_MAX, r);
    std::sort(r.clips.begin(), r.clips.end(), [](const HeardClip &a, const HeardClip &b) { return a.from != b.from ? a.from < b.from : a.way < b.way; });
    return r;
}

bool unchanged(const Project &view, const HeardClip &was) {
    // Место и видимость внутри составных меняются и у него, поэтому сравнивается то, что получилось снаружи
    for (const HeardClip &x : toHear(view).clips) {
        if (x.way != was.way) continue;
        const Clip &a = x.clip, &b = was.clip;
        const bool file = x.media.path == was.media.path || (!was.media.print.empty() && x.media.print == was.media.print);
        // У разделённого звука один клип — несколько кусков: подходит любой
        if (file && x.from <= was.from && x.to >= was.to && a.start == b.start && a.length == b.length && a.in == b.in && a.speedNum == b.speedNum && a.speedDen == b.speedDen) return true;
    }
    return false;
}

std::vector<HeardCue> cuesFrom(const std::vector<HeardWord> &heard, std::int64_t from, std::int64_t to) {
    // Одно короткое чужое слово между словами одного человека — ошибка: реплику из-за него не режут
    std::vector<HeardWord> words = heard;
    for (std::size_t i = 1; i + 1 < words.size(); ++i) if (heard[i].who >= 0 && heard[i].who != heard[i - 1].who && heard[i - 1].who >= 0 && heard[i - 1].who == heard[i + 1].who && heard[i].to - heard[i].from < kStray) words[i].who = heard[i - 1].who;
    const auto voice = [](const std::vector<HeardWord> &l) { for (const HeardWord &w : l) if (w.who >= 0) return w.who; return -1; };
    std::vector<HeardCue> r;
    std::vector<HeardWord> now;
    const auto close = [&] {
        if (now.empty()) return;
        HeardCue c{now.front().from, now.back().to, now.front().text, voice(now)};
        for (std::size_t i = 1; i < now.size(); ++i) c.text += ' ' + now[i].text;
        r.push_back(std::move(c));
        now.clear();
    };
    for (const HeardWord &w : words) {
        if (w.who >= 0 && voice(now) >= 0 && voice(now) != w.who) close();         // заговорил другой: хвост после запятой не переносится
        if (!now.empty()) {
            std::size_t letters = decode(w.text).size();
            for (const HeardWord &x : now) letters += decode(x.text).size() + 1;
            const bool pause = w.from - now.back().to >= kPause;
            if (pause || letters > kLetters || w.to - now.front().from > kLongestCue) {
                // Не поместилось — лучше разрезать по запятой, если она не в самом начале
                std::size_t cut = pause ? 0 : now.size() - 1;
                while (cut > 0 && !ends(now[cut].text, {",", ";", ":"})) --cut;
                if (cut > 0 && cut >= now.size() / 2) {
                    std::vector<HeardWord> tail(now.begin() + std::ptrdiff_t(cut) + 1, now.end());
                    now.resize(cut + 1);
                    close();
                    now = std::move(tail);
                } else close();
            }
        }
        now.push_back(w);
        if (ends(w.text, {".", "?", "!", "…"})) close();
    }
    close();
    // Не мелькают и не наезжают друг на друга
    for (std::size_t i = 0; i < r.size(); ++i) {
        const std::int64_t next = i + 1 < r.size() ? r[i + 1].from : r[i].to + kAfterLast;
        r[i].to = std::min(std::max(r[i].to + kTail, r[i].from + kBrief), std::max(next, r[i].from + kLeast));
    }
    for (HeardCue &c : r) { c.from = std::clamp(c.from, from, std::max(from, to - kLeast)); c.to = std::min(c.to, to); }
    std::erase_if(r, [](const HeardCue &c) { return c.to - c.from < kLeast; });
    return r;
}

std::vector<HeardCue> joined(std::vector<HeardCue> all) {
    std::stable_sort(all.begin(), all.end(), [](const HeardCue &a, const HeardCue &b) { return a.from < b.from; });
    for (std::size_t i = 0; i + 1 < all.size(); ++i) all[i].to = std::min(all[i].to, all[i + 1].from);
    std::erase_if(all, [](const HeardCue &c) { return c.to - c.from < kLeast; });
    return all;
}

PlacedCues placeHeard(const Project &view, const std::vector<HeardCue> &cues, const std::string &title, const Names &names, const Id &into, const std::map<int, Id> &people) {
    PlacedCues r{view};
    if (cues.empty()) return r;
    Project &p = r.project;
    std::set<std::string> taken;
    Id main, lane;
    p.each<Track>([&](const Track &t) {
        if (t.type != int(TrackType::Subs)) return;
        taken.insert(t.name);
        if (t.main) main = t.id;
    });
    if (main) if (const auto t = p.get<Track>(main); t->visible && !t->locked) {
        lane = main;
        p.each<Cue>([&](const Cue &c) { if (c.track == main) lane = {}; });
    }
    if (into) if (const auto t = p.get<Track>(into); t && t->type == int(TrackType::Subs) && t->visible && !t->locked) {
        bool free = true;
        const Grid g(p);
        p.each<Cue>([&](const Cue &c) { if (c.track == into) for (const HeardCue &h : cues) if (c.start < g.snap(h.to) && c.end > g.snap(h.from)) free = false; });
        if (free) lane = into;
    }
    if (!lane) {
        std::string name = title;
        for (int n = 2; taken.contains(name); ++n) name = title + ' ' + std::to_string(n);
        if (taken.empty()) lane = addTrack(p, TrackType::Subs, names.of(TrackType::Subs), true);
        else {
            lane = addTrack(p, TrackType::Subs, title);
            Track t = *p.get<Track>(lane);
            t.name = name;
            p.put(std::move(t));
        }
    }
    r.track = lane;
    const Grid g(p);
    std::int64_t last = 0;
    for (const HeardCue &h : cues) {
        Cue c;
        c.id = Id::make();
        c.track = lane;
        c.start = std::max(last, g.snap(h.from));
        c.end = std::max(g.time(g.nearest(c.start) + 1), g.snap(h.to));        // короче кадра не бывает
        c.text = h.text;
        if (const auto who = people.find(h.who); who != people.end()) c.speaker = who->second;
        last = c.end;
        p.put(std::move(c));
        ++r.cues;
    }
    return r;
}

}  // namespace core
