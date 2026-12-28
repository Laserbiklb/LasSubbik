#pragma once
// Установка: куда можно ставить и что лежит внутри установщика. Окно — src/setup.
#include "files.h"
#include <functional>
#include <optional>

namespace core {

// Удаление стирает папку программы целиком, поэтому чужого в ней быть не должно: она всегда своя
enum class SetupBad { None, Network, Removable, NoWrite, NoSpace, Foreign };
struct SetupPlace { SetupBad bad = SetupBad::None; std::uint64_t free = 0; };
SetupPlace checkSetup(const fs::path &dir, std::uint64_t need, const std::function<std::uint64_t(const fs::path &)> &freeSpace = {});
bool isProgram(const fs::path &dir);          // здесь уже стоит LasSubbik 2
// Что предложить сразу: диск, где больше места; на диске Windows — личная папка: в корень там без прав администратора не пишут
fs::path setupPlace(const fs::path &windows, const fs::path &personal, const fs::path &roomiest, const char *name);

// Что остаётся после программы. Стирается только своё: модели и проекты в кэше — с нашими пометками, в папках с нашими именами
struct Leftover {
    fs::path models, cache, settings, data;   // пусто — такой папки нет
    std::uint64_t size() const;               // модели и кэш, байт
    bool dropModels() const;                  // шрифты остаются
    bool dropSettings() const;                // настройки, шрифты, несохранённые правки; модели и кэш остаются. Ложь — что-то занято
};
Leftover findLeftover(const fs::path &settings, const fs::path &data);

// Установщик Velopack дописан в конец нашего файла, за ним — запись о нём
struct SetupCargo { std::uint64_t at = 0, size = 0, need = 0; };      // need — сколько места займёт программа
std::string cargoTail(const SetupCargo &c);
std::optional<SetupCargo> findCargo(const fs::path &exe);             // пусто — файл скачан не до конца
bool takeCargo(const fs::path &exe, const SetupCargo &c, const fs::path &to, const std::function<bool(double)> &progress);      // progress вернул false — остановили

}  // namespace core
