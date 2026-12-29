#include "collect.h"
#include "library.h"
#include <QDir>
#include <QFileInfo>
#include <QKeyEvent>
#include <QWheelEvent>

using namespace theme;

namespace {
constexpr QRgb kCard = 0xff303030, kRule = 0xff3a3a3a, kPlain = 0xff3d3d3d, kFound = 0xff58c08a;
constexpr int kRow = 38, kTall = 65, kMost = 6;
Button *plain(const QString &t, QWidget *p) { auto *b = new Button(Button::Normal, t, {}, p); b->setFill(QColor(kPlain)); b->setPadding(11, 11); return b; }
Button *blue(const QString &t, QWidget *p) { auto *b = new Button(Button::Primary, t, {}, p); b->setFontSize(13, 600); return b; }
QString iconOf(int type) { return type == 0 ? QStringLiteral("film") : type == 1 ? QStringLiteral("note") : type == 2 ? QStringLiteral("frm") : QStringLiteral("hist"); }
void middle(Dialog *d, int at) {
    const QSize o = d->parentWidget()->size(), b = d->body().size();
    d->openAt({(o.width() - b.width()) / 2, qBound(0, qRound(o.height() * at / 768.), qMax(0, o.height() - b.height()))}, true, true);
}
}  // namespace

// ---------------------------------------------------------------- «Собрать проект»

CollectWindow::CollectWindow(QWidget *owner, const QString &to) : Dialog(owner, tx("collect.title"), 500) {
    m_text = new Label(tx("collect.text"), 13, 400, kGray, this);
    m_text->setWrap(1.45);
    m_lost = new Label({}, 13, 400, 0xfff0b429, this);
    m_lost->setWrap(1.45);
    m_lost->hide();
    m_to = new TextField(tx("collect.to"), this);
    m_to->setText(QDir::toNativeSeparators(to));
    m_browse = plain(tx("collect.browse"), this);
    m_total = new Label(tx("collect.total").arg(QStringLiteral("…")), 13, 400, kGray, this);
    m_cancel = plain(tx("cancel"), this);
    m_go = blue(tx("collect.go"), this);
    m_go->setEnabled(false);
    m_rows = {{iconOf(0), tx("collect.video"), 0, QStringLiteral("…")}, {iconOf(3), tx("collect.rest"), 0, QStringLiteral("…")}};
    connect(m_browse, &QAbstractButton::clicked, this, [this] { if (const QString f = pick ? pick(m_to->text()) : QString(); !f.isEmpty()) m_to->setText(QDir::toNativeSeparators(f)); });
    connect(m_cancel, &QAbstractButton::clicked, this, [this] { close(); });
    connect(m_go, &QAbstractButton::clicked, this, [this] { if (m_to->text().trimmed().isEmpty()) return; const auto run = onGo; const QString f = m_to->text().trimmed(); close(); if (run) run(f); });
    arrange();
}

void CollectWindow::setPlan(const core::PackPlan &p) {
    m_rows.clear();
    const auto add = [&](const QString &icon, const char *name, const core::PackPlan::Part &x, bool counted) { if (x.size || x.count) m_rows << Row{icon, tx(name), counted ? x.count : 0, sizeText(x.size, 2)}; };
    add(iconOf(0), "collect.video", p.video, true);
    add(iconOf(1), "collect.sound", p.sound, true);
    add(iconOf(2), "collect.pictures", p.picture, true);
    add(QStringLiteral("aa"), "collect.fonts", p.fonts, true);
    add(iconOf(3), "collect.rest", p.rest, false);
    m_total->setText(tx("collect.total").arg(sizeText(p.size, 2)));
    if (!p.missing.empty()) {
        QStringList names;
        for (const std::string &s : p.missing) { if (names.size() == 5) { names << tx("drop.more").arg(int(p.missing.size()) - 5); break; } names << QString::fromStdString(s); }
        m_lost->setText(tx("collect.lost").arg(names.join(QStringLiteral(", "))));
        m_lost->show();
    }
    m_go->setEnabled(true);
    arrange();
}

QStringList CollectWindow::rows() const { QStringList r; for (const Row &x : m_rows) r << x.name + (x.count ? u' ' + QString::number(x.count) : QString()) + QStringLiteral(" — ") + x.size; return r; }

