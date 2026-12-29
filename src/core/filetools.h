#pragma once
// Файлы проекта: поиск переехавших файлов рядом с проектом, «Собрать проект».
#include "files.h"
#include "frames.h"
#include "history.h"
#include "lsub.h"
#include <optional>
#include <functional>
#include <map>
#include <stop_token>

namespace core {

// ---------- Файлы рядом с проектом
// Перед сохранением: путь каждого файла от папки проекта. На другом диске — только имя
Project withRelative(const Project &p, const fs::path &folder);
// После открытия: файла нет по прежнему пути, но он есть рядом с проектом, — путь новый. Сверяются имя, размер и отпечаток.
// Правится и история, шага отмены нет. Вернёт, сколько нашлось
int relink(State &s, const fs::path &folder);
std::vector<Media> missingFiles(const Project &p);         // которых нет на месте; трогает диск
// Поискать в папке и во всех внутри: по размеру и отпечатку — найдётся и переименованный; без них — по имени.
// Прежний путь — новый
std::map<std::string, std::string> findMoved(const std::vector<Media> &lost, const fs::path &folder, std::stop_token stop = {});

// ---------- «Собрать проект»
struct PackItem { fs::path from; std::string name; std::uint64_t size = 0; };      // name — путь внутри архива
struct PackPlan {
    State state;                                   // проект, который ляжет в архив: пути — к собранным файлам
    std::vector<PackItem> items;                   // кроме самого .lsub
    std::vector<std::string> missing;              // чего нет на месте: в архив не попадут
    std::uint64_t size = 0;
    struct Part { int count = 0; std::uint64_t size = 0; } video, sound, picture, rest, fonts;    // для окна; rest — папка данных
};
// project — имя без расширения; data — папка данных (может не быть). Одинаковые имена получают « (2)»
PackPlan packPlan(const State &s, const std::string &project, const fs::path &data);

// Архив .zip без сжатия, ZIP64: файлы больше 4 ГБ и больше 65 535 штук
class ZipWriter {
public:
    using Progress = std::function<void(std::uint64_t bytes)>;
    Error create(const fs::path &p) { return m_file.create(p); }
    Error add(const std::string &name, const fs::path &from, std::stop_token stop = {}, const Progress &progress = {});    // остановлено — Error::Io
    Error addData(const std::string &name, std::string_view data);
    Error finish();
private:
    struct Entry { std::string name; std::uint64_t size = 0, at = 0; std::uint32_t crc = 0; };
    void header(const Entry &e);                   // место файла в архиве; размер и сумма — после него
    Error tail(Entry e);
    AppendFile m_file;
    std::uint64_t m_at = 0;
    std::vector<Entry> m_all;
    std::string m_out;
};
// Весь архив: проект с новым номером, папка данных, файлы. Пишется рядом и встаёт на место целым; остановлено — Error::Io
Error packProject(const PackPlan &plan, const std::string &project, const std::string &app, const fs::path &to, std::stop_token stop = {}, const std::function<void(double)> &progress = {});
std::uint32_t crc32(std::uint32_t crc, const void *data, std::size_t size);
// Имя из архива годится, чтобы положить файл внутрь папки: не наружу, не на другой диск
bool safeName(std::string_view name);

}  // namespace core
