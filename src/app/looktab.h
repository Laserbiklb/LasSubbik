#pragma once
// Правая панель «Субтитров»: чей вид меняется, стиль, шрифт, размер, обводка, тень, фон, место. Лист TabSubs.
#include "animpopup.h"
#include "board.h"
#include "cuekeys.h"
#include "stack.h"
#include <QPointer>

class StyleTile;

class LookTab : public Board {
public:
    // key — под каким именем помнятся открытые разделы
    LookTab(QWidget *page, Settings &settings, QObject *parent, const QString &key = QStringLiteral("lookSections"));
    // Проект или выбор изменились; current — та реплика, по которой щёлкнули последней
    void show(const core::Project &p, const core::Picked &picked, const core::Id &current);
    core::Level level() const { return m_level; }
    void setLevel(core::Level l);
    core::CueStyle style() const { return styleIn(m_project); }            // что показывают поля
    QList<StyleTile *> tiles() const { return m_tiles; }
    QList<MenuItem> menu();                                    // «…» справа от стилей
    void put(const core::CueStyle &s);                         // выбрать стиль
    void allStyles(QWidget *at);
    void timeMoved();                                          // курсор времени: у надписи с ключами другие числа
    AnimPopup *anims() const { return m_anims; }
    std::function<core::KeyPlace()> where;                     // курсор времени и запись ключей
    std::function<void(const core::Project &, const letters::Demo &)> onDemo;  // сыграть анимации на видео, время стоит
    std::function<void()> onDemoEnd;
    std::function<void(const QString &)> onHint;
    std::function<void(std::function<void(const QString &)>)> askName;         // «Сохранить стиль…»
    std::function<void()> onNewStyle;                          // сменился стиль для новых проектов

    // Свои стили — в настройках программы
    static std::vector<core::NamedStyle> own(const Settings &s);
    static core::Json forNew(const Settings &s);               // общий вид нового проекта; пусто — исходный

protected:
    void buildRight() override;
    virtual QString shape() const;                             // от чего зависит состав панели
    void whose(QBoxLayout *v);                                 // «Все», «Персонаж», «Реплика»
    void settle();                                             // готовую панель — на страницу
    void pickFont(ComboBox *box);
    bool closed() const { return m_all && m_picked.empty() && m_level != core::Level::All; }      // выбранное заперто
    core::CueStyle styleIn(const core::Project &p) const;
    core::KeyPlace place() const { return where ? where() : core::KeyPlace{}; }
    void openAnims(ComboBox *box, core::AnimPart part = core::AnimPart::In);
    void set(const char *title, const core::Restyle &f, const QString &merge = {});
    void color(QHBoxLayout *h, const char *name, const char *title, std::function<std::string &(core::CueStyle &)> at);
    std::vector<core::NamedStyle> row() const;                 // четыре в ряду: последние свои, потом готовые
    void keep(const std::vector<core::NamedStyle> &all);
    void remember(const QString &name);
    std::shared_ptr<const core::Person> person(bool *all = nullptr) const;     // чей персонаж показать; all — все выбранные его
    QWidget *m_page;
    core::Picked m_picked;                                     // незапертые
    core::Id m_current;
    core::Level m_level = core::Level::All;
    QString m_shape;
    int m_all = 0;                                             // выбрано всего

private:
    QList<StyleTile *> m_tiles;
    QPointer<AnimPopup> m_anims;
};

// Образец стиля «Аа»
class StyleTile : public Control {
public:
    StyleTile(const core::CueStyle &s, const QString &name, QWidget *parent = nullptr);
    QSize sizeHint() const override { return {36, 28}; }
    void setOn(bool on) { m_on = on; update(); }
    bool on() const { return m_on; }
    std::function<void(const QPoint &)> onMenu;

protected:
    void paintEvent(QPaintEvent *) override;
    void contextMenuEvent(QContextMenuEvent *e) override { if (onMenu) onMenu(e->globalPos()); }

private:
    core::CueStyle m_style;
    bool m_on = false;
};

// Выбор шрифта: недавние, поиск, список; каждое имя — своим шрифтом
class FontPopup : public Popup {
public:
    FontPopup(QWidget *parent, const QStringList &recent, const QString &now, std::function<void(const QString &)> pick);
    void openAt(QWidget *box);
    TextField *find() const { return m_find; }
    QStringList shown() const { return m_shown; }
    static QStringList all();                                  // шрифты компьютера, по алфавиту

protected:
    void paintEvent(QPaintEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void filter();
    void step(int by);
    void take(int row);
    QRect list() const;
    int rowAt(const QPoint &p) const;
    const QStringList m_recent;
    const QString m_now;
    std::function<void(const QString &)> m_pick;
    QStringList m_shown;                                       // пустая строка — черта после недавних
    TextField *m_find;
    int m_scroll = 0, m_hot = -1;
};
