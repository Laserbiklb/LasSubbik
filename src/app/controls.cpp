#include "controls.h"
#include "popup.h"
#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QTextEdit>
#include <QEvent>
#include <QLineEdit>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPointer>
#include <QTextLayout>
#include <QTimerEvent>
#include <cmath>

using namespace theme;

// Обводка выбранного с клавиатуры. Она шире кнопки на 3 точки, поэтому живёт рядом с ней.
class RingOverlay : public QWidget {
public:
    explicit RingOverlay(QWidget *target) : QWidget(target->parentWidget()), m_target(target) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        target->installEventFilter(this);
    }
    void place(const QRectF &r, qreal radius) {
        m_rect = r;
        m_radius = radius;
        if (parentWidget() != m_target->parentWidget()) setParent(m_target->parentWidget());
        setGeometry(QRectF(r.translated(m_target->pos())).toAlignedRect().adjusted(-4, -4, 4, 4));
        raise();
        show();
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        focusRing(p, m_rect.translated(m_target->pos() - pos()), m_radius);
    }
    bool eventFilter(QObject *, QEvent *e) override {
        if (isVisible() && (e->type() == QEvent::Move || e->type() == QEvent::Resize)) place(m_target->rect(), m_radius);
        if (e->type() == QEvent::Hide) hide();
        return false;
    }

private:
    QPointer<QWidget> m_target;
    QRectF m_rect;
    qreal m_radius = 5;
};

namespace {
void ringFor(QWidget *w, bool on, const QRectF &r, qreal radius) {
    auto *o = static_cast<RingOverlay *>(w->property("ring").value<QObject *>());
    if (!on) { if (o) o->hide(); return; }
    if (!w->parentWidget()) return;
    if (!o) {
        o = new RingOverlay(w);
        w->setProperty("ring", QVariant::fromValue<QObject *>(o));
        QObject::connect(w, &QObject::destroyed, o, &QObject::deleteLater);
    }
    o->place(r, radius);
}
// Обводку нельзя двигать во время рисования — делаем это сразу после
void ringLater(QWidget *w, bool on, const QRectF &r, qreal radius) {
    if (!on && !w->property("ring").isValid()) return;
    QMetaObject::invokeMethod(w, [=] { ringFor(w, on, r, radius); }, Qt::QueuedConnection);
}
bool byKeyboard(QFocusEvent *e) {
    return e->reason() == Qt::TabFocusReason || e->reason() == Qt::BacktabFocusReason || e->reason() == Qt::ShortcutFocusReason;
}
}  // namespace

// ---------------------------------------------------------------- Control

Control::Control(QWidget *parent) : QAbstractButton(parent) {
    setFocusPolicy(Qt::TabFocus);
    setAttribute(Qt::WA_Hover);
}

void Control::setNotReady() {
    setEnabled(false);
    setToolTip(tx("not.ready"));
}

bool Control::event(QEvent *e) {
    // Щелчок по кнопке открытого окошка закрывает его и заново не открывает
    if ((e->type() == QEvent::MouseButtonPress || e->type() == QEvent::MouseButtonDblClick) && Popup::closedBy(static_cast<QMouseEvent *>(e), this)) { e->accept(); return true; }
    if (e->type() == QEvent::MouseButtonPress || e->type() == QEvent::MouseButtonDblClick || e->type() == QEvent::KeyPress) Popup::pressed(this);
    // Окошки сами фокус не забирают: набранное в их поле записывается до того, как кнопка что-то поменяет
    if (e->type() == QEvent::MouseButtonPress) if (auto *f = qobject_cast<QLineEdit *>(QApplication::focusWidget()); f && f->window() == window() && dynamic_cast<Popup *>(window())) f->clearFocus();
    switch (e->type()) {
    case QEvent::HoverEnter: m_hover = true; update(); break;
    case QEvent::HoverLeave: case QEvent::Hide: m_hover = false; update(); break;
    case QEvent::FocusOut: m_keyFocus = false; update(); break;
    case QEvent::EnabledChange: update(); break;
    default: break;
    }
    return QAbstractButton::event(e);
}

void Control::focusInEvent(QFocusEvent *e) {
    m_keyFocus = byKeyboard(e);
    QAbstractButton::focusInEvent(e);
}

void Control::keyPressEvent(QKeyEvent *e) {
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) { if (!e->isAutoRepeat()) click(); return; }
    QAbstractButton::keyPressEvent(e);
}

// ---------------------------------------------------------------- Button

Button::Button(Kind kind, const QString &text, const QString &icon, QWidget *parent) : Control(parent), m_kind(kind), m_icon(icon) {
    setText(text);
    setAccessibleName(text);
    switch (kind) {
    case Primary: m_weight = 600; break;
    case Link: m_padL = m_padR = 0; break;
    case Menu: m_padL = m_padR = 8; setFocusPolicy(Qt::NoFocus); break;
    case Tab: m_padL = m_padR = 14; m_gap = 7; setCheckable(true); break;
    case Window: case Close: setFocusPolicy(Qt::NoFocus); break;
    case Play: m_iconSize = 15; break;
    default: break;
    }
    if ((kind == Primary || kind == Normal) && !icon.isEmpty() && !text.isEmpty()) { m_iconSize = 15; m_padL = 8; m_padR = 11; }
}

