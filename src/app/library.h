#pragma once
// Модели и дополнения (скачать, докачать, удалить), папки на диске, перенос и чистка служебных файлов.
// Всё, что трогает диск, — в стороне. Листы WinDownload, WinTaskDl, WinSetModels, WinSetDisk.
#include "http.h"
#include "storage.h"
#include "tasks.h"
#include <QHash>
#include <QThreadPool>

struct ModelInfo {
    std::string id;                           // имя папки
    const char *section, *title;              // имена надписей
    QString tech;                             // «Qwen3-ASR»
    std::vector<core::RemoteFile> files;      // пусто — модель ещё не выбрана, кнопка серая
    quint64 shown = 0;                        // размер в списке; 0 — «…»
    const char *warn = nullptr;               // «Нужно 32 ГБ оперативной памяти»
    std::vector<std::string> take;            // из архива нужны только файлы с такими концами имён
    bool addon = false;                       // дополнение, а не модель
    bool nvidia = false;                      // нужно только тем, у кого есть видеокарта NVIDIA: остальным не показывается
    const char *about = nullptr;              // серым под названием: зачем это
    quint64 size() const { quint64 n = 0; for (const auto &f : files) n += f.size; return n; }
    std::string version() const;
};
std::vector<ModelInfo> modelCatalogue();

QString sizeText(quint64 bytes, int digits = 3);  // «1,35 ГБ», «208 МБ»; digits — значащих цифр

class Library : public QObject {
    Q_OBJECT
public:
    enum class State { Unknown, Absent, Part, Ready };
    struct Item { State state = State::Unknown; quint64 have = 0, real = 0; };
    // Что начать, когда скачается: само или кнопкой в плашке
    struct Wanted { QString button; std::function<void()> run; std::function<void()> refused{}; QString without{}, brief{}; };      // refused — скачивать не стали; without — вместо «Отмена», brief — пояснение, пока качается
    enum Place { Service, Models, All };      // All — «Данные» целиком: настройки, журнал и всё, что не отдельно
    static constexpr int kLimit = 50, kLimitMin = 5;

    Library(QWidget *window, Settings &settings, Tasks &tasks, const QString &data, std::vector<ModelInfo> models = modelCatalogue());
    ~Library() override;
    void begin();                             // при запуске: закончить прерванный перенос, проверить диск

    const std::vector<ModelInfo> &models() const { return m_models; }
    int find(const std::string &id) const;
    Item item(int i) const { return m_items[size_t(i)]; }
    int taskOf(int i) const { const auto v = m_loading.values(i); return v.isEmpty() ? 0 : v.last(); }  // номер задачи, которая это качает
    QString name(int i) const { return tx(m_models[size_t(i)].title); }
    quint64 modelsSize() const { return m_modelsSize; }
    bool counted() const { return m_counted; }

    void refresh();                           // пересчитать всё в стороне; потом changed()
    // Окно «Для автосубтитров нужно скачать модели»; всё уже есть — действие начинается сразу
    void whenKnown(std::function<void()> f);           // когда посчитано, что уже скачано
    void need(const QString &title, const QString &note, const QList<int> &which, const Wanted &w);
    int download(const QList<int> &which, const QString &note = {}, const Wanted &w = {});
    void askRemove(int i);

    core::fs::path file(int i, const char *name) const { return modelDir(m_models[size_t(i)].id) / name; }
    QString folder(Place p) const;            // пусто — ещё не выбрана
    bool gone() const { return m_gone; }      // диска с моделями нет
    bool locked() const { return m_recovering || m_tasks.busy(); }  // «Дождитесь конца задачи»
    bool moving() const { return m_moving; }
    void choose(Place p);
    bool apart(Place p) const;                // лежит отдельно от «Данных»
    void unite(Place p);                      // вернуть к остальным
    void settle();                            // один раз после обновления до 2.0.3: модели и кэш — в «Данные»
    core::fs::path tempFolder() const;
    std::function<void(const core::fs::path &to)> moveAll;    // перенести «Данные» с перезапуском; пусто — нельзя
    QString problem(Place p) const { return m_problem[p]; }  // причина под строкой
    int limitGb() const;
    void setLimitGb(int gb);
    std::uint64_t freeOnService() const { return m_free; }

