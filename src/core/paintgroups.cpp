#include "paintgroups.h"
#include "lead.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace core {
namespace {
constexpr int kVersion = 1;                                // меняется вместе с расчётом: прежние куски больше не подходят

Erasing erasingAt(const Project &p, const PaintGroup::One &x, std::int64_t time, int w, int h) {
    Erasing e{x.mask->id, x.look, {}};
    if (!x.moves) { e.box = maskBox(*x.mask, e.look, time, w, h); return e; }
    if (formed(*x.mask)) formAt(*x.mask, e.look, time);
    e.box = maskBox(*x.mask, e.look, time, w, h);
    if (!x.mask->bind.isNull()) if (auto d = rideOf(p, bindFrom(x.mask->bind), time, p.settings()->width, p.settings()->height); d && !d->still()) {
        d->plane = d->plane.zoomed(double(w) / p.settings()->width, 0, 0);
        e.box = carried(e.box, *d);
    }
    return e;
}
FillArea joined(const FillArea &a, const FillArea &b) { return !a ? b : !b ? a : FillArea{std::min(a.x0, b.x0), std::min(a.y0, b.y0), std::max(a.x1, b.x1), std::max(a.y1, b.y1)}; }
int marginOf(const FillArea &a) { return std::max(32, int(std::lround(.1 * std::max(a.w(), a.h())))); }
FillArea wider(const FillArea &a, int by, int w, int h) { return {std::max(0, a.x0 - by), std::max(0, a.y0 - by), std::min(w, a.x1 + by), std::min(h, a.y1 + by)}; }
bool meet(const FillArea &a, const FillArea &b) { return a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1; }

// Какой клип верхний под дорожкой order и когда
struct Top { std::int64_t from = 0, to = 0; std::shared_ptr<const Clip> clip; };
std::vector<Top> topsUnder(const Project &p, double order) {
    struct Item { std::int64_t from, to; double order; std::shared_ptr<const Clip> clip; };
    std::vector<Item> all;
    p.each<Clip>([&](const Clip &c) {
        const auto t = p.get<Track>(c.track);
        if (t && t->visible && t->type == int(TrackType::Video) && t->order > order && c.length > 0) all.push_back({c.start, c.start + c.length, t->order, p.get<Clip>(c.id)});
    });
    std::vector<std::int64_t> cuts;
    for (const Item &i : all) { cuts.push_back(i.from); cuts.push_back(i.to); }
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
    std::sort(all.begin(), all.end(), [](const Item &a, const Item &b) { return a.from < b.from; });
    std::vector<Top> r;
    std::vector<const Item *> live;
    std::size_t next = 0;
    for (std::size_t i = 0; i + 1 < cuts.size(); ++i) {
        while (next < all.size() && all[next].from <= cuts[i]) live.push_back(&all[next++]);
        std::erase_if(live, [&](const Item *x) { return x->to <= cuts[i]; });
        const auto top = std::min_element(live.begin(), live.end(), [](const Item *a, const Item *b) { return a->order < b->order; });
        if (top == live.end()) continue;
        if (!r.empty() && r.back().clip == (*top)->clip && r.back().to == cuts[i]) r.back().to = cuts[i + 1];
        else r.push_back({cuts[i], cuts[i + 1], (*top)->clip});
    }
    return r;
}
std::int64_t firstFrame(const Grid &g, std::int64_t time) { std::int64_t f = g.frame(time); while (g.time(f) < time) ++f; return f; }     // первый кадр не раньше этого мига

struct Pack {
    std::string s;
    void operator()(std::int64_t v) { s.append(reinterpret_cast<const char *>(&v), sizeof v); }
    void operator()(const std::string &v) { (*this)(std::int64_t(v.size())); s += v; }
};
}  // namespace

