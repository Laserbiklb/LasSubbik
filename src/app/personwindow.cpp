#include "personwindow.h"
#include <QKeyEvent>
#include <QMouseEvent>
#include <QWheelEvent>

using namespace theme;

namespace {
constexpr int kRow = 40, kWide = 380, kMaxRows = 8;
struct Named { int color; const char *name; };
constexpr Named kColors[] = {{0xC2410C, "color.rust"}, {0x0F766E, "color.teal"}, {0xBE185D, "color.crimson"}, {0x4D7C0F, "color.olive"}, {0x1D4ED8, "color.blue"}, {0xA16207, "color.ochre"}, {0x7E22CE, "color.violet"}, {0x475569, "color.steel"}};
QString counted(int n) { const int a = n % 10, b = n % 100; return tx(a == 1 && b != 11 ? "cue.one" : a >= 2 && a <= 4 && (b < 12 || b > 14) ? "cue.few" : "cue.many").arg(n); }
}  // namespace

QColor people::edge(int color) { return QColor::fromRgb(QRgb(core::personEdge(color)) | 0xff000000u); }
std::function<void(QPainter &, const QRectF &, const QColor &)> people::dot(int color) {
    return [color](QPainter &p, const QRectF &r, const QColor &) {
        const QRectF b(r.center().x() - 5, r.center().y() - 5, 10, 10);
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        if (color < 0) { p.setPen(QPen(QColor(0x8f, 0x8f, 0x8f), 1.3)); p.setBrush(Qt::NoBrush); p.drawEllipse(b.adjusted(.65, .65, -.65, -.65)); }
        else { p.setPen(Qt::NoPen); p.setBrush(edge(color)); p.drawEllipse(b); }
        p.restore();
    };
}

PersonWindow::PersonWindow(QWidget *owner) : Dialog(owner, tx("people.title"), kWide) {
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    m_hint = new Label(tx("people.hint"), 13, 400, kGray, this);
    m_hint->setWrap(1.45);
    const int h = m_hint->heightForWidth(kWide - 40);
    m_hint->setGeometry(kMargin + 20, kMargin + kHeader + 4, kWide - 40, h);
    m_top = kHeader + 4 + h + 8;
    const auto button = [this](const char *text) {
        auto *b = new Button(Button::Normal, tx(text), {}, this);
        b->setFill(QColor(0x3d, 0x3d, 0x3d));
        b->setPadding(11, 11);
        return b;
    };
    m_merge = button("people.merge");
    m_drop = button("people.drop");
    connect(m_merge, &QAbstractButton::clicked, this, [this] { closeName(true); open(mergeMenu(), m_merge->mapToGlobal(QPoint(0, m_merge->height() + 4)), m_merge->mapToGlobal(QPoint(0, -4)).y()); });
    connect(m_drop, &QAbstractButton::clicked, this, [this] { dropNow(); });
}

QRect PersonWindow::listRect() const { return {body().left() + 12, body().top() + m_top, kWide - 24, qMax(1, qMin(rows(), kMaxRows)) * kRow}; }
QRect PersonWindow::rowRect(int r) const { const QRect l = listRect(); return {l.left(), l.top() + r * kRow - m_scroll, l.width(), kRow}; }
QRect PersonWindow::colorRect(int r) const { const QRect b = rowRect(r); return {b.left() + 8, b.top() + 8, 24, 24}; }
int PersonWindow::maxScroll() const { return qMax(0, rows() * kRow - listRect().height()); }
int PersonWindow::rowAt(const QPoint &p) const {
    const QRect l = listRect();
    const int r = l.contains(p) ? (p.y() - l.top() + m_scroll) / kRow : -1;
    return r < rows() ? r : -1;
}

void PersonWindow::refresh(const core::Project &p) {
    m_people = core::persons(p);
    m_counts.clear();
    const auto counts = core::cueCounts(p);
    for (const auto &x : m_people) { const auto n = counts.find(x->id); m_counts.push_back(n == counts.end() ? 0 : n->second); }
    const bool have = std::any_of(m_people.begin(), m_people.end(), [&](const auto &x) { return x->id == m_current; });
    if (!have) m_current = {};
    if (m_field && std::none_of(m_people.begin(), m_people.end(), [&](const auto &x) { return x->id == m_naming; })) closeName(false);
    m_scroll = qBound(0, m_scroll, maxScroll());
    m_merge->setEnabled(have && rows() > 1);
    m_drop->setEnabled(have);
    const int y = m_top + listRect().height() + 18;
    m_merge->setGeometry(body().left() + 20, body().top() + y, m_merge->sizeHint().width(), 28);
    m_drop->setGeometry(m_merge->geometry().right() + 1 + 8, m_merge->y(), m_drop->sizeHint().width(), 28);
    setBodyHeight(y + 28 + 18);
    if (m_field) for (int i = 0; i < rows(); ++i) if (idAt(i) == m_naming) m_field->move(rowRect(i).left() + 38, rowRect(i).top() + 6);
    update();
}

