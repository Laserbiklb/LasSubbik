#include "comptabs.h"
#include <QMouseEvent>
#include <QPainter>
#include <cmath>

using namespace theme;

void CompTabs::set(std::vector<Tab> tabs, const core::Id &now) {
    if (tabs == m_tabs && now == m_now) return;
    m_tabs = std::move(tabs);
    m_now = now;
    update();
}

QRect CompTabs::place(int i) const {
    int x = 10;
    for (int k = 0; k <= i && k < int(m_tabs.size()); ++k) {
        const Tab &t = m_tabs[std::size_t(k)];
        // Ширина — по жирному имени: выбрали вкладку, и соседние не прыгают. Длинное имя обрезается
        const int w = k ? 12 + 14 + 7 + std::min(180, int(std::ceil(textWidth(t.name, inter(13, 600))))) + 7 + 22 + 4 : 24 + int(std::ceil(textWidth(t.name, inter(13, 600))));
        if (k == i) return {x, 0, w, kHeight};
        x += w + 2;
    }
    return {};
}
QRect CompTabs::cross(int i) const { const QRect r = place(i); return i ? QRect(r.right() + 1 - 26, 3, 22, 22) : QRect(); }
int CompTabs::at(const QPoint &p) const { for (int i = 0; i < int(m_tabs.size()); ++i) if (place(i).contains(p)) return i; return -1; }

void CompTabs::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), QColor(kTop));
    for (int i = 0; i < int(m_tabs.size()); ++i) {
        const QRect r = place(i);
        const bool on = m_tabs[std::size_t(i)].id == m_now, hot = i == m_hot;
        if (on) { p.fillRect(r, QColor(kPanel)); p.fillRect(r.x(), 0, r.width(), 2, QColor(kTrackGray)); }
        const QColor c(on || hot ? kText : kGray);
        if (i) drawIcon(p, QStringLiteral("lay"), QRectF(r.x() + 12, 7, 14, 14), c);
        theme::text(p, i ? QRectF(r.x() + 33, 0, r.width() - 33 - 33, kHeight) : QRectF(r), i ? Qt::AlignLeft | Qt::AlignVCenter : Qt::AlignCenter, m_tabs[std::size_t(i)].name, inter(13, on ? 600 : 400), c, true);
        if (!i) continue;
        const QRect x = cross(i);
        if (hot && m_crossHot) round(p, x, 5, QColor(kButtonHover));
        drawIcon(p, QStringLiteral("x"), QRectF(x.x() + 3, x.y() + 3, 16, 16), c);
    }
}
void CompTabs::mouseMoveEvent(QMouseEvent *e) {
    const int i = at(e->position().toPoint());
    const bool x = i > 0 && cross(i).contains(e->position().toPoint());
    if (i == m_hot && x == m_crossHot) return;
    m_hot = i;
    m_crossHot = x;
    update();
}
void CompTabs::mousePressEvent(QMouseEvent *e) {
    const int i = at(e->position().toPoint());
    if (i < 0) return;
    const core::Id id = m_tabs[std::size_t(i)].id;             // список сейчас сменится
    const bool x = i && (e->button() == Qt::MiddleButton || (e->button() == Qt::LeftButton && cross(i).contains(e->position().toPoint())));
    if (x) { if (onClose) onClose(id); } else if (e->button() == Qt::LeftButton && onOpen) onOpen(id);
}
bool CompTabs::event(QEvent *e) {
    if (e->type() == QEvent::ToolTip) setToolTip(m_crossHot ? tx("comp.close") : m_hot > 0 ? m_tabs[std::size_t(m_hot)].name : QString());
    return QWidget::event(e);
}
