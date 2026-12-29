#pragma once
// Окно «Появление»: плитки появления, исчезания и движения всё время, длительность, примерка на видео. Листы WinAnim и WinAnimLoop.
#include "controls.h"
#include "cueanim.h"
#include "popup.h"

class AnimTile;

QString animName(core::AnimPart part, int kind);

class AnimPopup : public Popup {
public:
    AnimPopup(QWidget *parent, const core::CueStyle &now, bool picture = false);     // picture — без тех, что по буквам
    void openAt(QWidget *box);
    QRect avoid;                                               // надпись на экране: окно её не заслоняет                                 // слева от панели, в которой этот список
    void setStyle(const core::CueStyle &s);                    // вид после правки
    std::function<void(core::AnimPart, int kind)> onPick;
    std::function<void(core::AnimPart, double value, bool live)> onAmount;     // мс или %; live — пока тянут
    std::function<void(core::AnimPart, int kind)> onTry;       // мышь над плиткой; kind −1 — ушла
    std::function<void()> onPlay;                              // «Показать на видео»
    // Для проверок
    Segmented *parts() const { return m_parts; }
    QList<AnimTile *> tiles() const { return m_tiles; }
    Slider *slider() const { return m_slider; }
    NumberField *field() const { return m_field; }
    Button *play() const { return m_play; }

protected:
    void paintEvent(QPaintEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void build();                                              // плитки этой вкладки
    void place();                                              // окно и плитки по местам
    void scrollTo(int y);
    void show_();                                              // отметка, число, доступность
    QRect grid() const;
    QRectF bar() const;                                        // ползунок прокрутки
    core::AnimPart part() const { return core::AnimPart(m_parts->current()); }
    core::CueStyle m_style;
    const bool m_picture;
    QPoint m_box;                                              // левый верхний угол списка на экране
    int m_scroll = 0, m_grab = -1;
    Segmented *m_parts;
    QWidget *m_clip;
    QList<AnimTile *> m_tiles;
    Label *m_name;
    Slider *m_slider;
    NumberField *m_field;
    Button *m_play;
};

// Плитка: картинка и имя
class AnimTile : public Control {
public:
    AnimTile(core::AnimPart part, int kind, QWidget *parent);
    int kind() const { return m_kind; }
    void setOn(bool on) { m_on = on; update(); }
    bool on() const { return m_on; }
    std::function<void(bool)> onOver;

protected:
    void paintEvent(QPaintEvent *) override;
    void enterEvent(QEnterEvent *e) override { Control::enterEvent(e); if (onOver) onOver(true); }
    void leaveEvent(QEvent *e) override { Control::leaveEvent(e); if (onOver) onOver(false); }

private:
    const core::AnimPart m_part;
    const int m_kind;
    bool m_on = false;
};
