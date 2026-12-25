#include "beforerender.h"
#include "compound.h"
#include "decor.h"
#include "effect.h"
#include "join.h"
#include "richtext.h"
#include "sequence.h"
#include <algorithm>

namespace core {
namespace {
constexpr int kDeep = 16;                          // столько вложенных составных понимает и просмотр

struct Walk {
    RenderNeeds &r;
    std::set<std::string> seen, late;
    bool subs;

    void file(const Media &m) { if (!m.path.empty() && seen.insert(m.path).second) r.files.push_back(m); }

    void chain(const SoundChain &c, const Id &owner, const std::string &track, bool inner) {
        for (const SoundEffect &e : c) {
            if (!e.on) continue;
            if (e.type == SoundFx::Plugin && e.plugin) r.plugins.push_back({e.plugin->cid, e.plugin->path, e.plugin->name, owner, e.id, inner, track});
            if (e.type == SoundFx::Denoise && !e.noise && late.insert(track).second) r.deaf.push_back(track);
        }
    }

    // Какой кусок содержимого виден за это время; кадр запаса с обеих сторон
    static std::pair<std::int64_t, std::int64_t> inside(const Clip &c, const Grid &g, std::int64_t from, std::int64_t to) {
        const std::int64_t a = insideFile(c, from), b = insideFile(c, to), one = g.time(1);
        return {std::min(a, b) - one, std::max(a, b) + one};
    }

    void picture(const Project &p, std::int64_t from, std::int64_t to, int deep) {
        const Grid g(p);
        const auto take = [&](const Clip &c, std::int64_t a, std::int64_t b) {
            a = std::max(a, from);
            b = std::min(b, to);
            const auto t = p.get<Track>(c.track);
            const auto m = p.get<Media>(c.media);
            if (a >= b || !t || !m || !t->visible || t->type == int(TrackType::Audio)) return;
            for (const Effect &e : c.effects) if (e.on && !e.file.empty()) if (const auto cube = p.get<Media>(Id::parse(e.file))) file(*cube);
            if (!isCompound(*m)) return file(*m);
            if (deep >= kDeep) return;
            if (const auto in = contentOf(p, m->id)) { const auto [x, y] = inside(c, g, a, b); picture(*in, x, y, deep + 1); }
        };
        p.each<Clip>([&](const Clip &c) {
            take(c, c.start, c.start + c.length);
            // Переход: левый клип виден дольше, правый — раньше
            if (!c.joinTo) return;
            if (const JoinSpan s = joinSpan(p, c)) for (const Clip *x : {&c, s.right.get()}) take(*x, g.time(s.from), g.time(s.from + s.count));
        });
        if (subs) p.each<Cue>([&](const Cue &c) {
            const auto t = p.get<Track>(c.track);
            if (!t || !t->visible || c.start >= to || c.end <= from || c.text.empty()) return;
            r.fonts.insert(styleOf(p, c).face);
            for (const WordSpan &w : wordsFrom(c.words, c.text.size())) if (!w.look.face.empty()) r.fonts.insert(w.look.face);
        });
    }

    // Ложь — в этом отрезке тихо
    bool sound(const Project &p, std::int64_t from, std::int64_t to, int deep) {
        const Grid g(p);
        bool any = false;
        std::set<Id> tracks;
        for (const Layer &l : soundsIn(p, from, to)) {
            const auto t = p.get<Track>(l.clip->track);
            if (isCompound(*l.media)) {
                const auto in = deep < kDeep ? contentOf(p, l.media->id) : nullptr;
                const auto [x, y] = inside(*l.clip, g, std::max(from, l.clip->start), std::min(to, l.clip->start + l.clip->length));
                if (!in || !sound(*in, x, y, deep + 1)) continue;
            } else file(*l.media);
            any = true;
            chain(l.clip->sounds, l.clip->id, t->name, deep > 0);
            if (tracks.insert(t->id).second) chain(t->sounds, t->id, t->name, deep > 0);
        }
        // Составной на видеодорожке без своего звукового клипа звучит сам: сразу в общий выход
        p.each<Clip>([&](const Clip &c) {
            const auto m = p.get<Media>(c.media);
            const auto t = p.get<Track>(c.track);
            if (!m || !t || !isCompound(*m) || t->type == int(TrackType::Audio) || c.off || c.start >= to || c.start + c.length <= from || deep >= kDeep) return;
            const auto in = contentOf(p, m->id);
            const auto [x, y] = inside(c, g, std::max(from, c.start), std::min(to, c.start + c.length));
            if (!in || !sound(*in, x, y, deep + 1)) return;
            any = true;
            chain(c.sounds, c.id, t->name, deep > 0);
        });
        return any;
    }
};
}  // namespace

RenderNeeds renderNeeds(const Project &p, std::int64_t from, std::int64_t to, bool subs, bool cover) {
    RenderNeeds r;
    Walk w{r, {}, {}, subs};
    w.picture(p, from, to, 0);
    if (w.sound(p, from, to, 0)) {
        w.chain(p.settings()->sounds, p.settings()->id, {}, false);
        p.each<Track>([&](const Track &t) { r.solo = r.solo || (t.solo && t.type == int(TrackType::Audio)); });
    }
    if (const WaterMark m = markOf(p); m.seen()) r.fonts.insert(m.style.face);
    r.fonts.erase("");
    if (const Cover c = coverOf(p); cover && c.on) {
        r.cover = true;
        if (const auto m = p.get<Media>(c.media)) r.coverPath = m->path;
    }
    return r;
}

}  // namespace core
