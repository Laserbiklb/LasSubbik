#include "stack.h"
#include "captionform.h"
#include "cuekeys.h"
#include <algorithm>
#include <cmath>
#include <optional>

namespace letters {
using namespace core;

CueTimes::CueTimes(const Project &p) {
    p.each<Cue>([&](const Cue &c) { if (const auto t = p.get<Track>(c.track); t && t->visible) { m_all.push_back({c.start, c.end, t->order, p.get<Cue>(c.id)}); m_longest = std::max(m_longest, c.end - c.start); } });
    std::sort(m_all.begin(), m_all.end(), [](const One &a, const One &b) { return a.start < b.start; });
}
std::vector<std::shared_ptr<const Cue>> CueTimes::at(std::int64_t time) const {
    std::vector<const One *> r;
    for (auto i = std::upper_bound(m_all.begin(), m_all.end(), time, [](std::int64_t t, const One &o) { return t < o.start; }); i != m_all.begin();) {
        --i;
        if (i->start + m_longest <= time) break;   // раньше — уже все кончились
        if (i->end > time) r.push_back(&*i);
    }
    std::sort(r.begin(), r.end(), [](const One *a, const One *b) { return a->order != b->order ? a->order > b->order : a->cue->id < b->cue->id; });
    std::vector<std::shared_ptr<const Cue>> out;
    for (const One *x : r) out.push_back(x->cue);
    return out;
}
std::vector<std::shared_ptr<const Cue>> cuesAt(const Project &p, std::int64_t time) {
    struct One { std::shared_ptr<const Cue> cue; double order; };
    std::vector<One> r;
    p.table(core::Kind::Cue).each([&](const core::ObjectPtr &o) {
        const auto &c = static_cast<const Cue &>(*o);
        if (c.start > time || c.end <= time) return;
        if (const auto t = p.get<core::Track>(c.track); t && t->visible) r.push_back({std::static_pointer_cast<const Cue>(o), t->order});
    });
    std::sort(r.begin(), r.end(), [](const One &a, const One &b) { return a.order != b.order ? a.order > b.order : a.cue->id < b.cue->id; });
    std::vector<std::shared_ptr<const Cue>> out;
    for (One &x : r) out.push_back(std::move(x.cue));
    return out;
}

std::vector<Shown> shownAt(const Project &p, const std::vector<std::shared_ptr<const Cue>> &cues, std::int64_t time, Fonts &fonts) {
    std::vector<Shown> r;
    for (const auto &c : cues) {
        r.push_back({c, {c->text, wordsFrom(c->words, c->text.size())}, styleAt(p, *c, time), {}});
        r.back().moves = !c->keys.empty() || animated(r.back().style);
    }
    moveTo(r, time);
    rideTo(r, p, time);
    if (r.size() < 2) return r;
    const int w = p.settings()->width, h = p.settings()->height;
    const auto plain = [](const CueStyle &s) { return std::abs(s.turn) < .05 && s.corners.isNull() && (s.bend || s.mesh.isNull()); };
    // Куда дошла стопка на каждом месте; место — каким оно было до подъёма
    struct Pile { CueStyle first; double end = 0; };
    std::vector<Pile> piles;
    for (Shown &x : r) {
        if (!plain(x.style) || !x.cue->bind.isNull()) continue;      // кто едет за маской, в стопку не встаёт
        const Laid l = lay(x.text, x.style, w, h, fonts);
        if (l.empty()) continue;
        const bool down = x.style.edge == CueStyle::Top;
        const double tall = l.frame.bottom - l.frame.top, high = std::max(.05, x.style.high / 100);         // «Высота букв» растит от низа рамки
        const Bounds bent = bentFrame(l, x.style);               // у изогнутой верх и низ — по согнутой рамке
        const double over = (l.frame.bottom - bent.top) * high, under = (bent.bottom - l.frame.bottom) * high;      // сколько видно выше и ниже низа рамки
        const auto pile = std::find_if(piles.begin(), piles.end(), [&](const Pile &q) { return q.first.edge == x.style.edge && std::abs(q.first.offset - x.style.offset) < .05 && std::abs(q.first.side - x.style.side) < .05; });
        double bottom = l.frame.bottom;
        // Своё место или ключи места — стоит, где поставили
        if (pile != piles.end() && levelOf(p, *x.cue) != Level::Cue && !x.cue->keys.find("place")) {
            bottom = down ? std::max(bottom, pile->end + over) : std::min(bottom, pile->end - under);
            const double top = bottom - tall;
            x.style.offset = (down ? top : x.style.edge == CueStyle::Center ? (h - tall) / 2 - top : h - bottom) / l.scale;
            pile->end = down ? std::max(pile->end, bottom + under) : std::min(pile->end, bottom - over);
        } else if (pile != piles.end()) pile->end = down ? std::max(pile->end, bottom + under) : std::min(pile->end, bottom - over);
        else piles.push_back({x.style, down ? bottom + under : bottom - over});
    }
    return r;
}

void rideTo(std::vector<Shown> &all, const Project &p, std::int64_t time, const Hold &hold) {
    for (Shown &x : all) {
        if (x.cue->bind.isNull()) continue;
        const Bind b = bindFrom(x.cue->bind);
        x.ride = rideOf(p, b, time, p.settings()->width, p.settings()->height, hold);
        if (x.ride && !p.get<Mask>(b.mask)->keys.empty()) x.moves = true;
    }
}
void moveTo(std::vector<Shown> &all, std::int64_t time) {
    const auto ms = [](std::int64_t t) { return double(t) * 1000 / double(kFlicks); };
    for (Shown &x : all) if (animated(x.style)) x.motion = motionAt(x.style, timingOf(x.style, ms(x.cue->end - x.cue->start)), ms(time - x.cue->start));
}

namespace {
// Полная длина, обрезанная только половиной самой реплики
Timing demoTiming(const Shown &s, const Demo &d) {
    Timing t = timingOf(s.style, double(s.cue->end - s.cue->start) * 1000 / double(kFlicks));
    t.length = std::max(200., (d.parts & kIn && s.style.in ? t.in : 0) + d.still + (d.parts & kOut && s.style.out ? t.out : 0));
    return t;
}
}  // namespace
double demoLength(const Shown &s, const Demo &d) { return demoTiming(s, d).length; }
void moveTo(std::vector<Shown> &all, const Demo &d) {
    for (Shown &x : all) if (const Timing t = demoTiming(x, d); animated(x.style)) x.motion = d.ms < t.length ? motionAt(x.style, t, d.ms, d.parts) : Motion();
}

}  // namespace letters
