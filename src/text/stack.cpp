#include "stack.h"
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
std::vector<std::shared_ptr<const Cue>> cuesAt(const Project &p, std::int64_t time) { return CueTimes(p).at(time); }

std::vector<Shown> shownAt(const Project &p, const std::vector<std::shared_ptr<const Cue>> &cues, Fonts &fonts) {
    std::vector<Shown> r;
    for (const auto &c : cues) r.push_back({c, {c->text, wordsFrom(c->words, c->text.size())}, styleOf(p, *c)});
    if (r.size() < 2) return r;
    const int w = p.settings()->width, h = p.settings()->height;
    const auto plain = [](const CueStyle &s) { return std::abs(s.turn) < .05 && s.corners.isNull() && s.mesh.isNull(); };
    // Куда дошла стопка на каждом месте; место — каким оно было до подъёма
    struct Pile { CueStyle first; double end = 0; };
    std::vector<Pile> piles;
    for (Shown &x : r) {
        if (!plain(x.style)) continue;
        const Laid l = lay(x.text, x.style, w, h, fonts);
        if (l.empty()) continue;
        const bool down = x.style.edge == CueStyle::Top;
        const double tall = l.frame.bottom - l.frame.top, seen = tall * std::max(.05, x.style.high / 100);         // «Высота букв» растит от низа рамки
        const auto pile = std::find_if(piles.begin(), piles.end(), [&](const Pile &q) { return q.first.edge == x.style.edge && std::abs(q.first.offset - x.style.offset) < .05 && std::abs(q.first.side - x.style.side) < .05; });
        double bottom = l.frame.bottom;
        if (pile != piles.end() && levelOf(p, *x.cue) != Level::Cue) {
            bottom = down ? std::max(bottom, pile->end + seen) : std::min(bottom, pile->end);
            const double top = bottom - tall;
            x.style.offset = (down ? top : x.style.edge == CueStyle::Center ? (h - tall) / 2 - top : h - bottom) / l.scale;
            pile->end = down ? std::max(pile->end, bottom) : std::min(pile->end, bottom - seen);
        } else if (pile != piles.end()) pile->end = down ? std::max(pile->end, bottom) : std::min(pile->end, bottom - seen);
        else piles.push_back({x.style, down ? bottom : bottom - seen});
    }
    return r;
}

std::string codeOf(const Project &p, const std::vector<std::shared_ptr<const Cue>> &cues) {
    std::string r;
    for (const auto &c : cues) {
        r += c->text;
        r += '\0';
        c->words.dump(r);
        toJson(styleOf(p, *c)).dump(r);
        r += levelOf(p, *c) == Level::Cue ? '1' : '0';
    }
    return r;
}

}  // namespace letters