void PersonWindow::setCurrent(const core::Id &id) {
    m_current = id;
    for (int i = 0; i < rows(); ++i) if (idAt(i) == id) m_scroll = qBound(qMax(0, (i + 1) * kRow - listRect().height()), m_scroll, i * kRow);
    const bool have = bool(id);
    m_merge->setEnabled(have && rows() > 1);
    m_drop->setEnabled(have);
    update();
}

void PersonWindow::open(const QList<MenuItem> &items, const QPoint &at, int otherY) {
    auto *m = new Menu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    m->set(items);
    m->popupAt(at, otherY);
}

QList<MenuItem> PersonWindow::mergeMenu() {
    QList<MenuItem> l;
    for (const auto &x : m_people) {
        if (x->id == m_current) continue;
        MenuItem m;
        m.text = QString::fromStdString(x->name);
        m.picture = people::dot(x->color);
        m.run = [this, from = m_current, into = x->id] { if (onMerge) onMerge(from, into); };
        l << m;
    }
    return l;
}

QList<MenuItem> PersonWindow::colorMenu(const core::Id &id) {
    QList<MenuItem> l;
    int now = -1;
    for (const auto &x : m_people) if (x->id == id) now = x->color;
    for (const Named &c : kColors) {
        MenuItem m;
        m.text = tx(c.name);
        m.checked = c.color == now;
        m.picture = [c](QPainter &p, const QRectF &r, const QColor &) { round(p, QRectF(r.center().x() - 7, r.center().y() - 7, 14, 14), 3, QColor::fromRgb(QRgb(c.color) | 0xff000000u)); };
        m.run = [this, id, c] { if (onColor) onColor(id, c.color); };
        l << m;
    }
    MenuItem own;
    own.text = tx("mark.own");
    own.run = [this, id, now] {
        int row = 0;
        for (int i = 0; i < rows(); ++i) if (idAt(i) == id) row = i;
        if (pickColor) pickColor(this, colorRect(row), now, [this, id](int c) { if (onColor) onColor(id, c); });
    };
    l << MenuItem::separator() << own;
    return l;
}

void PersonWindow::editName(int row) {
    closeName(true);
    if (row < 0 || row >= rows()) return;
    m_naming = idAt(row);
    m_field = new TextField(tx("people.name"), this);
    m_field->setMaxLength(core::kPersonName);
    m_field->setText(QString::fromStdString(m_people[std::size_t(row)]->name));
    m_field->setGeometry(rowRect(row).left() + 38, rowRect(row).top() + 6, kWide - 24 - 38 - 90, 28);
    m_field->installEventFilter(this);
    connect(m_field, &QLineEdit::returnPressed, this, [this] { closeName(true); });
    m_field->show();
    m_field->setFocus();
    m_field->selectAll();
}

void PersonWindow::closeName(bool write) {
    if (!m_field) return;
    TextField *f = std::exchange(m_field, nullptr);
    const core::Id id = std::exchange(m_naming, {});
    const QString name = f->text().trimmed();
    const bool had = f->hasFocus();
    f->hide();
    f->deleteLater();
    if (had) setFocus();
    if (write && !name.isEmpty() && onName) onName(id, name);     // пустое не принимается — остаётся прежнее
    update();
}

bool PersonWindow::eventFilter(QObject *o, QEvent *e) {
    if (o == m_field) {
        if (e->type() == QEvent::KeyPress && static_cast<QKeyEvent *>(e)->key() == Qt::Key_Escape) { closeName(false); return true; }
        if (e->type() == QEvent::FocusOut && static_cast<QFocusEvent *>(e)->reason() != Qt::PopupFocusReason) closeName(true);
    }
    return Dialog::eventFilter(o, e);
}

