#pragma once
// Вкладка «Чистка кадра»: слева новая маска и список, справа настройки выбранных. Листы TabClean, TabCleanPro, StCleanEmpty, StCleanDraw, AllMask.
#include "arrange.h"
#include "bindmenu.h"
#include "board.h"
#include "follow.h"
#include "mask.h"
#include "popup.h"
#include "tabs.h"
#include "tracks.h"
#include <QImage>
#include <QPointer>
#include <map>

core::WayNames wayNames();                                     // «Стереть», «Размытие», «Цвет», «Маска для привязки»
QString maskName(const core::MaskLook &l, int number);         // чей текст закрывает, иначе способ; у одинаковых — « (1)»

// Маски могут закрывать каждую вшитую реплику фильма: строки рисуются только те, что видно
class MaskList : public QWidget {
public:
    static constexpr int kRow = 37, kStep = 38;
    struct Row { core::Id id; QString name, time; bool on = true; bool operator==(const Row &) const = default; };
    explicit MaskList(QWidget *parent = nullptr, int step = kStep);      // step — от строки до строки
    void setRows(std::vector<Row> rows);
    void setPicked(const core::Picked &p);
    const std::vector<Row> &rows() const { return m_rows; }
    QRect rowRect(int i) const { return {0, i * m_step, width(), kRow}; }
    std::function<void(const core::Id &, bool more)> onPick;   // more — с Ctrl: к уже выбранным
    std::function<void(const core::Id &, const QPoint &)> onMenu;
    std::function<QImage(const core::Id &)> picture;
    std::function<void(QPainter &, const QRectF &, const core::Id &)> paint;       // вместо picture: рисует сам
    QSize sizeHint() const override { return {200, tall()}; }

protected:
    void paintEvent(QPaintEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void leaveEvent(QEvent *) override { m_hot = -1; update(); }
    void contextMenuEvent(QContextMenuEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void focusInEvent(QFocusEvent *) override { update(); }
    void focusOutEvent(QFocusEvent *) override { update(); }

private:
    int at(const QPoint &p) const { const int i = p.y() < 0 || p.y() % m_step >= kStep ? -1 : p.y() / m_step; return i < int(m_rows.size()) ? i : -1; }
    int tall() const { return m_rows.empty() ? 0 : int(m_rows.size()) * m_step - (m_step - kStep); }
    const int m_step;
    void reveal(int i);
    std::vector<Row> m_rows;
    core::Picked m_picked;
    int m_hot = -1;
};

class CleanTab : public Board {
public:
    enum class Pen { None, Pencil, Eraser };
    enum class Pull { None, Corners, Mesh };
    CleanTab(SidePanel &left, SidePanel &right, Settings &settings, QObject *parent);
    void show(const core::Project &p, const core::Picked &picked, const core::Id &taken, std::int64_t at);
    void setTime(std::int64_t at);
    void setDraw(std::optional<core::MaskForm> form, bool object = false);          // рисуют новую: справа объяснение; object — «По объекту»
    // Слежение за маской: доля, «осталось около 8 с»; пусто — не идёт
    struct Following { core::Id mask; double part = 0; QString left; bool waiting = false; };
    void setFollowing(std::optional<Following> f);
    void setDots(bool on);                                     // включены «Точки»
    void setPen(Pen p);
    double brush() const;                                      // радиус, единицы
    const std::vector<core::Id> &masks() const { return m_masks; }     // выбранные, текущая — m_main
    const core::Id &main() const { return m_main; }
    bool keyed() const { return m_keyed; }                     // у выбранной есть ключи: кнопка «Ставить ключи…» видна и без «Профи»
    void framesReady() { m_list->update(); }                   // можно снова собирать маленькие кадры
    void framesLost();                                         // начатые уже не придут

    std::function<void(const core::Id &, bool more)> onPick;
    std::function<void(core::MaskForm)> onDraw;                // нажали фигуру; повторно — «Отмена»
    std::function<bool()> canBest;                             // то же про «Максимум»
    std::function<bool()> canGood;                             // «Стереть», «Хорошо»: есть чем или можно скачать
    std::function<void()> onObject;                            // «По объекту»
    std::function<void(bool back)> onFollow;
    std::function<void()> onStopFollow, onTry;                 // «Остановить», «Проверить на кадре»
    std::function<void(bool)> onDots;
    std::function<void()> onCancel;
    std::function<void(Pen)> onPen;
    std::function<void()> onTake;                              // «Взять с видео»
    std::function<void(const QString &)> onHint;
    std::function<void(const core::Id &, const QPoint &)> onMenu;
    std::function<bool()> record;
    BindEdit onBind;
    std::function<void(const core::Id &)> onRider;             // щёлкнули по тому, кто едет за маской
    QList<MenuItem> attachMenu() const;                        // что на этом кадре можно прицепить
    RiderList *riders() const { return m_riders; }
    // Кадр ролика w × h: ложь — сейчас нельзя, спросят потом. Зовёт done всегда, пустая — не вышло
    std::function<bool(const core::Project &, std::int64_t at, int w, int h, std::function<void(const QImage &)> done)> shoot;

    enum class Track { Object, Plane, Form };
    Track trackWay() const;                                    // «Как следить»: один на все маски

    // Для проверок
    MaskList *list() const { return m_list; }
    Button *shapeButton(core::MaskForm f) const { return m_shapes[int(f)]; }
    Button *objectButton() const { return m_shapes[3]; }
    bool byObject() const { return m_draw && m_object; }
    std::optional<core::MaskForm> drawing() const { return m_draw; }
    int smalls() const;                                        // сколько маленьких кадров готово

private:
    struct Small { std::shared_ptr<const core::Mask> mask; std::vector<std::shared_ptr<const core::Clip>> under; QImage image; bool busy = false; };
    void buildLeft();
    void buildRight() override;
    void settings(QBoxLayout *v);
    void tracking(QBoxLayout *v);
    void followGo(QBoxLayout *b);
    bool busy() const { return m_following && m_following->mask == m_main; }
    void attached(QBoxLayout *v);
    void leadBoxes(QBoxLayout *v);
    std::map<core::Id, core::MaskWay> m_before;                // каким был способ до «Не закрывать, только вести»
    std::string signature() const;
    std::shared_ptr<const core::Mask> main_() const { return m_project.get<core::Mask>(m_main); }
    core::MaskLook look() const { const auto m = main_(); return m ? core::lookOf(*m) : core::MaskLook{}; }
    std::int64_t at() const { return core::Grid(m_project).snap(m_at); }
    template <class T> std::optional<T> same(const core::Project &p, const std::function<T(const core::MaskLook &)> &get) const;
    void change(const char *title, const std::function<void(core::MaskLook &)> &f, const QString &merge = {});
    void every(core::Project &p, const std::function<void(core::MaskLook &)> &f) const;
    QImage smallOf(const core::Id &id);

    core::Picked m_picked;
    std::vector<core::Id> m_masks;
    core::Id m_main;
    std::int64_t m_at = 0;
    std::optional<core::MaskForm> m_draw;
    Pen m_pen = Pen::None;
    bool m_keyed = false, m_asking = false;
    std::string m_built;
    std::optional<Following> m_following;
    core::Id m_asked;                                          // нажали «Следить за предметом»: раздел виден и до слежения
    bool m_object = false, m_dots = false;
    Button *m_shapes[4];
    QWidget *m_empty, *m_box;
    Label *m_count;
    QPointer<RiderList> m_riders;
    MaskList *m_list;
    std::map<core::Id, Small> m_small;
    struct Under { std::int64_t at = INT64_MIN; std::vector<std::shared_ptr<const core::Clip>> clips; };
    std::map<core::Id, Under> m_under;                         // что под маской на её первом кадре
    core::Project m_underOf, m_listOf;                         // для какого проекта это посчитано и собран список
    bool m_listed = false;
};
