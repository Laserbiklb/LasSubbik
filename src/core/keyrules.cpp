#include "keyrules.h"
#include <algorithm>

namespace core {
namespace {
constexpr const char *kPlaces[] = {"size", "turn", "place", "opacity", "left", "right", "top", "bottom"};
std::int64_t half(const Project &p) { return Grid(p).time(1) / 2; }
Blend blendOf(const std::string &name) { int id; std::string s; return splitRow(name, id, s) && s == "color" ? Blend::Color : Blend::Number; }
}  // namespace

bool canKey(const Clip &c, const std::string &name) {
    int id;
    std::string s;
    if (!splitRow(name, id, s)) return true;
    for (const Effect &e : c.effects) if (e.id == id) return effectKind(e.type).animated;
    return false;
}

Value valueNow(const Clip &c, const std::string &name, std::int64_t time) {
    const Row *r = c.keys.find(name);
    return r && !r->keys.empty() ? valueAt(*r, time - c.start) : clipValue(c, name);
}

KeyMark keyMark(const Project &p, const Clip &c, const std::string &name, std::int64_t time) {
    const Row *r = c.keys.find(name);
    if (!r || r->keys.empty()) return KeyMark::None;
    const Edit e = editAt(p, c, time);
    return e.inside && keyAt(*r, e.at, e.half) >= 0 ? KeyMark::Here : KeyMark::Elsewhere;
}

bool toggleKey(Project &p, const Id &clip, const std::string &name, std::int64_t time) {
    const auto was = p.get<Clip>(clip);
    if (!was || !canKey(*was, name)) return false;
    Clip c = *was;
    Value base = clipValue(c, name);
    const Edit e = editAt(p, c, time);
    if (!e.inside) return false;
    if (dropKey(c.keys, name, base, e)) setClipValue(c, name, base);
    else putKey(c.keys, name, blendOf(name), base, e);
    p.put(std::move(c));
    return true;
}

bool keyHere(Project &p, const Id &clip, std::int64_t time) {
    const auto was = p.get<Clip>(clip);
    if (!was) return false;
    Clip c = *was;
    const Edit e = editAt(p, c, time);
    std::vector<std::string> names = c.keys.names();
    if (names.empty()) names = {"place", "size", "turn", "opacity"};
    bool any = false;
    for (const std::string &n : names) any = putKey(c.keys, n, blendOf(n), clipValue(c, n), e) || any;
    if (any) p.put(std::move(c));
    return any;
}

bool keyedHere(const Project &p, const Clip &c, std::int64_t time) {
    for (const std::string &n : c.keys.names()) if (keyMark(p, c, n, time) == KeyMark::Here) return true;
    return false;
}

void dropKeysAt(Project &p, const Id &clip, std::int64_t at) {
    const auto was = p.get<Clip>(clip);
    if (!was) return;
    Clip c = *was;
    for (const std::string &n : c.keys.names()) {
        Value base = clipValue(c, n);
        if (dropKey(c.keys, n, base, {at, half(p)})) setClipValue(c, n, base);
    }
    p.put(std::move(c));
}

std::vector<KeyedSetting> keyedSettings(const Clip &c) {
    std::vector<KeyedSetting> r;
    const auto add = [&](const std::string &n) { if (const Row *k = c.keys.find(n); k && !k->keys.empty()) r.push_back({n, int(k->keys.size())}); };
    for (const char *n : kPlaces) add(n);
    for (const Effect &e : c.effects) {
        if (e.type == EffectType::Key) add(effectRow(e.id, "color"));
        for (const EffectSetting &s : effectKind(e.type).settings) add(effectRow(e.id, s.name));
    }
    return r;
}

std::vector<std::int64_t> keyFrames(const Project &p, const Clip &c) {
    const Grid g(p);
    std::vector<std::int64_t> r;
    for (const std::int64_t at : c.keys.frames()) if (const std::int64_t t = g.snap(c.start + at) - c.start; r.empty() || r.back() != t) r.push_back(t);
    return r;
}

std::int64_t keyPlace(const Project &p, const Clip &c, std::int64_t at) {
    const Grid g(p);
    return std::clamp(g.snap(c.start + at), c.start, std::max(c.start, g.snap(c.start + c.length) - g.time(1))) - c.start;
}

void shiftKeys(Project &p, const Id &clip, std::int64_t from, std::int64_t to) {
    const auto was = p.get<Clip>(clip);
    if (!was) return;
    Clip c = *was;
    moveKeys(c.keys, from, keyPlace(p, c, to), half(p));
    p.put(std::move(c));
}

void placeKey(Project &p, const Id &clip, const std::string &name, std::int64_t from, std::int64_t to, const Value &v) {
    const auto was = p.get<Clip>(clip);
    const Row *r = was ? was->keys.find(name) : nullptr;
    const int i = r ? keyAt(*r, from, half(p)) : -1;
    if (i < 0) return;
    Clip c = *was;
    Row row = *r;
    AnimKey k = row.keys[std::size_t(i)];
    row.keys.erase(row.keys.begin() + i);
    k.at = keyPlace(p, c, to);
    k.value = v;
    const Limits l = clipLimits(c, name);
    for (double &x : k.value.n) x = std::clamp(x, l.min, l.max);
    if (const int j = keyAt(row, k.at, half(p)); j >= 0) row.keys.erase(row.keys.begin() + j);
    row.keys.insert(std::upper_bound(row.keys.begin(), row.keys.end(), k.at, [](std::int64_t t, const AnimKey &x) { return t < x.at; }), k);
    c.keys.set(name, std::move(row));
    p.put(std::move(c));
}

CurveStrip curveStrip(const Clip &c, const std::string &name, std::optional<std::pair<double, double>> range) {
    CurveStrip r;
    const Row *row = c.keys.find(name);
    if (!row || row->keys.empty()) return r;
    const auto &keys = row->keys;
    const std::size_t count = row->blend == Blend::Number ? keys.front().value.n.size() : 0;
    if (!count) { for (const AnimKey &k : keys) r.dots.push_back({k.at, 0, .5}); return r; }
    r.lines.resize(count);
    const auto put = [&](std::int64_t at, const Value &v) { for (std::size_t n = 0; n < count && n < v.n.size(); ++n) r.lines[n].points.push_back({at, v.n[n]}); };
    for (std::size_t i = 0; i < keys.size(); ++i) {
        put(keys[i].at, keys[i].value);
        if (i + 1 == keys.size()) break;
        const std::int64_t a = keys[i].at, b = keys[i + 1].at;
        if (keys[i].ease == Ease::Hold) { put(b - 1, keys[i].value); continue; }
        const int steps = keys[i].ease == Ease::Linear ? 1 : 32;
        for (int k = 1; k < steps; ++k) { const std::int64_t t = a + (b - a) * k / steps; put(t, valueAt(*row, t)); }
    }
    double low = 1e300, high = -1e300;
    for (const CurveLine &l : r.lines) for (const auto &p : l.points) { low = std::min(low, p.second); high = std::max(high, p.second); }
    if (range) { low = range->first; high = range->second; }
    else if (high - low < 1e-9) {                          // всё одинаково — посередине; размах — чтобы ключ было куда тянуть
        const Limits l = clipLimits(c, name);
        const double by = l.max - l.min < 1e6 ? (l.max - l.min) / 20 : 1;
        low -= by;
        high += by;
    } else { const double by = (high - low) * .1; low -= by; high += by; }
    r.low = low;
    r.high = high;
    const auto y = [&](double v) { return std::clamp((v - low) / (high - low), 0., 1.); };
    for (CurveLine &l : r.lines) for (auto &p : l.points) p.second = y(p.second);
    for (const AnimKey &k : keys) for (std::size_t n = 0; n < count && n < k.value.n.size(); ++n) r.dots.push_back({k.at, int(n), y(k.value.n[n])});
    return r;
}

EaseNow easeAt(const Project &p, const Clip &c, std::int64_t at, const std::string &name) {
    EaseNow r;
    bool first = true;
    for (const std::string &n : c.keys.names()) {
        if (!name.empty() && n != name) continue;
        const Row &row = *c.keys.find(n);
        const int i = keyAt(row, at, half(p));
        if (i < 0) continue;
        const AnimKey &k = row.keys[std::size_t(i)];
        if (first) r = {k.ease, k.curve};
        else if (r.ease && (*r.ease != k.ease || (k.ease == Ease::Custom && r.curve != k.curve))) r.ease.reset();
        first = false;
    }
    return r;
}

void setEase(Project &p, const Id &clip, std::int64_t at, Ease e, const Curve &curve, bool every, const std::string &name) {
    const auto was = p.get<Clip>(clip);
    if (!was) return;
    Clip c = *was;
    for (const std::string &n : c.keys.names()) {
        if (!name.empty() && n != name) continue;
        Row row = *c.keys.find(n);
        const int i = keyAt(row, at, half(p));
        if (i < 0) continue;
        for (std::size_t k = 0; k < row.keys.size(); ++k) if (every || int(k) == i) { row.keys[k].ease = e; row.keys[k].curve = curve; }
        c.keys.set(n, std::move(row));
    }
    p.put(std::move(c));
}

}  // namespace core
