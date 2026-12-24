#pragma once
// Достать нужные файлы из архива .zip, не читая его в память целиком.
#include "files.h"
#include <functional>
#include <stop_token>
#include <string>

// where: имя в архиве → куда положить; пустой путь — не нужен. Каждый файл пишется рядом и встаёт на место целым.
core::Error unzip(const core::fs::path &zip, const std::function<core::fs::path(const std::string &)> &where, std::stop_token stop, const std::function<void(double)> &progress = {});

// Архив «Собрать проект»: распаковывается рядом, в папку с его именем; занята — « (2)». Не вышло или остановлено — папки нет.
// error: NotProject — проекта внутри нет, Broken — испорчен или пути ведут наружу, NoSpace — need байт не поместятся
struct Unpacked { core::Error error = core::Error::None; core::fs::path project; std::uint64_t need = 0; };
Unpacked unpackProject(const core::fs::path &zip, std::stop_token stop, const std::function<void(double)> &progress = {}, const std::function<std::uint64_t(const core::fs::path &)> &space = {});
