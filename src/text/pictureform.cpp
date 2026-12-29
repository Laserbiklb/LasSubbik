#include "pictureform.h"
#include <algorithm>
#include <cmath>
#include <map>

namespace letters {
using namespace core;

namespace {
struct Leaf { Frame flat; double unit; Spot middle; };         // рамка видимой части без поворота
Leaf leafOf(const ProjectSettings &z, const Placement &at, double shape) {
    Placement level = at;
    level.turn = 0;
    const FrameBox b = frameBox(z, level, shape);
    return {{b.x[0], b.y[0], b.x[2], b.y[2]}, std::min(z.width, z.height) / 1080. * at.size, {b.cx, b.cy}};
}
bool isBend(const std::string &n) { return n == "look.bend" || n == "look.bendPower" || n == "look.bendUpright"; }
bool one(Project &p, const Id &clip, const std::function<bool(Project &, const Id &)> &f) { return editAsCues(p, {clip}, [&](Project &q, const Picked &all) { return f(q, *all.begin()); }); }
}  // namespace

Form pictureForm(const ProjectSettings &z, const Placement &at, const CueStyle &look, double shape) {
    const Leaf l = leafOf(z, at, shape);
    CueStyle s = look;
    s.turn = at.turn;
    s.high = s.wide = 100;
    return Form(l.flat, s, l.unit, l.middle);
}
Form pictureForm(const Project &p, const Clip &c, double shape, std::int64_t time) {
    const std::int64_t at = Grid(p).snap(time);
    return pictureForm(*p.settings(), placementAt(c, at), lookAt(c, at), shape);
}

bool pictureLeans(const Project &p, const Id &clip) { const auto c = p.get<Clip>(clip); return c && (!lookOf(*c).corners.isNull() || c->keys.find("look.corners")); }
bool pictureBent(const Project &p, const Id &clip) {
    const auto c = p.get<Clip>(clip);
    if (!c) return false;
    const CueStyle s = lookOf(*c);
    if (!s.mesh.isNull() || s.bend || c->keys.find("look.mesh")) return true;
    const core::Row *r = c->keys.find("look.bend");
    return r && std::any_of(r->keys.begin(), r->keys.end(), [](const AnimKey &k) { return (!k.value.n.empty() && k.value.n[0] != 0) || (!k.value.word.empty() && k.value.word != "0"); });
}
bool straightenPicture(Project &p, const Id &clip, bool mesh) { return one(p, clip, [mesh](Project &q, const Id &id) { return straighten(q, id, mesh); }); }
bool splitPicture(Project &p, const Id &clip, std::int64_t time, double u, double v) { return one(p, clip, [=](Project &q, const Id &id) { return splitMesh(q, id, time, u, v); }); }
bool dropPictureLine(Project &p, const Id &clip, std::int64_t time, int pin) { return one(p, clip, [=](Project &q, const Id &id) { return dropLine(q, id, time, pin); }); }
bool choosePictureBend(Project &p, const std::vector<Id> &clips, const KeyPlace &at, int shape, bool *replaced) {
    return editAsCues(p, clips, [&](Project &q, const Picked &all) { return chooseBend(q, Level::Cue, all, at, shape, replaced); });
}

bool unbendPicture(Project &p, const Id &clip, double shape) {
    const auto c = p.get<Clip>(clip);
    if (!c) return false;
    bool any = false;
    const auto mesh = [&](const CueStyle &s, std::int64_t time) {
        if (!s.bend) return Mesh();
        any = true;
        const Frame f = leafOf(*p.settings(), placementAt(*c, time), shape).flat;
        return bendMesh(Bend(std::clamp(s.bend, 0, kBends - 1)), s.bendPower, s.bendUpright, f.wide() / std::max(1e-3, f.high()));
    };
    const auto numbers = [](const Mesh &m) { CueStyle s; s.mesh = m.json(); return cueValue(s, "mesh"); };
    std::map<std::int64_t, AnimKey> at;            // кривая — от ключа силы: она одна меняется плавно
    for (const char *name : {"look.bend", "look.bendUpright", "look.bendPower"}) if (const core::Row *r = c->keys.find(name)) for (const AnimKey &k : r->keys) at[k.at] = k;
    CueStyle s = lookOf(*c);
    s.mesh = mesh(s, c->start).json();
    s.bend = 0;
    core::Row row;
    row.blend = cueBlend("mesh");
    for (auto &[t, k] : at) { k.value = numbers(mesh(lookAt(*c, c->start + t), c->start + t)); row.keys.push_back(k); }
    if (!any) return false;
    Clip n = *c;
    for (const std::string &name : c->keys.names()) if (isBend(name)) n.keys.set(name, {});
    if (!row.keys.empty()) n.keys.set("look.mesh", std::move(row));
    setLook(n, s);
    p.put(std::move(n));
    return true;
}

PictureDrag::PictureDrag(const Project &p, const Id &clip, const CaptionHit &hit, double shape, double x, double y, const KeyPlace &at)
    : m_base([&] { Project q = p; if (hit.what == CaptionHit::Pin || hit.what == CaptionHit::Leaf) unbendPicture(q, clip, shape); return q; }()), m_id(clip), m_hit(hit), m_at(at), m_shape(shape), m_now(m_base) {
    const auto c = m_base.get<Clip>(clip);
    if (!c) return;
    const std::int64_t t = Grid(p).snap(at.time);
    m_place = placementAt(*c, t);
    m_look = lookAt(*c, t);
    m_ride = rideNow(p, c->bind, at.time);
    m_from = m_ride.flat() ? Spot{x, y} : m_ride.back({x, y});
}
const Project &PictureDrag::to(double x, double y, bool even) {
    m_now = m_base;
    if (m_ride.flat() || !m_base.get<Clip>(m_id)) return m_now;
    const Leaf l = leafOf(*m_base.settings(), m_place, m_shape);
    const CueStyle s = reshaped(pictureForm(*m_base.settings(), m_place, m_look, m_shape), l.flat, m_look, m_hit, {m_from, m_ride.back({x, y}), even}, l.unit);
    restyleLook(m_now, {m_id}, m_at, [&](CueStyle &z) { z.corners = s.corners; z.mesh = s.mesh; });
    return m_now;
}

}  // namespace letters
