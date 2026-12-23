#include "effect.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>

namespace core {

const EffectKind &effectKind(EffectType t) {
    static const EffectKind all[kEffectTypes] = {
        {"color", {{"brightness", 0, -100, 100}, {"contrast", 0, -100, 100}, {"saturation", 0, -100, 100}, {"warmth", 0, -100, 100}, {"shadows", 0, -100, 100}, {"highlights", 0, -100, 100}}},
        {"cube", {{"amount", 100, 0, 100}}},
        {"sharpen", {{"amount", 30, 0, 200}}},
        {"blur", {{"amount", 12, 0, 300}}},
        {"grain", {{"amount", 25, 0, 100}, {"size", 1.5, .5, 10}}},
        {"edges", {{"amount", 40, 0, 100}, {"size", 60, 0, 100}, {"soft", 50, 0, 100}}},
        {"key", {{"reach", 40, 0, 100}, {"soft", 10, 0, 100}, {"spill", 50, 0, 100}}},
        {"mirror", {{"down", 0, 0, 1}}, false}};
    return all[std::clamp(int(t), 0, kEffectTypes - 1)];
}

Effect usualEffect(EffectType t) {
    Effect e;
    e.type = t;
    const auto &s = effectKind(t).settings;
    for (std::size_t i = 0; i < s.size(); ++i) e.v[i] = s[i].usual;
    return e;
}

std::string effectRow(int id, const char *setting) { return "fx" + std::to_string(id) + "." + setting; }
bool splitRow(const std::string &row, int &id, std::string &setting) {
    if (row.rfind("fx", 0) != 0) return false;
    const char *end = row.data() + row.size();
    const auto r = std::from_chars(row.data() + 2, end, id);
    if (r.ec != std::errc() || r.ptr == end || *r.ptr != '.') return false;
    setting.assign(r.ptr + 1, end);
    return true;
}

// [{"id":3,"type":"blur","amount":12}, …]
Json effectsJson(const std::vector<Effect> &all) {
    if (all.empty()) return {};
    Json::Array list;
    for (const Effect &e : all) {
        Json j{Json::Object()};
        const EffectKind &k = effectKind(e.type);
        j.set("id", e.id);
        j.set("type", std::string(k.name));
        if (!e.on) j.set("on", false);
        if (e.seed) j.set("seed", std::int64_t(e.seed));
        if (!e.file.empty()) j.set("file", e.file);
        for (std::size_t i = 0; i < k.settings.size(); ++i) j.set(k.settings[i].name, e.v[i]);
        if (e.type == EffectType::Key) { Json::Array c; for (double x : e.color) c.push_back(Json(x)); j.set("color", Json(std::move(c))); }
        list.push_back(std::move(j));
    }
    return Json(std::move(list));
}

std::vector<Effect> parseEffects(const Json &j) {
    std::vector<Effect> r;
    for (const Json &x : j.array()) {
        const std::string name = x["type"].toString();
        int type = 0;
        while (type < kEffectTypes && name != effectKind(EffectType(type)).name) ++type;
        const std::int64_t id = x["id"].toInt();
        if (type == kEffectTypes || id <= 0 || id > INT32_MAX || r.size() == kMostEffects) continue;
        if (std::any_of(r.begin(), r.end(), [&](const Effect &e) { return e.id == id; })) continue;
        Effect e = usualEffect(EffectType(type));
        e.id = int(id);
        e.on = x["on"].toBool(true);
        e.seed = std::uint32_t(x["seed"].toInt());
        e.file = x["file"].toString();
        const auto &s = effectKind(e.type).settings;
        for (std::size_t i = 0; i < s.size(); ++i) e.v[i] = std::clamp(x[s[i].name].toDouble(s[i].usual), s[i].min, s[i].max);
        if (const auto &c = x["color"].array(); c.size() == 3) for (std::size_t i = 0; i < 3; ++i) e.color[i] = std::clamp(c[i].toDouble(), 0., 255.);
        r.push_back(std::move(e));
    }
    return r;
}

namespace {
bool number(std::string_view &s, double &v) {
    while (!s.empty() && (s[0] == ' ' || s[0] == '\t')) s.remove_prefix(1);
    if (!s.empty() && s[0] == '+') s.remove_prefix(1);
    const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
    if (r.ec != std::errc() || !std::isfinite(v)) return false;
    s.remove_prefix(std::size_t(r.ptr - s.data()));
    return s.empty() || s[0] == ' ' || s[0] == '\t';
}
bool blank(std::string_view s) { return s.find_first_not_of(" \t") == s.npos; }
}  // namespace

bool parseCube(std::string_view t, Cube &out) {
    Cube c;
    if (t.substr(0, 3) == "\xEF\xBB\xBF") t.remove_prefix(3);
    std::array<float, 3> lo1{0, 0, 0}, hi1{1, 1, 1};
    bool ranged = false;
    while (!t.empty()) {
        const std::size_t n = std::min(t.find_first_of("\r\n"), t.size());
        std::string_view s = t.substr(0, n);
        t.remove_prefix(std::min(n + 1, t.size()));
        while (!s.empty() && (s[0] == ' ' || s[0] == '\t')) s.remove_prefix(1);
        if (s.empty() || s[0] == '#') continue;
        if ((s[0] >= '0' && s[0] <= '9') || s[0] == '-' || s[0] == '+' || s[0] == '.') {
            double v[3];
            for (double &x : v) if (!number(s, x)) return false;
            if (!blank(s)) return false;
            c.points.push_back({float(v[0]), float(v[1]), float(v[2]), 0});
            if (c.points.size() > 65536u + 65 * 65 * 65) return false;
            continue;
        }
        const std::size_t w = std::min(s.find_first_of(" \t"), s.size());
        const std::string_view word = s.substr(0, w);
        s.remove_prefix(w);
        double v[3]{};
        if (word == "LUT_1D_SIZE" || word == "LUT_3D_SIZE") {
            const bool cube = word[4] == '3';
            if (!number(s, v[0]) || !blank(s) || v[0] != std::floor(v[0]) || v[0] < 2 || v[0] > (cube ? 65 : 65536)) return false;
            (cube ? c.side : c.line) = int(v[0]);
        } else if (word == "DOMAIN_MIN" || word == "DOMAIN_MAX") {
            for (double &x : v) if (!number(s, x)) return false;
            for (std::size_t i = 0; i < 3; ++i) (word[8] == 'I' ? c.min : c.max)[i] = float(v[i]);
        } else if (word == "LUT_3D_INPUT_RANGE" || word == "LUT_1D_INPUT_RANGE") {   // так пишет DaVinci
            if (!number(s, v[0]) || !number(s, v[1])) return false;
            const bool cube = word[4] == '3';
            ranged |= !cube;
            for (std::size_t i = 0; i < 3; ++i) { (cube ? c.min : lo1)[i] = float(v[0]); (cube ? c.max : hi1)[i] = float(v[1]); }
        }   // TITLE и незнакомое — мимо
    }
    if (!c.line && !c.side) return false;
    if (c.points.size() != std::size_t(c.line) + std::size_t(c.side) * std::size_t(c.side) * std::size_t(c.side)) return false;
    if (c.line && c.side) {                                // две таблицы подряд: 1D готовит вход для 3D, её диапазон 0…1
        for (std::size_t i = 0; i < 3; ++i) if (c.min[i] != 0 || c.max[i] != 1 || lo1[i] != 0 || hi1[i] != 1) return false;
    } else if (ranged) { c.min = lo1; c.max = hi1; }
    for (std::size_t i = 0; i < 3; ++i) if (!(c.max[i] > c.min[i])) return false;
    out = std::move(c);
    return true;
}

}  // namespace core
