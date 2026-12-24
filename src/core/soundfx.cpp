#include "soundfx.h"
#include "project.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace core {

const SoundFxKind &soundFxKind(SoundFx t) {
    static const SoundFxKind all[kSoundFx] = {
        {"equalizer", {{"cut", 0, 0, 1}, {"cutHz", 80, 20, 500}, {"lowHz", 120, 30, 500}, {"low", 0, -24, 24}, {"mid1Hz", 500, 100, 8000}, {"mid1", 0, -24, 24}, {"mid1Wide", 1, .1, 4},
                       {"mid2Hz", 3000, 500, 16000}, {"mid2", 0, -24, 24}, {"mid2Wide", 1, .1, 4}, {"highHz", 8000, 2000, 20000}, {"high", 0, -24, 24}}},
        {"compressor", {{"threshold", -18, -60, 0}, {"ratio", 3, 1, 20}, {"attack", 10, .1, 200}, {"release", 120, 10, 2000}, {"lift", 0, 0, 24}, {"knee", 3, 0, 12}}},
        {"denoise", {{"strength", 70, 0, 100}, {"smooth", 30, 0, 100}}},
        {"deess", {{"hz", 6500, 3000, 12000}, {"threshold", -24, -60, 0}, {"depth", 8, 0, 24}}},
        {"gain", {{"gain", 0, -24, 24}}},
        {"limiter", {{"ceiling", -1, -12, 0}, {"release", 50, 1, 500}}}};
    return all[std::clamp(int(t), 0, kSoundFx - 1)];
}

bool SoundEffect::operator==(const SoundEffect &o) const {
    return id == o.id && type == o.type && on == o.on && fitted == o.fitted && v == o.v && (noise == o.noise || (noise && o.noise && *noise == *o.noise));
}

SoundEffect usualSound(SoundFx t) {
    SoundEffect e;
    e.type = t;
    const auto &s = soundFxKind(t).settings;
    for (std::size_t i = 0; i < s.size(); ++i) e.v[i] = s[i].usual;
    return e;
}

namespace {
int freeId(const SoundChain &c) { int n = 0; for (const SoundEffect &e : c) n = std::max(n, e.id); return n + 1; }
auto find(SoundChain &c, int id) { return std::find_if(c.begin(), c.end(), [&](const SoundEffect &e) { return e.id == id; }); }
}  // namespace

int addSound(SoundChain &c, SoundFx t) { SoundEffect e = usualSound(t); e.id = freeId(c); c.push_back(e); return e.id; }
int copySound(SoundChain &c, int id) {
    const auto i = find(c, id);
    if (i == c.end()) return 0;
    SoundEffect e = *i;
    e.id = freeId(c);
    e.fitted = false;
    c.insert(i + 1, e);
    return e.id;
}
bool moveSound(SoundChain &c, int id, int to) {
    const auto i = find(c, id);
    if (i == c.end()) return false;
    const SoundEffect e = *i;
    const auto at = i - c.begin();
    to = std::clamp(to, 0, int(c.size()) - 1);
    if (at == to) return false;
    c.erase(i);
    c.insert(c.begin() + to, e);
    return true;
}
void dropSound(SoundChain &c, int id) { std::erase_if(c, [&](const SoundEffect &e) { return e.id == id; }); }
SoundEffect *soundOf(SoundChain &c, int id) { const auto i = find(c, id); return i == c.end() ? nullptr : &*i; }
void setSound(SoundEffect &e, int setting, double value) {
    const auto &s = soundFxKind(e.type).settings;
    if (setting < 0 || setting >= int(s.size()) || !std::isfinite(value)) return;
    e.v[std::size_t(setting)] = std::clamp(value, s[std::size_t(setting)].min, s[std::size_t(setting)].max);
    e.fitted = false;
}

bool useSet(SoundEffect &e, SoundSet set) {
    SoundEffect n = usualSound(e.type);
    auto &v = n.v;
    if (set == SoundSet::Voice) {
        if (e.type == SoundFx::Equalizer) { v[fx::CutOn] = 1; v[fx::Mid2Db] = 3; }
        else if (e.type == SoundFx::Compressor) v = {-20, 3, 5, 100, 3, 3};
        else if (e.type == SoundFx::Deess) v = {6500, -28, 6};
        else return false;
    } else if (set == SoundSet::Quiet) {
        if (e.type == SoundFx::Gain) v[0] = -10;
        else if (e.type == SoundFx::Equalizer) { v[fx::Mid1Hz] = 2000; v[fx::Mid1Db] = -4; v[fx::Mid1Wide] = 2; }
        else return false;
    }
    e.v = v;                                   // запомненный шум — не число набора, он остаётся
    e.fitted = false;
    return true;
}
std::optional<SoundSet> setOf(const SoundEffect &e) {
    for (const SoundSet s : {SoundSet::Usual, SoundSet::Voice, SoundSet::Quiet}) { SoundEffect n = e; if (useSet(n, s) && n.v == e.v) return s; }
    return {};
}

