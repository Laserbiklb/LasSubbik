#pragma once
// Шрифты для окна «Шрифты» и поля «Шрифт»: что есть на компьютере, полка избранного и категорий, образцы.
// Файлы читаются в стороне; за папками шрифтов программа следит сама. Правила списка — в core/fontshelf.
#include "face.h"
#include "fontshelf.h"
#include "settings.h"
#include <QFileSystemWatcher>
#include <QHash>
#include <QImage>
#include <QPainterPath>
#include <QTimer>
#include <map>

// Строка этим шрифтом. Буквы, которых в нём нет, видны квадратами; не влезла — многоточие. baseline — где в картинке линия
struct FontPicture { QPainterPath path; double width = 0; };
FontPicture fontPicture(letters::Fonts &fonts, const QString &family, const QString &text, double px, double width = 1e9, bool bold = false, bool italic = false);
// Готовая картинка строки высотой high: буквы посередине
QImage fontLine(letters::Fonts &fonts, const QString &family, const QString &text, double px, const QSize &size, qreal dpr, const QColor &c, bool bold = false, bool italic = false);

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
    void look(bool always = false);                            // проверить папки; переменилось — прочитать заново
    // Каталог бесплатных шрифтов
    bool loadable(const QString &) const { return false; }
    bool loading(const QString &) const { return false; }
    void load(const QStringList &) {}
    QImage sample(const QString &) const { return {}; }
    // Свои файлы
    bool canAdd() const { return false; }
    void addFiles(QWidget *) {}
    std::function<void()> onRead;                              // для проверок

signals:
    void changed();                                            // другой список шрифтов
    void shelfChanged();
    void loads();                                              // начали или кончили качать
    void added(const QStringList &names);

private:
    void watch();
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
