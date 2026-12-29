#pragma once
// Где лежат файлы самой программы. С 2.0.3 — в папке «Данные» внутри папки программы: настройки, журнал, несохранённые
// правки, модели, шрифты, кэш и временные файлы. Место можно сменить, оно записано отдельно и переживает переустановку.
//   Данные\settings.json, Данные\Data (журнал, правки, обновления), Данные\Модели, Данные\Кэш, Данные\Временные
#include "files.h"
#include <functional>

namespace core {

inline constexpr const char *kHomeName = "Данные", *kHomeOut = "LasSubbik 2 Данные", *kHomeAside = "LasSubbik 2 Данные (идёт установка)", *kHomeLeft = "LasSubbik 2 Данные (программа удалена)";
inline constexpr const char *kHomeOthers = "LasSubbik 2 Ваши файлы";
inline constexpr const char *kHomeModels = "Модели", *kHomeCache = "Кэш", *kHomeTemp = "Временные";
inline constexpr const char *kHomeMove = "files-move.log";            // дневник переноса «Данных» в другое место: лежит вне их

struct HomeWays {
    fs::path root;                            // папка установленной программы; пусто — запущена из сборки
    fs::path oldSettings, oldData;            // где всё лежало до 2.0.3
    fs::path noted;                           // записанное место
};
// Old — ещё на прежних местах; Fresh — ничего нет, первый запуск; Lost — диск с папкой не подключён
enum class HomeState { Ready, Old, Fresh, Lost };
struct Home { HomeState state = HomeState::Fresh; fs::path settings, data; };
Home findHome(const HomeWays &w);
bool isHome(const fs::path &dir);
fs::path homeIn(const fs::path &root);

// Переезд с прежних мест в папку программы: копия собирается рядом и встаёт одним переименованием. Прежнее стирает
// dropOld, и только если переезд дошёл до конца. Оборвалось — всё остаётся на прежних местах
Error adoptOld(const HomeWays &w, const std::function<void(const char *)> &step = {});
bool dropOld(const HomeWays &w);              // ложь — что-то занято, доделает следующий запуск

// Удаление и установка поверх стирают папку программы целиком: на это время «Данные» стоят рядом с ней.
// Новое место записывается раньше переименования, поэтому обрыв посередине ничего не теряет.
// После удаления назад не возвращать: Velopack ещё через секунду дочищает папку программы и стёр бы их вместе с ней
struct Aside { bool ok = true; fs::path at; };                        // at пусто — выносить было нечего
using Note = std::function<void(const fs::path &)>;
Aside homeAside(const fs::path &root, const char *name, const Note &note, int waitMs = 5000);
bool homeBack(const fs::path &root, const fs::path &at, const Note &note, int waitMs = 5000);
// Чужое в папке программы — проекты и ролики, которые человек сохранил прямо туда: их стёрли бы вместе с ней.
// Встаёт рядом, в «LasSubbik 2 Ваши файлы»; установка поверх возвращает на место
Aside othersAside(const fs::path &root, bool some = false);        // some — занятое остаётся, остальное всё равно выносится: папку сейчас сотрут
bool othersBack(const fs::path &root, const fs::path &at);
bool movedAside(const fs::path &noted);        // вынесены нами, а не выбраны человеком: следующий запуск вернёт
bool onlyHome(const fs::path &dir);           // в папке ничего, кроме «Данных», оставшихся от удалённой программы

#ifdef _WIN32
fs::path installRoot(const fs::path &exe);    // пусто — программа не установлена
fs::path notedHome(const wchar_t *id);
bool noteHome(const wchar_t *id, const fs::path &p);                  // пусто — забыть
HomeWays homeWays(const fs::path &exe, const wchar_t *id, const wchar_t *name);
#endif

}  // namespace core