QSize Button::sizeHint() const {
    switch (m_kind) {
    case Tool: return {30, 28};
    case Window: case Close: return {44, 40};
    case Play: return {32, 32};
    default: break;
    }
    qreal w = m_padL + m_padR + (text().isEmpty() ? 0 : textWidth(text(), inter(m_px, m_kind == Tab && isChecked() ? 600 : m_weight)));
    if (!m_icon.isEmpty()) w += m_iconSize + (text().isEmpty() ? 0 : m_gap);
    return {qRound(w), m_kind == Tab ? 40 : m_kind == Link ? 24 : 28};
}

void Button::setNativeState(bool hover, bool press) {
    if (hover == m_nHover && press == m_nDown) return;
    m_nHover = hover;
    m_nDown = press;
    update();
}

Button::Paint Button::paint(bool h, bool d) const {
    QColor bg = Qt::transparent, fg(kText);
    switch (m_kind) {
    case Primary:
        if (m_bright) { bg = d ? kBlueDown : h ? kBlueHover : kBlue; fg = QColor(kWhite); }
        else { bg = d ? kCalmDown : h ? kCalmHover : kCalm; fg = QColor(kCalmText); }
        break;
    case Normal: bg = d ? kButtonDown : h ? kButtonHover : kButton; break;
    case Tool: if (d || isChecked()) { bg = kToolOn; fg = QColor(kWhite); } else if (h) bg = kButtonHover; break;
    case Link: fg = d ? kLinkDown : h ? kLinkHover : kLink; break;
    case Menu: fg = kMenuText; if (m_open || d) { bg = QColor(0x3a, 0x3a, 0x3a); fg = kText; } else if (h) { bg = kButtonHover; fg = kText; } break;
    case Tab: fg = isChecked() ? kWhite : h || d ? kText : kGray; if (!isChecked() && (h || d)) bg = QColor(0x28, 0x28, 0x28); break;
    case Window: if (d) bg = kToolOn; else if (h) bg = kButtonHover; break;
    case Close: if (d) bg = QColor(0xb0, 0x26, 0x1a); else if (h) bg = QColor(0xc4, 0x2b, 0x1c); if (h || d) fg = kWhite; break;
    case Stop: bg = d ? QColor(0xb1, 0x35, 0x39) : h ? QColor(0xd6, 0x4c, 0x50) : QColor(0xc9, 0x3f, 0x43); fg = QColor(kWhite); break;
    case Play: bg = d ? QColor(0xc9, 0xc9, 0xc9) : h ? QColor(kWhite) : QColor(kText); fg = kTop; break;
    }
    if (m_fill.isValid() && !d) bg = h ? brighter(m_fill, 1.25) : m_fill;      // включённое остаётся включённым и под мышью
    if (m_color.isValid() && (m_kind != Tool || !isChecked())) fg = m_color;
    return {bg, fg};
}

void Button::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const bool h = hot() || m_nHover, d = down() || m_nDown;
    if (dim()) p.setOpacity(kDisabled);
    const int weight = m_kind == Tab && isChecked() ? 600 : m_weight;
    // Под мышью цвет приходит плавно, нажатие — сразу
    const double shine = m_shine.follow(this, h ? 1 : 0, 120);
    const Paint calm = paint(false, d), lit = paint(true, d);
    const QColor bg = d ? calm.back : motion::mix(calm.back, lit.back, shine), fg = d ? calm.ink : motion::mix(calm.ink, lit.ink, shine);
    if ((m_kind == Primary || m_kind == Normal || m_kind == Play || m_kind == Stop) && m_left && m_right)
        if (const double push = m_press.follow(this, d ? 1 : 0, 90); push > 0 && motion::on()) {
            const double k = 1 - push * (m_kind == Play ? .08 : .03);
            p.translate(width() / 2., height() / 2.);
            p.scale(k, k);
            p.translate(-width() / 2., -height() / 2.);
        }
    const QRectF r = rect();
    if (bg.alpha() && m_kind != Tab) {
        if (m_kind == Window || m_kind == Close) p.fillRect(r, bg);
        else if (m_kind == Play) round(p, r, r.width() / 2, bg);
        else {
            p.save();
            p.setClipRect(r);
            round(p, r.adjusted(m_left ? 0 : -8, 0, m_right ? 0 : 8, 0), m_radius, m_part < 0 ? bg : QColor(kCalm));  // у половинок кнопки скруглена одна сторона
            if (m_part > 0) { p.setClipRect(QRectF(0, 0, r.width() * m_part, r.height())); round(p, r, m_radius, m_bright ? bg : QColor(0x3a, 0x5c, 0x96)); }
            p.restore();
        }
    }
    if (m_kind == Tab) {                                       // подложка и плашка выбранной — TabPlate
        if (bg.alpha()) round(p, QRectF(3, 7, width() - 6, 26), 7, bg);
    }
    if (m_popup) innerLine(p, r, m_radius, 2, QColor(kAccent));
    QFont f = inter(m_px, weight);
    f.setItalic(font().italic());                              // «К» — курсив
    const qreal tw = text().isEmpty() ? 0 : textWidth(text(), f);
    const double turn = m_kind == Play ? std::abs(m_turn.follow(this, m_swap ? 1 : 0, 130) - (m_swap ? 0 : 1)) : 1;
    if (tw == 0 && turn < 1) {
        const double full = p.opacity();
        p.setOpacity(full * (1 - turn));
        iconCentered(p, m_wasIcon, r, m_iconSize * (1 - .4 * turn), fg);
        p.setOpacity(full * turn);
        iconCentered(p, m_icon, r, m_iconSize * (.6 + .4 * turn), fg);
        p.setOpacity(full);
    } else if (tw == 0) iconCentered(p, m_icon, r, m_iconSize, fg);
    else {
        // Содержимое по центру, а у ссылки — слева
        const qreal iw = m_icon.isEmpty() ? 0 : m_iconSize + m_gap;
        qreal x = m_kind == Link ? m_padL : m_padL + (width() - m_padL - m_padR - tw - iw) / 2;
        if (iw > 0) drawIcon(p, m_icon, {m_iconRight ? x + tw + m_gap : x, (height() - m_iconSize) / 2, m_iconSize, m_iconSize}, m_iconColor.isValid() ? m_iconColor : fg);
        if (!m_iconRight) x += iw;
        theme::text(p, {x, 0, tw + 1, qreal(height())}, Qt::AlignLeft | Qt::AlignVCenter, text(), f, fg);
        if (m_kind == Link && h) {
            const qreal y = std::round(height() / 2. + m_px * .5) - .5;
            p.setPen(QPen(fg, 1));
            p.drawLine(QPointF(x, y), QPointF(x + tw, y));
        }
    }
    ringLater(this, ring(), rect(), m_kind == Link ? 4 : m_kind == Play ? 16 : m_radius);
}

