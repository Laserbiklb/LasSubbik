#pragma once
// Вкладка «Звук»: что выбрано и правки громкости, каналов, входа и выхода у клипов, приглушения у дорожек.
#include "arrange.h"
#include "duck.h"
#include "level.h"
#include <functional>

namespace core {

struct SoundPick {
    enum What { None, Clips, Track, Output } what = None;
    std::vector<Id> clips;                         // звуковые клипы; первый — тот, по которому щёлкнули
    Id track;
    bool operator==(const SoundPick &) const = default;
};
// Звуковые клипы среди выделенного; у видео — его сцеплённый звук. Выделенные лишь потому, что сцеплены или соединены
// с тем, по которому щёлкнули, несколькими не считаются
std::vector<Id> soundsOf(const Project &p, const Picked &picked, const Id &clicked);
bool hasSounds(const Project &p);                  // есть хоть один звуковой клип
std::vector<Id> soundsOn(const Project &p, const Id &track);       // клипы дорожки по порядку
std::shared_ptr<const Track> mainSound(const Project &p);          // основная звуковая; пусто — звуковых нет

// Всем сразу. Запертые дорожки пропускаются; ложь — ничего не изменилось
bool changeClips(Project &p, const std::vector<Id> &clips, const std::function<void(Clip &)> &f);
void setFadeLength(Clip &c, bool out, std::int64_t length);        // не больше, чем помещается рядом с другим
// «Только эта»: щелчок — отметить или снять; only — одна она; clear — снять все
void setSolo(Project &p, const Id &track, bool only, bool clear);
// «Тише под речь» одной кнопкой: под первую дорожку, под которую можно; ложь — такой нет
bool duckUnderFirst(Project &p, const Id &track);

}  // namespace core
