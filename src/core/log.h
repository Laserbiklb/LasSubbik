#pragma once
// Журнал: по файлу на день, хранится 7 дней. Пишет отдельный поток, окно не ждёт.
// В строку попадают только слова из самого кода и числа: текст человека сюда не передать, компилятор не даст.
// Чужой текст (предупреждения Qt) идёт через foreign: пути, имена и ключи из него вырезаются.
#include "files.h"
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <thread>
#include <variant>
#include <vector>

namespace core {

struct Word {
    consteval Word(const char *s) : text(s) {}
    // Имя команды или вида окна из кода, уже собранное в программе. Слова человека сюда не передавать!
    static Word known(const char *s) { return Word(s, 0); }
    const char *text;
private:
    Word(const char *s, int) : text(s) {}
};
struct Field {
    template <class T> requires std::is_arithmetic_v<T> Field(Word n, T v) : name(n) {
        if constexpr (std::is_floating_point_v<T>) value = double(v); else value = std::int64_t(v);
    }
    Field(Word n, Word v) : name(n), value(v.text) {}
    Word name;
    std::variant<std::int64_t, double, const char *> value;
};

// Последние строки — в памяти, общей со сторожем: упала программа — он допишет то, что не успело в файл
struct LogTail {
    static constexpr std::size_t kSize = 1 << 15;
    std::atomic<std::uint64_t> put{0}, written{0};
    char data[kSize];
    std::string lost() const;
};

enum class LogLevel { Info, Warning, Error };

class Log {
public:
    struct Options {
        std::int64_t maxBytes = 20 << 20;
        int days = 7;
        std::function<std::int64_t()> clock;      // мс; для проверок
    };
    explicit Log(fs::path folder);
    Log(fs::path folder, Options o);
    ~Log();
    Log(const Log &) = delete;
    Log &operator=(const Log &) = delete;
    void write(LogLevel l, Word event, std::initializer_list<Field> fields = {});
    void foreign(LogLevel l, Word from, std::string_view text);
    void setTail(LogTail *t);
    bool drain(int ms);
    const fs::path &folder() const { return m_folder; }

    static std::string clean(std::string_view text);          // без путей, адресов, имён, кавычек и ключей
    static void hide(std::string secret);                     // имя пользователя, имя компьютера
    static std::string day(std::int64_t ms);                  // «2026-12-23»
    static std::vector<fs::path> files(const fs::path &folder);  // от старых к новым

private:
    void line(LogLevel l, std::string_view text);
    void run();
    void open(const std::string &day);
    void prune(std::int64_t now);
    const fs::path m_folder;
    const Options m_o;
    std::mutex m_mutex;
    std::condition_variable m_wake, m_done;
    std::vector<std::pair<std::int64_t, std::string>> m_queue;
    LogTail *m_tail = nullptr;
    bool m_stop = false, m_busy = false;
    AppendFile m_file;                                        // только поток журнала
    std::string m_day;
    std::int64_t m_bytes = 0;
    std::thread m_thread;
};

// Журнал программы. Не задан — запись ничего не делает (проверки).
void setLog(Log *l);
Log *theLog();
inline void note(Word event, std::initializer_list<Field> f = {}) { if (Log *l = theLog()) l->write(LogLevel::Info, event, f); }
inline void warn(Word event, std::initializer_list<Field> f = {}) { if (Log *l = theLog()) l->write(LogLevel::Warning, event, f); }
inline void fail(Word event, std::initializer_list<Field> f = {}) { if (Log *l = theLog()) l->write(LogLevel::Error, event, f); }

}  // namespace core