void TabPlate::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    round(p, QRectF(0, 4, width(), 32), 9, QColor(kPlate));
    for (int i = 0; i < m_tabs.size(); ++i) {
        if (!m_tabs[i]->isChecked()) continue;
        // Сменилась вкладка — плашка едет; сменился только размер окна — сразу на месте
        const QRectF to = QRectF(m_tabs[i]->geometry().translated(-pos())).adjusted(3, 7, -3, -7);
        if (i != m_at) { if (m_at >= 0) { m_from = m_now; m_move.jump(0); } else m_from = to; m_at = i; }
        const double k = m_move.follow(this, 1, 200);
        m_now = QRectF(m_from.x() + (to.x() - m_from.x()) * k, to.y(), m_from.width() + (to.width() - m_from.width()) * k, to.height());
        round(p, m_now, 7, QColor(0x33, 0x33, 0x33));
    }
}

// ---------------------------------------------------------------- Switch, CheckBox, ColorButton

namespace {
QColor lit(QColor c, bool h, bool d, qreal hoverK) { return h ? brighter(c, hoverK) : d ? brighter(c, .85) : c; }
}

Switch::Switch(const QString &name, QWidget *parent) : Control(parent) {
    setCheckable(true);
    setAccessibleName(name);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

// Щелчок часто пересобирает панель, и на месте этого выключателя встаёт новый: движение продолжает он
namespace { struct { QString name; bool was = false; double at = -1e9; } g_turned; }
void Switch::nextCheckState() { g_turned = {accessibleName(), isChecked(), motion::nowMs()}; Control::nextCheckState(); }

void Switch::paintEvent(QPaintEvent *) {
    if (m_move.fresh() && motion::on() && g_turned.was != isChecked() && motion::nowMs() - g_turned.at < 250 && g_turned.name == accessibleName()) m_move.jump(g_turned.was ? 1 : 0);
    const double on = m_move.follow(this, isChecked() ? 1 : 0, 150);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (dim()) p.setOpacity(kDisabled);
    if (m_eye) {
        // Черта проводится слева направо
        const QColor ink = motion::mix(motion::mix(QColor(0x7a, 0x7a, 0x7a), QColor(kMark), on), QColor(kWhite), glow());
        const double cut = width() * (1 - on);
        if (cut > 0) { p.save(); p.setClipRect(QRectF(0, 0, cut, height())); iconCentered(p, QStringLiteral("eyex"), rect(), 16, ink); p.restore(); }
        if (cut < width()) { p.save(); p.setClipRect(QRectF(cut, 0, width() - cut, height())); iconCentered(p, QStringLiteral("eye"), rect(), 16, ink); p.restore(); }
        return ringLater(this, ring(), rect(), 4);
    }
    const qreal y = (height() - 14) / 2.;
    round(p, {0, y, 26, 14}, 7, lit(motion::mix(QColor(kOff), QColor(kMark), on), hot(), down(), isChecked() ? 1.15 : 1.25));
    round(p, {2 + 12 * on, y + 2, 10, 10}, 5, lit(motion::mix(QColor(kWhite), QColor(kPlate), on), false, down(), 1));
    ringLater(this, ring(), rect(), 9);
}

CheckBox::CheckBox(const QString &text, QWidget *parent) : Control(parent) {
    setCheckable(true);
    setText(text);
    setAccessibleName(text);
}

QSize CheckBox::sizeHint() const { return {int(std::ceil(22 + textWidth(text(), inter()))), 26}; }

void CheckBox::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (dim()) p.setOpacity(kDisabled);
    const bool h = hot(), d = down();
    const QRectF box(0, (height() - 14) / 2., 14, 14);
    if (isChecked()) {
        round(p, box, 3, lit(QColor(kMark), h, d, 1.15));
        p.setPen(QPen(QColor(kPlate), 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        const QPointF o = box.topLeft();
        p.drawPolyline(QPolygonF{o + QPointF(3.6, 7.2), o + QPointF(6.1, 9.7), o + QPointF(10.6, 4.7)});
    } else
        innerLine(p, box, 3, 1.3, lit(QColor(kTrackGray), h, d, 1.15));
    theme::text(p, QRectF(rect()).adjusted(22, 0, 1, 0), Qt::AlignLeft | Qt::AlignVCenter, text(), inter(), lit(QColor(kText), h, d, 1.15));
    ringLater(this, ring(), rect(), 4);
}

ColorButton::ColorButton(const QString &name, const QColor &c, QWidget *parent) : Control(parent), m_color(c) {
    setAccessibleName(name);
    setToolTip(name);
}

void ColorButton::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (dim()) p.setOpacity(kDisabled);
    round(p, rect(), 5, m_color);
    innerLine(p, rect(), 5, 1, hot() ? QColor(kTrackGray) : QColor(0x5e, 0x5e, 0x5e));
    ringLater(this, ring() || isDown(), rect(), 5);
}

// ---------------------------------------------------------------- ComboBox

ComboBox::ComboBox(const QString &name, const QStringList &items, int current, QWidget *parent)
    : Control(parent), m_items(items), m_current(current) {
    setAccessibleName(name);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    connect(this, &QAbstractButton::pressed, this, [this] { open(); });
}

void ComboBox::setCurrent(int i) {
    if (i == m_current || i < 0 || i >= m_items.size()) return;
    m_current = i;
    update();
    if (onChange) onChange(i);
}

void ComboBox::open() {
    if (onOpen) { setDown(false); return onOpen(); }
    auto *m = new ::Menu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    for (int i = 0; i < m_items.size(); ++i) {
        MenuItem x{m_items[i], {}, !can || can(i), i == m_current, [this, i] { setCurrent(i); }};
        if (onOver) x.over = [this, i] { onOver(i); };
        m->add(x);
    }
    if (more) for (const MenuItem &x : more()) m->add(x);
    m->setChecks(true);
    m->setMinWidth(width());
    connect(m, &::Menu::closed, this, [this] { setDown(false); if (onOver) onOver(-1); });
    m->popupAt(mapToGlobal(QPoint(0, height() + 4)), mapToGlobal(QPoint(0, -4)).y());
}

void ComboBox::keyPressEvent(QKeyEvent *e) {
    if (e->key() == Qt::Key_F4 || (e->key() == Qt::Key_Down && e->modifiers() & Qt::AltModifier)) return open();
    if (onStep && (e->key() == Qt::Key_Up || e->key() == Qt::Key_Down)) return onStep(e->key() == Qt::Key_Up ? -1 : 1);
    const auto go = [this](int i, int by) { while (i >= 0 && i < m_items.size() && can && !can(i)) i += by; setCurrent(i); };
    switch (e->key()) {
    case Qt::Key_Up: go(m_current - 1, -1); break;
    case Qt::Key_Down: go(m_current + 1, 1); break;
    case Qt::Key_Home: go(0, 1); break;
    case Qt::Key_End: go(int(m_items.size()) - 1, -1); break;
    case Qt::Key_Space: case Qt::Key_Return: case Qt::Key_Enter: open(); break;
    default: Control::keyPressEvent(e);
    }
}

void ComboBox::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (dim()) p.setOpacity(kDisabled);
    round(p, rect(), 5, down() ? QColor(kButtonDown) : m_fill.isValid() ? motion::mix(m_fill, brighter(m_fill, 1.15), glow()) : motion::mix(QColor(kButton), QColor(kButtonHover), glow()));
    theme::text(p, QRectF(10, 0, width() - 10 - 6 - 14, height()), Qt::AlignLeft | Qt::AlignVCenter, shown(), inter(), QColor(m_lit ? kAccent : kText), true);
    drawIcon(p, QStringLiteral("dn"), {width() - 20., (height() - 14) / 2., 14, 14}, QColor(kGray));
    if (m_open) innerLine(p, rect(), 5, 2, QColor(kAccent));
    ringLater(this, ring(), rect(), 5);
}

