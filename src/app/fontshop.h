#pragma once
// Шрифты для окна «Шрифты» и поля «Шрифт»: что есть на компьютере, полка избранного и категорий, образцы.
// Файлы читаются в стороне; за папками шрифтов программа следит сама. Правила списка — в core/fontshelf.
#include "download.h"
#include "face.h"
#include "fontshelf.h"
#include "settings.h"
#include <QFileSystemWatcher>
#include <QHash>
#include <QPointer>
#include <QSet>
#include <QImage>
#include <QSize>
#include <QPainterPath>
#include <QTimer>
#include <map>
#include <set>

// Строка этим шрифтом. Буквы, которых в нём нет, видны квадратами; не влезла — многоточие. baseline — где в картинке линия
struct FontPicture { QPainterPath path; double width = 0; };
FontPicture fontPicture(letters::Fonts &fonts, const QString &family, const QString &text, double px, double width = 1e9, bool bold = false, bool italic = false);
// Готовая картинка строки высотой high: буквы посередине
QImage fontLine(letters::Fonts &fonts, const QString &family, const QString &text, double px, const QSize &size, qreal dpr, const QColor &c, bool bold = false, bool italic = false);

class Question;
class Tasks;

class FontShop : public QObject {
    Q_OBJECT
public:
    explicit FontShop(Settings &settings, QObject *parent = nullptr);
    ~FontShop() override;
    const std::vector<core::FontInfo> &fonts() const { return m_fonts; }
    const core::FontInfo *find(const QString &name) const;
    bool ready() const { return m_ready; }                     // список прочитан
    bool here(const QString &name);                            // и по старым именам вроде «Segoe UI Semibold»; не знает — спросит в стороне
    QStringList names() const;                                 // что есть, по алфавиту
    QStringList recent(int most = 5) const;                    // недавние из тех, что есть

    const core::FontShelf &shelf() const { return m_shelf; }
    void change(const std::function<void(core::FontShelf &)> &f);
    void used(const QString &name) { change([&](core::FontShelf &s) { s.used(name.toStdString()); }); }

    void setFolder(const QString &models);                     // папка моделей: шрифты LasSubbik 2 — в ней, в «Fonts»
    QString folder() const { return m_folder; }
    // Файлы из старой программы: новыми не считаются, имеющиеся пропускаются, занятое имя получает « (2)»
    void takeQuiet(const QStringList &files, std::function<void(int taken, const QStringList &failed)> done);
    void look(bool always = false);                            // проверить папки; переменилось — прочитать заново
    // Каталог бесплатных шрифтов
    struct Net {
        Tasks *tasks = nullptr;
        std::function<std::shared_ptr<core::Http>()> http;     // автотест подставляет свою сеть
        core::FetchOptions options{1, std::vector<int>(9, 2000), 50000000, 0, {}};         // десять попыток, адреса по очереди
        std::function<void(const QString &)> tell;             // плашка о неудаче
    } net;
    void readCatalog(const QByteArray &json);                  // до первого чтения; автотест подставляет свой
    bool loadable(const QString &name) const;
    bool loading(const QString &name) const { return m_loading.contains(name); }
    void load(const QStringList &names);                       // одной задачей, по порядку
    static constexpr QSize kSampleSize{228, 40};               // образцы каталога нарисованы заранее, вдвое крупнее
    QImage sample(const QString &name);                        // белым; пусто — ещё читается
    // Свои файлы: копируются в папку, о повторах — вопрос
    bool canAdd() const;
    void addFiles(QWidget *owner);
    std::function<QStringList(QWidget *)> pickFiles;
    Question *question() const;
    QStringList filesOf(const QString &family) const { return m_files.value(family.toLower()); }       // какие файлы папки в нём
    std::function<void()> onRead;                              // для проверок

signals:
    void changed();                                            // другой список шрифтов
    void shelfChanged();
    void loads();                                              // начали или кончили качать
    void failed(const QStringList &names);                     // не скачались или остановили
    void added(const QStringList &names);

private:
    struct CatalogFont { QString name; int group = 0, faces = 0, row = 0; std::uint64_t size = 0; std::vector<core::RemoteFile> files; bool ready = false, russian = true; };
    struct Adding;
    const CatalogFont *catalog(const QString &name) const;
    void merge();
    void addNext();
    void addOver();
    void watch();
    std::vector<CatalogFont> m_catalog;
    QSet<QString> m_loading, m_arrived;                        // качаются; докачались, но список ещё не прочитан
    QStringList m_added;                                       // свои: положены, но список ещё не прочитан
    QImage m_samples;
    bool m_sampling = false;
    std::shared_ptr<Adding> m_adding;
    QPointer<QObject> m_ask;
    std::set<std::string> m_fresh;                             // добавлены только что: новые, даже если были
    QHash<QString, QStringList> m_files;
    Settings &m_settings;
    core::FontShelf m_shelf;
    std::vector<core::FontInfo> m_fonts;
    std::map<std::string, std::int64_t> m_seen;                // когда появился; 0 — был всегда
    bool m_ready = false, m_known = false, m_busy = false, m_again = false, m_force = false;
    QString m_folder, m_file;                                  // папка шрифтов; где записано, когда какой появился
    QByteArray m_mark;                                         // что лежало в папках в прошлый раз
    QHash<QString, bool> m_other;                              // имена не из списка: есть ли такой
    QFileSystemWatcher m_watch;
    QTimer m_calm;
};
