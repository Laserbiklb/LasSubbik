#pragma once
// Таймлайн целиком: полоса инструментов, названия дорожек, линейка с дорожками, прокрутка и масштаб.
#include "timeline.h"
#include "tracks.h"
#include <QTimer>
#include <set>

// Названия дорожек слева: имя, глаз или динамик, замок
class TrackHeads : public QWidget {
public:
    explicit TrackHeads(QWidget *parent) : QWidget(parent) {}
    void set(std::shared_ptr<const core::Rows> rows, std::vector<core::Lane> lanes, int scroll);
    std::function<void(QWheelEvent *)> onWheel;

protected:
    void paintEvent(QPaintEvent *) override;
    void wheelEvent(QWheelEvent *e) override { if (onWheel) onWheel(e); }

private:
    std::shared_ptr<const core::Rows> m_rows;
    std::vector<core::Lane> m_lanes;
    int m_scroll = 0;
};

// Прокрутка по времени внизу
class TimeBar : public QWidget {
public:
    explicit TimeBar(QWidget *parent) : QWidget(parent) { setAttribute(Qt::WA_Hover); }
    void set(double from, double to);          // какая доля видна, 0–1; вся — полоски нет
    QRectF thumb() const;
    std::function<void(double from)> onMove;   // левый край, доля
    bool dragging() const { return m_drag >= 0; }

protected:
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
    void setStripes(std::vector<engine::TimelineScene::Stripe> s);   // кэш собранных кадров на линейке
    void fitAll();                             // «Показать весь таймлайн»
    const core::Rows &rows() const { return *m_rows; }
    const std::vector<core::Lane> &lanes() const { return m_lanes; }
    // Что видно сейчас, с учётом слежения и плавного перехода
    core::TimeView shown() const;
    core::TimeView aim() const { return m_aim; }
    void setView(const core::TimeView &v, int ms = 0);   // ms — за сколько доехать
    bool dragging() const { return m_grab == Grab::Cursor; }

protected:
    void resizeEvent(QResizeEvent *) override;
    void paintEvent(QPaintEvent *) override;
    bool event(QEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    enum class Grab { None, Near, Click, Cursor, Lanes };   // Near — нажали у линии, но ещё не потянули
    engine::TimelineScene scene() const { return std::get<engine::TimelineScene>(m_view->scene()); }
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
    void hover(const QPointF &p);
    bool nearLine(const QPointF &p) const;
    void drag(double x);
    void press(QMouseEvent *e);
    void release(QMouseEvent *e);

    ToolStrip *m_strip;
    EngineView *m_view;
    TrackHeads *m_heads;
    TimeBar *m_bar;
    Button *m_addTrack, *m_fit;
    Slider *m_scale;
    Player *m_player = nullptr;
    Settings *m_settings = nullptr;
    core::Project m_project;
    core::Id m_id;
    std::shared_ptr<const core::Rows> m_rows = std::make_shared<core::Rows>();
    std::vector<core::Lane> m_lanes;
    core::TimeView m_aim, m_from;              // куда едет вид и откуда
    double m_since = 0, m_lasts = 0;
    int m_scroll = 0;
    std::int64_t m_cursor = 0;
    bool m_running = false, m_bright = false, m_fresh = true;   // fresh — вид ещё никто не выбирал
    core::Id m_hover;
    std::shared_ptr<const std::set<core::Id>> m_lost;
    Grab m_grab = Grab::None;
    QPointF m_pressed;
    double m_offset = 0;                       // от мыши до линии; у прокрутки дорожек — до верха полоски
    double m_mouse = 0;
    QTimer m_ease, m_edge;                     // конец плавного перехода; прокрутка у края
};
