#pragma once
// Окно со своей верхней полосой, которое для Windows остаётся обычным: тень, прилипание к краям,
// окошко раскладок Windows 11 над кнопкой «Развернуть», меню окна по правой кнопке.
#include "controls.h"
#include <QMargins>
#include <windows.h>

class FrameWindow : public QWidget {
    Q_OBJECT
public:
    FrameWindow(QWidget *owner, int captionHeight);
    HWND hwnd() const { return reinterpret_cast<HWND>(internalWinId()); }

    struct Place { RECT normal{}; bool maximized = false; bool valid = false; };
    Place place() const;
    // Место вне экранов исправляется: окно не потеряется, если монитор отключили
    void setPlace(const Place &p);
    void showPlaced(bool activate = true);  // показать там, где задано setPlace

    void setFullScreen(bool on);
    bool isFullScreenNow() const { return m_full; }
    bool isMaximizedNow() const { return hwnd() && IsZoomed(hwnd()); }

    Button *minButton() const { return m_min; }
    Button *maxButton() const { return m_max; }
    Button *closeButton() const { return m_close; }
    long hitTest(const QPoint &local) const;  // чем это место считает Windows

signals:
    void placeChanged();
    void moving();       // окно ведут мышью
    void moveFinished();

protected:
    bool nativeEvent(const QByteArray &type, void *message, qintptr *result) override;
    bool event(QEvent *e) override;
    bool focusNextPrevChild(bool next) override;
    void resizeEvent(QResizeEvent *e) override;
    virtual QSize minimumPoints() const = 0;  // наименьший размер в точках
    int captionHeight() const { return m_full ? 0 : m_caption; }

private:
    void prepare();
    void buttonState(long hit, bool press);
    const int m_caption;
    Button *m_min, *m_max, *m_close;
    Place m_place;
    bool m_full = false, m_ready = false;
    long m_pressed = 0;
    WINDOWPLACEMENT m_before{};
    LONG_PTR m_style = 0;
};
