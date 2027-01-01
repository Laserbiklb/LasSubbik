#pragma once
// Файл проекта .lsub — база SQLite. Запись одной транзакцией: прервали посередине — остаётся прошлая версия.
#include "files.h"
#include "history.h"

namespace core {

inline constexpr int kFormat = 1;             // версия формата файла

struct Meta {
    Id project;                               // номер проекта
    Id mark;                                  // метка последнего сохранения
    std::string path;                         // где файл лежал при сохранении: так узнаётся копия
    std::string app;                          // какая версия программы записала
};

struct Loaded { Error error = Error::None; Meta meta; State state; };
Loaded loadProject(const fs::path &file, bool mend = true);
void mendOld(State &s);                       // проект из прежних версий: дорожка вотермарки, баланс у кусков; и в шагах отмены
Error readMeta(const fs::path &file, Meta &meta);

// Записать всё в новый файл (через временный рядом)
Error writeProject(const fs::path &file, const State &s, const Meta &m);
// Дописать в тот же файл только разницу; файл подменили или его нет — записывается целиком
Error updateProject(const fs::path &file, const State &before, const Id &markBefore, const State &s, const Meta &m);

// Копия проекта, сделанная в проводнике, получает новый номер
Error renumberProject(const fs::path &file, const Id &project);

// Папка «Имя — данные» рядом с проектом ищется по номеру проекта
fs::path dataFolderFor(const fs::path &file);
fs::path findDataFolder(const fs::path &file, const Id &project);   // нет — пустой путь
Error markDataFolder(const fs::path &folder, const Id &project);

namespace test { inline thread_local int maxPages = 0; }   // автотест: «на диске кончилось место»; только своему потоку — соседние проверки сохраняют одновременно

}  // namespace core