// ---------------------------------------------------------------- Segmented

Segmented::Segmented(const QString &name, const QStringList &items, int current, QWidget *parent)
    : Control(parent), m_items(items), m_enabled(items.size(), true), m_current(current) {
    setAccessibleName(name);
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

QSize Segmented::sizeHint() const {
    qreal w = 4;
    for (const QString &s : m_items) w += textWidth(s, inter()) + 12;
    return {int(std::ceil(w)), 28};
}

QList<QRectF> Segmented::cells() const {
    // flex: 1 1 auto — лишнее место делится поровну
    QList<qreal> w;
    qreal sum = 0;
    for (const QString &s : m_items) { w << textWidth(s, inter()) + 12 + (w.size() == m_dot ? 13 : 0); sum += w.last(); }
    const qreal extra = (width() - 4 - sum) / m_items.size();
    QList<QRectF> r;
    qreal x = 2;
    for (const qreal i : w) { r << QRectF(x, 2, i + extra, height() - 4); x += i + extra; }
    return r;
}

int Segmented::at(const QPointF &pos) const {
    const auto c = cells();
    for (int i = 0; i < c.size(); ++i) if (pos.x() < c[i].right() || i == c.size() - 1) return m_enabled[i] ? i : -1;
    return -1;
}

void Segmented::setCurrent(int i) {
    if (i == m_current || i < 0 || i >= m_items.size() || !m_enabled[i]) return;
    m_current = i;
    update();
    if (onChange) onChange(i);
}

void Segmented::mousePressEvent(QMouseEvent *e) { if (e->button() == Qt::LeftButton) setCurrent(at(e->position())); }
void Segmented::mouseMoveEvent(QMouseEvent *e) { const int i = at(e->position()); if (i != m_hot) { m_hot = i; update(); } }
void Segmented::leaveEvent(QEvent *) { m_hot = -1; update(); }

void Segmented::keyPressEvent(QKeyEvent *e) {
    const int d = e->key() == Qt::Key_Left ? -1 : e->key() == Qt::Key_Right ? 1 : 0;
    if (!d) return Control::keyPressEvent(e);
    for (int i = m_current + d; i >= 0 && i < m_items.size(); i += d) if (m_enabled[i]) { setCurrent(i); break; }
}

void Segmented::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const qreal base = dim() ? kDisabled : 1;
    p.setOpacity(base);
    round(p, rect(), 6, QColor(kWindow));
    const auto c = cells();
    if (m_current >= 0 && m_current < c.size()) {              // плашка переезжает на выбранное
        const double at = std::clamp(m_move.follow(this, m_current, 180), 0., c.size() - 1.);
        const QRectF a = c[int(at)], b = c[qMin(int(at) + 1, int(c.size()) - 1)];
        const double k = at - int(at);
        p.setOpacity(m_enabled[m_current] ? base : base * kDisabled);
        round(p, {a.x() + (b.x() - a.x()) * k, a.y(), a.width() + (b.width() - a.width()) * k, a.height()}, 4, QColor(kSegment));
    } else m_move = {};
    for (int i = 0; i < c.size(); ++i) {
        p.setOpacity(m_enabled[i] ? base : base * kDisabled);
        const bool dot = i == m_dot;
        if (dot) { p.setPen(Qt::NoPen); p.setBrush(m_dotColor); p.drawEllipse(QRectF(c[i].center().x() - (textWidth(m_items[i], inter()) + 13) / 2, c[i].center().y() - 3.5, 7, 7)); }
        theme::text(p, dot ? c[i].translated(6.5, 0) : c[i], Qt::AlignCenter, m_items[i], inter(), QColor(i == m_current ? kWhite : i == m_hot && isEnabled() ? kText : kGray));
    }
    ringLater(this, ring(), rect(), 6);
}

