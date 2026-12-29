#pragma once
// Пресеты: настройки одного куска или звуковой дорожки переносятся на другие. Время, файл и точки движения не переносятся.
#include "project.h"
#include <optional>
#include <vector>

namespace core {

enum class PresetKind { Sound, Text, Picture, Video, Track };       // звуковой клип, реплика, картинка, видео, звуковая дорожка
std::optional<PresetKind> presetKind(const Project &p, const Id &id);       // пусто — у этого настроек для пресета нет
Json presetOf(const Project &p, const Id &id);                      // его настройки
// Поставить: каждому того же вида и не на запертой дорожке. Ложь — ничего не изменилось
bool usePreset(Project &p, const std::vector<Id> &ids, PresetKind kind, const Json &preset);

}  // namespace core
