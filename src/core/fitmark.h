#pragma once
// Пометка «ждёт измерения» у добавленных файлов: их звук приведётся к −14 LUFS. Живёт в проекте, поэтому
// измерение продолжается и после закрытия программы. Глава «Рендер → Звук добавленных файлов к −14».
#include "project.h"
#include <map>
#include <optional>
#include <set>

namespace core {

// Новым звуковым клипам, которых не было в before, — пометка этого импорта
Project withFitMark(Project now, const Project &before, const Id &import);
// Человек сам изменил громкость, эффекты, каналы, дорожку файла или сам файл — пометка снимается
Project withoutTouched(const Project &before, Project now);

struct FitWait { std::set<Id> imports; std::map<Id, std::set<Id>> media; };      // импорт → файлы, которые надо измерить
FitWait fitWaiting(const Project &p);                      // клипы на запертых дорожках не ждут: им громкость уже не поставят

struct FitSound { double volume = 1; SoundChain sounds; };                      // что вышло у файла
// Ставит всем ждущим клипам импорта разом. files — измеренные; у кого громкости нет (тишина, не читается), пометка просто снимается
Project withoutFit(Project p, const Id &import);          // без пометок этого импорта: такое вернёт отмена шага
Project withFit(Project p, const Id &import, const std::map<Id, std::optional<FitSound>> &files);

}  // namespace core
