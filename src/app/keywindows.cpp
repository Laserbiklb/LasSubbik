#include "keywindows.h"
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <cmath>

using namespace theme;

namespace {
QPainterPath easePath(int kind) {                              // значки с листа, поле 18×18
    QPainterPath s;
    s.moveTo(3, 15);
    switch (kind) {
    case 0: s.lineTo(15, 3); break;
    case 1: s.cubicTo(9, 15, 9, 3, 15, 3); break;
    case 2: s.cubicTo(11, 15, 14, 10, 15, 3); break;
    case 3: s.cubicTo(4, 8, 7, 3, 15, 3); break;
    case 4: s.lineTo(15, 15); s.lineTo(15, 3); break;
    default: s.cubicTo(7, 15, 7, 1, 10, 2); s.cubicTo(13, 3, 13, 6, 15, 5); break;
    }
    return s;
}
void drawSign(QPainter &p, const QRectF &r, int kind, const QColor &c) {
    p.save();
    p.translate(r.topLeft());
    p.scale(r.width() / 18, r.height() / 18);
    p.setPen(QPen(c, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawPath(easePath(kind));
    p.restore();
}
class Sign : public Control {                                  // кнопка готовой кривой
public:
    Sign(int kind, const QString &name, QWidget *parent) : Control(parent), m_kind(kind) { setAccessibleName(name); setToolTip(name); setFixedSize(40, 32); }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        round(p, rect(), 5, QColor(hot() || down() ? 0xff474747 : 0xff3a3a3a));
        drawSign(p, QRectF(11, 7, 18, 18), m_kind, QColor(0xbd, 0xbd, 0xbd));
        if (ring()) innerLine(p, rect(), 5, 1.5, QColor(kAccent));
    }

private:
    const int m_kind;
};
}  // namespace

void drawEase(QPainter &p, const QRectF &r, core::Ease e, const QColor &c) { drawSign(p, r, e == core::Ease::Custom ? 5 : int(e), c); }

// ---------------------------------------------------------------- своя кривая

// Квадрат 180×180 внутри поля 232×232: слева внизу — прежний ключ, справа вверху — следующий
class CurveWindow::Square : public QWidget {
public:
    Square(CurveWindow *w) : QWidget(w), m_w(w) { setFixedSize(232, 232); setMouseTracking(true); setAccessibleName(tx("curve.title")); }

protected:
    static constexpr double kField = 26, kSide = 180;
    QPointF spot(double x, double y) const { return {kField + x * kSide, kField + (1 - y) * kSide}; }
    QPointF dot(int i) const {                                 // далёкая точка видна у края
        const QPointF p = spot(m_w->m_curve[std::size_t(i * 2)], m_w->m_curve[std::size_t(i * 2 + 1)]);
        return {p.x(), qBound(7., p.y(), height() - 7.)};
    }
    int hit(const QPointF &p) const {
        const double a = QLineF(p, dot(0)).length(), b = QLineF(p, dot(1)).length();
        return qMin(a, b) > 14 ? -1 : a <= b ? 0 : 1;
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        round(p, rect(), 8, QColor(kTop));
        p.setClipRect(rect());
        QPen dash(QColor(0x3a, 0x3a, 0x3a), 1);
        dash.setDashPattern({4, 5});
        p.setPen(dash);
        p.drawLine(spot(0, 0), spot(1, 1));
        p.setPen(QPen(QColor(0x2f, 0x2f, 0x2f), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(QRectF(kField, kField, kSide, kSide));
        const auto &c = m_w->m_curve;
        QPainterPath s;
        s.moveTo(spot(0, 0));
        s.cubicTo(spot(c[0], c[1]), spot(c[2], c[3]), spot(1, 1));
        p.setPen(QPen(QColor(kAccent), 2.5));
        p.drawPath(s);
        p.setPen(QPen(QColor(0xff, 0xd1, 0x5c), 1.5));
        p.drawLine(spot(0, 0), dot(0));
        p.drawLine(spot(1, 1), dot(1));
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0xff, 0xd1, 0x5c));
        for (int i = 0; i < 2; ++i) p.drawEllipse(dot(i), 6, 6);
        p.setBrush(QColor(kWhite));
        p.drawEllipse(spot(0, 0), 4.5, 4.5);
        p.drawEllipse(spot(1, 1), 4.5, 4.5);
    }
    void mousePressEvent(QMouseEvent *e) override { m_held = e->button() == Qt::LeftButton ? hit(e->position()) : -1; if (m_held >= 0) m_off = spot(m_w->m_curve[std::size_t(m_held * 2)], m_w->m_curve[std::size_t(m_held * 2 + 1)]) - e->position(); }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (m_held < 0) return setCursor(hit(e->position()) >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
        const QPointF p = e->position() + m_off;
        core::Curve c = m_w->m_curve;
        c[std::size_t(m_held * 2)] = qBound(0., (p.x() - kField) / kSide, 1.);         // время назад не идёт
        c[std::size_t(m_held * 2 + 1)] = qBound(-1., 1 - (p.y() - kField) / kSide, 2.);
        m_w->use(c);
    }
    void mouseReleaseEvent(QMouseEvent *) override { m_held = -1; }

private:
    CurveWindow *m_w;
    int m_held = -1;
    QPointF m_off;
};

const std::array<core::Curve, 5> &CurveWindow::ready() {
    static const std::array<core::Curve, 5> all{{{.25, .25, .75, .75}, {.5, 0, .5, 1}, {.55, 0, .9, .6}, {.1, .4, .45, 1}, {.34, 1.56, .64, 1}}};
    return all;
}

CurveWindow::CurveWindow(QWidget *owner, const core::Curve &now) : Dialog(owner, tx("curve.title"), 272), m_square(new Square(this)), m_curve(now) {
    setAttribute(Qt::WA_DeleteOnClose);
    const QRect b = body();
    int y = b.top() + kHeader + 4;
    m_square->move(b.left() + 20, y);
    y += 232 + 12;
    const char *const names[] = {"ease.linear", "ease.smooth", "ease.in", "ease.out", "curve.spring"};
    for (int i = 0; i < 5; ++i) {
        auto *s = new Sign(i == 4 ? 5 : i, tx(names[i]), this);
        s->move(b.left() + 20 + i * 48, y);
        connect(s, &QAbstractButton::clicked, this, [this, i] { use(ready()[std::size_t(i)]); });
    }
    y += 32 + 12;
    auto *l = new Label(tx("curve.note"), 12.5, 400, kGray, this);
    l->setWrap(1.45);
    l->setGeometry(b.left() + 20, y, 232, 38);
    y += 38 + 18;
    auto *done = new Button(Button::Primary, tx("curve.done"), {}, this);
    done->setFontSize(13, 600);
    auto *cancel = new Button(Button::Normal, tx("cancel"), {}, this);
    cancel->setFill(QColor(0x3d, 0x3d, 0x3d));
    cancel->setPadding(11, 11);
    const int w = done->sizeHint().width(), c = cancel->sizeHint().width();
    done->setGeometry(b.right() + 1 - 20 - w, y, w, 28);
    cancel->setGeometry(b.right() + 1 - 20 - w - 8 - c, y, c, 28);
    setBodyHeight(y + 28 + 18 - b.top());
    connect(cancel, &QAbstractButton::clicked, this, [this] { close(); });
    connect(done, &QAbstractButton::clicked, this, [this] { m_kept = true; const auto run = onDone; const core::Curve k = m_curve; close(); if (run) run(k); });
}
void CurveWindow::use(const core::Curve &c) {
    if (c == m_curve) return;
    m_curve = c;
    m_square->update();
    if (onLive) onLive(c);
}
void CurveWindow::open() {
    const QSize o = parentWidget()->size(), b = body().size();
    openAt({qMax(0, o.width() - b.width() - 304), qMax(0, (o.height() - b.height()) / 3)}, false, true);
}
void CurveWindow::closeEvent(QCloseEvent *e) { if (!m_kept && onCancel) onCancel(); Dialog::closeEvent(e); }
void CurveWindow::keyPressEvent(QKeyEvent *e) {
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) { m_kept = true; const auto run = onDone; const core::Curve k = m_curve; close(); if (run) run(k); return; }
    Dialog::keyPressEvent(e);
}

