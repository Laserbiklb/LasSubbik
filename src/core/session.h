#pragma once
// Открытый проект: данные с историей, файл, замок, журнал восстановления и запись в фоне.
#include "recovery.h"
#include <atomic>

namespace core {

class Session {
public:
    using Post = std::function<void(std::function<void()>)>;  // выполнить в потоке окна
    Session(fs::path data, std::string app, int limit, Post post);
    ~Session();

    Json subs;                                // общий вид субтитров у новых проектов; пусто — исходный
    Document doc;
    const fs::path &file() const { return m_file; }
    std::string name() const { return toUtf8(m_file.stem()); }
    const Id &id() const { return m_meta.project; }
    // Какой документ открыт: «Сохранить как…» меняет номер проекта, а документ на экране тот же — задачи сверяются с этим
    const Id &opened() const { return m_opened; }
    bool readOnly() const { return m_readOnly; }
    bool dirty() const { return doc.state().id() != m_savedId; }
    bool empty() const { return m_file.empty() && doc.state().steps.empty() && !doc.project().hasContent(); }
    std::int64_t lastEdit() const { return m_lastEdit; }
    fs::path dataFolder() const;              // где лежит тяжёлое этого проекта

    void create();                            // новый пустой
    // Открыть прочитанное. Busy — занят, owner — кем; force — «Открыть всё равно», только для чтения.
    Error open(const fs::path &file, Loaded l, bool force, std::string &owner);
    Error openRecovered(const Pending &p, Recovered r, std::string &owner);
    // Записать в фоне; пустой путь — туда же. done зовётся в потоке окна.
    void save(const fs::path &file, std::function<void(Error)> done);
    bool saving() const { return m_saving; }
    // Записать сейчас полную копию: до первой правки журнала нет, а терять уже есть что
    void guard() { m_journal.start(m_file, m_meta, doc.state(), m_savedId, true); m_journal.drain(3000); }
    const State &saved() const { return m_saved; }     // что лежит в .lsub
    void waitSave();                          // дождаться записи (done придёт как обычно)
    void close();                             // правки уже сохранены или не нужны
    // Рендер читает снимок по старым путям: пока жив ключ, прежняя папка данных не стирается
    std::shared_ptr<void> holdData() { return m_hold; }
    bool dataHeld() const { return m_hold.use_count() > 1; }
    bool drain(int ms) { return m_journal.drain(ms); }
    std::function<void(Error)> onTrouble;     // журнал не пишется; None — снова пишется

private:
    Error lock(const fs::path &file, std::string &owner);
    static Error moveData(const fs::path &from, const fs::path &to, const Id &project);
    void dropOld(const fs::path &folder, bool whole = false);          // прежняя папка данных; пока файлы заняты — подождать
    const fs::path m_data;
    const std::string m_app;
    Post m_post;
    fs::path m_file;
    Meta m_meta;
    Id m_opened;
    State m_saved;                            // что лежит в .lsub
    std::int64_t m_savedId = 0, m_lastEdit = 0;
    bool m_readOnly = false, m_saving = false;
    std::unique_ptr<LockFile> m_lock;
    std::thread m_thread, m_sweeper;
    std::atomic<bool> m_leaving{false};
    std::shared_ptr<int> m_hold = std::make_shared<int>(0);
    std::vector<std::pair<fs::path, std::function<void(Error)>>> m_queue;
    int m_turn = 0;                           // растёт с каждым закрытием
    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
    Journal m_journal;
};

}  // namespace core
