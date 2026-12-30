#include "cross.h"
#include "frameindex.h"
#include "level.h"
#include <algorithm>
#include <cstdlib>

namespace core {
namespace {
constexpr std::int64_t kSample = kFlicks / 48000, kLeast = kFlicks / 50, kMost = 20 * kFlicks;
bool sound(const Project &p, const Clip &c) { const auto t = p.get<Track>(c.track); return t && t->type == int(TrackType::Audio) && c.length > 0; }
bool meet(const Project &p, const Clip &a, const Clip &b) { return !(a.id == b.id) && a.track == b.track && std::abs(a.start + a.length - b.start) <= kSample && sound(p, a) && b.length > 0; }
std::int64_t toFile(const Clip &c, std::int64_t t) { return scaled(t, c.speedNum, c.speedDen); }
// Края клипа наружу (или внутрь, если меньше нуля): вместе с местом в файле
void grow(Clip &c, std::int64_t left, std::int64_t right) {
    const std::int64_t end = pieceEnd(c), l = toFile(c, left), r = toFile(c, right);
    const std::int64_t in = c.in - (c.reversed ? r : l), out = end + (c.reversed ? l : r);
    if (c.out) c.out = out;
    c.in = in;
    c.start -= left;
    c.length += left + right;
}
// Сколько звука в файле за краем, временем таймлайна
std::int64_t spare(const Project &p, const Clip &c, bool out) {
    const auto m = p.get<Media>(c.media);
    if (!m) return 0;
    const std::int64_t file = out != c.reversed ? m->duration - pieceEnd(c) : c.in;
    return scaled(std::max<std::int64_t>(0, file), c.speedDen, c.speedNum);
}
}  // namespace

std::optional<Cross> crossOf(const Project &p, const Clip &a) {
    if (!a.joinTo || a.joinLength <= 0) return {};
    const auto b = p.get<Clip>(a.joinTo);
    if (!b || !meet(p, a, *b)) return {};
    std::int64_t most = std::min({a.joinLength, a.length, b->length, kMost});
    const auto known = [&](const Clip &c) { const auto m = p.get<Media>(c.media); return m && m->duration > 0; };      // длина файла ещё не прочитана — не ограничиваем
    if (a.joinType != kHush && known(a) && known(*b)) most = std::min(most, crossRoom(p, a, *b));       // поменяли скорость — за краем осталось меньше
    const std::int64_t n = most / (2 * kSample) * (2 * kSample);
    if (n < kLeast) return {};
    return Cross{a.id, b->id, b->start, n, a.joinType == kHush};
}
std::shared_ptr<const Clip> touching(const Project &p, const Clip &c, bool out) {
    Id r;
    p.each<Clip>([&](const Clip &o) { if (out ? meet(p, c, o) : meet(p, o, c)) r = o.id; });
    return r ? p.get<Clip>(r) : nullptr;
}
std::optional<Cross> crossAt(const Project &p, const Clip &c, bool out) {
    if (out) return crossOf(p, c);
    std::optional<Cross> r;
    if (sound(p, c)) p.each<Clip>([&](const Clip &o) { if (o.joinTo == c.id && !r) r = crossOf(p, o); });
    return r;
}
std::int64_t crossRoom(const Project &p, const Clip &a, const Clip &b, bool hush) { return hush ? std::min({a.length, b.length, kMost}) : std::min({2 * spare(p, a, true), 2 * spare(p, b, false), a.length, b.length, kMost}); }

bool setCross(Project &p, const Id &left, std::int64_t length, std::optional<bool> want) {
    const auto a = p.get<Clip>(left);
    const auto t = a ? p.get<Track>(a->track) : nullptr;
    const auto b = a ? touching(p, *a, true) : nullptr;
    if (!b || !t || t->locked) return false;
    const bool hush = want.value_or(a->joinTo == b->id && a->joinType == kHush);
    const std::int64_t room = crossRoom(p, *a, *b, hush);
    if (room < kLeast) return false;
    Clip x = *a, y = *b;
    x.joinTo = b->id;
    x.joinType = hush ? kHush : 0;
    x.joinLength = std::clamp(length, kLeast, room);
    newFades(x, false, true);                      // свой переход у этого края больше не нужен
    newFades(y, true, false);
    p.put(std::move(x));
    p.put(std::move(y));
    return true;
}

bool crossOver(Project &p, const Id &one, const Id &two) {
    auto a = p.get<Clip>(one), b = p.get<Clip>(two);
    if (!a || !b || !(a->track == b->track) || !sound(p, *a)) return false;
    if (b->start < a->start) std::swap(a, b);
    const std::int64_t end = a->start + a->length, over = end - b->start;
    if (over <= 0 || a->start >= b->start || end >= b->start + b->length) return false;
    const std::int64_t middle = b->start + over / 2 / kSample * kSample;
    if (over < 2 * kLeast || middle - a->start < kLeast || b->start + b->length - middle < kLeast) return false;
    Clip x = *a, y = *b;
    const std::int64_t half = std::min(end - middle, middle - b->start);
    grow(x, 0, middle - end);
    grow(y, b->start - middle, 0);
    x.joinTo = y.id;
    x.joinType = 0;
    x.joinLength = 2 * half;
    newFades(x, false, true);
    newFades(y, true, false);
    p.put(std::move(x));
    p.put(std::move(y));
    return true;
}

std::map<Id, std::shared_ptr<const Clip>> heardWider(const Project &p) {
    std::map<Id, std::shared_ptr<Clip>> all;
    std::vector<Cross> joins;
    p.each<Clip>([&](const Clip &c) { if (c.joinTo) if (const auto x = crossOf(p, c)) joins.push_back(*x); });
    const auto of = [&](const Id &id) -> Clip & { auto &c = all[id]; if (!c) c = std::make_shared<Clip>(*p.get<Clip>(id)); return *c; };
    for (const Cross &x : joins) {
        Clip &a = of(x.left), &b = of(x.right);
        const bool same = a.media == b.media && a.stream == b.stream && a.reversed == b.reversed && a.speedNum * b.speedDen == b.speedNum * a.speedDen &&
                          std::abs(a.reversed ? pieceEnd(b) - a.in : pieceEnd(a) - b.in) <= 2 * kSample;
        if (!x.hush) { grow(a, 0, x.length / 2); grow(b, x.length / 2, 0); }
        a.fadeOut = b.fadeIn = x.hush ? x.length / 2 : x.length;
        // По мощности: вместе — ровная громкость. Разрез одной записи — та же волна с двух сторон: ей ровно по прямой
        a.fadeOutShape = b.fadeInShape = !x.hush && same ? Fade::Even : Fade::Smooth;
    }
    return {all.begin(), all.end()};
}

}  // namespace core
