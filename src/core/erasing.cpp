#include "erasing.h"
#include "compound.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace core {
namespace {
constexpr int kVersion = 1;                                // меняется вместе с расчётом: прежние куски больше не подходят
constexpr double kSeen = .01;                              // прозрачнее этого маска не закрывает

struct Tile { FillArea own, seen; int a = 0, b = 0; };     // что дорисовать, что показать; a…b — место вдоль полосы
struct Tiles { std::vector<Tile> all; bool wide = true; int lap = 0, length = 0; };
Tiles tilesOf(const FillArea &r, int w, int h) {
    Tiles t;
    t.wide = r.w() >= r.h();
    t.length = t.wide ? r.w() : r.h();
    const int n = std::clamp((t.length + 399) / 400, 1, 4);
    t.lap = n > 1 ? std::min(48, t.length / (n * 3)) : 0;
    for (int i = 0; i < n; ++i) {
        Tile x;
        x.a = std::max(0, t.length * i / n - t.lap / 2);
        x.b = std::min(t.length, t.length * (i + 1) / n + (t.lap + 1) / 2);
        x.own = t.wide ? FillArea{r.x0 + x.a, r.y0, r.x0 + x.b, r.y1} : FillArea{r.x0, r.y0 + x.a, r.x1, r.y0 + x.b};
        const int side = std::max(x.own.w(), x.own.h()), all = int(std::max(side * 1.6, side + 96.));
        const int cw = std::min(w, all), ch = std::min(h, all);
        x.seen.x0 = std::clamp((x.own.x0 + x.own.x1 - cw) / 2, 0, w - cw);
        x.seen.y0 = std::clamp((x.own.y0 + x.own.y1 - ch) / 2, 0, h - ch);
        x.seen.x1 = x.seen.x0 + cw;
        x.seen.y1 = x.seen.y0 + ch;
        t.all.push_back(x);
    }
    return t;
}
bool meet(const FillArea &a, const FillArea &b) { return a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1; }

// Одна плоскость: уменьшается по средним, увеличивается плавно
struct Reach { int from = 0; std::vector<float> k; };
std::vector<Reach> reach(int from, int to) {
    std::vector<Reach> r(static_cast<std::size_t>(to));
    const double s = double(from) / to, half = std::max(1., s);
    for (int i = 0; i < to; ++i) {
        const double c = (i + .5) * s - .5;
        Reach &x = r[std::size_t(i)];
        x.from = std::max(0, int(std::ceil(c - half)));
        double sum = 0;
        std::vector<double> k;
        for (int j = x.from; j < from && j <= c + half; ++j) { k.push_back(std::max(0., 1 - std::abs(j - c) / half)); sum += k.back(); }
        if (sum <= 0) { k.assign(1, 1.); sum = 1; x.from = std::clamp(int(std::lround(c)), 0, from - 1); }
        for (const double v : k) x.k.push_back(float(v / sum));
    }
    return r;
}
std::vector<float> resized(const float *in, int w, int h, int W, int H) {
    if (w == W && h == H) return {in, in + std::size_t(w) * std::size_t(h)};
    const auto across = reach(w, W), down = reach(h, H);
    std::vector<float> mid(std::size_t(W) * std::size_t(h)), out(std::size_t(W) * std::size_t(H));
    for (int y = 0; y < h; ++y) {
        const float *a = in + std::size_t(y) * std::size_t(w);
        float *b = &mid[std::size_t(y) * std::size_t(W)];
        for (int x = 0; x < W; ++x) { const Reach &r = across[std::size_t(x)]; float s = 0; for (std::size_t i = 0; i < r.k.size(); ++i) s += a[std::size_t(r.from) + i] * r.k[i]; b[x] = s; }
    }
    for (int y = 0; y < H; ++y) {
        const Reach &r = down[std::size_t(y)];
        float *b = &out[std::size_t(y) * std::size_t(W)];
        for (std::size_t i = 0; i < r.k.size(); ++i) { const float *a = &mid[(std::size_t(r.from) + i) * std::size_t(W)]; const float k = r.k[i]; for (int x = 0; x < W; ++x) b[x] += a[x] * k; }
    }
    return out;
}
float part(std::uint32_t v, int c) { return float(v >> c * 10 & 1023) / 1023.f; }

// Где маска закрывает: по точкам прямоугольника r
std::vector<float> coverIn(const Erasing &e, const FillArea &r, int w, int h) {
    std::vector<float> a(std::size_t(r.w()) * std::size_t(r.h()));
    const MaskCover c = coverOf(e.look, e.box, w, h, true);
    if (c.a.empty()) return a;
    for (int y = r.y0; y < r.y1; ++y) for (int x = r.x0; x < r.x1; ++x) a[std::size_t(y - r.y0) * std::size_t(r.w()) + std::size_t(x - r.x0)] = float(c.at(x + .5, y + .5));
    return a;
}
struct Pack {
    std::string s;
    void operator()(double v) { if (v == 0) v = 0; s.append(reinterpret_cast<const char *>(&v), sizeof v); }
    void operator()(const Spot &p) { (*this)(p.x); (*this)(p.y); }
};
void shapeOf(Pack &k, const Erasing &e, const Spot &from) {
    const MaskLook &l = e.look;
    k(double(l.form));
    k(l.soft);
    for (const Spot &s : e.box.at) k(Spot{s.x - from.x, s.y - from.y});
    k(e.box.free);
    if (l.form == MaskForm::Poly) { k(double(l.points.size())); for (const Spot &s : l.points) k(s); }
    k(double(l.strokes.size()));
    for (const MaskStroke &s : l.strokes) { for (const double v : {double(s.cut), s.rx, s.ry, double(s.dots.size())}) k(v); for (const Spot &d : s.dots) k(d); }
    if (!l.mesh.bent()) return;
    for (const auto *v : {&l.mesh.us, &l.mesh.vs}) { k(double(v->size())); for (const double x : *v) k(x); }
    for (const Spot &s : l.mesh.off) k(s);
}
}  // namespace

