#include "cards.h"

using namespace theme;

Button *cardButton(const QString &t, QWidget *parent) {
    auto *b = new Button(Button::Normal, t, {}, parent);
    b->setFill(QColor(0x3d, 0x3d, 0x3d));
    b->setPadding(11, 11);
    return b;
}

void CardPage::set(QList<Card> cards) {
    QList<QWidget *> keep;
    for (const Card &c : cards) for (const Row &r : c.rows) keep += r.right;
    // Удаляем чуть позже: щелчок по кнопке мог сам вызвать перестройку
    for (const Card &c : m_cards) for (const Row &r : c.rows) for (QWidget *w : r.right) if (!keep.contains(w)) { w->hide(); if (!m_pinned.contains(w)) w->deleteLater(); }
    m_cards = std::move(cards);
    arrange(width());
    for (QWidget *w : keep) w->show();
    update();
}

void CardPage::setFooter(QList<QWidget *> left, QList<QWidget *> right) { m_footLeft = std::move(left); m_footRight = std::move(right); }

int CardPage::arrange(int width) {
    // Высоты в макете дробные: складываем как есть, округляем только место
    qreal y = 0;
    const auto wideOf = [](const QWidget *w) { return w->maximumWidth() < 1000 ? w->maximumWidth() : w->sizeHint().width(); };
    const auto put = [&](QWidget *w, int x, int top, int height) {
        const int h = qMin(height - 2, w->maximumHeight() < 100 ? w->maximumHeight() : 28), wide = wideOf(w);
        w->setGeometry(x - wide, top + (height - h) / 2, wide, h);
        return wide;
    };
    for (Card &c : m_cards) {
        c.top = qRound(y);
        if (!c.title.isEmpty()) y += 16.9 + 7;
        if (!c.note.isEmpty()) {
            Label l(c.note, 12.5, 400);
            l.setWrap(1.45);
            c.noteHeight = l.heightForWidth(width);
            y += c.noteHeight + 12;
        }
        for (int i = 0; i < c.rows.size(); ++i) {
            Row &r = c.rows[i];
            // Модель: 36, с янтарной строкой 43; остальные: 44, с пояснением 52,4. Черта над строкой входит в 36 и 44
            const bool two = !r.sub.isEmpty() || (r.compact && !r.warn.isEmpty());
            r.lines = 1;
            if (two && !r.compact && !r.sub.contains(u'\\')) {
                int room = width - 28 - (r.valueWidth ? r.valueWidth + 14 : 0);
                for (QWidget *w : r.right) room -= wideOf(w) + 8;
                if (!r.right.isEmpty()) room -= 6;
                Label l(r.sub, 12.5, 400);
                l.setWrap(1.4);
                r.lines = qMax(1, qRound(l.heightForWidth(room) / 17.5));
            }
            const qreal h = (r.fixed ? r.fixed : r.compact ? (two ? 43.2 : 36) : (two ? 52.4 + 17.5 * (r.lines - 1) : 44)) + ((two || r.fixed) && i ? 1 : 0) + (r.error.isEmpty() ? 0 : 18);
            r.top = qRound(y) + (i ? 1 : 0);
            y += h;
            r.height = qRound(y) - r.top;
            int x = width - 14;
            for (auto k = r.right.size(); k-- > 0;) x -= put(r.right[k], x, r.top, r.height) + (r.compact ? 10 : 8);
        }
        if (!c.rows.isEmpty()) y += 16;
    }
    if (m_footLeft.isEmpty() && m_footRight.isEmpty()) return qRound(y);
    const int foot = qRound(y);
    int x = 0;
    for (QWidget *w : m_footLeft) { w->setGeometry(x, foot, w->sizeHint().width(), 28); x += w->width() + 8; }
    x = width;
    for (auto k = m_footRight.size(); k-- > 0;) { QWidget *w = m_footRight[k]; w->setGeometry(x - w->sizeHint().width(), foot, w->sizeHint().width(), 28); x -= w->width() + 8; }
    return foot + m_footHeight;
}

void CardPage::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const auto left = Qt::AlignLeft | Qt::AlignVCenter;
    for (const Card &c : m_cards) {
        int y = c.top;
        if (!c.title.isEmpty()) { theme::text(p, QRectF(0, y, width(), 17), left, c.title, inter(13, 600), QColor(kText)); y += 24; }
        if (!c.note.isEmpty()) {
            Label l(c.note, 12.5, 400, kGray);
            l.setWrap(1.45);
            l.drawWrapped(p, QPointF(0, y), width());
        }
        if (c.rows.isEmpty()) continue;
        const Row &last = c.rows.last();
        round(p, QRectF(0, c.rows[0].top, width(), last.top + last.height - c.rows[0].top), 8, QColor(0x30, 0x30, 0x30));
        for (int i = 0; i < c.rows.size(); ++i) {
            const Row &r = c.rows[i];
            if (i) p.fillRect(QRectF(0, r.top - 1, width(), 1), QColor(0x3a, 0x3a, 0x3a));
            int end = r.right.isEmpty() ? width() - 14 : r.right[0]->x() - (r.compact ? 10 : r.valueWidth ? 8 : 14);
            if (r.valueWidth) {
                theme::text(p, QRectF(end - r.valueWidth, r.top, r.valueWidth, r.height), Qt::AlignRight | Qt::AlignVCenter, r.value, inter(r.compact ? 12.5 : 13), QColor(kGray));
                end -= r.valueWidth + (r.compact ? 10 : 14);
            }
            // Длинный путь обрезается посередине: конец с самой папкой важнее
            const QString under = r.sub.isEmpty() ? r.warn : r.sub.contains(u'\\') ? QFontMetrics(inter(12.5)).elidedText(r.sub, Qt::ElideMiddle, int(end) - 16) : r.sub;
            const qreal block = 17 + (under.isEmpty() ? 0 : 2 + (r.compact ? 16 : 18) + 17.5 * (r.lines - 1)) + (r.error.isEmpty() ? 0 : 18), w = end - 14;
            qreal y0 = r.top + (r.height - block) / 2;
            theme::text(p, QRectF(14, y0, w, 17), left, r.text, inter(), QColor(kText), true);
            if (!r.tech.isEmpty()) { const qreal x = textWidth(r.text, inter()) + 9; theme::text(p, QRectF(14 + x, y0, w - x, 17), left, r.tech, inter(12.5), QColor(0x8f, 0x8f, 0x8f), true); }
            y0 += 19;
            if (r.lines > 1) {
                Label l(under, 12.5, 400, kGray);
                l.setWrap(1.4);
                l.drawWrapped(p, QPointF(14, qRound(y0)), int(w));
                y0 += 17.5 * r.lines;
            } else if (!under.isEmpty()) { theme::text(p, QRectF(14, y0, w, r.compact ? 16 : 18), left, under, inter(12.5), r.sub.isEmpty() ? QColor(0xd9, 0xa2, 0x5c) : QColor(kGray), true); y0 += 18; }
            if (!r.error.isEmpty()) theme::text(p, QRectF(14, y0, w, 18), left, r.error, inter(12.5), QColor(0xf2, 0x7a, 0x7e), true);
        }
    }
}