// ---------------------------------------------------------------- переход

QString joinName(core::JoinType t) { const char *const all[] = {"join.dissolve", "join.black", "join.slide", "join.wipe"}; return tx(all[int(t)]); }

void drawJoin(QPainter &p, const QRectF &r, core::JoinType t) {
    p.save();
    QPainterPath clip;
    clip.addRoundedRect(r, 3, 3);
    p.setClipPath(clip);
    p.translate(r.topLeft());
    p.scale(r.width() / 28, r.height() / 18);
    p.fillRect(QRectF(0, 0, 28, 18), QColor(0x5b, 0x72, 0x88));
    const QColor light(0xcf, 0xd8, 0xe2);
    if (t == core::JoinType::Dissolve) {
        QLinearGradient g(0, 0, 28, 0);
        g.setColorAt(0, light);
        g.setColorAt(1, QColor(0xcf, 0xd8, 0xe2, 0));
        p.fillRect(QRectF(0, 0, 28, 18), g);
    } else if (t == core::JoinType::Black) p.fillRect(QRectF(9, 0, 10, 18), QColor(0x0a, 0x0a, 0x0a));
    else if (t == core::JoinType::Slide) {
        p.fillRect(QRectF(0, 0, 13, 18), light);
        p.setPen(QPen(QColor(0x1b, 0x1b, 0x1b), 1.7));
        p.drawLine(QPointF(8, 9), QPointF(19, 9));
        p.drawPolyline(QPolygonF{QPointF(15.5, 5.5), QPointF(19, 9), QPointF(15.5, 12.5)});
    } else {
        p.setPen(Qt::NoPen);
        p.setBrush(light);
        p.drawPolygon(QPolygonF{QPointF(0, 0), QPointF(18, 0), QPointF(10, 18), QPointF(0, 18)});
    }
    p.restore();
}