void CollectWindow::arrange() {
    const QRect b = body();
    const int x = b.left() + 20, w = b.width() - 40;
    int y = b.top() + kHeader + 4;
    m_text->setGeometry(x, y, w, m_text->heightForWidth(w));
    m_list = y + m_text->height() + 12;
    y = m_list + int(m_rows.size()) * kRow;
    if (!m_lost->isHidden()) { m_lost->setGeometry(x, y + 12, w, m_lost->heightForWidth(w)); y += 12 + m_lost->height(); }
    m_field = y + 14;
    const int bw = m_browse->sizeHint().width();
    m_browse->setGeometry(x + w - bw, m_field, bw, 28);
    m_to->setGeometry(x + 104, m_field, w - 104 - 8 - bw, 28);
    y = m_field + 28 + 18;
    const int gw = m_go->sizeHint().width(), cw = m_cancel->sizeHint().width();
    m_go->setGeometry(x + w - gw, y, gw, 28);
    m_cancel->setGeometry(x + w - gw - 8 - cw, y, cw, 28);
    m_total->setGeometry(x, y, w - gw - cw - 24, 28);
    setBodyHeight(y + 28 + 18 - b.top());
    update();
}

void CollectWindow::open() { middle(this, 168); m_go->setFocus(); }

void CollectWindow::paintEvent(QPaintEvent *e) {
    Dialog::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF l(body().left() + 20, m_list, body().width() - 40, double(m_rows.size()) * kRow);
    round(p, l, 8, QColor(kCard));
    for (int i = 0; i < m_rows.size(); ++i) {
        const Row &r = m_rows[i];
        const QRectF b(l.left() + 14, l.top() + i * kRow, l.width() - 28, kRow);
        if (i) p.fillRect(QRectF(l.left(), b.top(), l.width(), 1), QColor(kRule));
        iconCentered(p, r.icon, QRectF(b.left(), b.top(), 16, kRow), 16, QColor(kGray));
        theme::text(p, b.adjusted(28, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, r.name, inter(), QColor(kText));
        if (r.count) theme::text(p, b.adjusted(28 + textWidth(r.name, inter()) + 8, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, QString::number(r.count), inter(), QColor(kGray));
        theme::text(p, b, Qt::AlignRight | Qt::AlignVCenter, r.size, inter(), QColor(kGray));
    }
    theme::text(p, QRectF(l.left(), m_field, 96, 28), Qt::AlignLeft | Qt::AlignVCenter, tx("collect.to"), inter(), QColor(kGray));
}

void CollectWindow::keyPressEvent(QKeyEvent *e) {
    if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && m_go->isEnabled()) return m_go->click();
    Dialog::keyPressEvent(e);
}

// ---------------------------------------------------------------- пропавшие файлы

MissingWindow::MissingWindow(QWidget *owner, QList<Row> rows, bool opening) : Dialog(owner, tx("missing.title"), 620), m_rows(std::move(rows)), m_opening(opening) {
    m_text = new Label(tx("missing.text"), 13, 400, kGray, this);
    m_text->setWrap(1.45);
    for (int i = 0; i < m_rows.size(); ++i) {
        m_points << plain(tx("missing.point"), this);
        connect(m_points.back(), &QAbstractButton::clicked, this, [this, i] { if (onPoint) onPoint(i); });
    }
    m_rest = plain(tx(opening ? "missing.without" : "missing.done"), this);
    m_search = blue(tx("missing.search"), this);
    connect(m_rest, &QAbstractButton::clicked, this, [this] { close(); });
    connect(m_search, &QAbstractButton::clicked, this, [this] { if (onSearch) onSearch(); });
    arrange();
}

Button *MissingWindow::pointButton(int row) const { return m_points[row]; }
QRect MissingWindow::listRect() const { return {body().left() + 20, m_text->geometry().bottom() + 1 + 12, body().width() - 40, int(qMin<qsizetype>(m_rows.size(), kMost)) * kTall}; }

void MissingWindow::arrange() {
    const QRect b = body();
    const int x = b.left() + 20, w = b.width() - 40;
    m_text->setGeometry(x, b.top() + kHeader + 4, w, m_text->heightForWidth(w));
    const QRect l = listRect();
    m_scroll = qBound(0, m_scroll, int(m_rows.size()) * kTall - l.height());
    for (int i = 0; i < m_rows.size(); ++i) {
        const int bw = m_points[i]->sizeHint().width(), y = l.top() + i * kTall - m_scroll + (kTall - 28) / 2;
        m_points[i]->setGeometry(l.right() + 1 - 14 - bw, y, bw, 28);
        m_points[i]->setVisible(m_rows[i].found.isEmpty() && y >= l.top() && y + 28 <= l.bottom() + 1);
    }
    const bool all = std::all_of(m_rows.begin(), m_rows.end(), [](const Row &r) { return !r.found.isEmpty(); });
    m_search->setVisible(!all);
    const int y = l.bottom() + 1 + 18, sw = all ? -8 : m_search->sizeHint().width(), rw = m_rest->sizeHint().width();
    if (!all) m_search->setGeometry(x + w - sw, y, sw, 28);
    m_rest->setGeometry(x + w - sw - 8 - rw, y, rw, 28);
    setBodyHeight(y + 28 + 18 - b.top());
    update();
}

void MissingWindow::open() { middle(this, 170); m_search->setFocus(); }

void MissingWindow::setFound(const QString &path, const QString &now) {
    for (Row &r : m_rows) if (r.path == path) r.found = now;
    // Нашлось всё — остаётся одна синяя «Готово»
    if (std::all_of(m_rows.begin(), m_rows.end(), [](const Row &r) { return !r.found.isEmpty(); })) {
        delete m_rest;
        m_rest = blue(tx("missing.done"), this);
        connect(m_rest, &QAbstractButton::clicked, this, [this] { close(); });
        m_rest->show();
    }
    arrange();
}

void MissingWindow::setBusy(bool on) {
    m_search->setEnabled(!on);
    for (Button *b : m_points) b->setEnabled(!on);
    m_text->setText(tx(on ? "missing.searching" : "missing.text"));
    arrange();
}

void MissingWindow::paintEvent(QPaintEvent *e) {
    Dialog::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRect l = listRect();
    round(p, l, 8, QColor(kCard));
    p.setClipRect(l);
    for (int i = 0; i < m_rows.size(); ++i) {
        const Row &r = m_rows[i];
        const QRectF b(l.left(), l.top() + i * kTall - m_scroll, l.width(), kTall);
        if (b.bottom() < l.top() || b.top() > l.bottom()) continue;
        if (i) p.fillRect(QRectF(b.left(), b.top(), b.width(), 1), QColor(kRule));
        iconCentered(p, iconOf(r.type), QRectF(b.left() + 14, b.top(), 16, kTall), 16, QColor(kGray));
        const qreal right = r.found.isEmpty() ? m_points[i]->width() + 28 : 42;
        const QFileInfo f(r.path);
        theme::text(p, QRectF(b.left() + 43, b.top() + 14, b.width() - 43 - right, 17), Qt::AlignLeft | Qt::AlignVCenter, f.fileName(), inter(), QColor(kText), true);
        theme::text(p, QRectF(b.left() + 43, b.top() + 33, b.width() - 43 - right, 16), Qt::AlignLeft | Qt::AlignVCenter,
                    r.found.isEmpty() ? tx("missing.was").arg(QDir::toNativeSeparators(f.path())) : tx("missing.found").arg(QDir::toNativeSeparators(r.found)), inter(12.5), QColor(r.found.isEmpty() ? kGray : kFound), true);
        if (!r.found.isEmpty()) theme::text(p, QRectF(b.right() - 34, b.top(), 20, kTall), Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("✓"), inter(), QColor(kFound));
    }
    p.setClipping(false);
    if (const int all = int(m_rows.size()) * kTall; all > l.height()) {
        const qreal h = qMax(24., double(l.height()) * l.height() / all);
        round(p, QRectF(l.right() + 6, l.top() + (l.height() - h) * m_scroll / (all - l.height()), 4, h), 2, QColor(kOff));
    }
}

void MissingWindow::wheelEvent(QWheelEvent *e) {
    m_scroll -= e->angleDelta().y() * kTall / 120;
    arrange();
    e->accept();
}
