#pragma once
// Достать нужные файлы из архива .zip, не читая его в память целиком.
#include "files.h"
#include <functional>
#include <stop_token>

// where: имя в архиве → куда положить; пустой путь — не нужен. Каждый файл пишется рядом и встаёт на место целым.
core::Error unzip(const core::fs::path &zip, const std::function<core::fs::path(const std::string &)> &where, std::stop_token stop, const std::function<void(double)> &progress = {});