// ---------------------------------------------------------------- Slider

Slider::Slider(const QString &name, int value, int max, QWidget *parent) : QSlider(Qt::Horizontal, parent) {
    setAccessibleName(name);
    setRange(0, max);
    setValue(value);
    setFocusPolicy(Qt::TabFocus);
    setAttribute(Qt::WA_Hover);
}

void Slider::setNotReady() {
    setEnabled(false);
    setToolTip(tx("not.ready"));
}

bool Slider::event(QEvent *e) {
    if (e->type() == QEvent::HoverEnter) m_hover = true;
    if (e->type() == QEvent::HoverLeave || e->type() == QEvent::Hide) m_hover = false;
    if (e->type() == QEvent::FocusOut) m_keyFocus = false;
    return QSlider::event(e);
}

void Slider::focusInEvent(QFocusEvent *e) { m_keyFocus = byKeyboard(e); QSlider::focusInEvent(e); }

int Slider::valueAt(qreal x) const {
    const qreal span = qMax(1, width());
    return minimum() + qRound(qBound(0., x / span, 1.) * (maximum() - minimum()));
}

void Slider::mousePressEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton) return e->ignore();
    setSliderDown(true);
    setSliderPosition(valueAt(e->position().x()));
    update();
}

void Slider::mouseReleaseEvent(QMouseEvent *e) { if (e->button() == Qt::LeftButton && isSliderDown()) { setSliderDown(false); update(); } }      // сам QSlider её не отпускает: нажатие было нашим

void Slider::mouseMoveEvent(QMouseEvent *e) { if (isSliderDown()) setSliderPosition(valueAt(e->position().x())); }