    const std::vector<core::CacheItem> &projects() const { return m_projects; }
    void clearProject(const std::string &key);
    void clearProjects();
    QStringList fonts() const { return m_fonts; }
    struct FontSet { QString name; QStringList files; bool used = false; };
    std::function<QList<FontSet>()> fontSets;          // какому шрифту какой файл принадлежит и нужен ли он проекту
    void askFonts();
    void askEverything();
    void projectOpened(const std::string &key, const std::string &name);
    core::fs::path serviceFolder() const;     // папка кэша; пусто — нет

    std::shared_ptr<core::Http> http;         // автотест подставляет свою сеть
    core::FetchOptions fetch;
    core::FolderMove::Options move;
    std::function<QString()> pickFolder;
    std::function<void()> leaving;            // сейчас файлы моделей удалят или перенесут: отпустить их
    quint64 nvidia = 0;                       // память видеокарты NVIDIA, байт; 0 — такой нет
    std::function<std::function<bool()>()> mayStart;  // условие, при котором действие начнётся само
    // Итог задачи: плашка и, если окно не на виду, уведомление Windows
    std::function<void(core::MessageKind, const QString &title, const QString &text, const QList<MessageAction> &, bool sticky, bool download, qint64 ms)> tell;
    Question *question() const { return m_question; }
    class DownloadAsk *asking() const { return m_ask; }

signals:
    void changed();

private:
    struct Outcome { core::FetchResult r; int model = -1; bool begun = false; core::Error disk = core::Error::None; };
    void ask(const QString &title, const QString &text, const QList<Question::Answer> &a);
    void downloaded(const QList<int> &which, const Outcome &o, const QString &note, const Wanted &w, const std::function<bool()> &same, qint64 ms);
    void startMove(const core::fs::path &to, std::uint64_t reserve = 0);
    void put(Place p, const core::fs::path &own);
    void chooseAll(const core::fs::path &chosen);
    core::fs::path usual(Place p) const;      // место внутри «Данных»
    void setFolder(Place p, const core::fs::path &f);
    bool commitFolder(const core::fs::path &to, std::stop_token stop);
    void after(std::function<void()> work, std::function<void()> done = {});
    core::fs::path modelDir(const std::string &id) const;

    QWidget *m_window;
    Settings &m_settings;
    Tasks &m_tasks;
    const core::fs::path m_data;
    const std::vector<ModelInfo> m_models;
    std::vector<Item> m_items;
    QMultiHash<int, int> m_loading;           // модель — её задачи; вторая ждёт, чтобы начать своё действие
    quint64 m_modelsSize = 0, m_free = 0;
    std::vector<core::CacheItem> m_projects;
    QStringList m_fonts;
    QHash<QString, quint64> m_fontSize;
    QString m_problem[3];
    bool m_counted = false, m_gone = false, m_recovering = false, m_moving = false, m_again = false, m_counting = false;
    QPointer<Question> m_question;
    QPointer<class DownloadAsk> m_ask;
    std::string m_open;                       // открытый проект: его служебные файлы сами не удаляются
    std::stop_source m_stop;
    QThreadPool *m_pool;
};

// Лист WinDownload
class DownloadAsk : public Dialog {
public:
    DownloadAsk(QWidget *owner, const QString &title, const QString &note, const QList<QPair<QString, QString>> &rows, const QString &total, std::function<void()> yes);
    void ask();
    void setMetered(const QString &line);
    Button *yes() const { return m_yes; }
    Button *no() const { return m_no; }
    int rows() const { return int(m_names.size()); }

protected:
    void paintEvent(QPaintEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;

private:
    void arrange();
    QList<Label *> m_names, m_sizes;
    Label *m_note, *m_metered = nullptr;
    Button *m_yes, *m_no;
    std::function<void()> m_run;
};