PaintPlan::PaintPlan(const Project &p, const Grid &g, Stamp stamp, PaintPlans *all) : m_project(p), m_grid(g), m_stamp(std::move(stamp)), m_all(all) {
    const auto set = p.settings();
    const int less = fillLess(set->width, set->height);
    m_w = set->width / less;
    m_h = set->height / less;
    if (m_w <= 0 || m_h <= 0) return;

    // Отрезки масок по клипам под ними
    struct Bit { PaintGroup::One one; double under = 0; bool best = false; Id clip; std::vector<FillArea> areas; FillArea area; };        // areas — по кадрам; у неподвижной — одно
    std::vector<Bit> bits;
    std::vector<double> lanes;                             // видеодорожки сверху вниз
    p.each<Track>([&](const Track &t) { if (t.type == int(TrackType::Video) && t.visible) lanes.push_back(t.order); });
    std::sort(lanes.begin(), lanes.end());
    std::map<double, std::vector<Top>> tops;               // по первой дорожке видео под маской
    const double fps = double(g.num) / double(g.den);
    p.each<Mask>([&](const Mask &m) {
        const auto t = p.get<Track>(m.track);
        if (!t || !t->visible || wayOf(m) != MaskWay::Erase || m.end <= m.start) return;
        const MaskLook l = lookOf(m);
        if (!l.on || l.quality < 1) return;
        const auto lane = std::upper_bound(lanes.begin(), lanes.end(), t->order);
        if (lane == lanes.end()) return;
        auto at = tops.find(*lane);
        if (at == tops.end()) at = tops.emplace(*lane, topsUnder(p, t->order)).first;
        const std::vector<Top> &list = at->second;
        for (auto i = std::upper_bound(list.begin(), list.end(), m.start, [](std::int64_t v, const Top &x) { return v < x.to; }); i != list.end() && i->from < m.end; ++i) {
            Bit b;
            b.one.mask = p.get<Mask>(m.id);
            b.one.look = l;
            b.one.from = firstFrame(g, std::max(m.start, i->from));
            b.one.to = firstFrame(g, std::min(m.end, i->to));
            if (b.one.to <= b.one.from) continue;
            b.one.moves = !m.keys.empty() || !m.bind.isNull();
            const double slow = std::max(1., double(i->clip->speedDen) / double(std::max<std::int64_t>(1, i->clip->speedNum)));
            if (b.one.moves) b.one.back = std::clamp(int(std::ceil(fps / 23.9 * slow)) - 1, 0, 60);
            b.under = *lane;
            b.best = l.quality >= 2;
            b.clip = i->clip->id;
            for (std::int64_t f = b.one.from; f < (b.one.moves ? b.one.to : b.one.from + 1); ++f) {
                b.areas.push_back(fillArea(erasingAt(p, b.one, g.time(f), m_w, m_h), m_w, m_h));
                b.area = joined(b.area, b.areas.back());
            }
            if (b.area) bits.push_back(std::move(b));
        }
    });
    std::sort(bits.begin(), bits.end(), [](const Bit &a, const Bit &b) {
        return std::tuple(a.under, a.one.from, a.clip, a.one.mask->id) < std::tuple(b.under, b.one.from, b.clip, b.one.mask->id);
    });

    // Цепочки: А пересекается с Б, а Б с В — одна группа
    std::vector<std::size_t> root(bits.size());
    std::iota(root.begin(), root.end(), std::size_t(0));
    const auto top = [&](std::size_t i) { while (root[i] != i) i = root[i] = root[root[i]]; return i; };
    std::vector<std::size_t> live;
    for (std::size_t i = 0; i < bits.size(); ++i) {
        const Bit &b = bits[i];
        std::erase_if(live, [&](std::size_t k) { return bits[k].under != b.under || bits[k].one.to <= b.one.from; });
        const auto during = [&](const Bit &x, std::int64_t from, std::int64_t to) {
            if (!x.one.moves) return x.area;
            FillArea r;
            for (std::int64_t f = from; f < to; ++f) r = joined(r, x.areas[std::size_t(f - x.one.from)]);
            return r;
        };
        for (const std::size_t k : live) {
            if (bits[k].clip != b.clip || bits[k].best != b.best || top(k) == top(i)) continue;
            const std::int64_t to = std::min(b.one.to, bits[k].one.to);
            const FillArea x = during(b, b.one.from, to), y = during(bits[k], b.one.from, to);
            if (x && y && meet(wider(x, marginOf(x), m_w, m_h), wider(y, marginOf(y), m_w, m_h))) root[top(i)] = top(k);
        }
        live.push_back(i);
    }
    std::map<std::size_t, std::size_t> where;
    for (std::size_t i = 0; i < bits.size(); ++i) {
        const auto [at, fresh] = where.emplace(top(i), m_groups.size());
        if (fresh) m_groups.emplace_back();
        PaintGroup &x = m_groups[at->second];
        Bit &b = bits[i];
        x.under = p.get<Track>(b.one.mask->track)->order;
        x.from = x.masks.empty() ? b.one.from : std::min(x.from, b.one.from);
        x.to = std::max(x.to, b.one.to);
        x.area = joined(x.area, b.area);
        x.best = b.best;
        x.masks.push_back(std::move(b.one));
    }
    std::erase_if(m_groups, [](const PaintGroup &x) { return x.to - x.from < 3; });
    for (std::size_t n = 0; n < m_groups.size(); ++n) {
        PaintGroup &x = m_groups[n];
        x.best = x.best && x.to - x.from >= kRefineFrames;
        x.parts = x.best ? refinePieces(int(x.to - x.from)) : paintPieces(int(x.to - x.from));
        const FillArea own = x.area;
        x.area = wider(own, marginOf(own), m_w, m_h);
        // До целых восьмёрок и не уже 128 точек: иначе нейросети не на что смотреть
        const auto grown = [](int &a, int &b, int most) {
            const int want = std::min(most, std::max(128, (b - a + 7) / 8 * 8)), more = want - (b - a);
            a = std::clamp(a - more / 2, 0, most - want);
            b = a + want;
        };
        grown(x.area.x0, x.area.x1, m_w);
        grown(x.area.y0, x.area.y1, m_h);
        const double k = std::min({1., double(kPaintLong) / std::max(x.area.w(), x.area.h()), std::sqrt(double(kPaintDots) / (double(x.area.w()) * x.area.h()))});
        x.picW = std::max(1, int(std::floor(x.area.w() * k)));
        x.picH = std::max(1, int(std::floor(x.area.h() * k)));
        x.w = std::max(128, (x.picW + 7) / 8 * 8);
        x.h = std::max(128, (x.picH + 7) / 8 * 8);
        x.kept = wider(own, int(std::ceil(4 / k)) + 2, m_w, m_h);
        for (const auto &o : x.masks) m_of[o.mask->id].push_back(int(n));
    }
}

