#include "historywindow.h"
#include <QDateTime>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QWheelEvent>

using namespace theme;

namespace { constexpr int kRow = 30, kWide = 320, kTopPart = Dialog::kHeader + 4 + 18 + 8, kBottom = 20, kMaxRows = 11; }

HistoryWindow::HistoryWindow(QWidget *owner) : Dialog(owner, tx("history.title"), kWide) {
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    m_hint = new Label(tx("history.hint"), 13, 400, kGray, this);
    m_hint->setGeometry(kMargin + 20, kMargin + kHeader + 4, kWide - 40, 18);
}

QRect HistoryWindow::listRect() const { return {body().left() + 14, body().top() + kTopPart, kWide - 28, body().height() - kTopPart - kBottom}; }
QRect HistoryWindow::rowRect(int r) const { const QRect l = listRect(); return {l.left(), l.top() + r * kRow - m_scroll, l.width(), kRow}; }
int HistoryWindow::maxScroll() const { return qMax(0, rows() * kRow - listRect().height()); }

int HistoryWindow::rowAt(const QPoint &p) const {
    const QRect l = listRect();
    if (!l.contains(p)) return -1;
    const int r = (p.y() - l.top() + m_scroll) / kRow;
    return r < rows() ? r : -1;
}

void HistoryWindow::refresh(const core::State &s) {
    m_steps = s.steps;
    m_pos = int(s.pos);
    setBodyHeight(kTopPart + qMin(rows(), kMaxRows) * kRow + kBottom);
    show(m_pos);
    update();
}

void HistoryWindow::show(int row) {
    const int y = row * kRow, h = listRect().height();
    if (y < m_scroll) m_scroll = y;
    if (y + kRow > m_scroll + h) m_scroll = y + kRow - h;
    m_scroll = qBound(0, m_scroll, maxScroll());
}

void HistoryWindow::paintEvent(QPaintEvent *e) {
    Dialog::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRect l = listRect();
    p.setClipRect(l);
    for (int r = m_scroll / kRow; r < rows(); ++r) {
        const QRectF b = rowRect(r);
        if (b.top() >= l.bottom()) break;
        const bool now = r == m_pos, undone = r > m_pos;
        if (now) round(p, b, 5, QColor(0x1f, 0x33, 0x54));
        else if (r == m_hot) round(p, b, 5, QColor(0x33, 0x33, 0x33));
        const QString name = r ? QString::fromStdString(m_steps[size_t(r - 1)]->title) : tx("history.start");
        const QString time = r ? QDateTime::fromMSecsSinceEpoch(m_steps[size_t(r - 1)]->time).toString(QStringLiteral("HH:mm")) : QString();
        theme::text(p, b.adjusted(12, 0, -12 - 44, 0), Qt::AlignLeft | Qt::AlignVCenter, name, inter(13, now ? 600 : 400), now ? QColor(kWhite) : undone ? QColor(0x7c, 0x7c, 0x7c) : QColor(kText), true);
        theme::text(p, b.adjusted(12, 0, -12, 0), Qt::AlignRight | Qt::AlignVCenter, time, inter(12), now ? QColor(0xb3, 0xc6, 0xe8) : undone ? QColor(0x6b, 0x6b, 0x6b) : QColor(kGray));
    }
    if (const int m = maxScroll()) {          // тонкая полоса справа: видно, что список длиннее
        p.setClipping(false);
        const qreal h = qMax(24., double(l.height()) * l.height() / (rows() * kRow));
        round(p, QRectF(body().right() - 7, l.top() + (l.height() - h) * m_scroll / m, 4, h), 2, QColor(kOff));
    }
}

void HistoryWindow::mousePressEvent(QMouseEvent *e) {
    if (const QPoint at = e->position().toPoint(); e->button() == Qt::LeftButton && maxScroll() && at.x() >= body().right() - 12 && at.y() >= listRect().top() && at.y() < listRect().bottom()) { m_barAt = at.y(); m_barFrom = m_scroll; return; }
    const int r = e->button() == Qt::LeftButton ? rowAt(e->position().toPoint()) : -1;
    if (r >= 0) { if (onGo && r != m_pos) onGo(r); }
    else Dialog::mousePressEvent(e);
}

void HistoryWindow::mouseMoveEvent(QMouseEvent *e) {
    if (m_barAt >= 0 && e->buttons() & Qt::LeftButton) {      // тянут полоску прокрутки
        const double h = listRect().height(), thumb = qMax(24., h * h / (rows() * kRow));
        m_scroll = qBound(0, m_barFrom + qRound((e->position().y() - m_barAt) * maxScroll() / qMax(1., h - thumb)), maxScroll());
        return update();
    }
    m_barAt = -1;
    if (const int r = e->buttons() ? -1 : rowAt(e->position().toPoint()); r != m_hot) { m_hot = r; update(); }
    Dialog::mouseMoveEvent(e);
}

void HistoryWindow::leaveEvent(QEvent *) { m_hot = -1; update(); }

void HistoryWindow::wheelEvent(QWheelEvent *e) {
    m_scroll = qBound(0, m_scroll - e->angleDelta().y() * kRow * 3 / 120, maxScroll());
    m_hot = rowAt(e->position().toPoint());
    update();
    e->accept();
}

void HistoryWindow::keyPressEvent(QKeyEvent *e) {
    const int to = e->key() == Qt::Key_Up ? m_pos - 1 : e->key() == Qt::Key_Down ? m_pos + 1 : -1;
    if (to >= 0 && to < rows()) { if (onGo) onGo(to); }
    else Dialog::keyPressEvent(e);
}
