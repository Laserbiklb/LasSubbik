#pragma once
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

class JoinPopup : public Popup {
public:
    JoinPopup(core::JoinType type, double seconds, double most, QWidget *parent);
    void popupAt(const QPoint &at);
    NumberField *length() const { return m_length; }
    std::function<void(core::JoinType)> onType;
    std::function<void(double seconds)> onLength;
    std::function<void()> onDrop;
    void choose(int row);                                      // 0…3 — вид, 4 — убрать

protected:
    void paintEvent(QPaintEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void leaveEvent(QEvent *) override { m_hot = -1; update(); }
    void keyPressEvent(QKeyEvent *e) override;

private:
    QRect row(int i) const;
    int at(const QPoint &p) const;
    core::JoinType m_type;
    NumberField *m_length;
    int m_hot = -1;
};
void drawJoin(QPainter &p, const QRectF &r, core::JoinType t);     // картинка вида 28×18
QString joinName(core::JoinType t);
void drawEase(QPainter &p, const QRectF &r, core::Ease e, const QColor &c);        // значок плавности 18×18
