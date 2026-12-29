#pragma once
// Субтитры из файлов в проекте: на какие дорожки встают, что убирает «Заменить», что идёт в сохранённый файл.
#include "cuefile.h"
#include <set>

namespace core {

bool hasCues(const Project &p);
struct CueSource { std::vector<FileCue> cues; std::int64_t at = 0; };      // at — откуда на таймлайне начинается время файла
struct LaidCues { Project project; int cues = 0, tracks = 0; };
// files — по порядку имён, дорожки следующего файла выше.
// replace: старые реплики убраны с незапертых и видимых дорожек, новые занимают опустевшие снизу вверх
LaidCues loadCues(const Project &p, const std::vector<CueSource> &files, bool replace, const Names &names = {});
// Реплики видимых дорожек по времени, при равном начале — сначала с нижней дорожки
std::vector<SavedCue> cuesToSave(const Project &p);
// «+ Реплика»: две секунды (или length) от этого места на первой свободной дорожке снизу; занято — на новой.
// lane — сначала попробовать эту дорожку субтитров
// Разделить реплику: текст — у этого байта или, если он не задан, у пробела ближе к середине; время — в той же доле
constexpr std::size_t kMiddle = std::size_t(-1);
enum class Split { Done, Short, OneWord };         // Short — по времени не делится; OneWord — делить нечего
Split splitCue(Project &p, const Id &id, std::size_t byte = kMiddle, Id *right = nullptr);
Id nextCue(const Project &p, const Id &id);        // следующая на той же дорожке; пусто — нет
bool joinCue(Project &p, const Id &id);            // со следующей: текст через пробел, время до её конца
Id addCue(Project &p, std::int64_t at, const std::string &text, const Names &names = {}, std::int64_t length = 2 * kFlicks, const Id &lane = {});
// Копия на то же время на новой дорожке прямо над своей; запертые не трогаются. Номера копий
std::set<Id> copyAbove(Project &p, const std::set<Id> &cues, const Names &names = {});
// Новые начало и конец числом. Оба сдвинуты одинаково — реплика переезжает целиком; иначе край встаёт не дальше соседа
enum class Retimed { Same, Done, NoRoom, Short };          // NoRoom — мешает соседняя; Short — конец не позже начала
Retimed retime(Project &p, const Id &cue, std::int64_t start, std::int64_t end);
bool nameBefore(std::string_view a, std::string_view b);       // как в Проводнике: серия 2 раньше серии 10

}  // namespace core