namespace {
constexpr char kLetters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
std::string noiseText(const NoiseProfile &n) {
    std::string raw;
    for (const auto &side : n) raw.append(reinterpret_cast<const char *>(side.data()), side.size() * sizeof(float));
    std::string r;
    for (std::size_t i = 0; i < raw.size(); i += 3) {
        std::uint32_t x = 0;
        for (std::size_t k = 0; k < 3; ++k) x = x << 8 | (i + k < raw.size() ? std::uint8_t(raw[i + k]) : 0u);
        for (std::size_t k = 0; k < 4; ++k) r += i + k > raw.size() ? '=' : kLetters[x >> (18 - 6 * k) & 63];
    }
    return r;
}
std::shared_ptr<const NoiseProfile> parseNoise(const std::string &t) {
    std::string raw;
    std::uint32_t x = 0;
    int bits = 0;
    for (const char c : t) {
        if (c == '=') break;
        const char *at = c ? std::strchr(kLetters, c) : nullptr;
        if (!at) return nullptr;
        x = x << 6 | std::uint32_t(at - kLetters);
        if ((bits += 6) >= 8) { bits -= 8; raw += char(x >> bits & 255); }
    }
    constexpr std::size_t side = kNoiseBands * sizeof(float);
    if (raw.size() != side * 2) return nullptr;
    auto n = std::make_shared<NoiseProfile>();
    for (std::size_t c = 0; c < 2; ++c) {
        (*n)[c].resize(kNoiseBands);
        std::memcpy((*n)[c].data(), raw.data() + side * c, side);
        for (const float v : (*n)[c]) if (!std::isfinite(v) || v < 0) return nullptr;
    }
    return n;
}
}  // namespace

Json chainJson(const SoundChain &c) {
    Json::Array list;
    for (const SoundEffect &e : c) {
        Json j{Json::Object()};
        const SoundFxKind &k = soundFxKind(e.type);
        j.set("id", e.id);
        j.set("type", std::string(k.name));
        if (!e.on) j.set("on", false);
        if (e.fitted) j.set("fitted", true);
        for (std::size_t i = 0; i < k.settings.size(); ++i) j.set(k.settings[i].name, e.v[i]);
        if (e.noise) j.set("noise", noiseText(*e.noise));
        list.push_back(std::move(j));
    }
    return Json(std::move(list));
}
SoundChain parseChain(const Json &j) {
    SoundChain r;
    for (const Json &x : j.array()) {
        const std::string name = x["type"].toString();
        int type = 0;
        while (type < kSoundFx && name != soundFxKind(SoundFx(type)).name) ++type;
        const std::int64_t id = x["id"].toInt();
        if (type == kSoundFx || id <= 0 || id >= INT32_MAX || std::any_of(r.begin(), r.end(), [&](const SoundEffect &e) { return e.id == id; })) continue;
        SoundEffect e = usualSound(SoundFx(type));
        e.id = int(id);
        e.on = x["on"].toBool(true);
        const auto &s = soundFxKind(e.type).settings;
        for (std::size_t i = 0; i < s.size(); ++i) setSound(e, int(i), x[s[i].name].toDouble(s[i].usual));
        e.fitted = x["fitted"].toBool();
        if (e.type == SoundFx::Denoise) e.noise = parseNoise(x["noise"].toString());
        r.push_back(std::move(e));
    }
    return r;
}

SoundChain chainOf(const Project &p, const Id &owner) {
    if (const auto c = p.get<Clip>(owner)) return c->sounds;
    if (const auto t = p.get<Track>(owner)) return t->sounds;
    return owner == ProjectSettings::kId ? p.settings()->sounds : SoundChain();
}
Project withChain(Project p, const Id &owner, SoundChain c) {
    if (const auto o = p.get<Clip>(owner)) { Clip n = *o; n.sounds = std::move(c); p.put(std::move(n)); }
    else if (const auto o2 = p.get<Track>(owner)) { Track n = *o2; n.sounds = std::move(c); p.put(std::move(n)); }
    else if (owner == ProjectSettings::kId) { ProjectSettings n = *p.settings(); n.sounds = std::move(c); p.put(std::move(n)); }
    return p;
}

}  // namespace core
