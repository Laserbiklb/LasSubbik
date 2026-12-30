#include "keyrules.h"
#include "mask.h"
#include "picturelook.h"
#include <algorithm>

namespace core {
namespace {
constexpr const char *kPlaces[] = {"size", "turn", "place", "opacity", "left", "right", "top", "bottom"};
std::int64_t half(const Project &p) { return Grid(p).time(1) / 2; }
Blend blendOf(const std::string &name) { if (isLook(name)) return cueBlend(name.substr(kLook.size())); int id; std::string s; return splitRow(name, id, s) && s == "color" ? Blend::Color : Blend::Number; }
}  // namespace

bool canKey(const Clip &c, const std::string &name) {
    int id;
    std::string s;
    if (!splitRow(name, id, s)) return true;
    for (const Effect &e : c.effects) if (e.id == id) return effectKind(e.type).animated;
    return false;
}

namespace {
// Чем клип и реплика отличаются для ключей
Value baseOf(const Project &, const Clip &c, const std::string &n) { return isLook(n) ? cueValue(lookOf(c), n.substr(kLook.size())) : clipValue(c, n); }
Value baseOf(const Project &p, const Cue &c, const std::string &n) { return cueValue(styleOf(p, c), n); }
Value baseOf(const Project &, const Mask &c, const std::string &n) { return maskValue(lookOf(c), n); }
void setBase(const Project &, Mask &c, const std::string &n, const Value &v) { MaskLook l = lookOf(c); setMaskValue(l, n, v); setLook(c, l); }
void setBase(const Project &, Clip &c, const std::string &n, const Value &v) { if (!isLook(n)) return setClipValue(c, n, v); CueStyle s = lookOf(c); setCueValue(s, n.substr(kLook.size()), v); setLook(c, s); }
void setBase(const Project &p, Cue &c, const std::string &n, const Value &v) { CueStyle s = styleOf(p, c); if (cueValue(s, n) == v) return; setCueValue(s, n, v); c.style = toJson(s); }      // то же значение своего вида не заводит
Blend blendFor(const Clip &, const std::string &n) { return blendOf(n); }
Blend blendFor(const Cue &, const std::string &n) { return cueBlend(n); }
Blend blendFor(const Mask &, const std::string &n) { return n == "form" ? Blend::Step : Blend::Number; }
Limits limitsOf(const Mask &, const std::string &n) { return maskLimits(n); }
Limits limitsOf(const Clip &c, const std::string &n) { return isLook(n) ? cueLimits(n.substr(kLook.size())) : clipLimits(c, n); }
Limits limitsOf(const Cue &, const std::string &n) { return cueLimits(n); }
void fit(const Mask &c, const std::string &n, Value &v) { const Limits l = limitsOf(c, n); for (double &x : v.n) x = std::clamp(x, l.min, l.max); }
void fit(const Clip &c, const std::string &n, Value &v) { const Limits l = limitsOf(c, n); for (double &x : v.n) x = std::clamp(x, l.min, l.max); }
void fit(const Cue &c, const std::string &n, Value &v) {
    const Limits l = limitsOf(c, n);
    for (double &x : v.n) x = std::clamp(x, l.min, l.max);
    if (n == "place") { CueStyle s; setCueValue(s, n, v); v = cueValue(s, n); }        // у «вбок» и «от края» пределы разные
}
bool can(const Clip &c, const std::string &n) { return canKey(c, n); }
bool can(const Cue &, const std::string &n) { return canKeyCue(n); }
std::int64_t lastKey(const Grid &g, const Clip &c) { return std::max(c.start, g.snap(c.start + c.length) - g.time(1)); }
bool can(const Mask &c, const std::string &n) { if (n == "form") return formed(c); return !maskValue(lookOf(c), n).n.empty() && (n == "corners") == bool(lookOf(c).corners); }
std::vector<std::string> usual(const Clip &) { return {"place", "size", "turn", "opacity"}; }
std::vector<std::string> usual(const Cue &) { return {"place", "size", "turn", "opacity"}; }
std::vector<std::string> usual(const Mask &c) { if (lookOf(c).corners) return {"corners"}; return {"place", "size", "turn"}; }
std::int64_t lastKey(const Grid &, const Mask &c) { return c.end; }
std::int64_t lastKey(const Grid &, const Cue &c) { return c.end; }         // у реплики кадр конца входит

// Правка того, что за этим номером: клип, реплика или маска. f — ложь: ничего не менять
template <class F> bool with(Project &p, const Id &id, const F &f) {
    if (const auto was = p.get<Clip>(id)) { Clip c = *was; if (!f(c)) return false; p.put(std::move(c)); return true; }
    if (const auto was = p.get<Cue>(id)) { Cue c = *was; if (!f(c)) return false; p.put(std::move(c)); return true; }
    if (const auto was = p.get<Mask>(id)) { Mask c = *was; if (!f(c)) return false; p.put(std::move(c)); return true; }
    return false;
}

template <class T> Value now_(const Project &p, const T &c, const std::string &name, std::int64_t time) {
    const Row *r = c.keys.find(name);
    return r && !r->keys.empty() ? valueAt(*r, time - c.start) : baseOf(p, c, name);
}
template <class T> KeyMark mark_(const Project &p, const T &c, const std::string &name, std::int64_t time) {
    const Row *r = c.keys.find(name);
    if (!r || r->keys.empty()) return KeyMark::None;
    const Edit e = editAt(p, c, time);
    return e.inside && keyAt(*r, e.at, e.half) >= 0 ? KeyMark::Here : KeyMark::Elsewhere;
}
template <class T> bool here_(const Project &p, const T &c, std::int64_t time) {
    for (const std::string &n : c.keys.names()) if (mark_(p, c, n, time) == KeyMark::Here) return true;
    return false;
}
template <class T> std::vector<std::int64_t> frames_(const Project &p, const T &c) {
    const Grid g(p);
    std::vector<std::int64_t> r;
    for (const std::int64_t at : c.keys.frames()) if (const std::int64_t t = g.snap(c.start + at) - c.start; r.empty() || r.back() != t) r.push_back(t);
    return r;
}
template <class T> std::int64_t place_(const Project &p, const T &c, std::int64_t at) {
    const Grid g(p);
    return std::clamp(g.snap(c.start + at), c.start, lastKey(g, c)) - c.start;
}
}  // namespace

Value valueNow(const Clip &c, const std::string &name, std::int64_t time) { return now_({}, c, name, time); }
Value valueNow(const Project &p, const Cue &c, const std::string &name, std::int64_t time) { return now_(p, c, name, time); }
Value valueNow(const Project &p, const Mask &c, const std::string &name, std::int64_t time) { return now_(p, c, name, time); }
KeyMark keyMark(const Project &p, const Clip &c, const std::string &name, std::int64_t time) { return mark_(p, c, name, time); }
KeyMark keyMark(const Project &p, const Cue &c, const std::string &name, std::int64_t time) { return mark_(p, c, name, time); }
KeyMark keyMark(const Project &p, const Mask &c, const std::string &name, std::int64_t time) { return mark_(p, c, name, time); }
bool keyedHere(const Project &p, const Clip &c, std::int64_t time) { return here_(p, c, time); }
bool keyedHere(const Project &p, const Cue &c, std::int64_t time) { return here_(p, c, time); }
bool keyedHere(const Project &p, const Mask &c, std::int64_t time) { return here_(p, c, time); }
std::vector<std::int64_t> keyFrames(const Project &p, const Clip &c) { return frames_(p, c); }
std::vector<std::int64_t> keyFrames(const Project &p, const Cue &c) { return frames_(p, c); }
std::vector<std::int64_t> keyFrames(const Project &p, const Mask &c) { return frames_(p, c); }
std::int64_t keyPlace(const Project &p, const Clip &c, std::int64_t at) { return place_(p, c, at); }
std::int64_t keyPlace(const Project &p, const Cue &c, std::int64_t at) { return place_(p, c, at); }
std::int64_t keyPlace(const Project &p, const Mask &c, std::int64_t at) { return place_(p, c, at); }

bool toggleKey(Project &p, const Id &id, const std::string &name, std::int64_t time) {
    return with(p, id, [&](auto &c) {
        const Edit e = editAt(p, c, time);
        if (!can(c, name) || !e.inside) return false;
        Value base = baseOf(p, c, name);
        if (dropKey(c.keys, name, base, e)) { if (!c.keys.find(name)) setBase(p, c, name, base); }
        else putKey(c.keys, name, blendFor(c, name), base, e);
        return true;
    });
}

bool keyHere(Project &p, const Id &id, std::int64_t time) {
    return with(p, id, [&](auto &c) {
        const Edit e = editAt(p, c, time);
        std::vector<std::string> names = c.keys.names();
        if (names.empty()) names = usual(c);
        bool any = false;
        for (const std::string &n : names) any = putKey(c.keys, n, blendFor(c, n), baseOf(p, c, n), e) || any;
        return any;
    });
}

void dropKeysAt(Project &p, const Id &id, std::int64_t at, const std::string &only) {
    with(p, id, [&](auto &c) {
        bool any = false;
        for (const std::string &n : c.keys.names()) {
            if (!only.empty() && n != only) continue;
            Value base = baseOf(p, c, n);
            if (!dropKey(c.keys, n, base, {at, half(p)})) continue;
            any = true;
            if (!c.keys.find(n)) setBase(p, c, n, base);       // последний убран — его значение остаётся
        }
        return any;
    });
}

std::vector<KeyedSetting> keyedSettings(const Clip &c) {
    std::vector<KeyedSetting> r;
    const auto add = [&](const std::string &n) { if (const Row *k = c.keys.find(n); k && !k->keys.empty()) r.push_back({n, int(k->keys.size())}); };
    for (const char *n : kPlaces) add(n);
    for (const std::string &n : lookRows(c)) add(n);
    for (const Effect &e : c.effects) {
        if (e.type == EffectType::Key) add(effectRow(e.id, "color"));
        for (const EffectSetting &s : effectKind(e.type).settings) add(effectRow(e.id, s.name));
    }
    return r;
}

std::vector<KeyedSetting> keyedSettings(const Cue &c) {
    static const std::vector<std::string> order = [] {
        std::vector<std::string> r;
        CueStyle s;
        eachLeaf(s, [&](const CueLeaf &l) { if (l.name == "turn") r.push_back("place"); if (l.name != "place") r.push_back(l.name); });       // «Место» — первым в своём разделе
        return r;
    }();
    std::vector<KeyedSetting> r;
    if (!c.keys.empty()) for (const std::string &n : order) if (const Row *k = c.keys.find(n); k && !k->keys.empty()) r.push_back({n, int(k->keys.size())});
    return r;
}

std::vector<KeyedSetting> keyedSettings(const Mask &c) {
    std::vector<KeyedSetting> r;
    for (const char *n : {"place", "size", "turn", "corners", "form"}) if (const Row *k = c.keys.find(n); k && !k->keys.empty()) r.push_back({n, int(k->keys.size())});
    return r;
}

void shiftKeys(Project &p, const Id &id, std::int64_t from, std::int64_t to) { with(p, id, [&](auto &c) { moveKeys(c.keys, from, keyPlace(p, c, to), half(p)); return true; }); }

void placeKey(Project &p, const Id &id, const std::string &name, std::int64_t from, std::int64_t to, const Value &v) {
    with(p, id, [&](auto &c) {
        const Row *r = c.keys.find(name);
        const int i = r ? keyAt(*r, from, half(p)) : -1;
        if (i < 0) return false;
        Row row = *r;
        AnimKey k = row.keys[std::size_t(i)];
        row.keys.erase(row.keys.begin() + i);
        k.at = keyPlace(p, c, to);
        k.value = v;
        fit(c, name, k.value);
        if (const int j = keyAt(row, k.at, half(p)); j >= 0) row.keys.erase(row.keys.begin() + j);
        row.keys.insert(std::upper_bound(row.keys.begin(), row.keys.end(), k.at, [](std::int64_t t, const AnimKey &x) { return t < x.at; }), k);
        c.keys.set(name, std::move(row));
        return true;
    });
}

void dropAllKeys(Project &p, const Id &id, std::int64_t time) {
    if (p.get<Mask>(id)) return dropMaskKeys(p, id, time);
    with(p, id, [&](auto &c) {
        const std::vector<std::string> names = c.keys.names();
        if (names.empty()) return false;
        std::vector<std::pair<std::string, Value>> seen;
        for (const std::string &n : names) seen.push_back({n, now_(p, c, n, std::clamp(time, c.start, lastKey(Grid(p), c)))});
        for (const auto &[n, v] : seen) { c.keys.set(n, {}); setBase(p, c, n, v); }
        return true;
    });
}

namespace {
CurveStrip strip_(const Keys &all, const Limits &limits, const std::string &name, std::optional<std::pair<double, double>> range) {
    CurveStrip r;
    const Row *row = all.find(name);
    if (!row || row->keys.empty()) return r;
    const auto &keys = row->keys;
    std::size_t count = row->blend == Blend::Number ? keys.front().value.n.size() : 0;
    if (count > 2) count = 0;                      // перспектива и сетка: десятки чисел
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
        const double by = limits.max - limits.min < 1e6 ? (limits.max - limits.min) / 20 : 1;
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
}  // namespace
CurveStrip curveStrip(const Clip &c, const std::string &name, std::optional<std::pair<double, double>> range) { return strip_(c.keys, limitsOf(c, name), name, range); }
CurveStrip curveStrip(const Cue &c, const std::string &name, std::optional<std::pair<double, double>> range) { return strip_(c.keys, cueLimits(name), name, range); }
CurveStrip curveStrip(const Mask &c, const std::string &name, std::optional<std::pair<double, double>> range) { return strip_(c.keys, maskLimits(name), name, range); }

namespace {
EaseNow ease_(const Project &p, const Keys &keys, std::int64_t at, const std::string &name) {
    EaseNow r;
    bool first = true;
    for (const std::string &n : keys.names()) {
        if (!name.empty() && n != name) continue;
        const Row &row = *keys.find(n);
        const int i = keyAt(row, at, half(p));
        if (i < 0) continue;
        const AnimKey &k = row.keys[std::size_t(i)];
        if (first) r = {k.ease, k.curve};
        else if (r.ease && (*r.ease != k.ease || (k.ease == Ease::Custom && r.curve != k.curve))) r.ease.reset();
        first = false;
    }
    return r;
}

}  // namespace
EaseNow easeAt(const Project &p, const Clip &c, std::int64_t at, const std::string &name) { return ease_(p, c.keys, at, name); }
EaseNow easeAt(const Project &p, const Cue &c, std::int64_t at, const std::string &name) { return ease_(p, c.keys, at, name); }
EaseNow easeAt(const Project &p, const Mask &c, std::int64_t at, const std::string &name) { return ease_(p, c.keys, at, name); }

void setEase(Project &p, const Id &id, std::int64_t at, Ease e, const Curve &curve, bool every, const std::string &name) {
    with(p, id, [&](auto &c) {
        for (const std::string &n : c.keys.names()) {
            if (!name.empty() && n != name) continue;
            Row row = *c.keys.find(n);
            const int i = keyAt(row, at, half(p));
            if (i < 0) continue;
            for (std::size_t k = 0; k < row.keys.size(); ++k) if (every || int(k) == i) { row.keys[k].ease = e; row.keys[k].curve = curve; }
            c.keys.set(n, std::move(row));
        }
        return true;
    });
}

}  // namespace core
