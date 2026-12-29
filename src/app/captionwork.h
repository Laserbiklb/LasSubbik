#pragma once
#include <QCursor>

QCursor wayCursor(double dx, double dy);
// Полоска поверх видео, пока тянут углы или сетку надписи. Листы StCorners, StGrid.
#include "controls.h"
#include "popup.h"

class FormBar : public QWidget {
public:
    static constexpr int kShadow = 24;
    explicit FormBar(QWidget *owner);
    void setText(const QString &s);
    QString text() const { return m_text; }
    QRect body() const { return rect().adjusted(kShadow, kShadow, -kShadow, -kShadow); }
    Button *flat() const { return m_flat; }
    Button *done() const { return m_done; }
    std::function<void()> onFlat, onDone;

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QString m_text;
    Button *m_flat, *m_done;
    QPixmap m_shadow;
};
