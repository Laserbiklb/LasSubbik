#include "letterlook.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace core {
namespace {
// Имена — как в записи стиля
constexpr std::array kOwn{"gradient", "outline", "second", "rings", "kept", "shadow", "shadowShift", "shadowBlur", "shadowAngle", "shadowSpread", "shadowColor",
    "glow", "glowPower", "glowWidth", "glowSpread", "glowColor", "innerGlow", "innerGlowPower", "innerGlowWidth", "innerGlowChoke", "innerGlowCenter", "innerGlowColor",
    "innerShadow", "innerShadowShift", "innerShadowBlur", "innerShadowChoke", "innerShadowOwn", "innerShadowAngle", "innerShadowColor",
    "bevel", "bevelSize", "bevelDepth", "bevelSoft", "bevelHigh", "bevelDown", "bevelLight", "bevelDark", "volume", "volumeDepth", "volumeColor", "light"};
bool has(const Json &j, std::string_view n) { return std::any_of(j.object().begin(), j.object().end(), [&](const auto &x) { return x.first == n; }); }
Json patchOf(const WordLook &k) { Json j; return !k.style.empty() && Json::parse(k.style, j) && j.isObject() ? j : Json(); }
}  // namespace

CueStyle letterStyle(const CueStyle &line, const WordLook &k) {
    CueStyle s = line;
    if (const Json own = patchOf(k); own.isObject()) {
        Json j = toJson(line);
        for (const char *n : kOwn) if (has(own, n)) j.set(n, own[n]);
        s = styleFrom(j);
        s.corners = line.corners;
        s.mesh = line.mesh;
    }
    if (!k.color.empty()) { s.color = k.color; if (!ownGradient(k)) s.gradient.on = false; }
    if (!k.face.empty()) s.face = k.face;
    if (k.size) s.size = line.size * k.size / 100;
    s.bold = k.bold || (line.bold && !k.thin);
    s.italic = k.italic || (line.italic && !k.upright);
    return s;
}

bool ownGradient(const WordLook &k) { const Json own = patchOf(k); return own.isObject() && own["gradient"]["on"].toBool(); }

void setLetterStyle(WordLook &k, const CueStyle &line, const CueStyle &to) {
    const CueStyle now = letterStyle(line, k);
    if (to.color != now.color) k.color = to.color == line.color && !line.gradient.on ? std::string() : to.color;
    if (to.face != now.face) k.face = to.face == line.face ? std::string() : to.face;
    if (std::abs(to.size - now.size) > 1e-6 && line.size > 0) { k.size = std::clamp(int(std::lround(to.size / line.size * 100)), 1, 1000); if (k.size == 100) k.size = 0; }
    if (to.bold != now.bold) { k.bold = to.bold && !line.bold; k.thin = !to.bold && line.bold; }
    if (to.italic != now.italic) { k.italic = to.italic && !line.italic; k.upright = !to.italic && line.italic; }
    // Отличия от строки, а не от прежнего: вернули как было — своего больше нет
    const Json base = toJson(line), next = toJson(to), before = toJson(now);
    Json own = patchOf(k);
    if (!own.isObject()) own = Json(Json::Object{});
    bool any = false;
    for (const char *n : kOwn) {
        if (next[n].dump() == before[n].dump()) continue;
        any = true;
        if (std::string_view(n) == "gradient" && !to.gradient.on && !line.gradient.on && to.gradient.dots.empty()) { own.set(n, Json()); continue; }
        own.set(n, next[n]);                       // нет такого поля — исходное значение
    }
    if (!any) return;
    Json::Object left;
    for (const char *n : kOwn) if (has(own, n) && own[n].dump() != base[n].dump()) left.emplace_back(n, own[n]);
    k.style = left.empty() ? std::string() : Json(std::move(left)).dump();
}

RichText richOf(const Cue &c) { return {c.text, wordsFrom(c.words, c.text.size())}; }

bool relook(Project &p, const Id &cue, std::size_t from, std::size_t to, const std::function<void(WordLook &)> &f) {
    const auto was = p.get<Cue>(cue);
    if (!was || from >= to || from >= was->text.size()) return false;
    const RichText t = richOf(*was);
    RichText r;
    std::vector<std::size_t> cuts{0, t.text.size(), std::min(from, t.text.size()), std::min(to, t.text.size())};
    for (const WordSpan &w : t.words) { cuts.push_back(w.from); cuts.push_back(w.to); }
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
    for (std::size_t i = 0; i + 1 < cuts.size(); ++i) {
        WordLook k = t.at(cuts[i]);
        if (cuts[i] >= from && cuts[i] < to) f(k);
        r.add(std::string_view(t.text).substr(cuts[i], cuts[i + 1] - cuts[i]), k);
    }
    const Json words = r.words.empty() ? Json() : toJson(r.words);
    if (words.dump() == was->words.dump()) return false;
    Cue c = *was;
    c.words = words;
    p.put(std::move(c));
    return true;
}

bool restyleLetters(Project &p, const Id &cue, std::size_t from, std::size_t to, const CueStyle &line, const Restyle &f) {
    return relook(p, cue, from, to, [&](WordLook &k) { CueStyle s = letterStyle(line, k); f(s); setLetterStyle(k, line, s); });
}
void plainLetters(Project &p, const Id &cue, std::size_t from, std::size_t to) { relook(p, cue, from, to, [](WordLook &k) { k = {}; }); }

}  // namespace core
