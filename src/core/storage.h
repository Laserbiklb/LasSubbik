#pragma once
// Папки «LasSubbik 2 Кэш» и «LasSubbik 2 Модели»: где лежат, чистка, предел, перенос.
// Стирается только своё: папки проектов со своей пометкой и файлы, которые переносили сами.
#include "files.h"
#include <functional>
#include <stop_token>
#include <vector>

namespace core {

inline constexpr const char *kCacheName = "LasSubbik 2 Кэш", *kModelsName = "LasSubbik 2 Модели";

enum class Drive { Fixed, Removable, Network, Other };
Drive driveOf(const fs::path &p);

// Своя папка в выбранном месте: выбрана она сама — она и есть
fs::path ownFolder(const fs::path &chosen, const char *name);
bool canWrite(const fs::path &dir);           // можно ли завести здесь свою папку и писать в неё
// Диск с самым большим свободным местом из постоянных; нет таких, куда можно писать, — запасное место
fs::path defaultPlace(const fs::path &spare);
bool insideOf(const fs::path &p, const fs::path &folder);  // p — сама папка или внутри неё

enum class PlaceBad { None, Inside, Program, Network, Removable, NoWrite };
// Можно ли сюда: current — нынешние папки кэша и моделей
PlaceBad checkPlace(const fs::path &chosen, const std::vector<fs::path> &current, const fs::path &program);

bool isLink(const fs::path &p);              // ссылка на другую папку или файл
// Папка со всем, что в ней; по ссылкам не ходит — убирает сами ссылки. Ложь — что-то занято и осталось
bool removeTree(const fs::path &dir);
std::uint64_t folderSize(const fs::path &p, std::stop_token stop = {});

struct CacheItem { std::string key, name; std::int64_t opened = 0; std::uint64_t size = 0; };

class Cache {
public:
    explicit Cache(fs::path folder) : m_folder(std::move(folder)) {}
    const fs::path &folder() const { return m_folder; }
    // Папка проекта; создаётся, когда в неё есть что положить
    fs::path project(const std::string &key, const std::string &name, std::int64_t now) const;
    void opened(const std::string &key, const std::string &name, std::int64_t now) const;  // только если папка уже есть
    std::vector<CacheItem> list(std::stop_token stop = {}) const;  // недавние впереди
    bool clear(const std::string &key) const;  // false — часть файлов занята
    bool clearAll() const;                    // и сама папка, если в ней не осталось чужого
    // Больше предела или на диске меньше reserve — уходят самые давние, кроме открытого
    int trim(std::uint64_t limit, const std::string &openKey, std::uint64_t reserve, const std::function<std::uint64_t()> &freeNow = {}) const;

private:
    fs::path m_folder;
};

// Перенос папки моделей: всё или ничего. Дневник переноса переживает падение программы.
class FolderMove {
public:
    enum class Result { Done, Stopped, NoSpace, Failed };
    struct Options {
        bool links = true;                    // на том же диске — мгновенно, без копирования
        std::uint64_t reserve = 1ull << 30;
        std::function<std::uint64_t(const fs::path &)> freeSpace;
        std::function<void(const char *)> step;  // для проверок: обрыв посередине
    };
    struct Out { Result result = Result::Done; std::uint64_t need = 0, free = 0; Error error = Error::None; };
    // commit записывает новый путь в настройки; вернул false — перенос отменяется
    static Out run(const fs::path &from, const fs::path &to, const fs::path &journal, const std::function<bool()> &commit, const Options &o, std::stop_token stop,
                   const std::function<void(std::uint64_t done, std::uint64_t all)> &progress = {});
    // При запуске: доделать или убрать за прошлым переносом. current — папка, записанная в настройках
    static void recover(const fs::path &journal, const fs::path &current);
};

}  // namespace core
