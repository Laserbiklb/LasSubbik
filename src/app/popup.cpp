#include "popup.h"
#include "motion.h"
#include <QApplication>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QScreen>
#include <QTimer>
#include <QTimerEvent>
#include <cmath>
#include <cstring>

using namespace theme;

// Мягкая тень: три прохода усреднения дают почти то же, что размытие в браузере.
// Середина у тени ровная, поэтому считаются только углы и края, а середина растягивается: большое окно появляется без заминки
QPixmap softShadow(const QSize &size, qreal dpr, qreal radius, int margin, int down, int alpha, qreal soft) {
    const QSize px = size * dpr;
    const int r = int(soft * dpr), edge = int(std::ceil((margin + qAbs(down) + radius) * dpr)) + 3 * r + 3;
    const int w = qMin(px.width(), 2 * edge + 1), h = qMin(px.height(), 2 * edge + 1), moreX = px.width() - w, moreY = px.height() - h;
    QImage img(w, h, QImage::Format_Alpha8);
    img.fill(0);
    {
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(dpr, dpr);
        p.setCompositionMode(QPainter::CompositionMode_Source);
        round(p, QRectF(QPointF(), size).adjusted(margin, margin + down, -margin - moreX / dpr, -margin + down - moreY / dpr), radius, QColor(0, 0, 0, alpha));
    }
    std::vector<uchar> line(size_t(qMax(w, h)));
    auto blur = [&](uchar *d, int step, int n) {
        for (int pass = 0; pass < 3; ++pass) {
            int sum = 0;
            for (int i = 0; i < n; ++i) line[size_t(i)] = d[i * step];
            for (int i = -r; i < n; ++i) {
                if (i + r < n) sum += line[size_t(i + r)];
                if (i - r - 1 >= 0) sum -= line[size_t(i - r - 1)];
                if (i >= 0) d[i * step] = uchar(sum / (2 * r + 1));
            }
        }
    };
    for (int y = 0; y < h; ++y) blur(img.scanLine(y), 1, w);
    for (int x = 0; x < w; ++x) blur(img.bits() + x, int(img.bytesPerLine()), h);
    QImage out(px, QImage::Format_ARGB32_Premultiplied);
    const int cutX = moreX ? edge : w, cutY = moreY ? edge : h;
    for (int y = 0; y < px.height(); ++y) {
        auto *o = reinterpret_cast<QRgb *>(out.scanLine(y));
        if (y > cutY && y <= cutY + moreY) { std::memcpy(o, out.constScanLine(cutY), size_t(px.width()) * sizeof *o); continue; }
        const uchar *a = img.constScanLine(y <= cutY ? y : y - moreY);
        for (int x = 0; x < cutX; ++x) o[x] = qRgba(0, 0, 0, a[x]);
        if (moreX) std::fill_n(o + cutX, moreX, qRgba(0, 0, 0, a[cutX]));
        for (int x = cutX; x < w; ++x) o[x + moreX] = qRgba(0, 0, 0, a[x]);
    }
    QPixmap pm = QPixmap::fromImage(std::move(out));
    pm.setDevicePixelRatio(dpr);
    return pm;
}

namespace {
QRect workArea(const QPoint &at) {
    const QScreen *s = QGuiApplication::screenAt(at);
    return (s ? s : QGuiApplication::primaryScreen())->availableGeometry();
}
}  // namespace

Popup::Popup(QWidget *parent, Qt::WindowFlags type)
    : QWidget(parent, type | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint) {
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_NoMouseReplay);
    setMouseTracking(true);
}

void Popup::paintEvent(QPaintEvent *) {
    const qreal dpr = devicePixelRatioF();
    if (m_shadow.deviceIndependentSize().toSize() != size() || m_shadow.devicePixelRatio() != dpr)
        m_shadow = softShadow(size(), dpr, m_radius, kShadow, 6, 140, kShadow / 4.);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.drawPixmap(0, 0, m_shadow);
    round(p, QRectF(body()).adjusted(-1, -1, 1, 1), m_radius + 1, m_edge);
    round(p, body(), m_radius, m_back);
}