JoinPopup::JoinPopup(core::JoinType type, double seconds, double most, QWidget *parent) : Popup(parent), m_type(type) {
    setAttribute(Qt::WA_DeleteOnClose);
    setMouseTracking(true);
    setBodySize({230, 5 + 25 + 4 * 32 + 34 + 11 + 28 + 5});
    m_length = new NumberField(tx("join.length"), seconds, .1, most, 2, this);
    m_length->setStep(.1);
    m_length->setFixedSize(54, 28);
    m_length->move(kShadow + 230 - 5 - 12 - 54, kShadow + 30 + 4 * 32 + 3);
    m_length->onChange = [this](double v) { if (onLength) onLength(v); };
}
QRect JoinPopup::row(int i) const { return i < 4 ? QRect(kShadow + 5, kShadow + 30 + i * 32, 220, 32) : QRect(kShadow + 5, kShadow + 30 + 4 * 32 + 34 + 11, 220, 28); }
int JoinPopup::at(const QPoint &p) const { for (int i = 0; i < 5; ++i) if (row(i).contains(p)) return i; return -1; }
void JoinPopup::paintEvent(QPaintEvent *e) {
    Popup::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const int x = kShadow + 17;
    theme::text(p, QRectF(x, kShadow + 5, 200, 25), Qt::AlignLeft | Qt::AlignVCenter, tx("join.title"), inter(12), QColor(kGray));
    for (int i = 0; i < 5; ++i) {
        const QRect r = row(i);
        const bool on = i == m_hot;
        if (on) round(p, r, 4, QColor(kBlue));
        const QColor fg(on ? kWhite : kText);
        if (i == 4) {
            theme::text(p, QRectF(x, r.y(), 160, r.height()), Qt::AlignLeft | Qt::AlignVCenter, tx("join.drop"), inter(), fg);
            theme::text(p, QRectF(r).adjusted(0, 0, -12, 0), Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("Delete"), inter(12), QColor(on ? kWhite : kGray));
            continue;
        }
        drawJoin(p, QRectF(x, r.y() + 7, 28, 18), core::JoinType(i));
        theme::text(p, QRectF(x + 39, r.y(), 140, r.height()), Qt::AlignLeft | Qt::AlignVCenter, joinName(core::JoinType(i)), inter(), fg);
        if (core::JoinType(i) == m_type) {
            p.setPen(QPen(fg, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            const double cx = r.right() - 20, cy = r.center().y() + .5;
            p.drawPolyline(QPolygonF{QPointF(cx, cy + .5), QPointF(cx + 3, cy + 3.5), QPointF(cx + 8.5, cy - 3.5)});
        }
    }
    const int y = kShadow + 30 + 4 * 32;
    theme::text(p, QRectF(x, y, 120, 34), Qt::AlignLeft | Qt::AlignVCenter, tx("join.length"), inter(), QColor(kGray));
    p.fillRect(kShadow + 5, y + 34 + 5, 220, 1, QColor(kPopupLine));
}
void JoinPopup::mouseMoveEvent(QMouseEvent *e) { if (const int i = at(e->position().toPoint()); i != m_hot) { m_hot = i; update(); } }
void JoinPopup::mousePressEvent(QMouseEvent *e) {
    if (const int i = at(e->position().toPoint()); i >= 0 && e->button() == Qt::LeftButton) return choose(i);
    Popup::mousePressEvent(e);
}
void JoinPopup::choose(int i) {
    if (m_length->isModified()) m_length->commit();
    const auto type = onType;
    const auto drop = onDrop;
    close();
    if (i == 4) { if (drop) drop(); } else if (type) type(core::JoinType(i));
}
void JoinPopup::keyPressEvent(QKeyEvent *e) {
    if (e->key() == Qt::Key_Delete) return choose(4);
    if (e->key() == Qt::Key_Escape || e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) { if (e->key() != Qt::Key_Escape && m_length->isModified()) m_length->commit(); close(); return; }
    Popup::keyPressEvent(e);
}
void JoinPopup::popupAt(const QPoint &pos) {
    const QScreen *s = QGuiApplication::screenAt(pos);
    const QRect a = s ? s->availableGeometry() : QRect(pos, body().size());
    placeBody({qBound(a.left(), pos.x(), qMax(a.left(), a.right() + 1 - body().width())), pos.y() + body().height() > a.bottom() ? qMax(a.top(), pos.y() - body().height()) : pos.y()});
    show();
    setFocus();
}