void PersonWindow::paintEvent(QPaintEvent *e) {
    Dialog::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRect l = listRect();
    if (!rows()) { theme::text(p, l.adjusted(8, 0, -8, 0), Qt::AlignLeft | Qt::AlignVCenter, tx("people.none"), inter(), QColor(kGray)); return; }
    p.setClipRect(l);
    for (int r = m_scroll / kRow; r < rows(); ++r) {
        const QRectF b = rowRect(r);
        if (b.top() >= l.bottom()) break;
        const core::Person &x = *m_people[std::size_t(r)];
        const bool on = x.id == m_current;
        if (on) round(p, b, 6, QColor(kPicked)); else if (r == m_hot) round(p, b, 6, QColor(0x33, 0x33, 0x33));
        round(p, colorRect(r), 5, QColor::fromRgb(QRgb(x.color) | 0xff000000u));
        const QString n = counted(m_counts[std::size_t(r)]);
        const double w = textWidth(n, inter(12.5));
        if (!(m_field && m_naming == x.id)) theme::text(p, b.adjusted(44, 0, -10 - w - 12, 0), Qt::AlignLeft | Qt::AlignVCenter, QString::fromStdString(x.name), inter(13, on ? 600 : 400), QColor(kText), true);
        theme::text(p, b.adjusted(44, 0, -10, 0), Qt::AlignRight | Qt::AlignVCenter, n, inter(12.5), on ? QColor(0xb3, 0xc6, 0xe8) : QColor(kGray));
    }
    if (const int m = maxScroll()) {
        p.setClipping(false);
        const qreal h = qMax(24., double(l.height()) * l.height() / (rows() * kRow));
        round(p, QRectF(body().right() - 7, l.top() + (l.height() - h) * m_scroll / m, 4, h), 2, QColor(kOff));
    }
}

void PersonWindow::dropNow() { closeName(false); if (onDrop && m_current) onDrop(m_current); }

void PersonWindow::mousePressEvent(QMouseEvent *e) {
    if (const QPoint at = e->position().toPoint(); e->button() == Qt::LeftButton && maxScroll() && at.x() >= body().right() - 12 && at.y() >= listRect().top() && at.y() < listRect().bottom()) { m_barAt = at.y(); m_barFrom = m_scroll; return; }
    const int r = e->button() == Qt::LeftButton ? rowAt(e->position().toPoint()) : -1;
    if (r < 0) return Dialog::mousePressEvent(e);
    const core::Id id = idAt(r);
    closeName(true);
    if (colorRect(r).contains(e->position().toPoint())) {
        const QRect c = colorRect(r);
        return open(colorMenu(id), mapToGlobal(QPoint(c.left(), c.bottom() + 4)), mapToGlobal(QPoint(0, c.top() - 4)).y());
    }
    setCurrent(id);
    if (onPick) onPick(id);
}

void PersonWindow::mouseDoubleClickEvent(QMouseEvent *e) {
    const int r = e->button() == Qt::LeftButton ? rowAt(e->position().toPoint()) : -1;
    if (r >= 0 && !colorRect(r).contains(e->position().toPoint())) editName(r);
}

void PersonWindow::mouseMoveEvent(QMouseEvent *e) {
    if (m_barAt >= 0 && e->buttons() & Qt::LeftButton) {      // тянут полоску прокрутки
        const double h = listRect().height(), thumb = qMax(24., h * h / (rows() * kRow));
        m_scroll = qBound(0, m_barFrom + qRound((e->position().y() - m_barAt) * maxScroll() / qMax(1., h - thumb)), maxScroll());
        return update();
    }
    m_barAt = -1;
    const int r = e->buttons() ? -1 : rowAt(e->position().toPoint());
    setCursor(r >= 0 && colorRect(r).contains(e->position().toPoint()) ? Qt::PointingHandCursor : Qt::ArrowCursor);
    if (r != m_hot) { m_hot = r; update(); }
    Dialog::mouseMoveEvent(e);
}

void PersonWindow::leaveEvent(QEvent *) { m_hot = -1; update(); }

void PersonWindow::wheelEvent(QWheelEvent *e) {
    closeName(true);
    m_scroll = qBound(0, m_scroll - e->angleDelta().y() * kRow * 2 / 120, maxScroll());
    m_hot = rowAt(e->position().toPoint());
    update();
    e->accept();
}

void PersonWindow::keyPressEvent(QKeyEvent *e) {
    int now = -1;
    for (int i = 0; i < rows(); ++i) if (idAt(i) == m_current) now = i;
    if ((e->key() == Qt::Key_Up || e->key() == Qt::Key_Down) && rows()) {
        const int to = qBound(0, e->key() == Qt::Key_Up ? now - 1 : now + 1, rows() - 1);
        setCurrent(idAt(to));
        if (onPick) onPick(m_current);
    } else if (e->key() == Qt::Key_F2 && now >= 0) editName(now);
    else Dialog::keyPressEvent(e);
}
