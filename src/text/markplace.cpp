#include "markplace.h"
#include <algorithm>
#include <cmath>

namespace letters {
using namespace core;

std::optional<Shown> markAt(const Project &p, const WaterMark &m, std::int64_t time, std::int64_t end, Fonts &fonts) {
    if (!m.seen()) return {};
    const auto set = p.settings();
    const MarkSlot slot = markSlot(m, time, end);
    Shown r;
    Cue c;
    c.id = kMark;
    c.end = std::max(end, kFlicks);
    c.text = m.text;
    r.cue = std::make_shared<const Cue>(std::move(c));
    r.text = {m.text, {}};
    r.style = m.style;
    if (slot.corner >= 0) {
        CueStyle plain = m.style;                  // меряется без растяжения и «Между строками»
        plain.wide = plain.high = plain.lines = 100;
        plain.bend = 0;
        plain.corners = plain.mesh = {};
        const Laid l = lay(r.text, plain, set->width, set->height, fonts);
        double wide = 0;
        for (const Row &x : l.rows) wide = std::max(wide, x.width);
        const double unit = std::min(set->width, set->height) / 1080., w = set->width / unit, h = set->height / unit;
        wide /= unit;
        const double tall = l.lineHigh * double(l.rows.size()) / unit;
        const bool left = slot.corner == 1 || slot.corner == 2, top = slot.corner >= 2;
        r.style.turn = 0;
        r.style.edge = CueStyle::Bottom;
        r.style.side = wide > w - 68 ? 0 : std::round((w / 2 - 34 - wide / 2) * (left ? -1 : 1));
        r.style.offset = !top || tall > h - 68 ? 34 : std::round(h - 34 - tall);
    }
    r.moves = animated(r.style);
    if (r.moves) r.motion = motionAt(r.style, timingOf(r.style, slot.length), slot.at);
    return r;
}

}  // namespace letters