Pixels resized(const Pixels &p, int w, int h) {
    if (p.w == w && p.h == h) return p;
    Pixels r;
    r.w = w;
    r.h = h;
    r.data.assign(std::size_t(w) * std::size_t(h), 3u << 30);
    std::vector<float> plane(p.data.size());
    for (int c = 0; c < 3; ++c) {
        for (std::size_t i = 0; i < plane.size(); ++i) plane[i] = part(p.data[i], c);
        const std::vector<float> s = resized(plane.data(), p.w, p.h, w, h);
        for (std::size_t i = 0; i < s.size(); ++i) r.data[i] |= std::uint32_t(std::clamp(s[i], 0.f, 1.f) * 1023.f + .5f) << c * 10;
    }
    return r;
}
std::string shapeCode(const Erasing &e) { Pack k; shapeOf(k, e, {}); return k.s; }
void addHole(const Erasing &e, const FillArea &area, int w, int h, std::vector<std::uint8_t> &r) {
    FillArea a = fillArea(e, w, h);
    if (!a || !meet(a, area)) return;
    a = {std::max(a.x0, area.x0), std::max(a.y0, area.y0), std::min(a.x1, area.x1), std::min(a.y1, area.y1)};
    const std::vector<float> c = coverIn(e, a, w, h);
    for (int y = a.y0; y < a.y1; ++y) for (int x = a.x0; x < a.x1; ++x)
        if (c[std::size_t(y - a.y0) * std::size_t(a.w()) + std::size_t(x - a.x0)] > kSeen) r[std::size_t(y - area.y0) * std::size_t(area.w()) + std::size_t(x - area.x0)] = 1;
}

int fillLess(int w, int h) { return h >= 1600 && w % 2 == 0 && h % 2 == 0 ? 2 : 1; }

