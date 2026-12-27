#pragma once
// Вкладка «Звук»: что выбрано и правки громкости, каналов, входа и выхода у клипов, приглушения у дорожек.
#include "arrange.h"
#include "duck.h"
#include "level.h"
#include <functional>
#include <optional>

namespace core {

struct SoundPick {
    enum What { None, Clips, Track, Output, Joint } what = None;
    std::vector<Id> clips;                         // звуковые клипы; первый — тот, по которому щёлкнули
    Id track;                                      // у стыка мест — левый клип
    bool operator==(const SoundPick &) const = default;
};
// Звуковые клипы среди выделенного; у видео — его сцеплённый звук. Выделенные лишь потому, что сцеплены или соединены
// с тем, по которому щёлкнули, несколькими не считаются
std::vector<Id> soundsOf(const Project &p, const Picked &picked, const Id &clicked);
bool hasSounds(const Project &p);                  // есть хоть один звуковой клип
std::vector<Id> soundsOn(const Project &p, const Id &track);       // клипы дорожки по порядку
std::shared_ptr<const Track> mainSound(const Project &p);          // основная звуковая; пусто — звуковых нет

// «Что в звуке». Не выбирали — по самому файлу: звук видео и составного — «Всё вместе», запись с микрофона — «Голос»,
// звуковой файл — по речи в нём, а без речи короче 10 с — «Звуки», длиннее — «Музыка»
using ShareOf = std::function<std::optional<double>(const Media &m, int stream)>;      // какая часть файла — речь; пусто — ещё не слушали
inline constexpr double kSpeech = .3;              // столько речи — и это «Голос»
inline constexpr std::int64_t kShort = 10 * kFlicks;
SoundKind contentOf(const Project &p, const Clip &c, const ShareOf &share);
std::optional<SoundKind> contentOf(const Project &p, const std::vector<Id> &clips, const ShareOf &share);      // разное — пусто
SoundKind trackContent(const Project &p, const Id &track, const ShareOf &share);        // чего на дорожке больше по времени
struct Unheard { std::shared_ptr<const Media> media; int stream = 0; };
std::vector<Unheard> unheard(const Project &p);    // какие файлы для этого нужно послушать

// Всем сразу. Запертые дорожки пропускаются; ложь — ничего не изменилось
bool changeClips(Project &p, const std::vector<Id> &clips, const std::function<void(Clip &)> &f);
void setFadeLength(Clip &c, bool out, std::int64_t length);        // не больше, чем помещается рядом с другим
// «Только эта»: щелчок — отметить или снять; only — одна она; clear — снять все
void setSolo(Project &p, const Id &track, bool only, bool clear);
// «Тише под речь» одной кнопкой: под первую дорожку, под которую можно; ложь — такой нет.
// Сначала — под ту, где голос, потом — под ту, где хоть что-то есть
bool duckUnderFirst(Project &p, const Id &track, const ShareOf &share = {});

}  // namespace core
