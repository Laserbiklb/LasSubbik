#pragma once
// Таймлайн целиком: полоса инструментов, названия дорожек, линейка с дорожками, прокрутка и масштаб.
#include "comptabs.h"
#include "options.h"
#include "meter.h"
#include "mixer.h"
#include "transport.h"
#include <array>
#include "sequence.h"
#include "timeline.h"
#include "levelgrip.h"
#include "montage.h"
#include "keyrules.h"
#include "keywindows.h"
#include "placing.h"
#include "tracktools.h"
#include "tracks.h"
#include <QGuiApplication>
#include <QPointer>
#include <QTimer>
#include <map>
#include <memory>
#include <set>

// Названия дорожек слева: имя, глаз или динамик, замок. Имя тянут — дорожка переставляется, нижний край — меняется высота
class TrackHeads : public QWidget {
public:
    explicit TrackHeads(QWidget *parent) : QWidget(parent) { setMouseTracking(true); }
    void set(std::shared_ptr<const core::Rows> rows, std::vector<core::Lane> lanes, int scroll);
    void rename(const core::Id &id);           // поле на месте имени
    TextField *field() const { return m_field; }
    bool busy() const { return m_grab == Grab::Move || m_grab == Grab::Height || m_grab == Grab::Volume; }
    bool cancel();                             // Esc: ложь — отменять нечего
    void letGo() { if (m_grab == Grab::Move) { m_grab = Grab::No; m_line = -1; unsetCursor(); } }      // проект сменился: прежний порядок уже не к месту
    std::function<void(QWheelEvent *)> onWheel;
    std::function<void(const core::Id &, bool lock)> onToggle;         // глаз с динамиком или замок
    std::function<void(const core::Id &, const QString &)> onRename;
    std::function<void(const core::Id &, int line, bool drop)> onMove; // line — выше какой строки; −1 — отменили
    std::function<void(const core::Id &, int height, bool drop)> onHeight;     // 0 — автоматическая, −1 — отменили
    std::function<void(const core::Id &, const QPoint &global)> onMenu;
    std::function<bool()> refuse;
    std::function<void(const core::Id &, double db, bool drop)> onVolume;      // NaN — отменили
    std::function<void(const core::Id &, double by)> onVolumeStep;             // колесо, дБ
    // Уровни звуковых дорожек, усиление; правда — ещё не погасли
    bool step(const std::vector<sound::TrackPeak> &peaks, double seconds, bool playing);
    double level(const core::Id &id) const { const auto i = m_needles.find(id); return i == m_needles.end() ? sound::Needle::kFloor : i->second[0].level(); }
    static QString volumeText(double db);      // «−3,5 дБ»
    void setPlain(bool on) { if (on != m_plain) { m_plain = on; update(); } }     // вкладка «Звук»: громкость и уровни — в ней самой
    std::function<void(const core::Id &)> onTouch;     // нажали на название
    void setCurve(int row, const QString &name) { m_curveRow = row; m_curveName = name; update(); }     // полоска кривой под этой дорожкой; −1 — нет
    std::function<void()> onCurveClose;

protected:
    void paintEvent(QPaintEvent *) override;
    void wheelEvent(QWheelEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void leaveEvent(QEvent *) override { m_over = {-1, None}; m_wheel = {}; update(); }
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    enum Part { None, Name, Eye, Lock, Edge, Volume, Meter };
    enum class Grab { No, Pressed, Move, Height, Volume };
    struct Place { int row = -1; Part part = None; bool operator==(const Place &) const = default; };
    Place at(const QPoint &p) const;
    const core::Track *track(int row) const { return row >= 0 && m_rows && row < int(m_rows->rows.size()) ? m_rows->rows[std::size_t(row)]->track.get() : nullptr; }
    void closeField(bool keep);
    Place m_over, m_down;
    Grab m_grab = Grab::No;
    QPoint m_from;
    int m_height = 0, m_line = -1;
    std::map<core::Id, std::array<sound::Needle, 2>> m_needles;
    double m_place = 0, m_live = 0;            // положение ползунка в тяге, 0…1; громкость сейчас
    int m_lastX = 0;
    bool m_plain = false;
    core::Id m_wheel;                          // по ползунку щёлкнули и мышь с него не уходила: его крутит колесо
    QPointer<TextField> m_field;
    core::Id m_renaming, m_held;
    int m_curveRow = -1;
    QString m_curveName;
    QRect curveCross() const;                  // крестик полоски
    bool m_crossHot = false;
    std::shared_ptr<const core::Rows> m_rows, m_baseRows;      // base — какими были, когда дорожку взяли: сама она уже стоит на новом месте
    std::vector<core::Lane> m_lanes, m_baseLanes;
    int m_scroll = 0;
};

// Прокрутка по времени внизу
class TimeBar : public QWidget {
public:
    explicit TimeBar(QWidget *parent) : QWidget(parent) { setAttribute(Qt::WA_Hover); }
    void set(double from, double to);          // какая доля видна, 0–1; вся — полоски нет
    QRectF thumb() const;
    std::function<void(double from)> onMove;   // левый край, доля
    std::function<void(QWheelEvent *)> onWheel;
    bool dragging() const { return m_drag >= 0; }

protected:
    void wheelEvent(QWheelEvent *e) override { if (onWheel) onWheel(e); }
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *) override { m_drag = -1; update(); }
    bool event(QEvent *e) override;

private:
    double m_from = 0, m_to = 1, m_drag = -1;
};