FillArea fillArea(const Erasing &e, int w, int h) {
    double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
    const auto with = [&](const Spot &k) { x0 = std::min(x0, k.x); y0 = std::min(y0, k.y); x1 = std::max(x1, k.x); y1 = std::max(y1, k.y); };
    for (const Spot &k : e.box.at) with(k);
    if (e.look.mesh.bent()) for (int i = 0; i < e.look.mesh.cols() * e.look.mesh.rows(); ++i) { const Spot m = e.look.mesh.point(i); with(onMask(e.box, e.look.mesh, m.x, m.y)); }
    if (!(x1 > 0 && y1 > 0 && x0 < w && y0 < h)) return {};
    // Две точки запаса: у холста другого размера край берётся между точками
    return {std::max(0, int(std::floor(x0)) - 2), std::max(0, int(std::floor(y0)) - 2), std::min(w, int(std::ceil(x1)) + 2), std::min(h, int(std::ceil(y1)) + 2)};
}

std::string fillCode(const std::string &video, const std::vector<Erasing> &all, std::size_t which, int w, int h) {
    const FillArea own = fillArea(all[which], w, h);
    if (video.empty() || !own) return {};
    const Tiles t = tilesOf(own, w, h);
    Pack k;
    for (const double v : {double(kVersion), double(w), double(h)}) k(v);
    k.s += video;
    shapeOf(k, all[which], {});
    for (std::size_t i = 0; i < all.size(); ++i) {
        const FillArea a = i == which ? FillArea{} : fillArea(all[i], w, h);
        if (a && std::any_of(t.all.begin(), t.all.end(), [&](const Tile &x) { return meet(x.seen, a); })) shapeOf(k, all[i], {});
    }
    return quickHash(k.s);
}

