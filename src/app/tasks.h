#pragma once
// Долгие задачи в окне: окно хода, полоска внизу, список «Что сейчас делается», вопросы об остановке.
// Листы WinTaskAsr, WinTaskDl, WinTaskMin, WinTasks, WinTaskStop, WinAskBusy. Порядок и очередь — в core/tasks.
#include "dialog.h"
#include "popup.h"
#include "settings.h"
#include "tasklist.h"
#include "toasts.h"
#include <QTimer>
#include <atomic>
#include <list>
#include <map>
#include <mutex>
#include <stop_token>
#include <thread>

// Слова одной задачи. %1 в вопросах — «43 %»
struct TaskText {
    QString name;                             // «Распознаю речь» — в полоске и списке
    QString note;                             // серое пояснение в окне хода
    QString stopTitle, stopText;              // «Остановить распознавание?»
    QString busyTitle, busyText;              // «Идёт распознавание речи, готово %1»; %1 в тексте — «закрыть проект»
    QString window = {};                      // заголовок окна хода, «Автосубтитры»; пусто — name
};

// То, что видит сама задача в своём потоке
class TaskControl {
public:
    std::stop_token stop() const { return m_stop.get_token(); }
    bool stopped() const { return m_stop.stop_requested(); }
    void part(double p) { std::lock_guard l(m_mutex); m_part = p; }
    void doing(const QString &s) { std::lock_guard l(m_mutex); m_doing = s; }

private:
    friend class Tasks;
    std::stop_source m_stop;
    std::mutex m_mutex;
    double m_part = -1;
    QString m_doing;
};

struct TaskSpec {
    core::TaskGroup group = core::TaskGroup::Hand;
    core::TaskLane lane = core::TaskLane::Free;
    const char *kind = "task";                // свёрнуто или развёрнуто — помнится для вида
    TaskText text;
    bool window = true;                       // есть своё окно хода
    bool project = true;                      // закрытие проекта её прерывает; иначе — только закрытие программы
    bool ask = true;                          // спрашивать о ней, закрывая проект и программу
    int askAfter = 0;                         // мс: раньше останавливается без вопроса
    QString check{};                          // галочка в окне хода
    std::shared_ptr<std::atomic<bool>> checked{};
    std::function<void(TaskControl &)> work;  // в своём потоке
    std::function<void(bool stopped)> done;   // в потоке окна
};

enum class Leaving { Close, Quit, Other };    // закрыть проект, закрыть программу, открыть другой проект

class TaskWindow;
class TaskPopup;

class Tasks : public QObject {
    Q_OBJECT
public:
    static constexpr int kShowAfter = 1000;   // задача короче секунды окна не показывает
    Tasks(QWidget *window, Settings &settings);
    ~Tasks() override;
    int start(TaskSpec spec);
    void askStop(int id);                     // с вопросом; ждущая очереди снимается сразу
    void stop(int id);
    void finish();                            // остановить и дождаться: программа закрывается
    void stopAll();                           // Windows завершает работу
    // Мешает ли что-то закрыть; go зовётся, когда всё прервано
    bool blocks(Leaving l) const;
    void askBusy(Leaving l, std::function<void()> go);

    const core::TaskList &list() const { return m_list; }
    bool running(int id) const { return m_list.find(id); }
    bool busy() const;                        // идёт рендер, ручная задача или загрузка: «Дождитесь конца задачи»
    void openWindow(int id);
    bool hasWindow(int id) const { const auto i = m_runs.find(id); return i != m_runs.end() && i->second.spec.window; }
    void collapse(int id);
    void openList();
    // Для полоски: задачи без открытого окна
    QList<int> inStrip() const;
    bool doing(const char *kind) const { for (const auto &[id, r] : m_runs) if (!qstrcmp(r.spec.kind, kind)) return true; return false; }
    QString line(int id) const;               // «Распознаю речь, 43 %, осталось 2 мин»
    QString state(int id) const;              // «43 %, осталось 2 мин» или «Ждёт видеокарту»
    QString name(int id) const;
    QString windowTitle(int id) const;
    QString doing(int id) const;
    QString note(int id) const;
    const TaskSpec *spec(int id) const;
    QString leftText(int id) const;           // «осталось около 3 мин»
    double part(int id) const;
    bool waiting(int id) const;
    bool stopping(int id) const;
    TaskWindow *windowOf(int id) const;
    TaskPopup *popup() const { return m_popup; }
    Question *question() const { return m_question; }
    std::function<bool()> hasStrip;                           // есть ли куда свернуть окно хода
    std::function<bool(const QString &command)> command;      // общие клавиши из окна хода: при нём можно работать дальше

signals:
    void changed();                           // задача появилась, ушла, окно открыто или свёрнуто
    void ticked();                            // новые проценты

private:
    struct Run {
        TaskSpec spec;
        std::shared_ptr<TaskControl> control = std::make_shared<TaskControl>();
        std::thread thread;
        QPointer<TaskWindow> window;
        QString doing;
        qint64 since = 0;
        bool shown = false, stopping = false;
    };
    void launch(int id);
    void over(int id);
    void tick();
    bool stops(const Run &r, Leaving l) const { return r.spec.ask && (l == Leaving::Quit || r.spec.project); }
    static qint64 now();
    QWidget *m_window;
    Settings &m_settings;
    core::TaskList m_list;
    std::map<int, Run> m_runs;
    QPointer<TaskPopup> m_popup;
    QPointer<Question> m_question;
    int m_asked = 0;                          // о какой задаче вопрос
    std::list<std::pair<QList<int>, std::function<void()>>> m_after;
    QTimer m_timer;
    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
};

class TaskWindow : public Dialog {
public:
    TaskWindow(QWidget *owner, Tasks &tasks, int id);
    void refresh();
    void finish();                            // задача кончилась — без вопроса
    int id() const { return m_id; }
    Button *stopButton() const { return m_stop; }
    Button *minButton() const { return m_min; }
    CheckBox *check() const { return m_check; }
    QString percentText() const { return m_percent->text(); }
    QString leftText() const { return m_left->text(); }
    QString doingText() const { return m_doing->text(); }

protected:
    void closeEvent(QCloseEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;

private:
    void arrange();
    Tasks &m_tasks;
    const int m_id;
    bool m_over = false;
    Label *m_percent, *m_left, *m_doing, *m_note;
    ProgressBar *m_bar;
    Button *m_stop, *m_min;
    CheckBox *m_check = nullptr;
};

// Список над строкой внизу
class TaskPopup : public Popup {
public:
    TaskPopup(QWidget *window, Tasks &tasks);
    void rebuild();
    void refresh();
    QList<Button *> stopButtons() const;
    QList<QWidget *> rows() const;
    void place();

private:
    struct Row { int id; QWidget *box; Label *name, *state; ProgressBar *bar; Button *stop; };
    QWidget *m_window;
    Tasks &m_tasks;
    QList<Row> m_rows;
};

// Полоска в строке подсказок
class TaskStrip : public QWidget {
public:
    TaskStrip(Tasks &tasks, QWidget *parent);
    int need() const { return m_need; }       // ширина, 0 — задач нет
    void refresh();
    QString text() const { return m_text->text(); }
    Button *side() const { return m_side; }   // «Остановить» или «Ещё 2»

protected:
    void resizeEvent(QResizeEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;

private:
    void open();
    Tasks &m_tasks;
    Label *m_text;
    ProgressBar *m_bar;
    Button *m_side;
    int m_need = 0, m_barWidth = 120;
    bool m_many = false;
};