class TimelinePanel : public QWidget {
public:
    TimelinePanel(engine::Engine &engine, Commands &commands, QWidget *parent = nullptr);
    ToolStrip *strip() const { return m_strip; }
    EngineView *view() const { return m_view; }
    TrackHeads *heads() const { return m_heads; }
    TimeBar *bar() const { return m_bar; }
    Slider *scale() const { return m_scale; }
    void setPlayer(Player &p, Settings &s);
    // Другой проект (id) — вид с начала; прежний — вид на месте
    void setProject(const core::Project &p, const core::Id &id);
    void setLost(std::set<core::Id> media);    // файлы, которых нет на месте
    void setLive(const core::Id &clip, std::vector<std::int64_t> at);      // ромбики по ходу слежения; пусто — нет
    void setStripes(std::vector<engine::TimelineScene::Stripe> s);   // кэш собранных кадров на линейке
    void fitAll();                             // «Показать весь таймлайн»
    const core::Rows &rows() const { return *m_rows; }
    const std::vector<core::Lane> &lanes() const { return m_lanes; }
    // Что видно сейчас, с учётом слежения и плавного перехода
    core::TimeView shown() const;
    core::TimeView aim() const { return m_aim; }
    void setView(const core::TimeView &v, int ms = 0);   // ms — за сколько доехать
    bool dragging() const { return m_grab == Grab::Cursor; }
    bool arranging() const { return m_grab == Grab::Move || m_grab == Grab::Trim || m_grab == Grab::Frame; }
    bool busy() const { return m_grab != Grab::None || m_heads->busy(); }      // мышью что-то держат
    const core::Picked &picked() const { return m_picked; }
    static QCursor fadeCursor(bool out);                       // мышь на краю перехода
    QList<MenuItem> fadeItems(const std::vector<core::Id> &clips, bool out);
    void setPicked(core::Picked s, const core::Id &main = {});      // main — по какому щёлкнули
    core::Picked unit(const core::Id &id) const;
    core::Picked units(const core::Picked &s) const;           // то же сразу для многих
    void pickAll() { setPicked(core::everything(m_project)); }
    // Дорожки, маркеры, отрезок
    QList<MenuItem> kindsMenu();               // «Добавить дорожку ▸»
    QList<MenuItem> trackMenu(const core::Id &id);
    void addTrack(core::TrackType t);
    void removeTrack(const core::Id &id);
    void markHere();                           // M
    void setRange(bool start);                 // I и O
    void clearRange();
    // Идёт запись: на какую дорожку (пусто — новая, с этим именем), откуда и громкости. peaks пуст — записи нет
    void setPaints(std::shared_ptr<const engine::TimelineScene::Paints> p) { m_paints = std::move(p); push(); }     // что из «Хорошо» посчитано
    const std::shared_ptr<const engine::TimelineScene::Paints> &paints() const { return m_paints; }
    std::function<void()> onFind;              // «Найти файл…» у пропавшего
    void showLevels(const core::Project &p);   // громкость тянут справа: линия на куске едет вместе с числом
    void setTake(const core::Id &track, const std::string &name, std::int64_t from, std::shared_ptr<const std::vector<float>> peaks, double step);
    // Отрезок звука для эффекта: Alt и протяжка по клипу; пусто — нет
    struct Segment { core::Id clip; std::int64_t from = 0, to = 0; };
    const Segment &segment() const { return m_segment; }
    void clearSegment() { if (m_segment.clip) { m_segment = {}; push(); } }
    core::Id marker() const { return m_marker; }       // выбранный
    // Составные клипы
    enum class Comp { Open, Unpack, Rename };
    std::function<void(Comp what, const core::Id &clip)> onCompound;
    std::function<void(const core::Id &clip)> onSplit;         // «Отделить голос от музыки»: звуковой клип
    std::function<MenuItem()> cutBack;        // «Убрать фон» у выделенных картинок
    std::function<QList<MenuItem>(const core::Id &)> presets;       // «Скопировать настройки» и «Вставить» у куска или дорожки; пусто — нет
    std::function<MenuItem()> stick;           // «Привязать к маске ▸» для выделенных
    std::function<void(std::int64_t at, const core::Id &lane)> onText;      // «Добавить текст здесь»
    std::function<void(const core::Id &cue)> onCueText;                     // двойной щелчок по субтитру
    std::function<MenuItem()> whoSpeaks;      // «Кто говорит ▸» для выделенных реплик
    CompTabs *tabs() const { return m_tabs; }
    void setTabs(std::vector<CompTabs::Tab> tabs, const core::Id &now);        // пусто — полоски нет
    // Ключи и переходы
    struct KeySpot { core::Id clip; std::int64_t at = 0; };    // at — от начала клипа
    const KeySpot &key() const { return m_key; }       // выбранный ромбик
    core::Id join() const { return m_join; }           // выбранный переход: его левый клип
    void openCurve(const core::Id &clip, const std::string &row);      // полоска кривой клипа или реплики; второй раз — закрыть
    std::string curveOf(const core::Id &clip) const { return m_curve.clip == clip ? m_curve.row : std::string(); }
    std::function<void()> onCurve;             // полоску открыли или закрыли
    void closeCurve();
    void joinMenu(const core::Id &left, const QPoint &at);
    QList<MenuItem> keyMenu(const QPointF &p);
    CurveWindow *curveWindow() const { return m_curveWindow; }
    JoinWindow *joinWindow() const { return m_joinWindow; }
    enum class Tool { Cursor, Cut };
    void setTool(Tool t);
    Tool tool() const { return m_tool; }
    // Действия над выделенным: из меню, с клавиш и правой кнопкой
    void cutAtCursor();                        // Ctrl+B
    void erasePicked();                        // только выделенные куски, даже если выбран ключ или переход
    void eraseMarked();
    void copyMarked();
    void cutMarked();                          // «Вырезать»
    void paste(std::int64_t at);
    void duplicateMarked();
    void groupMarked(bool on);                 // «Соединить» и «Разъединить»
    std::vector<core::Id> soundsMarked() const;
    void muteMarked();                         // «Выключить клип»
    bool canPaste() const { return !m_clipboard.empty(); }
    const core::Clipboard &clipboard() const { return m_clipboard; }
    std::function<void(const core::Id &clip, core::SoundEdit type, bool part)> onOne;      // разовый эффект
    std::function<void(const core::Id &clip, core::Speed)> onSpeed;                        // Ctrl и правый край видео
    std::function<core::PaceRules()> paceRules;
    std::function<void(const std::vector<core::Id> &clips, const QPoint &global)> onSpeedMenu;     // «Скорость…»
    std::function<void()> onPicked;            // выделение изменилось
    std::function<void(const core::Id &left)> onJoint;                                     // выбран переход места; пусто — уже нет
    core::Id taken() const { return m_taken; } // по какому клипу щёлкнули последним
    void take(const core::Id &id) { if (m_picked.contains(id)) { m_taken = id; push(); } }   // главный из уже выбранных
    std::function<void(const sound::Heard &, double seconds, bool playing)> onHeard;       // уровни: спрашивает их только таймлайн
    void undone() { m_undone = true; }         // следующая версия — после отмены: вернувшиеся клипы подсветить
    QList<MenuItem> menuAt(const QPointF &p);  // правая кнопка
    std::function<void()> onCopy;
    std::function<core::Project(core::Project)> beforePaste;           // чужим записям с микрофона нужна своя копия файла
    std::function<void(const QString &title, const QString &text)> say;   // плашка
    std::function<QString(const char *command)> keyOf;                 // клавиша команды для меню
    bool cancel();                             // Esc: начатое мышью отменить; ложь — нечего
    // Файлы держат над дорожками: место с магнитом и как они встанут. files пуст — ещё читаются, видна только линия.
    // Пусто — мышь не над дорожками или таймлайн пуст: файлы встанут как обычно
    std::optional<core::DropAt> dropOver(const QPoint &global, const std::vector<core::NewFile> &files);
    void dropLeave();
    std::function<Qt::KeyboardModifiers()> heldKeys = [] { return QGuiApplication::queryKeyboardModifiers(); };     // автотест подменяет
    std::function<bool()> refuse;              // правда — править нельзя: идёт запись
    std::function<void(core::Project, const QString &title, const QString &merge)> onEdit;   // отпустили — один шаг отмены
    std::function<void()> onPress;             // нажали на таймлайн
    QRect barRect(const core::Id &id) const;   // где на экране видна эта реплика; пусто — не видна
    QRect viewRect() const { return {m_view->mapToGlobal(QPoint(0, 0)), m_view->size()}; }
    std::function<void()> onMarkLane;          // щёлкнули по полоске водяного знака
    std::function<void(core::Look)> onOpen;    // щёлкнули по клипу: открыть его вкладку

protected:
    void resizeEvent(QResizeEvent *) override;
    void paintEvent(QPaintEvent *) override;
    bool event(QEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    // Near — нажали у линии, Body — на клипе, Click — на пустом месте; но ещё не потянули
    enum class Grab { None, Near, Click, Cursor, Lanes, Body, Move, Trim, Frame, RangeIn, RangeOut, Mark, Level, Segment, Key, Dot, Join, Plus, Lane };     // Dot — ключ в полоске кривой
    struct JoinSpot { core::Id left; int edge = 0; bool place = false; };              // edge: −1 и 1 — за край
    struct Seam { core::Id left; int row = -1; double at = 0; bool taken = false; };
    KeySpot keyAt(const QPointF &p) const;
    int curveAt(const QPointF &p) const;       // номер ромбика; −1 — мимо, −2 — не полоска
    double stripTop() const;
    double stripY(double part) const;
    JoinSpot joinAt(const QPointF &p) const;
    Seam seamAt(double x, int row, double reach) const;
    std::vector<engine::TimelineScene::Join> joinsOf(const core::Project &p, const core::Rows &rows) const;
    void keyScene(engine::TimelineScene &s) const;
    void keysChanged();
    bool pressKeys(QMouseEvent *e);
    bool pullKeys(const QPointF &p, Qt::KeyboardModifiers m, bool pulled);
    bool dropKeys(Grab was);
    bool cancelKeys();
    bool hoverKeys(const QPointF &p);
    bool shut(const core::Id &piece) const;    // на запертой дорожке
    bool eraseKeys();
    void showPiece(core::Project p, std::optional<std::int64_t> at);
    MenuItem joinItem(const core::Id &clip, std::int64_t at);
    const engine::TimelineScene &scene() const { return std::get<engine::TimelineScene>(m_view->scene()); }
    double viewWidth() const { return qMax(1, m_view->width()); }
    double end() const { return double(m_rows->end) / double(core::kFlicks); }
    int room() const;                          // высота места под дорожки
    void push();                               // всё, что изменилось, — движку
    void settle();                             // высоты дорожек и прокрутка по размеру окна
    void showBar();
    void playChanged();
    void cursorMoved();
    void wheel(QWheelEvent *e, double x);
    void scrollLanes(int to);

public:
    void revealTrack(const core::Id &track);               // дорожка за краем — подъехать к ней

private:
    void hover(const QPointF &p);
    bool nearLine(const QPointF &p) const;
    double headX() const;                                      // где наконечник красной линии
    bool onHead(const QPointF &p) const;
    void drag(double x);
    struct Hit { const core::Bar *bar = nullptr; int row = -1; bool left = false, right = false; core::LevelHit level; core::ClipBox box; };    // left, right — за край; level — громкость на звуковом клипе
    Hit hitAt(const QPointF &p) const;
    void grabLine(const QPointF &at);
    bool m_rangePulled = false;                // край отрезка тянули, а не просто щёлкнули
    int lanesOver() const;                     // тянут у верхнего или нижнего края: листать дорожки
    void arrange(const QPointF &p, Qt::KeyboardModifiers m);   // мышь тянет клип, край или рамку
    void show(const core::Arranged &a, bool copy);
    void click(const QPointF &p, Qt::KeyboardModifiers m);
    // Дорожку тянут: она уже стоит там, где останется. line — выше какой строки прежнего порядка, −1 — на своём месте
    void order(const core::Id &id, int line, bool drop);
    int m_order = -1;
    bool markLane(int row) const { return row >= 0 && row < int(m_rows->rows.size()) && m_rows->rows[std::size_t(row)]->track->id == core::kMarkTrack; }
    std::vector<core::Lane> m_orderLanes;      // за полоску водяного знака берутся прямо на таймлайне
    void restore();                            // таймлайн и просмотр — как было до правки
    std::int64_t flicks(double x) const { return std::int64_t(std::llround(shown().at(x) * double(core::kFlicks))); }
    std::int64_t reach() const;                // магнит: 12 точек, во времени
    std::int64_t cutPlace(double x);           // с магнитом
    void cutHere(const core::Id &id, std::int64_t at);
    void appear(const core::Project &now, const std::shared_ptr<core::Rows> &rows);
    bool motion() const { return !m_settings || optionOn(*m_settings, "motion"); }
    void edit(core::Project p, const char *title, const QString &merge = {});
    core::Id markerAt(double x) const;
    void pullLevel(const QPointF &p, Qt::KeyboardModifiers m);         // тянут линию, точку или уголок
    void dropLevel();
    void clickLevel(const QPointF &p);                                 // щелчок по линии ставит точку
    void editClip(const core::Id &id, const char *title, const std::function<void(core::Clip &)> &f);
    void markAt(std::int64_t at);
    void rangeAt(bool start, std::int64_t at);
    std::int64_t here() const { return m_player->playing() ? m_player->place() : m_cursor; }
    void showRange();                          // отрезок и маркеры — в рисование
    void popup(const QList<MenuItem> &items, const QPoint &global, int otherY = Menu::kNoOther);
    void contextMenu(const QPointF &p, const QPoint &global);
    void measureApart(const core::Project &p);
    void press(QMouseEvent *e);
    void release(QMouseEvent *e);

    int top() const;                           // где начинается линейка
    ToolStrip *m_strip;
    CompTabs *m_tabs;
    EngineView *m_view;
    TrackHeads *m_heads;
    TimeBar *m_bar;
    Button *m_addTrack, *m_fit;
public:
    Button *addButton() const { return m_addTrack; }

private:
    Slider *m_scale;
    Player *m_player = nullptr;
    Settings *m_settings = nullptr;
    core::Project m_project;
    core::Id m_id;
    std::shared_ptr<const core::Rows> m_rows = std::make_shared<core::Rows>();
    std::vector<core::Lane> m_lanes;
    core::TimeView m_aim, m_was;               // куда едет вид и откуда
    double m_since = 0, m_lasts = 0;
    int m_scroll = 0;
    std::int64_t m_cursor = 0;
    bool m_running = false, m_bright = false, m_fresh = true;   // fresh — вид ещё никто не выбирал
    core::Id m_hover;
    std::shared_ptr<const std::set<core::Id>> m_lost;
    std::shared_ptr<const std::set<core::Id>> m_led;           // едут за маской
    Grab m_grab = Grab::None;
    QPointF m_pressed;
    double m_offset = 0;                       // от мыши до линии; у прокрутки дорожек — до верха полоски
    double m_mouse = 0;
    QPointF m_at;                              // где мышь сейчас
    Qt::KeyboardModifiers m_held;
    core::Picked m_picked, m_before;           // before — что было выделено до рамки
    core::Id m_taken;                          // за какой клип взялись
    bool m_left = false;                       // за левый край
    std::int64_t m_from = 0;                   // время под мышью, когда нажали
    double m_fromY = 0;                        // и место по высоте, с прокруткой
    std::unique_ptr<core::Move> m_move;
    std::unique_ptr<core::Trim> m_trim;
    std::unique_ptr<core::EdgePace> m_pace;    // правый край видео тянут с Ctrl
    std::unique_ptr<core::Ripple> m_ripple;    // край тянут с Shift
    std::unique_ptr<core::LevelDrag> m_level;
    Hit m_levelAt;                             // за что взялись; bar здесь не хранится
    core::Magnet m_levelMagnet;
    engine::TimelineScene::Tip m_tip;
    engine::TimelineScene::Take m_take;
    std::shared_ptr<const engine::TimelineScene::Paints> m_paints;
    Segment m_segment;
    core::Id m_marker;
    bool m_dropping = false;                   // над дорожками держат файлы
    double m_rangeFrom = -1, m_rangeTo = -1;
    Tool m_tool = Tool::Cursor;
    double m_cut = -1;                         // где пройдёт разрез, секунда
    core::Clipboard m_clipboard;               // переживает открытие другого проекта
    bool m_still = false;                      // отпустили кусок, новое место ещё не пришло
    std::pair<int, std::int64_t> m_cutKey{-1, 0};              // магнит «Обрезки»: для какой правки и места курсора собран
    core::Magnet m_cutMagnet;
    bool alone(const core::Id &id) const;
    mutable std::pair<int, core::Id> m_aloneKey{-1, {}};
    mutable bool m_alone = false;
    core::Picked m_lit;                        // для какого выделения посчитано, что подсвечено
    int m_litOf = -1;
    std::shared_ptr<const std::set<core::Id>> m_litAll;
    double m_markAt = -1;                      // маркер в руке: где он сейчас, с
    void peek(const QPointF &p);               // кадр под мышью
    bool m_peeking = false;
    void followMouse(double x);                // временный ползунок под мышью; меньше нуля — убрать
    double m_mouseLine = -1;
    QPointF m_mouseAt{-100, -100};
    void hoverAgain();
    int m_sets = 0;                            // сколько раз пришёл проект: правка встала или нет
    bool m_undone = false, m_quiet = false;    // quiet — клипы и так были на глазах: без появления
    std::shared_ptr<const std::map<core::Id, engine::TimelineScene::Fade>> m_fades;
    std::shared_ptr<const std::vector<engine::TimelineScene::Gone>> m_gone;
    QTimer m_fading;
    std::shared_ptr<const std::map<core::Id, std::string>> m_apart;
    // Пока тянут, рисуется это, а не m_rows
    struct Live { std::shared_ptr<const core::Rows> rows; core::Picked picked, ghosts; double caught = -1; int insert = -1; std::vector<core::Lane> lanes; } m_live;      // lanes — когда среди строк есть новые; под мышью строки прежние
    engine::TimelineScene::Box m_frame;
    core::Magnet m_magnet;                     // для курсора
    double m_caught = -1;
    QTimer m_meters;
    double m_metered = 0;
    core::Id m_turned;                         // чью громкость крутят колесом
    double m_turnedAt = 0;
    int m_turn = 0;
    KeySpot m_key;
    engine::TimelineScene::Live m_follow;
    std::int64_t m_keyNow = 0;                 // куда его утащили
    core::Id m_join;
    core::Id m_toldJoint;                      // про какой переход места уже сказано
    bool placeJoint(const core::Id &left) const;                   // это переход места, а не картинки
    void tellJoint();
    void placesOf(const core::Rows &rows);
    std::shared_ptr<const std::map<core::Id, std::string>> m_placed;
    std::vector<engine::TimelineScene::Echo> m_echoes;
    int m_joinEdge = 0;
    std::vector<engine::TimelineScene::Join> m_joins;
    Seam m_seam;                               // стык под мышью
    bool m_plusHot = false;
    struct { core::Id clip; std::string row; } m_curve;        // чья полоска открыта: клип или реплика
    int m_curveRow = -1, m_line = 0;           // под какой дорожкой; какую из линий тянут
    bool m_lined = false;                      // у настройки есть линия: ключ тянут и по значению
    std::optional<std::pair<double, double>> m_range;          // пока тянут, пределы полоски прежние
    std::unique_ptr<core::Project> m_livePiece;                // пока тянут ключ или край перехода
    QPointer<CurveWindow> m_curveWindow;
    QPointer<JoinWindow> m_joinWindow;
    core::Id m_joinOf;                                         // чей переход в окне
    void playJoin();
    void refreshJoin();                                        // проект поменялся: окно показывает нынешнее или уходит
    QTimer m_ease, m_edge;                     // конец плавного перехода; прокрутка у края
};
