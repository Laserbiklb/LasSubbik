#pragma once
#include <optional>
// Маленькие окна таймлайна: «Своя кривая» (лист WinKeyCurve) и переход между клипами (WinCtxTrans).
#include "anim.h"
#include "dialog.h"
#include "join.h"
#include "popup.h"

class CurveWindow : public Dialog {
public:
    CurveWindow(QWidget *owner, const core::Curve &now);
    void open();
    const core::Curve &curve() const { return m_curve; }
    void use(const core::Curve &c);                            // и для проверок
    static const std::array<core::Curve, 5> &ready();          // Ровно, Плавно, Разгон, Торможение, Пружинка
    std::function<void(const core::Curve &)> onLive, onDone;
    std::function<void()> onCancel;

protected:
    void closeEvent(QCloseEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;

private:
    class Square;
    Square *m_square;
    core::Curve m_curve;
    bool m_kept = false;
};

// Переход между двумя видео: виды картинками, сторона, длительность. Обычное окно, как у эффектов звука: стоит, пока его
// не закроют крестиком; выбрали вид — он сразу проигрывается
class JoinWindow : public Dialog {
public:
    JoinWindow(QWidget *owner, int type, int side, double seconds, double most);       // type −1 — перехода ещё нет
    void show(int type, int side, double seconds, double most);                        // поменяли снаружи: отмена, край на таймлайне
    using QWidget::show;
    void setPlaying(bool on);
    NumberField *length() const { return m_length; }
    Button *playButton() const { return m_play; }
    std::function<void(core::JoinType, std::optional<core::JoinSide>, double seconds)> onPick;
    std::function<void(double seconds, bool last)> onLength;   // last ложь — ползунок ещё ведут
    std::function<void()> onDrop, onPlay;
    void choose(int row);                                      // вид, дальше четыре стороны, последнее — убрать
    static constexpr int kSides = core::kJoins, kDrop = core::kJoins + 4;

protected:
    void paintEvent(QPaintEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void leaveEvent(QEvent *) override { m_hot = -1; update(); }
    void keyPressEvent(QKeyEvent *e) override;

private:
    QRect cell(int i) const;                                   // виды и стороны
    int at(const QPoint &p) const;
    void fill();
    int m_type, m_side, m_hot = -1;
    double m_most;
    Slider *m_slider;
    NumberField *m_length;
    Button *m_play, *m_drop;
};
void drawJoin(QPainter &p, const QRectF &r, core::JoinType t);     // картинка вида 96×54
QString joinName(core::JoinType t);
void drawEase(QPainter &p, const QRectF &r, core::Ease e, const QColor &c);        // значок плавности 18×18