Pixels Fill::patch(const Pixels &frame, const std::vector<Erasing> &all, std::size_t which, const FillNet &net, bool similar) {
    m_reused = false;
    const int w = frame.w, h = frame.h;
    const Erasing &me = all[which];
    const FillArea r = fillArea(me, w, h);
    Pixels out;
    if (!r || frame.data.size() != std::size_t(w) * std::size_t(h)) return out;
    const auto dot = [&](int x, int y) { return frame.data[std::size_t(y) * std::size_t(w) + std::size_t(x)]; };
    const std::size_t rw = std::size_t(r.w());
    out.w = r.w();
    out.h = r.h();
    out.data.resize(rw * std::size_t(r.h()));
    for (int y = r.y0; y < r.y1; ++y) for (int x = r.x0; x < r.x1; ++x) out.data[std::size_t(y - r.y0) * rw + std::size_t(x - r.x0)] = dot(x, y);
    const std::vector<float> mine = coverIn(me, r, w, h);
    const Tiles t = tilesOf(r, w, h);
    // Дыры — и свои, и соседние: чужую надпись рядом нейросеть иначе приняла бы за фон
    FillArea scene = t.all[0].seen;
    for (const Tile &x : t.all) scene = {std::min(scene.x0, x.seen.x0), std::min(scene.y0, x.seen.y0), std::max(scene.x1, x.seen.x1), std::max(scene.y1, x.seen.y1)};
    std::vector<float> hole(std::size_t(scene.w()) * std::size_t(scene.h()));
    for (std::size_t i = 0; i < all.size(); ++i) {
        FillArea a = fillArea(all[i], w, h);
        if (!a || !meet(a, scene)) continue;
        a = {std::max(a.x0, scene.x0), std::max(a.y0, scene.y0), std::min(a.x1, scene.x1), std::min(a.y1, scene.y1)};
        const std::vector<float> c = coverIn(all[i], a, w, h);
        for (int y = a.y0; y < a.y1; ++y) for (int x = a.x0; x < a.x1; ++x)
            if (c[std::size_t(y - a.y0) * std::size_t(a.w()) + std::size_t(x - a.x0)] > kSeen) hole[std::size_t(y - scene.y0) * std::size_t(scene.w()) + std::size_t(x - scene.x0)] = 1;
    }
    const auto holed = [&](int x, int y) { return hole[std::size_t(y - scene.y0) * std::size_t(scene.w()) + std::size_t(x - scene.x0)] > 0; };

    // Кадры подряд: в мультфильмах рисунок держится 2–3 кадра, а движение в стороне на кусок не влияет
    Last now;
    if (similar) {
        Pack k;
        for (const int v : {r.x0, r.y0, r.x1, r.y1, w, h}) k(v);
        for (const Erasing &e : all) shapeOf(k, e, {});
        now.shape = std::move(k.s);
        const int pad = std::max(12, std::min(r.w(), r.h()) / 3);
        const FillArea a{std::max(scene.x0, r.x0 - pad), std::max(scene.y0, r.y0 - pad), std::min(scene.x1, r.x1 + pad), std::min(scene.y1, r.y1 + pad)};
        std::vector<float> plane(std::size_t(a.w()) * std::size_t(a.h()));
        for (int c = 0; c < 3; ++c) {
            for (int y = a.y0; y < a.y1; ++y) for (int x = a.x0; x < a.x1; ++x) plane[std::size_t(y - a.y0) * std::size_t(a.w()) + std::size_t(x - a.x0)] = holed(x, y) ? 0.f : part(dot(x, y), c) * 255;
            const std::vector<float> s = resized(plane.data(), a.w(), a.h(), 32, 32);
            now.around.insert(now.around.end(), s.begin(), s.end());
        }
        if (const auto old = m_last.find(me.mask); old != m_last.end() && old->second.shape == now.shape) {
            double sum = 0, most = 0;
            for (std::size_t i = 0; i < now.around.size(); ++i) { const double d = std::abs(now.around[i] - old->second.around[i]); sum += d; most = std::max(most, d); }
            if (sum / double(now.around.size()) < 3.5 && most < 40) { m_reused = true; return old->second.patch; }
        }
    }

    std::vector<FillSheet> ask;
    std::vector<const Tile *> of;
    constexpr std::size_t kAll = std::size_t(kFillNet) * kFillNet;
    for (const Tile &x : t.all) {
        bool any = false;
        for (int y = x.own.y0; y < x.own.y1 && !any; ++y) for (int c = x.own.x0; c < x.own.x1 && !any; ++c) any = mine[std::size_t(y - r.y0) * rw + std::size_t(c - r.x0)] > kSeen;
        if (!any) continue;
        const int cw = x.seen.w(), ch = x.seen.h();
        std::vector<float> plane(std::size_t(cw) * std::size_t(ch));
        FillSheet s;
        s.rgb.reserve(kAll * 3);
        for (int c = 0; c < 3; ++c) {
            for (int y = 0; y < ch; ++y) for (int i = 0; i < cw; ++i) plane[std::size_t(y) * std::size_t(cw) + std::size_t(i)] = part(dot(x.seen.x0 + i, x.seen.y0 + y), c);
            const std::vector<float> got = resized(plane.data(), cw, ch, kFillNet, kFillNet);
            s.rgb.insert(s.rgb.end(), got.begin(), got.end());
        }
        for (int y = 0; y < ch; ++y) for (int i = 0; i < cw; ++i) plane[std::size_t(y) * std::size_t(cw) + std::size_t(i)] = holed(x.seen.x0 + i, x.seen.y0 + y) ? 1.f : 0.f;
        s.hole = resized(plane.data(), cw, ch, kFillNet, kFillNet);
        for (float &v : s.hole) v = v > 8 / 255.f ? 1.f : 0.f;
        ask.push_back(std::move(s));
        of.push_back(&x);
    }
    if (ask.empty()) return out;
    const auto said = net(ask);
    if (said.size() != ask.size()) throw std::runtime_error("заливка ответила не тем числом картинок");
    std::vector<float> sum(rw * std::size_t(r.h()) * 3), weight(rw * std::size_t(r.h()));
    for (std::size_t n = 0; n < said.size(); ++n) {
        if (said[n].size() != kAll * 3) throw std::runtime_error("заливка ответила не той картинкой");
        const Tile &x = *of[n];
        const int cw = x.seen.w(), ch = x.seen.h();
        const auto ramp = [&](int at) {                    // к соседней части вес спадает
            float k = 1;
            if (t.lap && x.a > 0) k = std::min(k, (float(at - x.a) + .5f) / float(t.lap));
            if (t.lap && x.b < t.length) k = std::min(k, (float(x.b - 1 - at) + .5f) / float(t.lap));
            return k;
        };
        for (int c = 0; c < 3; ++c) {
            const std::vector<float> got = resized(said[n].data() + kAll * std::size_t(c), kFillNet, kFillNet, cw, ch);
            for (int y = x.own.y0; y < x.own.y1; ++y) for (int i = x.own.x0; i < x.own.x1; ++i) {
                const float k = ramp(t.wide ? i - r.x0 : y - r.y0);
                const std::size_t at = std::size_t(y - r.y0) * rw + std::size_t(i - r.x0);
                sum[at * 3 + std::size_t(c)] += k * got[std::size_t(y - x.seen.y0) * std::size_t(cw) + std::size_t(i - x.seen.x0)];
                if (!c) weight[at] += k;
            }
        }
    }
    for (std::size_t i = 0; i < weight.size(); ++i) {
        if (mine[i] <= kSeen || weight[i] <= 0) continue;
        std::uint32_t v = 3u << 30;
        for (std::size_t c = 0; c < 3; ++c) v |= std::uint32_t(std::clamp(sum[i * 3 + c] / weight[i], 0.f, 1.f) * 1023.f + .5f) << c * 10;
        out.data[i] = v;
    }
    if (similar) { now.patch = out; if (m_last.size() > 64) m_last.clear(); m_last[me.mask] = std::move(now); }
    return out;
}