std::optional<PaintPlan::Where> PaintPlan::at(const Id &mask, std::int64_t frame) const {
    const auto i = m_of.find(mask);
    if (i == m_of.end()) return {};
    for (const int n : i->second) {
        const PaintGroup &g = m_groups[std::size_t(n)];
        if (std::none_of(g.masks.begin(), g.masks.end(), [&](const PaintGroup::One &x) { return x.mask->id == mask && frame >= x.from && frame < x.to; })) continue;
        Where r{n, {}};
        const int f = int(frame - g.from);
        // Кадр есть не больше чем в двух кусках подряд
        std::size_t k = std::min(g.parts.size() - 1, std::size_t(f / (kPaintPiece - kPaintLap)));
        if (k) --k;
        for (; k < g.parts.size() && g.parts[k].from <= f; ++k)
            if (f < g.parts[k].to) if (const double s = paintShare(g.parts, k, f); s > 0) r.parts.push_back({int(k), s});
        return r;
    }
    return {};
}

std::string PaintPlan::code(int group, int part) const {
    { std::lock_guard l(m_lock); if (const auto i = m_codes.find({group, part}); i != m_codes.end()) return i->second; }
    const PaintGroup &g = m_groups[std::size_t(group)];
    Pack k;
    for (const int v : {kVersion, m_w, m_h, g.area.x0, g.area.y0, g.area.x1, g.area.y1, g.kept.x0, g.kept.y0, g.kept.x1, g.kept.y1, g.w, g.h, g.parts[std::size_t(part)].size()}) k(v);
    std::vector<std::string> still(g.masks.size());
    for (std::int64_t f = g.start(std::size_t(part)); f < g.end(std::size_t(part)); ++f) {
        const std::string video = videoCode(m_project, f, m_grid, m_stamp, g.under, m_all);
        if (video.empty()) return {};
        k(video);
        std::vector<std::string> shapes;
        for (std::size_t i = 0; i < g.masks.size(); ++i) {
            const auto &x = g.masks[i];
            if (f < x.from || f >= x.to) continue;
            if (!x.moves) { if (still[i].empty()) still[i] = shapeCode(erasingAt(m_project, x, m_grid.time(f), m_w, m_h)); shapes.push_back(still[i]); continue; }
            for (std::int64_t b = std::max(x.from, f - x.back); b <= f; ++b) shapes.push_back(shapeCode(erasingAt(m_project, x, m_grid.time(b), m_w, m_h)));
        }
        std::sort(shapes.begin(), shapes.end());           // чьи это маски, на картинку не влияет
        k(std::int64_t(shapes.size()));
        for (const std::string &s : shapes) k(s);
    }
    std::string r = quickHash(k.s);
    std::lock_guard l(m_lock);
    return m_codes.emplace(std::pair(group, part), std::move(r)).first->second;
}

