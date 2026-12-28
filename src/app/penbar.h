#pragma once
// Полоска карандаша в строке под видео: чем рисовать, цвет, толщина, ластик. Лист TabDecorDraw.
#include "controls.h"
#include "drawing.h"
#include <array>

class Settings;

class PenBar : public QWidget {
public:
    PenBar(Settings &settings, QWidget *parent);
    static constexpr int kWidth = 463;
    core::Pen pen() const { return m_pen; }
    const core::PenStyle &style() const { return m_style; }
    bool eraser() const { return m_eraser; }
    void load();
    void setPen(core::Pen p);                                  // и возвращает перо вместо ластика
    void setEraser(bool on);
    void setBin(bool on) { m_bin->setEnabled(on); }            // есть что стирать на этом кадре
    std::function<bool()> canErase;                            // ложь — рисунков нет, ластик не включается
    std::function<void()> onChange, onBin;                     // другая фигура или ластик; корзина
    std::function<void(const QString &)> onHint;

    // Для проверок
    Button *shape(core::Pen p) const { return m_shapes[std::size_t(p)]; }
    Button *eraserButton() const { return m_rubber; }
    Button *binButton() const { return m_bin; }
    ColorButton *colorButton() const { return m_color; }
    Slider *slider() const { return m_slider; }
    NumberField *width_() const { return m_number; }
    CheckBox *fillBox() const { return m_fill; }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    void refresh();
    void keep();
    void pickColor();
    Settings &m_settings;
    core::Pen m_pen = core::Pen::Free;
    core::PenStyle m_style;
    bool m_eraser = false;
    std::array<Button *, 5> m_shapes{};
    ColorButton *m_color;
    Slider *m_slider;
    NumberField *m_number;
    CheckBox *m_fill = nullptr;
    Button *m_rubber, *m_bin;
};