void Slider::paintEvent(QPaintEvent *) {
    const bool d = m_look == Look::Down || (m_look == Look::Auto && isSliderDown());
    const bool h = d || m_look == Look::Hover || (m_look == Look::Auto && m_hover && isEnabled());
    const bool off = m_look == Look::Disabled || (m_look == Look::Auto && !isEnabled());
    const bool key = m_look == Look::Focus || (m_look == Look::Auto && m_keyFocus && hasFocus());
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (off) p.setOpacity(kDisabled);
    const qreal y = std::floor((height() - 3) / 2.), k = maximum() > minimum() ? qreal(sliderPosition() - minimum()) / (maximum() - minimum()) : 0;
    round(p, {0, y, qreal(width()), 3}, 1.5, QColor(kTrack));
    if (k > 0) round(p, {0, y, width() * k, 3}, 1.5, QColor(kTrackGray));
    const double halo = m_halo.follow(this, d ? 1 : 0, 120);
    const qreal size = 11 + 2 * m_big.follow(this, h ? 1 : 0, 120), c = qBound(size / 2, width() * k, width() - size / 2);
    const QRectF knob(c - size / 2, y + 1.5 - size / 2, size, size);
    if (halo > 0) round(p, knob.adjusted(-5 * halo, -5 * halo, 5 * halo, 5 * halo), size / 2 + 5 * halo, QColor(255, 255, 255, int(50 * halo)));
    round(p, knob, size / 2, h ? QColor(kWhite) : QColor(kKnob));
    if (key) focusRing(p, knob, size / 2);
}

// ---------------------------------------------------------------- TextField, NumberField

TextField::TextField(const QString &name, QWidget *parent) : QLineEdit(parent) {
    setAccessibleName(name);
    setFrame(false);
    setAttribute(Qt::WA_Hover);
    setTextMargins(8, 0, 8, 0);
    QPalette pal = palette();
    pal.setColor(QPalette::Base, Qt::transparent);
    setPalette(pal);
    setFont(theme::inter());
}

void TextField::contextMenuEvent(QContextMenuEvent *e) {
    const bool some = hasSelectedText(), open = echoMode() == QLineEdit::Normal, write = isEnabled() && !isReadOnly();
    editMenu(this, e->globalPos(), {some && open && write ? std::function<void()>([this] { cut(); }) : nullptr, some && open ? std::function<void()>([this] { copy(); }) : nullptr,
                                    write && !QGuiApplication::clipboard()->text().isEmpty() ? std::function<void()>([this] { paste(); }) : nullptr, text().isEmpty() ? nullptr : std::function<void()>([this] { selectAll(); })});
}

void editMenu(QWidget *of, const QPoint &global, const std::array<std::function<void()>, 4> &run, const QList<MenuItem> &first) {
    auto *m = new ::Menu(of->window());
    m->setAttribute(Qt::WA_DeleteOnClose);
    static const char *const names[] = {"menu.cut", "menu.copy", "menu.paste", "menu.select.all"}, *const keys[] = {"Ctrl+X", "Ctrl+C", "Ctrl+V", "Ctrl+A"};
    QList<MenuItem> l = first;
    if (!l.isEmpty()) l << MenuItem::separator();
    for (int i = 0; i < 4; ++i) { MenuItem x; x.text = tx(names[i]); x.right = QString::fromLatin1(keys[i]); x.enabled = bool(run[std::size_t(i)]); x.run = run[std::size_t(i)]; l << x; }
    m->set(l);
    m->popupAt(global);
}
void editMenu(QTextEdit *e, const QPoint &global) {
    const bool some = e->textCursor().hasSelection(), write = e->isEnabled() && !e->isReadOnly();
    editMenu(e, global, {some && write ? std::function<void()>([e] { e->cut(); }) : nullptr, some ? std::function<void()>([e] { e->copy(); }) : nullptr, write && e->canPaste() ? std::function<void()>([e] { e->paste(); }) : nullptr, std::function<void()>([e] { e->selectAll(); })});
}

void TextField::setNotReady() {
    setEnabled(false);
    setToolTip(tx("not.ready"));
}

void TextField::setError(const QString &why) {
    m_error = !why.isEmpty();
    setToolTip(why);
    update();
}

bool TextField::event(QEvent *e) {
    if (e->type() == QEvent::HoverEnter) { m_hover = true; update(); }
    if (e->type() == QEvent::HoverLeave) { m_hover = false; update(); }
    return QLineEdit::event(e);
}

void TextField::paintEvent(QPaintEvent *e) {
    const bool on = m_look == Look::Down || m_look == Look::Focus || (m_look == Look::Auto && hasFocus());
    const bool h = m_look == Look::Hover || (m_look == Look::Auto && m_hover && isEnabled());
    const bool off = m_look == Look::Disabled || (m_look == Look::Auto && !isEnabled());
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (off) p.setOpacity(kDisabled);
    round(p, rect(), 5, !m_number || (on && !m_error) ? QColor(kTop) : h ? QColor(kButtonHover) : m_fill.isValid() ? m_fill : QColor(kButton));
    if (m_error) innerLine(p, rect(), 5, 1.5, QColor(kError));
    else if (on) innerLine(p, rect(), 5, 1.5, QColor(kAccent));
    if (off || (m_number && !hasFocus()))  // текст рисуем сами: по центру на целом пикселе
        theme::text(p, QRectF(rect()).adjusted(m_number ? 0 : 10, 0, m_number ? 0 : -10, 0), m_number ? Qt::AlignCenter : Qt::AlignLeft | Qt::AlignVCenter,
                    text(), theme::inter(), text() == QStringLiteral("—") ? QColor(kGray) : QColor(kText), true);
    p.end();
    if (!off && (!m_number || hasFocus())) QLineEdit::paintEvent(e);
}

