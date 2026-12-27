#pragma once
// Правая панель «Субтитров»: чей вид меняется, стиль, шрифт, размер, обводка, тень, фон, место. Лист TabSubs.
#include "animpopup.h"
#include "board.h"
#include "cuekeys.h"
#include "stack.h"
#include <QPointer>

class StyleTile;
class FontShop;

class LookTab : public Board {
public:
    // key — под каким именем помнятся открытые разделы
    LookTab(QWidget *page, Settings &settings, QObject *parent, const QString &key = QStringLiteral("lookSections"));
    // Проект или выбор изменились; current — та реплика, по которой щёлкнули последней
    void show(const core::Project &p, const core::Picked &picked, const core::Id &current);
    core::Level level() const { return m_level; }
    const core::Picked &picked() const { return m_picked; }
    void setLevel(core::Level l);
    core::CueStyle style() const { return styleIn(m_project); }            // что показывают поля
    QList<StyleTile *> tiles() const { return m_tiles; }
    QList<MenuItem> menu();                                    // «…» справа от стилей
    void put(const core::CueStyle &s);                         // выбрать стиль
    void allStyles(QWidget *at);
    virtual void timeMoved();                                          // курсор времени: у надписи с ключами другие числа
    AnimPopup *anims() const { return m_anims; }
    core::Id current() const { return m_current; }
    core::Project withFont(const QString &name) const;         // проект, каким он станет с этим шрифтом
    bool setFont(const QString &name, bool recent = true);     // шаг отмены; ложь — сейчас нельзя
    QList<MenuItem> fontMenu();                                // недавние и «Все шрифты…»; пусто — недавних нет
    FontShop *fonts = nullptr;
    std::function<void()> onFontMenu;                          // открылось меню недавних: пауза
    std::function<void()> onFonts;                             // окно «Шрифты»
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
    virtual core::CueStyle styleIn(const core::Project &p) const;
    virtual void restyle(core::Project &p, const core::Restyle &f) const;
    std::vector<core::Id> along() const { return m_level == core::Level::Cue ? m_along : std::vector<core::Id>(); }      // картинки, выбранные вместе с надписями: вид персонажа и общий их не касаются
    virtual std::vector<core::Id> pictures() const { return {}; }              // правится вид картинок, а не реплик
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
    std::vector<core::Id> m_along;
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
