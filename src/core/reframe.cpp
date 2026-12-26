#include "reframe.h"
#include "compound.h"
#include "cuekeys.h"
#include "decor.h"
#include "drawing.h"
#include "lead.h"
#include "mask.h"
#include <algorithm>
#include <cmath>

namespace core {

double keptSide(double side, double was, double now, double w, double z) {
    if (side < -was / 6) return side + (was - now) / 2 + (z - w) / 2;
    if (side > was / 6) return side - (was - now) / 2 - (z - w) / 2;
    return side;
}

Project withFrame(Project p, int width, int height, const FrameTools &tools) {
    const ProjectSettings was = *p.settings();
    if (width <= 0 || height <= 0 || (was.width == width && was.height == height)) return p;
    const Project old = p;
    const double least = std::min(was.width, was.height), next = std::min(width, height), u = least / 1080, v = next / 1080;
    const double W = was.width / u, H = was.height / u, W2 = width / v, H2 = height / v;
    const auto side = [&](const RichText &t, const CueStyle &s) {
        double w = 0, z = 0;
        if (tools.wide && s.frameWide <= 0) { w = tools.wide(t, s, was.width, was.height) / u; z = tools.wide(t, s, width, height) / v; }
        return std::clamp(keptSide(s.side, W, W2, w, z), -6000., 6000.);
    };

    // ---- надписи: край и отступ прежние, по ширине — по третям
    const auto styled = [&](const Json &j, const RichText &t) { CueStyle s = styleFrom(j); s.side = side(t, s); return toJson(s); };
    // Кто едет за маской, по третям не двигается: пересчитывается, где маска была при привязке
    const Canvas before(was.width, was.height), after(width, height);
    p.each<Cue>([&](const Cue &c) {
        const bool own = !c.style.isNull();
        const Row *r = c.keys.find("place");
        if (!c.bind.isNull()) { Cue n = c; n.bind = reframedBind(c.bind, before, after); p.put(std::move(n)); return; }
        if (!own && !r) return;
        Cue n = c;
        const RichText text{c.text, wordsFrom(c.words, c.text.size())};
        if (own) n.style = styled(c.style, text);
        if (r) {
            Row to = *r;
            for (AnimKey &k : to.keys) if (k.value.n.size() == 2) {
                CueStyle s = styleAt(old, c, c.start + k.at);
                s.side = k.value.n[0];
                k.value.n[0] = side(text, s);
            }
            n.keys.set("place", std::move(to));
        }
        p.put(std::move(n));
    });
    p.each<Person>([&](const Person &x) { if (!x.style.isNull()) { Person n = x; n.style = styled(x.style, {}); p.put(std::move(n)); } });

    // ---- клипы: видео — от середины, картинка — у своего края; оба той же величины в единицах
    p.each<Clip>([&](const Clip &c) {
        const auto m = old.get<Media>(c.media);
        if (!m || isCompound(*m)) return;                  // содержимое составного пересчитано само
        const bool picture = m->type == int(MediaType::Image);
        if (!picture && m->type != int(MediaType::Video)) return;
        double shape = tools.shape ? tools.shape(m->id) : 0;
        if (shape <= 0) shape = W / H;
        const double k = next / least * std::min(was.width / shape, double(was.height)) / std::min(width / shape, double(height));
        const Limits l = clipLimits("size");
        const auto size = [&](double x) { return std::clamp(x * k, l.min, l.max); };
        const auto place = [&](double &x, double &y) { if (picture && c.bind.isNull()) { x = keptSide(x, W, W2); y = keptSide(y, H, H2); } };
        Clip n = c;
        n.bind = reframedBind(c.bind, before, after);
        n.size = size(c.size);
        place(n.x, n.y);
        for (const char *name : {"size", "place"}) if (const Row *r = c.keys.find(name)) {
            Row to = *r;
            for (AnimKey &q : to.keys) if (q.value.n.size() == 2) place(q.value.n[0], q.value.n[1]); else if (q.value.n.size() == 1) q.value.n[0] = size(q.value.n[0]);
            n.keys.set(name, std::move(to));
        }
        p.put(std::move(n));
    });

    // ---- рисунки: от середины
    p.each<Drawing>([&](const Drawing &d) {
        Drawing n = d;
        n.strokes = std::make_shared<const Strokes>(reframed(*d.strokes, before, after));
        n.bind = reframedBind(d.bind, before, after);
        p.put(std::move(n));
    });

    // ---- маски: вместе с видео, от середины
    p.each<Mask>([&](const Mask &m) { Mask n = reframed(m, before, after); n.bind = reframedBind(m.bind, before, after); p.put(std::move(n)); });

    ProjectSettings s = *p.settings();
    s.width = width;
    s.height = height;
    if (!s.subs.isNull()) s.subs = styled(s.subs, {});
    p.put(std::move(s));
    if (!was.mark.isNull()) {                              // водяной знак — как надпись
        WaterMark m = markOf(p);
        if (m.bind.isNull()) m.style.side = side({m.text, {}}, m.style);
        m.bind = reframedBind(m.bind, before, after);
        setMark(p, m);
    }
    return p;
}

}  // namespace core
