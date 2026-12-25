#pragma once
// Отложенное применение шрифта: нажали «Применить» у нескачанного — ляжет на те же надписи, когда скачается.
#include "cuekeys.h"

namespace core {

struct FontLater {
    std::string font;
    Level level = Level::All;
    std::map<Id, std::string> was;                 // чьи буквы (реплика, персонаж; пустой номер — общий вид) и какой у них тогда был шрифт
    KeyPlace at;
};
FontLater fontLater(const Project &p, Level level, const Picked &cues, const KeyPlace &at, std::string font);
// Проект изменился: удалённое и то, чему шрифт с тех пор меняли, больше не ждёт. Ложь — ждать некому
bool keepLater(const Project &p, FontLater &l);
// Новое «Применить» для тех же целей снимает прежнее
void dropLater(std::vector<FontLater> &all, const FontLater &by);
bool sameTargets(const FontLater &a, const FontLater &b);
bool putLater(Project &p, const FontLater &l);     // правда — проект изменился

}  // namespace core
