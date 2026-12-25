#pragma once
// Окно градиента: полоска с точками, вид, угол, масштаб. Лист WinGrad.
#include "colorpopup.h"
#include "cuestyle.h"

class GradientPopup : public Popup {
public:
    GradientPopup(QWidget *parent, Settings &settings, const QString &title, const core::Gradient &now);
    void openAt(QWidget *button, QWidget *panel);              // под кнопкой, правым краем к краю панели
    const core::Gradient &gradient() const { return m_now; }
    std::function<void(const core::Gradient &)> onLive;        // пока тянут
    std::function<void(const core::Gradient &)> onDone;        // один шаг
    std::function<void(const QString &)> onHint;
    // Для проверок
    QRect strip() const;
    QRect dot(int i) const;
    int picked() const { return m_dot; }
    Switch *on() const { return m_on; }
    Switch *reversed() const { return m_flip; }
    ComboBox *kind() const { return m_kind; }
    NumberField *place() const { return m_placeField; }
    NumberField *angle() const { return m_angleField; }
    NumberField *scale() const { return m_scaleField; }
    ColorButton *color() const { return m_color; }

protected:
    void paintEvent(QPaintEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;

private:
    void show_();
    void done() { m_now.on = true; tell(); }                   // правка выключенного его включает
    void live() { m_now.on = true; show_(); if (onLive) onLive(m_now); }
    void tell() { show_(); if (onDone) onDone(m_now); }
    void pair(Slider *s, NumberField *f, double max, std::function<void(double)> put);
    void moveDot(double at);
    void drop();
    Settings &m_settings;
    const QString m_title;
    core::Gradient m_now, m_was;                               // m_was — до того, как точку взяли
    int m_dot = 0;
    bool m_drag = false, m_moved = false, m_away = false;      // m_away — точку утянули вниз: отпустят — её нет
    Switch *m_on, *m_flip;
    ColorButton *m_color;
    ComboBox *m_kind;
    Slider *m_place, *m_angle, *m_scale;
    NumberField *m_placeField, *m_angleField, *m_scaleField;
};