Hole PaintPlan::cover(const PaintGroup &g, std::int64_t frame) const {
    Hole r(std::size_t(g.area.w()) * std::size_t(g.area.h()));
    for (const auto &x : g.masks) {
        if (frame < x.from || frame >= x.to) continue;
        for (std::int64_t b = x.moves ? std::max(x.from, frame - x.back) : frame; b <= frame; ++b) addHole(erasingAt(m_project, x, m_grid.time(b), m_w, m_h), g.area, m_w, m_h, r);
    }
    return r;
}

Pixels PaintPlan::sheet(int group, const Pixels &frame) const {
    const PaintGroup &g = m_groups[std::size_t(group)];
    Pixels cut;
    cut.w = g.area.w();
    cut.h = g.area.h();
    cut.data.reserve(std::size_t(cut.w) * std::size_t(cut.h));
    for (int y = g.area.y0; y < g.area.y1; ++y) {
        const auto row = frame.data.begin() + std::ptrdiff_t(y) * frame.w;
        cut.data.insert(cut.data.end(), row + g.area.x0, row + g.area.x1);
    }
    cut = resized(cut, g.picW, g.picH);
    if (cut.w == g.w && cut.h == g.h) return cut;
    Pixels r;                                              // за краем — крайняя точка
    r.w = g.w;
    r.h = g.h;
    r.data.resize(std::size_t(r.w) * std::size_t(r.h));
    for (int y = 0; y < r.h; ++y) for (int x = 0; x < r.w; ++x) r.data[std::size_t(y) * std::size_t(r.w) + std::size_t(x)] = cut.data[std::size_t(std::min(y, cut.h - 1)) * std::size_t(cut.w) + std::size_t(std::min(x, cut.w - 1))];
    return r;
}

