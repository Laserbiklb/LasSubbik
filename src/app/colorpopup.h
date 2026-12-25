#pragma once
// Выбор цвета: квадрат, тон, видимость, код, «Мои цвета», пипетка с лупой. Листы WinColor и WinColorPick.
#include "controls.h"
#include "popup.h"

class Settings;

class ColorPopup : public Popup {
public:
    // color — «#rrggbb» или «#rrggbbaa»
    ColorPopup(QWidget *parent, Settings &settings, const QString &color);
    void openAt(QWidget *button, const QRect &part = {});                              // под кнопкой, не влезает — над ней
    QString color() const;                                     // видимость 100 % не пишется
    std::function<void(const QString &)> onLive;               // меняется прямо сейчас
    std::function<void(const QString &)> onDone;               // закрыли, цвет другой: один шаг
    std::function<void(const QString &)> onHint;               // слова в строку внизу; пусто — убрать
    // Для проверок
    TextField *code() const { return m_code; }
    Slider *seen() const { return m_seen; }
    QRect square() const, hue() const, cell(int i) const;      // cell 0 — «+», дальше цвета
    int cells() const { return int(m_mine.size() + m_usual.size()) + 1; }
    int mine() const { return int(m_mine.size()); }
    void take(const QColor &c);                                // пипетка: видимость прежняя
    void pipette();

protected:
    void paintEvent(QPaintEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void hideEvent(QHideEvent *e) override;
    bool event(QEvent *e) override;

private:
    void set(const QString &color, bool live);                 // тон серого остаётся прежним
    void changed();
    void show_();                                              // числа и код — по цвету
    void drag(const QPoint &p);
    void arrange();
    int cellAt(const QPoint &p) const;
    QString cellColor(int i) const;
    Settings &m_settings;
    const QString m_was;
    double m_h = 0, m_s = 0, m_v = 0;                          // 0…1
    int m_a = 100;                                             // видимость, %
    enum class Grab { None, Square, Hue } m_grab = Grab::None;
    bool m_picking = false;
    int m_hot = -1;
    QStringList m_mine, m_usual;
    Slider *m_seen;
    NumberField *m_part;
    TextField *m_code;
    Button *m_pipette;
};
