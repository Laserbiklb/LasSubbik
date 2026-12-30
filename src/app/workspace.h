#pragma once
// Открытый проект и всё вокруг него: открыть, сохранить, спросить, закрыть, восстановить, последние проекты.
// Файлы читаются и пишутся в фоне, окно не ждёт.
#include "compound.h"
#include "dialog.h"
#include "session.h"
#include "settings.h"
#include "startscreen.h"
#include "tasks.h"
#include "toasts.h"
#include <list>
#include <QElapsedTimer>
#include <QTimer>

class Workspace : public QObject {
    Q_OBJECT
public:
    static constexpr int kRecent = 8, kPlaces = 40;
    Workspace(QWidget *window, Settings &settings, Messages &messages, const QString &data);
    ~Workspace() override;
    static QString defaultData();             // папка Data внутри «Данных»

    core::Session &session() { return *m_session; }
    // То, что открыто на таймлайне: весь ролик или содержимое составного клипа. Правят это же: edit сам вернёт на место
    const core::Project &project() const;
    const core::Project &whole() const { return m_session->doc.project(); }     // всё целиком: для файла, сборки, проверок
    const core::Project &film() const { return m_filmer.look(whole(), {}); }    // весь ролик, что бы ни было открыто: для рендера
    core::Id at() const;                      // какой составной открыт; пусто — весь ролик
    void openAt(const core::Id &media);
    bool editWhole(core::Project p, const QString &title, const QString &mergeKey = {}, const core::Project *back = nullptr);       // правка не только открытого: размер, частота, громкость к −14
    bool hasProject() const { return !m_session->empty(); }
    QString name() const;                     // «интервью» или «Новый проект»
    bool busy() const { return m_busy; }      // проект читается

    bool edit(core::Project p, const QString &title, const QString &mergeKey = {});
    void undo();
    void redo();
    void goTo(int step);
    std::function<void(const core::fs::path &data)> onDrop;    // несохранённая работа этого проекта не нужна
    std::function<bool()> refuse;             // правда — сейчас править и сохранять нельзя (идёт запись)
    std::function<bool(const core::Project &)> allow;          // ложь — этой правки сейчас нельзя: маска занята слежением
    std::function<bool()> later;              // правда — сохранять самим пока рано: идёт запись с микрофона
    static void allowAutosave(bool on);       // сама программа включает, автотесты — только свои
    bool savesItself() const;                 // этот проект сохраняется сам
    void autosaveChanged();                   // настройку поменяли
    void whenIdle(std::function<void()> f);   // когда допишется проект
    std::function<void()> onUndo;             // сейчас будет отмена, повтор или переход по истории

    void open(const QString &path = {});      // пусто — спросить файл
    std::function<void(const QString &zip)> onArchive;     // архив «Собрать проект»: сначала распаковать
    void save(std::function<void()> then = {});
    void saveAs(std::function<void()> then = {});
    // Идёт задача — вопрос о ней, потом «Сохранить?»; проект закрыт — then
    void leave(std::function<void()> then, Leaving how = Leaving::Close);
    std::function<bool(Leaving how, std::function<void()> again)> onLeave;  // true — ещё рано, again — когда можно
    void restore(int i);
    void resume(const QString &id, const QString &path);  // после падения: этот проект сразу, без вопроса
    std::function<void(Dialog *over)> onReport;            // «Отправить отчёт» в окне ошибки
    void discard(int i);
    void restore(const core::Pending &p);     // текущий проект закрывается как обычно, потом восстанавливается эта работа
    std::function<void()> onRisk;             // сейчас начнётся восстановление: если программа упадёт, это заметят
    const core::fs::path &lastFile() const { return m_lastFile; }  // закрытый последним; пусто — его не сохраняли
    void removeRecent(int i);
    QString frameFile(const QString &project) const;       // кадр для карточки: картинка в папке данных, сам проект не тяжелеет
    void refreshStart();                      // перечитать, что восстановить и какие файлы пропали

    const QList<RecentProject> &recent() const { return m_recent; }
    const std::vector<core::Pending> &pending() const { return m_pending; }          // несохранённая работа после сбоя
    QList<PendingWork> work() const;
    bool firstTime() const;                   // проектов ещё не было
    Question *question() const { return m_question; }
    int undoLimit() const;
    void undoLimitChanged();                  // больше — сразу, меньше — при сохранении

    // Окна Windows «Открыть» и «Сохранить как»; автотест подставляет свои
    std::function<QString()> pickOpen;
    std::function<QString(const QString &suggested)> pickSave;
    std::function<QJsonObject()> placeNow;    // где остановились
    std::function<void(const QJsonObject &)> placeBack;

signals:
    void saved();
    void openedProject();                     // открыт или восстановлен
    void changed();                           // проект, его имя или «сохранено»
    void startChanged();

private:
    mutable core::Viewer m_viewer, m_filmer;
    mutable core::Id m_at;
    struct Opening;
    void ask(const QString &title, const QString &text, const QList<Question::Answer> &a, const QString &check = {}, std::function<void()> cancel = {}, const Question::Extra &extra = {});
    void background(std::function<void()> work, std::function<void()> done);
    int unsavedRecordings() const;
    void write(const QString &path, std::function<void()> then, bool quiet = false);     // quiet — сама: без вопросов и окон
    void planAutosave();
    void autosave();
    void openRead(std::shared_ptr<Opening> o);
    void openCopy(std::shared_ptr<Opening> o);
    void openWork(std::shared_ptr<Opening> o);
    void openRestored(std::shared_ptr<Opening> o);
    Question::Extra failure(core::Error e);
    void openLock(std::shared_ptr<Opening> o);
    void openNow(std::shared_ptr<Opening> o);
    void opened();
    void openFailed(const QString &path, core::Error e);
    void takeWork(const core::Pending &p);
    void addRecent(const QString &path);
    void storeRecent();
    void remember();
    void trouble(core::Error e);
    void cloudWarning();

    QWidget *m_window;
    Settings &m_settings;
    Messages &m_messages;
    const core::fs::path m_data;
    std::unique_ptr<core::Session> m_session;
    QPointer<Question> m_question;
    QList<RecentProject> m_recent;
    std::vector<core::Pending> m_pending;
    std::vector<std::function<void()>> m_idle;
    std::list<std::thread> m_threads;
    bool m_busy = false;
    int m_trouble = 0, m_restored = 0, m_stuck = 0;            // m_stuck — «сам не сохранился»
    QTimer m_auto;
    QElapsedTimer m_dirtyFor, m_told;         // с первой несохранённой правки; с прошлого saved()
    std::int64_t m_editSeen = 0;
    bool m_quiet = false;                     // сохранялся сам, а saved() ещё не было
    core::fs::path m_lastFile;
};

QString reasonText(core::Error e, const QString &path);  // «На диске D: кончилось место.»