Hole PaintPlan::hole(int group, std::int64_t frame) const {
    const PaintGroup &g = m_groups[std::size_t(group)];
    const Hole all = cover(g, frame);
    const int aw = g.area.w(), ah = g.area.h();
    Hole r(std::size_t(g.w) * std::size_t(g.h));
    // Задета хоть краем — дыра: иначе от надписи остался бы след
    for (int y = 0; y < ah; ++y) for (int x = 0; x < aw; ++x) {
        if (!all[std::size_t(y) * std::size_t(aw) + std::size_t(x)]) continue;
        const int x0 = int(std::int64_t(x) * g.picW / aw), x1 = int((std::int64_t(x + 1) * g.picW - 1) / aw), y0 = int(std::int64_t(y) * g.picH / ah), y1 = int((std::int64_t(y + 1) * g.picH - 1) / ah);
        for (int j = y0; j <= std::max(y0, y1); ++j) for (int i = x0; i <= std::max(x0, x1); ++i) r[std::size_t(j) * std::size_t(g.w) + std::size_t(i)] = 1;
    }
    return r;
}

Pixels PaintPlan::back(int group, std::int64_t frame, const Pixels &sheet) const {
    const PaintGroup &g = m_groups[std::size_t(group)];
    Pixels pic;
    pic.w = g.picW;
    pic.h = g.picH;
    pic.data.reserve(std::size_t(pic.w) * std::size_t(pic.h));
    for (int y = 0; y < pic.h; ++y) { const auto row = sheet.data.begin() + std::ptrdiff_t(y) * sheet.w; pic.data.insert(pic.data.end(), row, row + pic.w); }
    const int aw = g.area.w();
    pic = resized(pic, aw, g.area.h());
    const Hole near_ = widened(cover(g, frame), aw, g.area.h(), std::max(1, int(std::ceil(4. * aw / g.picW))));
    Pixels r;
    r.w = g.kept.w();
    r.h = g.kept.h();
    r.data.assign(std::size_t(r.w) * std::size_t(r.h), 3u << 30);
    for (int y = std::max(g.kept.y0, g.area.y0); y < std::min(g.kept.y1, g.area.y1); ++y) for (int x = std::max(g.kept.x0, g.area.x0); x < std::min(g.kept.x1, g.area.x1); ++x) {
        const std::size_t from = std::size_t(y - g.area.y0) * std::size_t(aw) + std::size_t(x - g.area.x0);
        if (near_[from]) r.data[std::size_t(y - g.kept.y0) * std::size_t(r.w) + std::size_t(x - g.kept.x0)] = pic.data[from] | 3u << 30;
    }
    return r;
}

std::shared_ptr<const PaintPlan> PaintPlans::of(const Project &p) {
    { std::lock_guard l(m_lock); if (const auto i = m_plans.find(p.at); i != m_plans.end()) return i->second; }
    auto made = std::make_shared<const PaintPlan>(p, m_grid, m_stamp, this);
    std::lock_guard l(m_lock);
    return m_plans.emplace(p.at, std::move(made)).first->second;
}

Pixels mixed(const Pixels &a, const Pixels &b, double share) {
    Pixels r = a;
    const std::uint32_t k = std::uint32_t(std::clamp(share, 0., 1.) * 256 + .5), n = 256 - k;
    if (b.data.size() != a.data.size()) return r;
    // Крайние числа и среднее — порознь: в 32 битах каждому хватает места
    for (std::size_t i = 0; i < r.data.size(); ++i) {
        const std::uint64_t x = a.data[i], y = b.data[i];
        const auto spread = [](std::uint64_t v) { return (v & 0x3ff) | (v & 0xffc00) << 10 | (v & 0x3ff00000) << 20; };
        const std::uint64_t s = (spread(x) * n + spread(y) * k + (std::uint64_t(128) | std::uint64_t(128) << 20 | std::uint64_t(128) << 40)) >> 8;
        r.data[i] = std::uint32_t((s & 0x3ff) | (s >> 10 & 0xffc00) | (s >> 20 & 0x3ff00000)) | 3u << 30;
    }
    return r;
}

}  // namespace core