Project videoUnder(const Project &p, double order) {
    Project r = p;
    const auto drop = [&]<class T>(const T *) {
        std::vector<Id> all;
        p.each<T>([&](const T &x) { all.push_back(x.id); });
        for (const Id &id : all) r.erase<T>(id);
    };
    drop(static_cast<const Cue *>(nullptr));
    drop(static_cast<const Mask *>(nullptr));
    drop(static_cast<const Drawing *>(nullptr));
    p.each<Clip>([&](const Clip &c) {
        const auto t = p.get<Track>(c.track);
        if (t && (t->type == int(TrackType::Image) || (t->type == int(TrackType::Video) && t->order <= order))) r.erase<Clip>(c.id);
    });
    // Водяной знак — не видео: иначе он попал бы и в стёртое место, и в слежение
    if (ProjectSettings s = *r.settings(); !s.mark.isNull()) { s.mark = {}; r.put(std::move(s)); }
    return r;
}

double eraseWork(const Project &p, std::int64_t from, std::int64_t to, EraseWay way) {
    const auto s = p.settings();
    const Grid g(p);
    const int k = fillLess(s->width, s->height), w = s->width / k, h = s->height / k;
    double r = 0;
    const auto seen = [&](const Id &track) { const auto t = p.get<Track>(track); return t && t->visible; };
    p.each<Mask>([&](const Mask &m) {
        const std::int64_t a = std::max(from, m.start), b = std::min(to, m.end);
        const MaskLook l = lookOf(m);
        if (b <= a || l.way != MaskWay::Erase || !l.on || !seen(m.track)) return;
        const std::int64_t frames = g.frame(m.end - 1) - g.frame(m.start) + 1;
        const bool good = l.quality >= 1 && frames >= 3;
        if (way == EraseWay::Best ? !(l.quality >= 2 && frames >= 22) : way != EraseWay::Any && (way == EraseWay::Good) != good) return;
        const FillArea at = fillArea({m.id, l, maskBox(m, l, a, w, h)}, w, h);
        r += double(std::max<std::int64_t>(1, g.frame(b - 1) - g.frame(a) + 1)) * double(at ? tilesOf(at, w, h).all.size() : 1);
    });
    p.each<Clip>([&](const Clip &c) {
        const std::int64_t a = std::max(from, c.start), b = std::min(to, c.start + c.length);
        if (b <= a || !isCompound(p, c) || !seen(c.track)) return;
        const auto in = contentOf(p, c.media);
        if (!in) return;
        const Grid inner(*in);
        const std::int64_t x = innerFrame(c, *in, g, a), y = innerFrame(c, *in, g, b - 1);
        r += eraseWork(*in, inner.time(std::min(x, y)), inner.time(std::max(x, y) + 1), way);
    });
    return r;
}

}  // namespace core
