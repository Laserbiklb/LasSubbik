#pragma once
// Автосубтитры: какой звук распознавать, как слова собираются в реплики и куда реплики встают. Глава «Автосубтитры и перевод».
#include "compound.h"
#include "tracktools.h"

#include <map>

namespace core {

struct HeardClip {                                 // клип, речь которого распознаётся
    std::vector<Id> way;                           // составные снаружи внутрь, последний — сам клип
    Clip clip;                                     // как лежит на открытом таймлайне, вместе со скоростью составных
    Media media;
    std::int64_t from = 0, to = 0;                 // какая часть таймлайна
    std::int64_t inFile(std::int64_t time) const;  // миг таймлайна — место в файле
    std::int64_t outside(std::int64_t file) const; // и обратно
};
struct ToHear {
    std::vector<HeardClip> clips;                  // по времени
    bool backwards = false;                        // был звук, идущий задом наперёд: он пропущен
};
// Звук из видеофайлов на всех звуковых дорожках, и заглушённый тоже; внутри составных — видимая часть
ToHear toHear(const Project &view, const std::optional<Range> &range = {});
// Тот же ли это звук на том же месте: пока распознавали, клип могли сдвинуть, подрезать, удалить
bool unchanged(const Project &view, const HeardClip &was);

struct HeardWord { std::int64_t from = 0, to = 0; std::string text; int who = -1; };     // время таймлайна; who — чей голос, −1 — неизвестно
struct HeardCue { std::int64_t from = 0, to = 0; std::string text; int who = -1; bool operator==(const HeardCue &) const = default; };
// Реплики одного клипа. Новая — после паузы 0,7 с, конца предложения, 84 знаков или 6 секунд и перед словом другого человека
std::vector<HeardCue> cuesFrom(const std::vector<HeardWord> &words, std::int64_t from, std::int64_t to);
// Реплики всех клипов вместе: по времени и без нахлёста
std::vector<HeardCue> joined(std::vector<HeardCue> all);

struct PlacedCues { Project project; int cues = 0; Id track; };
// На основную дорожку, если она пуста, видна и не заперта; иначе — на новую. title — «Автосубтитры».
// into — куда легло начало этого же распознавания: остаток встаёт рядом, если место свободно.
// people — кто из персонажей говорит каким голосом
PlacedCues placeHeard(const Project &view, const std::vector<HeardCue> &cues, const std::string &title, const Names &names = {}, const Id &into = {}, const std::map<int, Id> &people = {});

}  // namespace core
