#include "beforewindow.h"
#include <QKeyEvent>
#include <QPainter>

using namespace theme;

BeforeWindow::BeforeWindow(QWidget *owner, const QList<Row> &rows) : Dialog(owner, tx("before.title"), 520), m_rows(rows) {
    const auto plain = [this](const QString &t) { auto *b = new Button(Button::Normal, t, {}, this); b->setFill(QColor(0x3d, 0x3d, 0x3d)); b->setPadding(11, 11); return b; };
    const QRect b = body();
    const int x = b.left() + 20, w = b.width() - 40;
    int y = b.top() + kHeader + 4;
    auto *text = new Label(tx("before.text"), 13, 400, 0xffd2d2d2, this);
    text->setWrap(1.5);
    text->setGeometry(x, y, w, text->heightForWidth(w));
    y += text->height() + 12;
    for (const Row &r : m_rows) {
        const int top = y + (m_places.isEmpty() ? 0 : 1);
        int right = 14;
        Button *find = nullptr;
        if (r.find) {
            find = m_find = plain(tx("missing.find"));
            right += find->sizeHint().width() + 12;
            connect(find, &QAbstractButton::clicked, this, [this] { const auto f = onFind; close(); if (f) f(); });
        }
        auto *title = new Label(r.title, 13, 400, kText, this), *sub = new Label(r.text, 12.5, 400, kGray, this);
        title->setWrap(1.45);
        sub->setWrap(1.45);
        const int tw = w - 43 - right, th = title->heightForWidth(tw), sh = sub->heightForWidth(tw);
        title->setGeometry(x + 43, top + 11, tw, th);
        sub->setGeometry(x + 43, top + 11 + th, tw, sh);
        const int bottom = top + 11 + th + sh + 11;
        if (find) { const QSize s = find->sizeHint(); find->setGeometry(x + w - 14 - s.width(), top + (bottom - top - 28) / 2, s.width(), 28); }
        m_places << QRect(x, y, w, bottom - y);
        y = bottom;
    }
    y += 18;
    m_go = plain(tx("before.go"));
    m_cancel = new Button(Button::Primary, tx("cancel"), {}, this);
    m_cancel->setFontSize(13, 600);
    m_cancel->setPadding(11, 11);
    const int cw = m_cancel->sizeHint().width(), gw = m_go->sizeHint().width();
    m_cancel->setGeometry(x + w - cw, y, cw, 28);
    m_go->setGeometry(x + w - cw - 8 - gw, y, gw, 28);
    setBodyHeight(y + 28 + 18 - b.top());
    connect(m_cancel, &QAbstractButton::clicked, this, [this] { close(); });
    connect(m_go, &QAbstractButton::clicked, this, [this] { const auto f = onGo; close(); if (f) f(); });
}

void BeforeWindow::ask() {
    const QSize o = parentWidget()->size(), b = body().size();
    openAt({(o.width() - b.width()) / 2, qBound(0, qRound(o.height() * 210 / 768.), qMax(0, o.height() - b.height()))}, true, true);
}

void BeforeWindow::paintEvent(QPaintEvent *e) {
    Dialog::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    round(p, m_places.first().united(m_places.last()), 8, QColor(0x30, 0x30, 0x30));
    for (int i = 0; i < m_rows.size(); ++i) {
        const QRectF r = m_places[i];
        if (i) p.fillRect(QRectF(r.left(), r.top(), r.width(), 1), QColor(0x3a, 0x3a, 0x3a));
        iconCentered(p, m_rows[i].icon, QRectF(r.left() + 14, r.top(), 17, r.height()), 17, QColor(kGray));
    }
}

void BeforeWindow::keyPressEvent(QKeyEvent *e) {
    // Enter — синяя «Отмена», если Tab не увёл на другую кнопку
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) {
        auto *f = dynamic_cast<Button *>(focusWidget());
        (f ? f : m_cancel)->click();
    } else Dialog::keyPressEvent(e);
}
