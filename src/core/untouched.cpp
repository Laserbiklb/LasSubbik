#include "untouched.h"
#include "decor.h"
#include "mask.h"
#include "picturelook.h"

namespace core {

std::optional<Untouched> untouched(const Project &p, const RenderSetup &s, const RenderSpan &span) {
    if ((s.codec != RenderCodec::H264 && s.codec != RenderCodec::H265) || s.ten || s.clear || s.quality == RenderQuality::Small) return {};
    const auto set = p.settings();
    if (renderFrame(s.size, set->width, set->height).bars() || markOf(p).seen() || (!span.part && coverOf(p).on)) return {};
    const auto seen = [&](const Id &track) { const auto t = p.get<Track>(track); return t && t->visible; };
    const auto now = [&](std::int64_t from, std::int64_t to) { return from < span.to && to > span.from; };
    bool clean = true;
    if (s.subs) p.each<Cue>([&](const Cue &c) { clean = clean && (c.inside || c.text.empty() || !now(c.start, c.end) || !seen(c.track)); });
    p.each<Mask>([&](const Mask &m) { clean = clean && (m.inside || !now(m.start, m.end) || !seen(m.track) || !covers({nullptr, lookOf(m)})); });
    p.each<Drawing>([&](const Drawing &d) { clean = clean && (d.inside || d.strokes->empty() || !now(d.start, d.end) || !seen(d.track)); });
    if (!clean) return {};

    // Виден ровно один клип, и он закрывает весь ролик
    std::shared_ptr<const Clip> one;
    int count = 0;
    p.each<Clip>([&](const Clip &c) {
        const auto t = p.get<Track>(c.track);
        if (c.inside || !t || !t->visible || t->type == int(TrackType::Audio) || !now(c.start, c.start + c.length)) return;
        ++count;
        one = p.get<Clip>(c.id);
    });
    const RenderClock clock = renderClock(p, s, span);
    if (count != 1 || clock.frames < 1 || one->start > span.from || one->start + one->length <= clock.time(clock.frames - 1)) return {};
    const Clip &c = *one;
    if (c.speedNum != c.speedDen || c.reversed || c.off || c.joinTo || !(placementAt(c, span.from) == Placement())) return {};
    for (const Effect &e : c.effects) if (e.on) return {};
    if (decorated(c)) return {};
    p.each<Clip>([&](const Clip &x) { clean = clean && !(x.joinTo == c.id); });
    if (!clean || !c.keys.empty()) return {};
    const auto m = p.get<Media>(c.media);
    if (!m || m->type != int(MediaType::Video) || m->path.empty()) return {};
    return Untouched{*m, one};
}

}  // namespace core
