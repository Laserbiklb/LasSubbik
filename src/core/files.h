#pragma once
// Работа с файлами, которой нет в стандартной библиотеке. Пути — std::filesystem::path.
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>

namespace core {
namespace fs = std::filesystem;

std::string toUtf8(const fs::path &p);
fs::path fromUtf8(std::string_view s);
std::int64_t nowMs();
// Файл из папки данных проекта хранится в нём не полным путём, а «:data/audio/…»: папка переезжает вместе с проектом
std::string dataName(std::string_view inside);
void setDataFolder(const fs::path &folder);    // папка данных открытого проекта
fs::path realPath(std::string_view stored);    // где файл на самом деле; обычный путь — он сам

enum class Error { None, NotFound, Busy, NoSpace, ReadOnly, Broken, Newer, NotProject, Io };

std::uint32_t lastSystemError();               // код системы у последней неудачи, для «Подробнее»
void clearSystemError();                         // перед новым действием, чтобы не показать старую причину

// Файл, который только дописывается. После append данные держит система: падение программы их не теряет.
class AppendFile {
public:
    AppendFile() = default;
    ~AppendFile() { close(); }
    AppendFile(const AppendFile &) = delete;
    AppendFile &operator=(const AppendFile &) = delete;
    Error create(const fs::path &p);          // новый, прежний стирается
    Error openEnd(const fs::path &p);         // дописывать к тому, что есть; могут писать двое сразу
    Error append(std::string_view data);
    Error flush();                            // на диск — от отключения света
    void close();
    bool isOpen() const { return m_h != -1; }

private:
    std::intptr_t m_h = -1;
};

// Замок рядом с проектом. Держится открытым; упала программа — система отпускает сама.
class LockFile {
public:
    LockFile() = default;
    ~LockFile() { release(); }
    LockFile(const LockFile &) = delete;
    LockFile &operator=(const LockFile &) = delete;
    // Busy — проект открыт кем-то ещё; owner — «ПК, пользователь». Другая ошибка — замок поставить нельзя.
    Error acquire(const fs::path &p, std::string &owner);
    void release();
    bool held() const { return m_h != -1; }
    void swap(LockFile &o) { std::swap(m_h, o.m_h); m_path.swap(o.m_path); }

private:
    std::intptr_t m_h = -1;
    fs::path m_path;   // вне Windows файл замка стираем сами
};

std::string quickHash(std::string_view s);       // 128 бит, 32 знака; не для защиты
std::string quickPrint(const fs::path &p);       // короткий отпечаток файла: размер, начало, середина и конец
Error readFile(const fs::path &p, std::string &out);
Error replaceFile(const fs::path &from, const fs::path &to);          // переименовать поверх
Error writeFile(const fs::path &p, std::string_view data);            // через временный файл
Error copyTree(const fs::path &from, const fs::path &to);             // жёсткими ссылками, где можно
bool isCloudOrNetwork(const fs::path &p);                             // OneDrive, Google Drive, Dropbox, сеть

}  // namespace core