namespace { quint64 g_closedBy = 0; QPointer<QWidget> g_pressed, g_opener; }
void Popup::pressed(QWidget *button) { g_pressed = button; }
bool Popup::closedBy(const QMouseEvent *e, const QWidget *button) { return e->timestamp() && e->timestamp() == g_closedBy && g_opener == button; }
void Popup::setVisible(bool on) {
    if (on != isVisible() && isWindow() && !m_aside) { if (on) motion::appear(this, m_from); else if (!m_plain) motion::leave(this); }
    QWidget::setVisible(on);
}
void Popup::showEvent(QShowEvent *e) { if (!m_aside && !m_opener) m_opener = std::exchange(g_pressed, nullptr); QWidget::showEvent(e); }

void Popup::mousePressEvent(QMouseEvent *e) {
    if (isWindow() && (windowFlags() & Qt::WindowType_Mask) == Qt::Popup && !body().contains(e->position().toPoint())) { g_closedBy = e->timestamp(); g_opener = m_opener; close(); }
}

void Popup::hideEvent(QHideEvent *e) { QWidget::hideEvent(e); if (!m_aside) emit closed(); }

// ---------------------------------------------------------------- Menu

namespace { constexpr int kRow = 28, kPad = 5, kLineRow = 11; }

Menu::Menu(QWidget *parent) : Popup(parent, parent && qobject_cast<Menu *>(parent) ? Qt::ToolTip : Qt::Popup) {
    m_parentMenu = qobject_cast<Menu *>(parent);
    m_from = {0, -5};
}

QRect Menu::itemRect(int i) const {
    const QRect b = body();
    int y = b.y() + kPad - m_scroll;
    for (int k = 0; k < i; ++k) y += m_items[k].line ? kLineRow : kRow;
    return {b.x() + kPad, y, b.width() - 2 * kPad, m_items[i].line ? kLineRow : kRow};
}

int Menu::at(const QPoint &p) const {
    if (!body().contains(p)) return -1;
    for (int i = 0; i < m_items.size(); ++i) if (!m_items[i].line && itemRect(i).contains(p)) return i;
    return -1;
}

void Menu::popupAt(const QPoint &pos, int otherY) {
    qreal w = 0;
    int h = 2 * kPad;
    for (const MenuItem &m : m_items) m_checks = m_checks || m.checked;    // есть что отметить — место под галочку
    for (const MenuItem &m : m_items) {
        h += m.line ? kLineRow : kRow;
        const qreal right = m.sub ? 12 : m.right.isEmpty() ? 0 : textWidth(m.right, inter(12));
        w = qMax(w, 24 + 2 * kPad + (m.words ? 0 : textWidth(m.text, inter())) + 10 + right + (m_checks ? 20 : 0) + (m.picture ? 30 : 0));
    }
    QPoint at = pos;
    const QRect area = workArea(pos);
    m_most = h;                                    // длиннее экрана — листается колёсиком и стрелками
    h = qMin(h, area.height());
    m_scroll = 0;
    m_armed = false;
    m_openAt = QCursor::pos();
    setBodySize({qMin(qMax(int(std::ceil(w)), m_minWidth), area.width()), h});
    if (at.y() + h > area.bottom() + 1) at.setY(otherY != kNoOther && otherY - h >= area.top() ? otherY - h : area.bottom() + 1 - h);
    at.setX(qMax(area.left(), qMin(at.x(), area.right() + 1 - body().width())));
    at.setY(qMax(area.top(), at.y()));
    placeBody(at);
    m_home = at;
    Tooltips::hideNow();
    show();
    if (!m_parentMenu) setFocus();
}

void Menu::scrollTo(int y) {
    const int to = qBound(0, y, qMax(0, m_most - body().height()));
    if (to == m_scroll) return;
    closeSub();
    m_scroll = to;
    update();
}

void Menu::wheelEvent(QWheelEvent *e) {
    const QPoint g = e->globalPosition().toPoint();
    Menu *deep = this;
    for (Menu *m = this; m; m = m->m_sub) if (m->body().contains(m->mapFromGlobal(g))) deep = m;
    deep->scrollTo(deep->m_scroll - e->angleDelta().y() * 3 * kRow / 120);
    deep->m_current = deep->at(deep->mapFromGlobal(g));
    deep->update();
    e->accept();
}

