#pragma once
// Запись озвучки в проекте: на какую дорожку, докуда можно писать, готовый клип; где лежат файлы записей.
#include "history.h"
#include "files.h"
#include <set>

namespace core {

struct RecordPlace {
    Id track;                                      // пусто — новая
    std::string name;                              // её имя: «Запись N»
    std::int64_t limit = INT64_MAX;                // начало следующего клипа, флики
};
// current — текущая звуковая дорожка, last — куда писали в прошлый раз. Не подходят — новая дорожка внизу звуковых
RecordPlace recordPlace(const Project &p, std::int64_t at, const Id &current, const Id &last, const std::string &name = "Запись");
struct Voiced { Project project; Id clip, track; };
// Поставить запись. Дорожку за это время убрали или место заняли — встаёт на новую
Voiced withRecording(Project p, const RecordPlace &where, Media m, std::int64_t start, std::int64_t length);

// Записи лежат в «audio/recordings» папки данных и в проекте хранятся как media.path = ":data/…"
fs::path recordingsFolder(const fs::path &data);
std::string recordingName(std::int64_t ms, const fs::path &folder);    // «Запись 2026-12-24 15-04-05.wav», занятое — с номером
std::set<std::string> recordingsIn(const State &s);                    // пути всех записей проекта и его истории
// Стереть записи, которых нет в keep. Недописанные после сбоя (с запиской рядом) не трогаются
// snapshot — когда составили keep, мс: записанное позже не трогается
void sweepRecordings(const fs::path &data, const std::set<std::string> &keep, std::int64_t snapshot);

}  // namespace core
