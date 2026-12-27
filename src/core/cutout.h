#pragma once
// «Убрать фон» у картинки: ровный фон, вырезанная картинка рядом с исходной. Глава «Рисунки, картинки, оформление».
#include "files.h"
#include "history.h"
#include "reading.h"
#include <set>
#include <span>
#include <vector>

namespace core {

// Точки — по четыре байта: три цвета и прозрачность, цвет на неё не умножен.
// Ложь — ровного фона нет, точки не тронуты
bool cutFlat(std::span<std::uint8_t> dots, int width, int height);

// Предмет с пёстрого фона. mask — ответ нейросети side × side по участку where: больше нуля — предмет.
// Край ложится по самой картинке, примесь фона из него вычитается. Ложь — предмета нет, точки не тронуты
bool cutThing(std::span<std::uint8_t> dots, int width, int height, std::span<const float> mask, int side, const Cell &where);

// Вырезанная картинка — отдельный файл в папке данных. Она помнит исходную: «Вернуть фон» ставит её обратно
bool isCut(const Project &p, const Clip &c);
bool canCut(const Project &p, const Clip &c);              // картинка с фоном на незапертой дорожке
bool canUncut(const Project &p, const Clip &c);
Id cutFor(const Project &p, const Media &source);          // уже вырезана раньше; пусто — нет
bool putCut(Project &p, const std::vector<Id> &clips, const Id &source, Media cut);
bool dropCut(Project &p, const std::vector<Id> &clips);
// Исходный файл переписали снаружи: вырезанное больше не о нём
struct CutSource { Id media; std::string path, taken; };
std::vector<CutSource> cutSources(const Project &p);       // только стоящие на таймлайне
bool renewSource(Project &p, const Id &media, std::int64_t size, const std::string &print);

std::string freeCut(const fs::path &data, const std::string &name);      // «cut/3/стрелка.png»: имя видно в списке
std::set<std::string> cutsIn(const State &s);
void sweepCuts(const fs::path &data, const std::set<std::string> &keep, std::int64_t snapshot);

}  // namespace core
