#pragma once
// Окно «Шрифты»: разделы и свои категории, поиск, образцы, примерка на видео, карточка. Листы WinFonts и WinFontsGet.
#include "controls.h"
#include "dialog.h"
#include "fontshop.h"
#include <QSet>

class NameDialog;
QString fontSize(std::uint64_t bytes);                         // «214 КБ», «1,2 МБ»

class FontWindow : public Dialog {
public:
    struct Links {
        QString now, sample;                                   // нынешний шрифт; первая строка реплики
        bool bold = false, italic = false;                     // какими буквами рисовать образцы
        std::function<void(const QString &)> live;             // показать на видео; пусто — прежний. Нет — примерить негде
        std::function<void(const QString &)> apply;
        std::function<void(const QString &)> later;            // применить, когда скачается
        std::function<bool(const QString &)> waits;            // уже ждёт этого
        std::function<void(const QString &font, const QString &sample, const QSize &px, std::function<void(const QImage &)>)> picture;     // кадр ролика с надписью
    };
    FontWindow(QWidget *owner, FontShop &shop, Links links);
    void ask();                                                // размер под экран, посередине окна программы

    struct Row { core::FontLine line; QString name; int top = 0, high = 0; };       // top — от начала списка
    const QList<Row> &rows() const { return m_rows; }
    QStringList shown() const;                                 // «#» — подзаголовок
    int section() const { return m_section; }
    void setSection(int s);
    QRect sectionRect(int s) const;                            // пусто — прокручен
    QRect rowRect(int row) const;
    QRect starRect(int row) const;
    int rowOf(const QString &font) const;
    QString current() const { return m_current; }
    QStringList picked() const;                                // выделенные, сверху вниз
    void setCurrent(const QString &font);
    TextField *find() const { return m_find; }
    TextField *sample() const { return m_sample; }
    Switch *russian() const { return m_russian; }
    Switch *video() const { return m_video; }
    Button *applyButton() const { return m_apply; }
    Button *starButton() const { return m_star; }
    Button *plus() const { return m_plus; }
    Button *toCategory() const { return m_to; }
    Button *addOwn() const { return m_add; }
    Button *loadAll() const { return m_all; }
    QRect loadRect(int row) const;                             // «214 КБ»; пусто — качать нечего
    QList<Button *> chips() const { return m_chips; }
    NameDialog *naming() const { return m_naming; }
    Question *question() const { return m_question; }
    QString emptyText() const;
    QStringList cardLines() const;
    QList<MenuItem> rowMenu(const QString &font);
    QList<MenuItem> sectionMenu(int section);
    QList<MenuItem> categories(const QString &font);
    bool drawn() const { return m_making == 0 && m_want.isEmpty(); }       // все видимые образцы готовы
    static constexpr int kHover = 140;                         // мс до примерки под мышью

protected:
    void paintEvent(QPaintEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;
    void closeEvent(QCloseEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void leaveEvent(QEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    QRect listRect() const;
    QString heading(const core::FontLine &l) const;
    QString title(int section) const;
    QStringList left() const;                                  // не скачано в этом разделе и не качается
    QRect ownRect() const;                                     // свои категории: место прокрутки
    int listHeight() const { return m_rows.isEmpty() ? 0 : m_rows.last().top + m_rows.last().high; }
    int rowAt(const QPoint &p) const;                          // только шрифт; −1 — мимо
    int sectionAt(const QPoint &p) const;
    Qt::Edges edgeAt(const QPoint &p) const;                   // край окна: им меняют размер
    void arrange();
    void rebuild();                                            // список заново, выделение остаётся у тех же
    void place();                                              // карточка
    void settle();                                             // что показать на видео
    void hover(const QPoint &p);
    void step(int by);
    void scrollTo(int row);
    void take();                                               // «Применить»
    void click(int row, Qt::KeyboardModifiers k);
    void setFavorite(const QStringList &fonts, bool on);
    QStringList target(const QString &font) const;             // щёлкнули по выделенному — все выделенные
    void name(const QString &title, const QString &now, int category, const QStringList &put = {});
    void drop(int category);
    void open(const QList<MenuItem> &items, const QPoint &at, int otherY);
    void askPicture();
    QString text() const;                                      // чем рисовать образцы
    const QImage *line(const QString &font, const QString &text, double px, const QSize &size);
    void draw();                                               // следующие образцы — в стороне
    void paintList(QPainter &p);
    void paintSections(QPainter &p);
    void paintCard(QPainter &p);

    FontShop &m_shop;
    const Links m_links;
    QList<Row> m_rows;
    int m_section = core::kAllFonts, m_scroll = 0, m_ownScroll = 0, m_barAt = -1, m_barFrom = 0;
    QString m_current, m_anchor;
    QSet<QString> m_picked;
    int m_hot = -1, m_hotSection = -1, m_dropTo = -1;
    QString m_over, m_tried;                                   // над каким дольше 140 мс; какой сейчас на видео
    QTimer m_hover;
    std::optional<QPoint> m_press;
    int m_pressRow = -1;
    QPoint m_at;                                               // куда донесли
    bool m_drag = false, m_late = false, m_applied = false, m_bar = false, m_hotLoad = false;
    struct Want { QString key, font, text; double px; QSize size; };
    QHash<QString, QImage> m_lines;
    QList<Want> m_want;
    QSet<QString> m_busy;
    int m_making = 0;
    QImage m_picture;
    QString m_pictureOf;
    int m_age = 0;                                             // список шрифтов сменился — образцы устарели
    TextField *m_find, *m_sample;
    Label *m_russianText, *m_videoText;
    Switch *m_russian, *m_video;
    Button *m_plus, *m_add, *m_star, *m_to, *m_cancel, *m_apply, *m_all = nullptr;
    QList<Button *> m_chips;
    QPointer<NameDialog> m_naming;
    QPointer<Question> m_question;
};
