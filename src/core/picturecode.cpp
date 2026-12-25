#include "picturecode.h"
#include "compound.h"
#include "cueanim.h"
#include "cuekeys.h"
#include "files.h"
#include "join.h"
#include <algorithm>
#include <type_traits>

namespace core {
namespace {
struct Pack {
    std::string s;
    template <class T> void operator()(const T &v) {
        static_assert(std::is_arithmetic_v<T> || std::is_enum_v<T>);
        T x = v;
        if constexpr (std::is_floating_point_v<T>) if (x == 0) x = 0;      // −0 и 0 — одно и то же
        s.append(reinterpret_cast<const char *>(&x), sizeof x);
    }
    void operator()(const std::string &t) { (*this)(std::int64_t(t.size())); s += t; }
};
}  // namespace

std::string pictureCode(const Project &p, std::int64_t frame, const Grid &g, const Stamp &stamp) {
    const std::int64_t time = g.time(frame);
    const std::vector<Layer> layers = layersAt(p, time);
    if (layers.empty()) return {};
    const auto set = p.settings();
    Pack k;
    k(kPictureVersion);
    k(set->width);
    k(set->height);
    bool pair = false;                                     // второй клип перехода
    for (const Layer &l : layers) {
        const Clip &c = *l.clip;
        if (isCompound(*l.media)) {                        // что внутри на этом кадре
            const auto in = contentOf(p, l.media->id);
            if (!in) return {};
            const std::int64_t f = innerFrame(c, *in, g, time);
            const std::string code = pictureCode(*in, f, g, stamp);
            if (code.empty() && !layersAt(*in, g.time(f)).empty()) return {};      // файла нет
            k(std::string("составной"));
            k(code);
            // Надписи внутри попадают на его холст
            in->each<Cue>([&](const Cue &q) {
                const std::int64_t t = g.time(f);
                const auto lane = in->get<Track>(q.track);
                if (q.start > t || q.end <= t || !lane || !lane->visible) return;
                k(q.text);
                k(q.words.dump());
                const CueStyle s = styleAt(*in, q, t);
                k(toJson(s).dump());
                if (animated(s)) { k(t - q.start); k(q.end - q.start); }
                k(int(levelOf(*in, q)));
                k(lane->order);
            });
        } else {
            const std::string file = stamp(l.media->path);
            if (file.empty()) return {};
            k(l.media->path);
            k(file);
            k(l.at);
            k(c.reversed);
        }
        k(l.join);
        k(l.part);
        const Placement a = placementAt(c, time);
        for (const double v : {a.size, a.turn, a.x, a.y, a.opacity, a.left, a.right, a.top, a.bottom}) k(v);
        const auto effects = effectsAt(c, time, g);
        k(std::int64_t(effects.size()));
        for (const EffectNow &x : effects) {
            k(x.effect.type);
            for (const double v : x.effect.v) k(v);
            for (const double v : x.effect.color) k(v);
            if (x.effect.type == EffectType::Grain) { k(x.effect.seed); k(x.frame); }
            if (x.effect.type == EffectType::Cube) {
                const auto m = p.get<Media>(Id::parse(x.effect.file));
                const std::string cube = m ? stamp(m->path) : std::string();
                if (cube.empty()) return {};
                k(m->path);
                k(cube);
            }
        }
        // Файл может кончиться раньше клипа: тогда стоит крайний кадр вместе со своими ключами, и важен клип целиком
        const bool out = time < c.start || time >= c.start + c.length;
        const bool ends = l.media->duration <= 0 || l.at < kFlicks || l.at > l.media->duration - kFlicks;
        if (pair || l.join >= 0 || out || (ends && !c.keys.empty())) { k(c.json().dump()); k(time); }
        pair = l.join >= 0;
    }
    return quickHash(k.s);
}

std::vector<Stretch> stretches(const Project &p) {
    const Grid g(p);
    std::vector<std::int64_t> cuts;
    p.each<Clip>([&](const Clip &c) {
        cuts.push_back(g.nearest(c.start));
        cuts.push_back(g.nearest(c.start + c.length));
        if (!c.joinTo) return;
        if (const JoinSpan s = joinSpan(p, c)) { cuts.push_back(s.from); cuts.push_back(s.from + s.count); }
    });
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
    std::vector<Stretch> r;
    for (std::size_t i = 0; i + 1 < cuts.size(); ++i) {
        Stretch s{std::max<std::int64_t>(0, cuts[i]), cuts[i + 1], {}};
        if (s.from >= s.to) continue;
        for (const Layer &l : layersAt(p, g.time(s.from))) s.clips.push_back(l.clip->id);
        if (s.clips.empty()) continue;
        if (!r.empty() && r.back().to == s.from && r.back().clips == s.clips) r.back().to = s.to;   // стык внутри перехода
        else r.push_back(std::move(s));
    }
    return r;
}

}  // namespace core
