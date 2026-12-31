#pragma once
// Обновления: проверить, скачать в стороне, собрать новую версию из отличий. Ставит её запускающий файл.
// Решения и подпись — в core/update; окна и плашки — в главном окне.
#include "http.h"
#include "update.h"
#include <QObject>
#include <QStringList>
#include <QThreadPool>
#include <QTimer>
#include <atomic>
#include <memory>

class Updates : public QObject {
    Q_OBJECT
public:
    enum class State { Idle, Checking, Asking, Queued, Loading, Ready };  // Asking — лимитное подключение, ждём «Скачать»
    enum class Bad { None, Offline, Refused, Sign, NoSpace, Disk };
    static constexpr int kFirst = 10000, kEvery = 6 * 3600 * 1000;

    explicit Updates(const QString &data, QObject *parent = nullptr);
    ~Updates() override;
    void begin(bool automatic);               // при запуске: что было с прошлым обновлением, потом проверки по часам
    void setAutomatic(bool on);
    void adopt();                             // только узнать, что новая уже скачана
    void check(bool byHand);
    void download();                          // «Скачать» в плашке
    bool canInstall() const { return !root.isEmpty(); }
    // Команда запускающему файлу: дождаться конца программы и поставить
    bool restart(const QStringList &args);

    State state() const { return m_state; }
    const core::Version &found() const { return m_found; }
    quint64 size() const { return m_size; }   // сколько качать
    int percent() const { return m_percent; } // скачано; 100 — всё здесь, собирается новая версия
    // «Что нового»: свежая история из списка обновления, пока нет — из самой программы
    std::vector<core::VersionNote> notes() const;
    core::Version previous() const { return m_previous; }  // с какой обновились; та же — не обновлялись
    static QString why(Bad b, int code);
    static QString installed();               // папка установки, пусто — программа не установлена

    core::Version now;
    QString root;                             // где лежат Update.exe, current и packages
    std::string key, base, program;
    std::shared_ptr<core::Http> http;
    core::FetchOptions fetch;
    std::function<bool()> metered;            // зовётся в стороне
    std::function<bool()> mayLoad;            // модели в очереди уже скачаны
    std::function<bool(const core::fs::path &old, const core::fs::path &delta, const core::fs::path &out, std::stop_token)> patch;
    std::function<bool(const QString &exe, const QStringList &)> launch;

signals:
    void latest();                            // проверяли кнопкой, новее нет
    void failed(Updates::Bad why, int code);  // проверяли кнопкой
    void arrived(bool byHand, bool asks);     // нашлась новая; asks — ждёт «Скачать»
    void moved();                             // сменился percent
    void ready();
    void updated();                           // первый запуск новой версии
    void notInstalled(const QString &why);
    void changed();

private:
    struct Result { Bad bad = Bad::None; int code = 0; core::UpdateList list; bool metered = false, none = false; };
    void answered(const Result &r);
    void load();
    void part(quint64 have, quint64 all);     // из любого потока
    void loaded(Bad bad, int code, std::int64_t loadMs, std::int64_t glueMs);
    void fail(Bad b, int code);
    void set(State s) { m_state = s; emit changed(); }
    void background(std::function<void()> work, std::function<void()> done);
    core::fs::path folder() const { return m_data / "update"; }
    const core::fs::path m_data;
    State m_state = State::Idle;
    core::Version m_found, m_previous, m_ready;
    core::UpdateList m_list;
    quint64 m_size = 0;
    std::atomic<int> m_percent = 0;           // меняют потоки скачивания
    bool m_byHand = false, m_asked = false;
    QTimer m_first, m_every, m_wait;
    std::stop_source m_stop;
    QThreadPool m_pool;
};