NumberField::NumberField(const QString &name, double value, double min, double max, int decimals, QWidget *parent)
    : TextField(name, parent), m_value(value), m_min(min), m_max(max), m_decimals(decimals) {
    m_number = true;
    setTextMargins(0, 0, 0, 0);
    setAlignment(Qt::AlignCenter);
    show();
}

void NumberField::show() {
    // Дробная часть через запятую, лишние нули не пишутся
    QString s = QString::number(m_value, 'f', m_decimals);
    if (m_decimals) { while (s.endsWith(u'0')) s.chop(1); if (s.endsWith(u'.')) s.chop(1); }
    // Ниже −100 дБ — тишина
    if (!m_unit.isEmpty() && m_unit == tx("unit.db") && m_value < -100) s = QStringLiteral("−∞");
    s.replace(u'.', u',').replace(u'-', u'−');
    if (m_plus && !hasFocus() && s != QStringLiteral("0") && !s.startsWith(u'−')) s.prepend(u'+');
    setText(m_mixed ? QStringLiteral("—") : m_unit.isEmpty() || hasFocus() ? s : m_unit == QStringLiteral("°") || m_unit == QStringLiteral("×") ? s + m_unit : s + u' ' + m_unit);
    m_shown = text();
}

void NumberField::setValue(double v) {
    const double k = std::pow(10., m_decimals), n = qBound(m_min, std::round(v * k) / k, m_max);
    const bool changed = m_mixed || n != m_value;
    m_value = n;
    m_mixed = false;
    show();
    if (changed && onChange) onChange(n);
}

void NumberField::setMixed() { m_mixed = true; if (!hasFocus()) show(); }
void NumberField::setQuiet(double v) {
    m_value = v;
    m_mixed = false;
    if (!hasFocus() || !isModified()) show();
}

void NumberField::commit() {
    if (text() == m_shown) return show();                 // не печатали: на экране число округлено, и записалось бы не то
    bool ok = false;
    QString s = text().trimmed().toLower();
    if (!m_unit.isEmpty() && s.endsWith(m_unit.toLower())) s = s.chopped(m_unit.size()).trimmed();
    s.replace(u',', u'.').replace(u'−', u'-');
    const bool silent = !m_unit.isEmpty() && m_unit == tx("unit.db") && (s == QStringLiteral("-∞") || s == QStringLiteral("-inf"));
    const double v = silent ? m_min : s.toDouble(&ok);
    ok = ok || silent;
    if (ok) setValue(v);
    else show();  // не число — остаётся прежнее
}

void NumberField::contextMenuEvent(QContextMenuEvent *e) {
    if (!m_usual || !isEnabled() || (!m_mixed && std::abs(*m_usual - m_value) < 1e-6)) return TextField::contextMenuEvent(e);
    MenuItem back;
    QString s = QString::number(*m_usual, 'f', m_decimals);
    if (m_decimals) { while (s.endsWith(u'0')) s.chop(1); if (s.endsWith(u'.')) s.chop(1); }
    back.text = tx("number.usual").arg(s.replace(u'.', u',').replace(u'-', u'−') + (m_unit.isEmpty() ? QString() : u' ' + m_unit));
    back.run = [this] { setValue(*m_usual); };
    const bool some = hasSelectedText();
    editMenu(this, e->globalPos(), {some ? std::function<void()>([this] { cut(); }) : nullptr, some ? std::function<void()>([this] { copy(); }) : nullptr, std::function<void()>([this] { paste(); }), std::function<void()>([this] { selectAll(); })}, {back});
}

void NumberField::keyPressEvent(QKeyEvent *e) {
    const double step = m_step * (e->modifiers() & Qt::ShiftModifier ? 10 : e->modifiers() & Qt::AltModifier && m_decimals ? .1 : 1);
    switch (e->key()) {
    case Qt::Key_Return: case Qt::Key_Enter: commit(); selectAll(); break;
    case Qt::Key_Escape: show(); clearFocus(); break;
    case Qt::Key_Up: case Qt::Key_Down:
        commit();
        {
            static int turns = 0, last = 0;
            m_held = last = e->isAutoRepeat() && last ? last : ++turns;
        }
        // У громкости ниже −60 дБ — сразу тишина, и обратно так же
        if (!m_unit.isEmpty() && m_unit == tx("unit.db") && m_min < -100 && (m_value < -60 || (m_value <= -60 && e->key() == Qt::Key_Down))) setValue(e->key() == Qt::Key_Up ? -60 : m_min);
        else setValue(m_value + (e->key() == Qt::Key_Up ? step : -step));
        m_held = 0;
        selectAll();
        break;
    default: TextField::keyPressEvent(e);
    }
}

void NumberField::focusInEvent(QFocusEvent *e) { TextField::focusInEvent(e); if (!m_unit.isEmpty()) show(); QMetaObject::invokeMethod(this, [this] { if (hasFocus()) selectAll(); }, Qt::QueuedConnection); }
void NumberField::focusOutEvent(QFocusEvent *e) { TextField::focusOutEvent(e); commit(); if (!m_unit.isEmpty()) show(); }

