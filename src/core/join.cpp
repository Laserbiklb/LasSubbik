#include "join.h"
#include "cross.h"
#include "frameindex.h"
#include <algorithm>

namespace core {
namespace {
bool isVideo(const Project &p, const Clip &c) { const auto t = p.get<Track>(c.track); return t && t->type == int(TrackType::Video) && c.length > 0; }
bool together(const Project &p, const Clip &a, const Clip &b) { return a.id != b.id && a.track == b.track && a.start + a.length == b.start && isVideo(p, a) && b.length > 0; }
std::int64_t least(const Grid &g) { return std::max<std::int64_t>(2, (g.num + 10 * g.den - 1) / (10 * g.den)); }   // 0,1 с, вверх до кадра
std::int64_t most(const Project &p, const Clip &a, const Clip &b) {
    const Grid g(p);
    const auto frames = [&](const Clip &c) { return g.nearest(c.start + c.length) - g.nearest(c.start); };
    const std::int64_t n = std::min({frames(a) / 2, frames(b) / 2, 5 * g.num / g.den});
    return n < least(g) ? 0 : n;
}
}  // namespace

std::shared_ptr<const Clip> nextTo(const Project &p, const Clip &c) {
    Id r;
    p.each<Clip>([&](const Clip &o) { if (together(p, c, o)) r = o.id; });
    return r ? p.get<Clip>(r) : nullptr;
}

std::int64_t joinLimit(const Project &p, const Clip &a, const Clip &b) { return Grid(p).time(most(p, a, b)); }

JoinSpan joinSpan(const Project &p, const Clip &left) {
    if (!left.joinTo) return {};
    auto right = p.get<Clip>(left.joinTo);
    if (!right || !together(p, left, *right)) return {};
    const Grid g(p);
    const std::int64_t top = most(p, left, *right);
    if (!top) return {};
    const std::int64_t n = std::clamp(g.nearest(left.joinLength), least(g), top);
    return {g.nearest(right->start) - n / 2, n, std::move(right)};
}

JoinStill joinStill(const Project &p, const Clip &left, const JoinSpan &s) {
    if (!s) return {};
    const Grid g(p);
    const std::int64_t edge = s.right->start, before = edge - g.time(s.from), after = g.time(s.from + s.count) - edge;
    // Запас файла за краем: у левого — после конца, у правого — до начала; у идущего назад наоборот
    const auto spare = [&](const Clip &c, bool end) {
        const auto m = p.get<Media>(c.media);
        if (!m || (m->type != int(MediaType::Video) && m->type != int(MediaType::Compound)) || m->duration <= 0) return INT64_MAX;      // картинка стоит всегда
        const std::int64_t file = end != c.reversed ? m->duration - pieceEnd(c) : c.in;
        return std::int64_t(double(std::max<std::int64_t>(0, file)) * double(c.speedDen) / double(c.speedNum));
    };
    const std::int64_t frame = g.time(1) / 2;              // доли кадра не видно
    const std::int64_t a = after - spare(left, true), b = before - spare(*s.right, false);
    return {a > frame ? a : 0, b > frame ? b : 0};
}

bool sided(JoinType t) { return t == JoinType::Slide || t == JoinType::Wipe || t == JoinType::Whip || t == JoinType::Page; }
JoinSide usualSide(JoinType t) { return t == JoinType::Page ? JoinSide::Left : JoinSide::Right; }

bool setJoin(Project &p, const Id &left, JoinType type, std::int64_t length, std::optional<JoinSide> side) {
    const auto c = p.get<Clip>(left);
    const auto t = c ? p.get<Track>(c->track) : nullptr;
    const auto r = c ? nextTo(p, *c) : nullptr;
    if (!r || !t || t->locked) return false;
    const std::int64_t top = most(p, *c, *r);
    if (!top) return false;
    const Grid g(p);
    Clip n = *c;
    n.joinTo = r->id;
    n.joinSide = !sided(type) ? 0 : int(side ? *side : c->joinTo && c->joinType == int(type) ? JoinSide(c->joinSide) : usualSide(type));
    n.joinType = int(type);
    n.joinLength = g.time(std::clamp(g.nearest(length), least(g), top));
    p.put(std::move(n));
    return true;
}

namespace { void clear(Project &p, Clip c) { c.joinTo = {}; c.joinType = c.joinSide = 0; c.joinLength = 0; p.put(std::move(c)); } }
void dropJoin(Project &p, const Id &left) { if (const auto c = p.get<Clip>(left); c && c->joinTo) clear(p, *c); }

void settleJoins(Project &p) {
    std::vector<Id> all;
    p.each<Clip>([&](const Clip &c) { if (c.joinTo) all.push_back(c.id); });
    for (const Id &id : all) {
        const Clip c = *p.get<Clip>(id);
        if (const auto x = crossOf(p, c)) { if (x->length != c.joinLength) { Clip n = c; n.joinLength = x->length; p.put(std::move(n)); } continue; }      // у звука — перекрёстное затухание
        const JoinSpan s = joinSpan(p, c);
        if (!s) { clear(p, c); continue; }
        if (const std::int64_t n = Grid(p).time(s.count); n != c.joinLength) { Clip x = c; x.joinLength = n; p.put(std::move(x)); }
    }
}

}  // namespace core
