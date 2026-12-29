#pragma once
// Вкладка «Оформление»: слева картинки, рисунки, водяной знак и обложка, справа настройки выбранного.
// Листы TabDecor, TabDecorEmpty, TabDecorDraw, TabDecorMark, TabDecorCover.
#include "bindmenu.h"
#include "decor.h"
#include "drawing.h"
#include "looktab.h"
#include "protab.h"
#include "smallpic.h"
#include "tabs.h"

// Строка «Картинки и рисунки»: маленький кадр, имя, время начала
class DecorRow : public Control {
public:
    DecorRow(const core::Id &id, const QString &name, const QString &time);
    const core::Id &id() const { return m_id; }
    void setPicked(bool on) { if (on != m_picked) { m_picked = on; update(); } }
    bool picked() const { return m_picked; }
    const QString &name() const { return m_name; }
    std::function<void(QPainter &, const QRectF &)> picture;
    std::function<void(const QPoint &)> onMenu;
    QSize sizeHint() const override { return {200, 37}; }

protected:
    void paintEvent(QPaintEvent *) override;
    void contextMenuEvent(QContextMenuEvent *e) override { if (onMenu) onMenu(e->globalPos()); }

private:
    const core::Id m_id;
    const QString m_name, m_time;
    bool m_picked = false;
};

// «Водяной знак», «Обложка»: кадр, название, состояние, выключатель
class WholeRow : public Control {
public:
    explicit WholeRow(const QString &name);
    void set(const QString &state, bool on);
    void setPicked(bool on) { if (on != m_picked) { m_picked = on; update(); } }
    bool picked() const { return m_picked; }
    QString state() const { return m_state; }
    Switch *toggle() const { return m_switch; }
    std::function<void(QPainter &, const QRectF &)> picture;   // пусто — пунктирная рамка
    std::function<void(bool)> onTurn;
    QSize sizeHint() const override { return {200, 41}; }

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;

private:
    const QString m_name;
    QString m_state;
    Switch *m_switch;
    bool m_on = false, m_picked = false;
};

// Настройки знака: для них он — надпись в маленьком проекте из одной реплики
class MarkTab : public LookTab {
public:
    MarkTab(QWidget *page, Settings &settings, QObject *parent) : LookTab(page, settings, parent, QStringLiteral("markOpen")) {}
    void showMark(const core::Project &p);
    core::WaterMark typed(core::WaterMark m) const;            // с текстом, который ещё печатают
    void focusText();
    TextField *text() const { return m_text; }
    std::function<void(core::WaterMark, const QString &title, const QString &merge)> onMark;
    std::function<void(const core::WaterMark &)> onMarkLive;
    std::function<void(bool)> onTurn;

protected:
    void buildRight() override;
    QString shape() const override;

private:
    QHBoxLayout *number(QBoxLayout *v, const char *name, double min, double max, double low, double high, const char *title, std::function<double(const core::CueStyle &)> read, std::function<void(core::CueStyle &, double)> write, const QString &unit = {}, bool curved = false);
    void change(const char *title, const std::function<void(core::WaterMark &)> &f, const QString &merge = {});
    void follow(const core::Id &mask);                         // знак за маской
    core::Project m_whole;                                     // настоящий проект: маски — в нём
    core::WaterMark m_mark;
    QPointer<TextField> m_text;
};

class DecorTab : public Board {
public:
    enum class What { None, Clips, Drawing, Mark, Cover };
    DecorTab(SidePanel &left, SidePanel &right, Settings &settings, QObject *parent);
    void show(const core::Project &p, const core::Picked &picked, const core::Id &taken, std::int64_t at);
    void setTime(std::int64_t at);
    void choose(What w);                                       // «Водяной знак», «Обложка»
    void setPencil(bool on);                                   // карандаш включён: справа подсказка, пока рисунка нет
    What what() const { return m_what; }
    const std::vector<core::Id> &clips() const { return m_clips; }

    std::function<void(const core::Id &)> onPick;              // пусто — снять выделение
    std::function<void()> onPicture, onPencil, onAll;          // «Картинка», «Рисунок», «Все настройки»
    std::function<void(const core::Id &)> onReplace;
    std::function<void()> onCut;                               // «Убрать фон» или «Вернуть фон» у выделенных
    BindEdit onBind;
    std::function<bool()> cutting;                             // фон как раз убирается
    std::function<void(bool)> onMarkTurn, onCoverTurn;
    std::function<void()> onFrame, onOwn, onChat;              // обложка: «Текущий кадр», «Своя картинка», «Нарисовать в ChatGPT»
    std::function<void(const core::Id &, const QPoint &)> onMenu;
    std::function<double(const core::Id &media)> pictureShape;
    std::function<void(const core::Project &, const letters::Demo &)> onDemo;  // сыграть появление выделенных картинок
    std::function<void()> onDemoEnd;
    std::function<bool()> record;
    std::function<void()> onWhat;                              // выбрали другое: рамка на видео

    // Для проверок
    const QList<DecorRow *> &rows() const { return m_rows; }
    WholeRow *markRow() const { return m_markRow; }
    void fillMark(const core::WaterMark &m);       // строка знака в списке; текст печатают — меняется вместе с ним
    WholeRow *coverRow() const { return m_coverRow; }
    MarkTab *mark() const { return m_mark; }
    AnimPopup *anims() const { return m_anims; }
    SmallPictures &pictures() { return m_small; }
    Button *pictureButton() const { return m_picture; }
    Button *drawButton() const { return m_draw; }

private:
    void buildLeft();
    void buildRight() override;
    void fillWhole();
    void picture(QBoxLayout *v);
    using Restyle = std::function<void(core::CueStyle &)>;
    void dress(core::Project &p, const Restyle &f) const;      // оформление выделенных незапертых картинок
    void openAnims(ComboBox *box);
    void drawing(QBoxLayout *v);
    void cover(QBoxLayout *v);
    std::string signature() const;
    std::int64_t at() const { return core::Grid(m_project).snap(m_at); }
    double unitHigh(const core::Clip &c) const;                // высота «Целиком» в единицах
    core::Picked m_picked;
    core::Id m_taken;
    std::int64_t m_at = 0;
    What m_what = What::None;
    bool m_pencil = false;
    std::vector<core::Id> m_clips;                             // выбранные картинки
    core::Id m_drawing;
    std::string m_built, m_listed;
    SmallPictures m_small;
    Button *m_picture, *m_draw;
    QWidget *m_empty, *m_list, *m_listBox, *m_markPage;
    Label *m_listTitle;
    QList<DecorRow *> m_rows;
    WholeRow *m_markRow, *m_coverRow;
    MarkTab *m_mark;
    QPointer<AnimPopup> m_anims;
};

void paintStrokes(QPainter &p, const QRectF &r, const core::Strokes &s, double aspect);      // рисунок в маленьком кадре, целиком и по середине