// ---------------------------------------------------------------- ListRow, ProgressBar

ListRow::ListRow(const QString &text, QWidget *parent) : Control(parent) {
    setText(text);
    setAccessibleName(text);
    setCheckable(true);
}

void ListRow::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (dim()) p.setOpacity(kDisabled);
    if (down() || isChecked() || ring()) round(p, rect(), 5, QColor(kPicked));
    else if (hot()) round(p, rect(), 5, QColor(0x2c, 0x2c, 0x2c));
    if (ring()) innerLine(p, rect(), 5, 1.5, QColor(kAccent));
    theme::text(p, QRectF(rect()).adjusted(10, 0, -10, 0), Qt::AlignLeft | Qt::AlignVCenter, text(), inter(), QColor(kText), true);
}

ProgressBar::ProgressBar(double value, QWidget *parent) : QWidget(parent), m_value(0) { setValue(value); }

void ProgressBar::setValue(double v) {
    m_value = v;
    if (v < 0 && !m_timer) m_timer = startTimer(33);
    if (v >= 0 && m_timer) { killTimer(m_timer); m_timer = 0; }
    update();
}

void ProgressBar::timerEvent(QTimerEvent *) { if (isVisible()) { m_phase += .02; if (m_phase > 1.3) m_phase = -.3; update(); } }

void ProgressBar::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor back(kPopupLine), on(kAccent);
    if (m_value >= 0) {
        round(p, rect(), height() / 2., back);
        if (m_value > 0) round(p, {0, 0, width() * qMin(1., m_value), qreal(height())}, height() / 2., on);
        return;
    }
    QLinearGradient g(width() * (m_phase - .3), 0, width() * (m_phase + .3), 0);
    g.setStops({{0, back}, {.5, on}, {1, back}});
    p.setPen(Qt::NoPen);
    p.setBrush(g);
    p.drawRoundedRect(rect(), height() / 2., height() / 2.);
}

// ---------------------------------------------------------------- Label

Label::Label(const QString &text, qreal px, int weight, QRgb color, QWidget *parent)
    : QWidget(parent), m_text(text), m_font(theme::inter(px, weight)), m_px(px), m_color(color) {
    setAccessibleName(text);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
}

void Label::setText(const QString &t) {
    if (t == m_text) return;
    m_text = t;
    setAccessibleName(t);
    updateGeometry();
    update();
}

void Label::setWrap(qreal lineHeight) {
    m_wrap = lineHeight;
    QSizePolicy s(QSizePolicy::Preferred, QSizePolicy::Preferred);
    s.setHeightForWidth(true);
    setSizePolicy(s);
}

qreal Label::layoutText(QTextLayout &l, int width) const {
    // Новая строка в QTextLayout — свой знак
    l.setText(QString(m_text).replace(u'\n', QChar::LineSeparator));
    l.setFont(m_font);
    QTextOption o(m_align & Qt::AlignHCenter ? Qt::AlignHCenter : Qt::AlignLeft);
    o.setWrapMode(QTextOption::WordWrap);
    l.setTextOption(o);
    if (m_bold) { QTextLayout::FormatRange r; r.start = 0; r.length = m_bold; r.format.setFont(inter(m_px, 600)); l.setFormats({r}); }
    const QFontMetricsF m(m_font);
    const qreal k = fontScale(m_font), line = m_px * m_wrap / k;
    qreal y = 0;
    l.beginLayout();
    for (QTextLine t = l.createLine(); t.isValid(); t = l.createLine()) {
        t.setLineWidth(width / k);
        t.setPosition({0, y + (line - m.ascent() - m.descent()) / 2});
        y += line;
    }
    l.endLayout();
    return y * k;
}

int Label::heightForWidth(int w) const {
    if (m_wrap <= 0) return sizeHint().height();
    QTextLayout l;
    return int(std::ceil(layoutText(l, w)));
}

QSize Label::sizeHint() const {
    return {int(std::ceil(textWidth(m_text, m_font))), int(std::ceil(m_px * (m_wrap > 0 ? m_wrap : 1.3)))};
}

void Label::paintEvent(QPaintEvent *) {
    QPainter p(this);
    if (!isEnabled()) p.setOpacity(kDisabled);
    if (m_wrap <= 0) return theme::text(p, rect(), m_align, m_text, m_font, QColor(m_color), m_elide);
    drawWrapped(p, {}, width());
}

void Label::drawWrapped(QPainter &p, const QPointF &at, int width) const {
    QTextLayout l;
    layoutText(l, width);
    p.save();
    p.setOpacity(p.opacity() * kGrayText);
    p.setPen(QColor(m_color));
    const qreal k = fontScale(m_font), dpr = p.device()->devicePixelRatioF() * k;
    p.translate(at);
    p.scale(k, k);
    for (int i = 0; i < l.lineCount(); ++i) {
        QTextLine t = l.lineAt(i);
        const qreal base = t.y() + t.ascent();
        t.draw(&p, {0, std::round(base * dpr) / dpr - base});
    }
    p.restore();
}
