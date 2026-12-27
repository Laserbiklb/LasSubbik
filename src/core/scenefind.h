#pragma once
// «Подогнать под сцену»: где искать голос героя и какие проекты слушать, чтобы сравнить его с озвучкой.
#include "project.h"
#include "soundpick.h"

namespace core {

inline constexpr std::int64_t kSceneView = 8 * kFlicks, kSceneLeast = kFlicks / 2, kSceneUsual = 3 * kFlicks;      // что видно в окне; короче не бывает; сначала
struct SceneSource {
    Id clip;                                   // звук видео
    std::string name;                          // имя файла
    std::int64_t from = 0, to = 0;             // что видно, время таймлайна
};
// Звук видео под этим местом, а нет — ближайший; озвучка, которую подгоняют, не считается. Пусто — такого нет
std::optional<SceneSource> sceneAt(const Project &p, const std::vector<Id> &own, std::int64_t at);
std::optional<SceneSource> sceneOf(const Project &p, const SceneSound &s);         // выбранный прежде кусок, если он ещё на месте
Project hearScene(const Project &p, const Id &clip);       // один этот клип: запись как есть, со своей громкостью
Project hearOwn(const Project &p, const Id &clip);         // один этот клип: с голосом и эффектами, но без места
// Послушать только эти клипы, картинка остаётся: остальной звук молчит
Project hearOnly(const Project &p, const std::vector<Id> &clips);

}  // namespace core