void Menu::paintEvent(QPaintEvent *e) {
    Popup::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (m_most > body().height()) {
        const QRect b = body();
        const double k = double(b.height()) / m_most, high = qMax(24., (b.height() - 8) * k);
        round(p, QRectF(b.right() - 4, b.top() + 4 + (b.height() - 8 - high) * m_scroll / (m_most - b.height()), 3, high), 1.5, QColor(0x5a, 0x5a, 0x5a));
        p.setClipRect(b);
    }
    for (int i = 0; i < m_items.size(); ++i) {
        const MenuItem &m = m_items[i];
        const QRectF r = itemRect(i);
        if (m.line) { p.fillRect(QRectF(r.x(), r.y() + 5, r.width(), 1), QColor(kPopupLine)); continue; }
        const bool on = i == m_current && m.enabled;
        if (on) round(p, r, 4, QColor(0x48, 0x48, 0x48));
        QRectF t = r.adjusted(12, 0, -12, 0);
        const QColor fg = on ? QColor(kWhite) : m.enabled ? QColor(kText) : QColor(0x75, 0x75, 0x75);
        const QColor gray = on ? QColor(0xd6, 0xd6, 0xd6) : m.enabled ? QColor(kGray) : QColor(0x68, 0x68, 0x68);
        // Галочка слева, где для неё оставлено место
        auto check = [&](qreal x) {
            p.setPen(QPen(fg, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            const qreal y = r.center().y();
            p.drawPolyline(QPolygonF{{x, y + .5}, {x + 3, y + 3.5}, {x + 8.5, y - 3.5}});
        };
        if (m_checks) {
            if (m.checked) check(t.x() - 2);
            t.adjust(20, 0, 0, 0);
        }
        if (m.picture) { m.picture(p, QRectF(t.x(), r.center().y() - 8.5, 18, 18), fg); t.adjust(30, 0, 0, 0); }
        if (m.words) m.words(p, t, fg); else theme::text(p, t.adjusted(0, 0, m.sub ? -14 : m.right.isEmpty() ? 0 : -10 - textWidth(m.right, inter(12)), 0), Qt::AlignLeft | Qt::AlignVCenter, m.text, inter(), fg, true);
        if (m.sub) {
            const QPointF c(t.right() - 3, r.center().y());
            p.setPen(Qt::NoPen);
            p.setBrush(gray);
            p.drawPolygon(QPolygonF{c + QPointF(-3, -3), c + QPointF(2, 0), c + QPointF(-3, 3)});
        } else if (!m.right.isEmpty())
            theme::text(p, t, Qt::AlignRight | Qt::AlignVCenter, m.right, inter(12), gray);
    }
}

void Menu::setCurrent(int i, bool sub) {
    if (i != m_current) {
        m_current = i;
        update();
        if (i >= 0 && m_items[i].over) m_items[i].over();
    }
    if (m_sub && m_subOf != i) closeSub();
    if (sub && i >= 0 && m_items[i].sub && m_items[i].enabled && !m_sub) openSub(i, false);
}

void Menu::openSub(int i, bool selectFirst) {
    closeSub();
    m_sub = new Menu(this);
    m_subOf = i;
    m_sub->set(m_items[i].sub());
    m_sub->m_checks = m_checks;
    m_sub->setMinWidth(m_items[i].subWidth);
    const QRect r(mapToGlobal(itemRect(i).topLeft()), itemRect(i).size());
    m_sub->popupAt({mapToGlobal(body().topRight()).x() + 3, r.y() - kPad});
    // Справа не поместилось — слева от меню
    const QRect sb(m_sub->m_home, m_sub->body().size());       // не pos(): окошко ещё подъезжает
    if (sb.left() < mapToGlobal(body().topRight()).x()) m_sub->placeBody({mapToGlobal(body().topLeft()).x() - 2 - sb.width(), sb.y()});
    if (selectFirst) m_sub->step(1);
}

void Menu::closeSub() {
    if (!m_sub) return;
    m_sub->closeSub();
    m_sub->hide();
    m_sub->deleteLater();
    m_sub = nullptr;
    m_subOf = -1;
}

void Menu::closeAll() {
    Menu *root = this;
    while (root->m_parentMenu) root = root->m_parentMenu;
    root->closeSub();
    root->close();
}

void Menu::trigger(int i) {
    if (i < 0 || i >= m_items.size() || !m_items[i].enabled) return;
    if (m_items[i].sub) { if (m_subOf != i) openSub(i, false); return; }
    const auto run = m_items[i].run;
    closeAll();
    // Меню сначала исчезает, потом начинается действие
    if (run) QTimer::singleShot(0, qApp, run);
}

void Menu::step(int d) {
    if (m_items.isEmpty()) return;
    int i = m_current;
    for (int n = 0; n < m_items.size(); ++n) {
        i = i < 0 ? (d > 0 ? 0 : int(m_items.size()) - 1) : (i + d + int(m_items.size())) % int(m_items.size());
        if (!m_items[i].line && m_items[i].enabled) {
            const QRect r = itemRect(i), b = body();
            if (r.top() < b.top() + kPad) scrollTo(m_scroll + r.top() - b.top() - kPad);
            else if (r.bottom() > b.bottom() - kPad) scrollTo(m_scroll + r.bottom() - b.bottom() + kPad);
            setCurrent(i);
            return;
        }
    }
}

// Мышь и клавиши получает корневое меню, а отдаёт тому, что под мышью
void Menu::mouseMoveEvent(QMouseEvent *e) {
    const QPoint g = e->globalPosition().toPoint();
    if ((g - m_openAt).manhattanLength() > 4) m_armed = true;
    for (Menu *m = this, *deep = nullptr; m; m = m->m_sub) {
        deep = m->body().contains(m->mapFromGlobal(g)) ? m : deep;
        if (m->m_sub) continue;
        if (!deep) {
            if (onOutsideMove) onOutsideMove(g);
            return;
        }
        const int i = deep->at(deep->mapFromGlobal(g));
        if (i < 0) return;
        if (i != deep->m_current && deep->m_items[i].over) deep->m_items[i].over();
        deep->m_current = i;
        deep->update();
        Tooltips::hideNow();
        if (deep->m_timer) deep->killTimer(deep->m_timer);
        deep->m_timer = deep->m_subOf == i ? 0 : deep->startTimer(deep->m_sub || deep->m_items[i].sub ? 150 : 500);
        return;
    }
}

void Menu::timerEvent(QTimerEvent *) {
    killTimer(m_timer);
    m_timer = 0;
    if (!isVisible() || m_current < 0) return;
    if (m_sub && m_subOf != m_current) closeSub();
    if (m_items[m_current].sub && m_items[m_current].enabled && !m_sub) return openSub(m_current, false);
    // Серый пункт объясняет, почему он серый
    if (!m_items[m_current].enabled && !m_items[m_current].hint.isEmpty()) {
        QHelpEvent h(QEvent::ToolTip, QPoint(), QCursor::pos());
        setToolTip(m_items[m_current].hint);
        QApplication::sendEvent(this, &h);
        setToolTip({});
    }
}

void Menu::mousePressEvent(QMouseEvent *e) {
    m_armed = true;
    const QPoint g = e->globalPosition().toPoint();
    for (Menu *m = this; m; m = m->m_sub) if (m->body().contains(m->mapFromGlobal(g))) return;
    g_closedBy = e->timestamp();
    g_opener = m_opener;
    closeAll();
}

void Menu::mouseReleaseEvent(QMouseEvent *e) {
    if (!m_armed) return;                          // это отпустили кнопку, что открыла меню, а не выбрали пункт
    const QPoint g = e->globalPosition().toPoint();
    Menu *deep = nullptr;
    for (Menu *m = this; m; m = m->m_sub) if (m->body().contains(m->mapFromGlobal(g))) deep = m;
    if (!deep) return;
    const int i = deep->at(deep->mapFromGlobal(g));
    if (e->button() == Qt::RightButton && i >= 0 && deep->m_items[i].other) {
        const auto run = deep->m_items[i].other;
        closeAll();
        return run(g);
    }
    deep->trigger(i);
}

void Menu::leaveEvent(QEvent *) { if (!m_sub) { m_current = -1; update(); } }

void Menu::keyPressEvent(QKeyEvent *e) {
    Menu *m = this;
    while (m->m_sub && m->m_sub->m_current >= 0) m = m->m_sub;
    switch (e->key()) {
    case Qt::Key_Up: m->step(-1); break;
    case Qt::Key_Down: m->step(1); break;
    case Qt::Key_Home: m->m_current = -1; m->step(1); break;
    case Qt::Key_End: m->m_current = -1; m->step(-1); break;
    case Qt::Key_Return: case Qt::Key_Enter: case Qt::Key_Space:
        if (m->m_current >= 0 && m->m_items[m->m_current].sub) m->openSub(m->m_current, true);
        else m->trigger(m->m_current);
        break;
    case Qt::Key_Right:
        if (m->m_current >= 0 && m->m_items[m->m_current].sub && m->m_items[m->m_current].enabled) m->openSub(m->m_current, true);
        else if (onSideKey) onSideKey(1);
        break;
    case Qt::Key_Left:
        if (m->m_parentMenu) m->m_parentMenu->closeSub();
        else if (onSideKey) onSideKey(-1);
        break;
    case Qt::Key_Escape:
        if (m->m_parentMenu) m->m_parentMenu->closeSub();
        else closeAll();
        break;
    case Qt::Key_F10: closeAll(); break;
    default: break;
    }
}

void Menu::hideEvent(QHideEvent *e) {
    Tooltips::hideNow();
    closeSub();
    Popup::hideEvent(e);
}

// ---------------------------------------------------------------- Подсказка

namespace {
class Tip : public QWidget {
public:
    Tip() : QWidget(nullptr, Qt::ToolTip | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint) {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        m_timer.setInterval(100);
        connect(&m_timer, &QTimer::timeout, this, [this] { if (!m_owner || !m_owner->isVisible() || !m_area.contains(QCursor::pos())) hide(); });
    }
    void showFor(QWidget *owner, const QString &text, const QString &key, const QPoint &cursor) {
        m_owner = owner;
        m_text = text;
        m_key = key;
        m_area = QRect(owner->mapToGlobal(QPoint()), owner->size());
        const QFont f = inter(12.5);
        const QRect area = workArea(cursor);
        // Длинная — в несколько строк по словам
        const double most = qMin(440, area.width() - 40);
        m_lines.clear();
        for (const QString &part : text.split(u'\n')) {
            QString now;
            for (const QString &word : part.split(u' ')) {
                const QString more = now.isEmpty() ? word : now + u' ' + word;
                if (!now.isEmpty() && textWidth(more, f) > most) { m_lines << now; now = word; } else now = more;
            }
            m_lines << now;
        }
        double wide = 0;
        for (const QString &l : m_lines) wide = qMax(wide, textWidth(l, f));
        if (!key.isEmpty()) wide = qMax(wide, textWidth(m_lines.last(), f) + 8 + textWidth(key, f));
        resize(int(std::ceil(wide)) + 22, 30 + 18 * int(m_lines.size() - 1));
        QPoint at(cursor.x() + 2, cursor.y() + 20);
        if (at.y() + height() > area.bottom()) at.setY(cursor.y() - height() - 6);
        at.setX(qMax(area.left(), qMin(at.x(), area.right() - width())));
        move(at);
        show();
        raise();
        update();
        m_timer.start();
    }
    QString text() const { return m_text; }

protected:
    void hideEvent(QHideEvent *) override { m_timer.stop(); }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        round(p, rect(), 7, QColor(0x50, 0x50, 0x50));
        round(p, QRectF(rect()).adjusted(1, 1, -1, -1), 6, QColor(kButtonHover));
        const QFont f = inter(12.5);
        const QRectF r = QRectF(rect()).adjusted(11, 0, -10, 0);
        for (int i = 0; i < m_lines.size(); ++i) theme::text(p, QRectF(r.left(), 18 * i, r.width(), 30), Qt::AlignLeft | Qt::AlignVCenter, m_lines[i], f, QColor(kText));
        if (!m_key.isEmpty()) theme::text(p, QRectF(r.left(), r.bottom() - 30, r.width(), 30), Qt::AlignRight | Qt::AlignVCenter, m_key, f, QColor(kGray));
    }

private:
    QPointer<QWidget> m_owner;
    QString m_text, m_key;
    QStringList m_lines;
    QRect m_area;
    QTimer m_timer;
};
QPointer<Tip> g_tip;
}  // namespace

Tooltips::Tooltips(QObject *parent) : QObject(parent) {
    g_tip = new Tip;
    qApp->installEventFilter(this);
    connect(this, &QObject::destroyed, [] { delete g_tip; });
}

void Tooltips::hideNow() { if (g_tip) g_tip->hide(); }
QWidget *Tooltips::shown() { return g_tip && g_tip->isVisible() ? g_tip : nullptr; }

bool Tooltips::eventFilter(QObject *o, QEvent *e) {
    switch (e->type()) {
    case QEvent::ToolTip: {
        auto *w = qobject_cast<QWidget *>(o);
        if (!w || !g_tip || w->toolTip().isEmpty()) return false;
        g_tip->showFor(w, w->toolTip(), w->property("key").toString(), static_cast<QHelpEvent *>(e)->globalPos());
        return true;
    }
    case QEvent::MouseButtonPress: case QEvent::Wheel: case QEvent::KeyPress: case QEvent::WindowDeactivate: hideNow(); break;
    default: break;
    }
    return false;
}
