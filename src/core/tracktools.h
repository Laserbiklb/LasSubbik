#pragma once
// Дорожки, маркеры и отрезок для рендера: имя, порядок, высота, удаление.
#include "tracks.h"
#include <optional>

namespace core {

inline constexpr int kTrackName = 40;              // знаков в имени, не больше
// Своё имя: пробелы по краям убираются, пустое — возвращается имя, которое дала программа. Ложь — ничего не изменилось
bool renameTrack(Project &p, const Id &id, std::string name);
enum class Removal { Yes, Last, Locked, Gone };    // Last — последняя видео- или звуковая дорожка
Removal canRemove(const Project &p, const Id &id);
bool removeTrack(Project &p, const Id &id);        // вместе с клипами; отметка основной переходит к соседней того же вида
// Переставить: встать выше строки с этим номером. Звук остаётся под остальными
bool moveTrack(Project &p, const Rows &rows, const Id &id, int line);
int trackLine(const Rows &rows, const Id &id, int line);   // куда на самом деле встанет; −1 — никуда не сдвинется
void setTrackHeight(Project &p, const Id &id, int height); // 0 — автоматическая
void stepHeights(Project &p, const std::vector<Lane> &now, const Rows &rows, int by);     // Alt и колёсико: у всех сразу

Id addMarker(Project &p, std::int64_t at);         // на ближайший кадр; там уже есть — он же
std::optional<Id> markerAt(const Project &p, std::int64_t from, std::int64_t to);          // ближайший к середине

// Отрезок для рендера. Задано только начало — до конца проекта, только конец — от нуля; короче 0,1 с — не считается
struct Range { std::int64_t from = 0, to = 0; };
std::optional<Range> rangeOf(const Project &p);
bool hasRange(const Project &p);                   // задан хоть один край
void setRangeStart(Project &p, std::int64_t at);   // позже конца — конец снимается
void setRangeEnd(Project &p, std::int64_t at);
void clearRange(Project &p);

}  // namespace core
