#pragma once
// Файл восстановления: каждое действие сразу дописывается в конец. Пишет отдельный поток, окно не ждёт.
// Строка — контрольная сумма и JSON; оборвалась посередине — чтение останавливается на последней целой.
#include "lsub.h"
#include <condition_variable>
#include <deque>
#include <thread>

namespace core {

inline constexpr int kJournalFormat = 1;

class Journal {
public:
    explicit Journal(fs::path data);          // папка «LasSubbik 2 Data»
    ~Journal();
    Journal(const Journal &) = delete;
    Journal &operator=(const Journal &) = delete;

    // Начать для проекта. Сам файл появляется с первым действием; full — сразу, с полной копией (после восстановления).
    void start(const fs::path &project, const Meta &m, const State &s, std::int64_t savedId, bool full, bool near_ = true);       // near_ — писать рядом с проектом; ложь — он открыт только для чтения
    void step(const State &after, StepPtr step, bool amended);
    void go(const State &after);
    std::uint64_t mark(const Id &mark);       // перед записью .lsub; вернуть номер — для wait
    void saved(const fs::path &project, const Meta &m, const State &s);  // .lsub записан: журнал начинается заново от метки
    void notSaved();                          // запись .lsub не вышла
    void finish();                            // проект закрыт: файл больше не нужен
    void wait(std::uint64_t ticket);          // пока не записано
    bool drain(int ms);                       // дождаться всего — при падении программы
    // Беда с записью (None — снова пишется). Зовётся из потока журнала.
    std::function<void(Error)> onTrouble;

    static fs::path nearPath(const fs::path &project);
    static fs::path dataPath(const fs::path &data, const Id &project);

private:
    struct Op {
        enum Type { Start, Record, Mark, Saved, NotSaved, Finish } type;
        fs::path project;
        Meta meta;
        State state;
        StepPtr step;
        std::int64_t savedId = 0;
        bool flag = false;
        bool near_ = true;
    };
    std::uint64_t push(Op op);
    void run();
    void handle(Op &op);
    void write(const std::string &line);      // в файл; не вышло — запасное место
    Error openAt(const fs::path &target, bool full, const std::string &tail);
    void open(bool full, const std::string &tail);
    void remove(const fs::path &file);
    void trouble(Error e);

    const fs::path m_data;
    std::mutex m_mutex;
    std::condition_variable m_wake, m_done;
    std::deque<Op> m_queue;
    std::uint64_t m_pushed = 0, m_handled = 0;
    bool m_stop = false;

    // Только поток журнала
    AppendFile m_file;
    bool m_near = true;                       // журнал рядом с проектом — наш
    fs::path m_path, m_project;
    Meta m_meta;
    State m_state;
    std::int64_t m_savedId = 0;
    std::string m_tail;                       // записи после метки, пока .lsub пишется
    std::vector<Id> m_marks;                  // метки записей с начала журнала
    bool m_saving = false, m_unflushed = false, m_failed = false;
    std::size_t m_bytes = 0, m_fullBytes = 0;
    std::thread m_thread;
};

struct Pending {                              // несохранённая работа
    fs::path journal, project;                // project пустой — проект ещё не сохраняли
    Id id;
    std::string name, app;
    std::int64_t time = 0;
    bool otherVersion = false;                // восстановить может только версия app
};
// Всё, что можно восстановить; новые впереди
void healPending(const fs::path &data);       // после переноса папки данных; до первого findPending
std::vector<Pending> findPending(const fs::path &data);
// Для открываемого проекта: рядом с ним или в папке данных, где правки позже
bool findPendingFor(const fs::path &data, const fs::path &project, Pending &out);

struct Recovered : Loaded { std::int64_t savedId = 0; };
Recovered recover(const Pending &p, int limit);
void discard(const fs::path &data, const Pending &p);  // «Не нужно»

}  // namespace core
