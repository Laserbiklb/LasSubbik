#include "presets.h"
#include "cuestyle.h"
#include "effect.h"
#include "files.h"
#include "level.h"
#include "sequence.h"

namespace core {
namespace {
using Names = std::vector<const char *>;
const Names &namesOf(PresetKind k) {
    static const Names sound{"volume", "sounds", "fadeIn", "fadeOut", "fadeInShape", "fadeOutShape", "channels", "place", "voice"},
        video{"size", "turn", "x", "y", "opacity", "left", "right", "top", "bottom", "effects"},
        picture{"size", "turn", "x", "y", "opacity", "left", "right", "top", "bottom", "effects", "look"}, track{"volume", "sounds", "place", "voice"}, text{"style"};
    return k == PresetKind::Sound ? sound : k == PresetKind::Video ? video : k == PresetKind::Picture ? picture : k == PresetKind::Track ? track : text;
}
ObjectPtr objectOf(const Project &p, const Id &id) {
    if (const auto c = p.get<Clip>(id)) return c;
    if (const auto c = p.get<Cue>(id)) return c;
    return p.get<Track>(id);
}
}  // namespace

std::optional<PresetKind> presetKind(const Project &p, const Id &id) {
    if (p.get<Cue>(id)) return PresetKind::Text;
    if (const auto t = p.get<Track>(id)) return t->type == int(TrackType::Audio) ? std::optional(PresetKind::Track) : std::nullopt;
    const auto c = p.get<Clip>(id);
    const auto t = c ? p.get<Track>(c->track) : nullptr;
    if (!t) return {};
    return t->type == int(TrackType::Audio) ? PresetKind::Sound : t->type == int(TrackType::Image) ? PresetKind::Picture : PresetKind::Video;
}

Json presetOf(const Project &p, const Id &id) {
    const auto kind = presetKind(p, id);
    if (!kind) return {};
    Json r{Json::Object()};
    if (*kind == PresetKind::Text) { r.set("style", toJson(styleOf(p, *p.get<Cue>(id)))); return r; }      // вид целиком, а не только своё
    const Json all = objectOf(p, id)->json();
    for (const char *n : namesOf(*kind)) r.set(n, all[n]);
    return r;
}

bool usePreset(Project &p, const std::vector<Id> &ids, PresetKind kind, const Json &preset) {
    if (!preset.isObject()) return false;
    bool any = false;
    for (const Id &id : ids) {
        if (presetKind(p, id) != kind) continue;
        const auto was = objectOf(p, id);
        const auto lane = kind == PresetKind::Track ? p.get<Track>(id) : p.get<Track>(kind == PresetKind::Text ? p.get<Cue>(id)->track : p.get<Clip>(id)->track);
        if (!lane || lane->locked) continue;
        Json j = was->json();
        for (const char *n : namesOf(kind)) j.set(n, preset[n]);
        if (kind == PresetKind::Sound) { j.set("fitted", 0.); j.set("fit", Json()); }      // громкость теперь из пресета, а не подобрана при добавлении
        ObjectPtr now = readObject(was->kind(), j);
        if (!now) continue;
        if (const auto *c = now->kind() == Kind::Clip ? static_cast<const Clip *>(now.get()) : nullptr; c && !c->effects.empty()) {
            // Цветовой фильтр — файл своего проекта: в другом его может не быть
            Clip n = *c;
            std::erase_if(n.effects, [&](const Effect &e) { return e.type == EffectType::Cube && !p.get<Media>(Id::parse(e.file)); });
            now = std::make_shared<const Clip>(std::move(n));
        }
        // Точки прежних настроек вели бы новые: чужой эффект по чужим числам, место — мимо вставленного
        if (kind == PresetKind::Video || kind == PresetKind::Picture) { Clip n = static_cast<const Clip &>(*now); n.keys = {}; now = std::make_shared<const Clip>(std::move(n)); }
        if (kind == PresetKind::Text) { Cue n = static_cast<const Cue &>(*now); n.keys = {}; now = std::make_shared<const Cue>(std::move(n)); }
        if (now->json().dump() == was->json().dump()) continue;
        if (now->kind() == Kind::Clip) {                   // нарастание и затухание не длиннее самого куска
            Clip n = static_cast<const Clip &>(*now);
            fitFades(n);
            now = std::make_shared<const Clip>(std::move(n));
        }
        p.putObject(now);
        any = true;
    }
    return any;
}

}  // namespace core
