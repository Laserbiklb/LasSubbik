#include "soundfx.h"
#include "base64.h"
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
        {"limiter", {{"ceiling", -1, -12, 0}, {"release", 50, 1, 500}}},
        {"balance", {{"balance", 0, -100, 100}}},       // −100 — слева, +100 — справа
        {"vst3", {}}};
    return all[std::clamp(int(t), 0, kSoundFx - 1)];
}

bool SoundEffect::operator==(const SoundEffect &o) const {
    return id == o.id && type == o.type && on == o.on && fitted == o.fitted && v == o.v && (noise == o.noise || (noise && o.noise && *noise == *o.noise)) &&
           (plugin == o.plugin || (plugin && o.plugin && *plugin == *o.plugin));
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
int addPlugin(SoundChain &c, PluginUse p) {
    const int id = addSound(c, SoundFx::Plugin);
    c.back().plugin = std::make_shared<const PluginUse>(std::move(p));
    return id;
}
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
    if (e.type == SoundFx::Plugin) return false;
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
std::string noiseText(const NoiseProfile &n) {
    std::string raw;
    for (const auto &side : n) raw.append(reinterpret_cast<const char *>(side.data()), side.size() * sizeof(float));
    return toText64(raw);
}
std::shared_ptr<const NoiseProfile> parseNoise(const std::string &t) {
    const std::string raw = fromText64(t).value_or(std::string());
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
        if (e.plugin) {
            const PluginUse &p = *e.plugin;
            j.set("cid", p.cid);
            j.set("path", p.path);
            j.set("name", p.name);
            j.set("vendor", p.vendor);
            if (!p.state.empty()) j.set("state", toText64(p.state));
            if (!p.view.empty()) j.set("view", toText64(p.view));
        }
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
        if (e.type == SoundFx::Plugin) {
            PluginUse p{x["cid"].toString(), x["path"].toString(), x["name"].toString(), x["vendor"].toString(), {}, {}};
            if (p.cid.empty()) continue;
            p.state = fromText64(x["state"].toString()).value_or(std::string());
            p.view = fromText64(x["view"].toString()).value_or(std::string());
            e.plugin = std::make_shared<const PluginUse>(std::move(p));
        }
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
Project withPlugin(Project p, const Id &owner, int id, std::shared_ptr<const PluginUse> use) {
    SoundChain c = chainOf(p, owner);
    SoundEffect *e = soundOf(c, id);
    if (!e || e->type != SoundFx::Plugin || !use || use->cid != e->plugin->cid) return p;
    e->plugin = std::move(use);
    return withChain(std::move(p), owner, std::move(c));
}

void balanceToClips(Project &p) {
    std::vector<Track> tracks;
    p.each<Track>([&](const Track &t) { if (t.balance) tracks.push_back(t); });
    for (Track &t : tracks) {
        std::vector<Clip> clips;
        p.each<Clip>([&](const Clip &c) { if (c.track == t.id && std::none_of(c.sounds.begin(), c.sounds.end(), [](const SoundEffect &e) { return e.type == SoundFx::Balance; })) clips.push_back(c); });
        for (Clip &c : clips) { const int id = addSound(c.sounds, SoundFx::Balance); soundOf(c.sounds, id)->v[0] = std::clamp(t.balance, -100, 100); p.put(std::move(c)); }
        t.balance = 0;
        p.put(std::move(t));
    }
}

}  // namespace core
