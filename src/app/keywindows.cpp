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

QString joinName(core::JoinType t) {
    static const char *const all[core::kJoins] = {"join.dissolve", "join.black", "join.slide", "join.wipe", "join.white", "join.blur", "join.zoomin", "join.zoomout", "join.turn", "join.circle", "join.clock", "join.blinds", "join.mosaic", "join.glitch", "join.whip", "join.page"};
    return tx(all[qBound(0, int(t), core::kJoins - 1)]);
}

// Два кадра с человечками, красный уступает синему
void drawJoin(QPainter &p, const QRectF &r, core::JoinType t) {
    using T = core::JoinType;
    const QColor a(0xc9, 0x55, 0x6b), a2(0xe8, 0xa3, 0xae), b(0x3f, 0x6f, 0xb5), b2(0x9d, 0xbb, 0xe6), black(0, 0, 0), white(255, 255, 255);
    p.save();
    QPainterPath clip;
    clip.addRoundedRect(r, 4, 4);
    p.setClipPath(clip, Qt::IntersectClip);
    p.translate(r.topLeft());
    p.scale(r.width() / 96, r.height() / 54);
    p.setPen(Qt::NoPen);
    const QRectF all(0, 0, 96, 54);
    const auto shot = [&](const QColor &back, const QColor &man) { p.fillRect(all, back); p.setBrush(man); p.drawEllipse(QPointF(48, 22), 10, 10); p.drawRoundedRect(QRectF(33, 35, 30, 22), 8, 8); };
    const auto moved = [&](const QTransform &m, bool next) { p.save(); p.setTransform(m, true); next ? shot(b, b2) : shot(a, a2); p.restore(); };
    const auto see = [&](double k, const auto &draw) { p.save(); p.setOpacity(p.opacity() * k); draw(); p.restore(); };
    const auto cut = [&](const QPainterPath &by) { shot(a, a2); p.save(); p.setClipPath(by, Qt::IntersectClip); shot(b, b2); p.restore(); };
    const auto about = [](double z, double turn = 0) { QTransform m; m.translate(48, 27); m.rotate(turn); m.scale(z, z); m.translate(-48, -27); return m; };
    QPainterPath by;
    switch (t) {
    case T::Dissolve: shot(a, a2); see(.5, [&] { shot(b, b2); }); break;
    case T::Black: shot(a, a2); see(.75, [&] { p.fillRect(all, black); }); break;
    case T::White: shot(a, a2); see(.75, [&] { p.fillRect(all, white); }); break;
    case T::Slide: moved(QTransform::fromTranslate(48, 0), false); moved(QTransform::fromTranslate(-48, 0), true); break;
    case T::Wipe: by.addPolygon(QPolygonF{QPointF(0, 0), QPointF(60, 0), QPointF(36, 54), QPointF(0, 54)}); cut(by); break;
    case T::Blur: p.fillRect(all, a); for (const auto &[z, k] : {std::pair(25., .3), {18., .35}, {11., .4}}) { p.setBrush(z > 20 ? a2 : b2); see(k, [&, z = z] { p.drawEllipse(QPointF(48, 27), z, z); }); } break;
    case T::ZoomIn: moved(about(2), false); see(.45, [&] { shot(b, b2); }); break;
    case T::ZoomOut: shot(b, b2); moved(about(.5), false); break;
    case T::Turn: shot(b, b2); moved(about(.62, 24), false); break;
    case T::Circle: by.addEllipse(QPointF(48, 27), 20, 20); cut(by); break;
    case T::Clock: by.moveTo(48, 27); by.lineTo(48, -80); by.lineTo(200, -80); by.lineTo(200, 200); by.lineTo(48, 200); by.closeSubpath(); cut(by); break;
    case T::Blinds: for (int i = 0; i < 6; ++i) by.addRect(QRectF(i * 16, 0, 9, 54)); cut(by); break;
    case T::Mosaic: { const QColor c[]{a, b, a2, b2}; p.setRenderHint(QPainter::Antialiasing, false); for (int y = 0; y < 4; ++y) for (int x = 0; x < 7; ++x) p.fillRect(QRectF(x * 14, y * 14, 14.5, 14.5), c[(x * 3 + y * 5 + x * y) % 4]); p.setRenderHint(QPainter::Antialiasing); break; }
    case T::Glitch: shot(a, a2); for (int i = 0; i < 4; ++i) p.fillRect(QRectF(i % 2 ? -11 : 9, 4 + 13 * i, 96, 6), i % 2 ? b2 : QColor(0x5f, 0xe0, 0xd0)); break;
    case T::Whip: p.fillRect(all, a); for (int i = 0; i < 5; ++i) { p.setBrush(i % 2 ? b2 : a2); p.drawRoundedRect(QRectF(i * 7, 6 + i * 9.5, 70 - i * 5, 4), 2, 2); } break;
    case T::Page:
        shot(b, b2);
        by.addPolygon(QPolygonF{QPointF(0, 0), QPointF(62, 0), QPointF(38, 54), QPointF(0, 54)});
        p.save(); p.setClipPath(by, Qt::IntersectClip); shot(a, a2); p.restore();
        p.setBrush(QColor(0xf3, 0xd3, 0xd9));
        p.drawPolygon(QPolygonF{QPointF(62, 0), QPointF(38, 54), QPointF(30, 14)});
        break;
    }
    p.restore();
}

namespace { constexpr int kCellW = 86, kCellH = 68, kCells = 4, kJoinTop = Dialog::kHeader + 2, kJoinSide = 16, kJoinFoot = kJoinTop + 4 * (kCellH + 6) + 6; }
JoinWindow::JoinWindow(QWidget *owner, int type, int side, double seconds, double most)
    : Dialog(owner, tx("join.title"), 2 * kJoinSide + kCells * kCellW + (kCells - 1) * 6), m_type(type), m_side(side), m_most(most) {
    setAttribute(Qt::WA_DeleteOnClose);
    setMouseTracking(true);
    setSide(kJoinSide);
    const int x = kMargin + kJoinSide, w = body().width() - 2 * kJoinSide, y = kMargin + kJoinFoot + 34;
    m_slider = new Slider(tx("join.length"), 0, 1000, this);
    m_slider->setGeometry(x + 112, y, w - 112 - 64, 28);
    m_length = new NumberField(tx("join.length"), seconds, .1, most, 2, this);
    m_length->setStep(.1);
    m_length->setGeometry(x + w - 54, y, 54, 28);
    const auto value = [this](int v) { return std::round((.1 + (m_most - .1) * v / 1000.) * 100) / 100; };
    connect(m_slider, &QSlider::valueChanged, this, [this, value](int v) { m_length->setQuiet(value(v)); if (onLength && m_type >= 0) onLength(value(v), !m_slider->isSliderDown()); });
    connect(m_slider, &QSlider::sliderReleased, this, [this] { if (onLength && m_type >= 0) onLength(m_length->value(), true); });
    m_length->onChange = [this](double v) { { const QSignalBlocker quiet(m_slider); m_slider->setValue(qRound(1000 * (v - .1) / qMax(.01, m_most - .1))); } if (onLength && m_type >= 0) onLength(v, true); };
    m_play = new Button(Button::Normal, tx("join.play"), QStringLiteral("play"), this);
    m_play->setFill(QColor(0x3d, 0x3d, 0x3d));
    connect(m_play, &QAbstractButton::clicked, this, [this] { if (onPlay) onPlay(); });
    m_drop = new Button(Button::Link, tx("join.drop"), {}, this);
    connect(m_drop, &QAbstractButton::clicked, this, [this] { choose(kDrop); });
    const int foot = y + 28 + 12;
    m_play->setGeometry(x, foot, m_play->sizeHint().width(), 28);
    m_drop->setGeometry(x + w - m_drop->sizeHint().width(), foot, m_drop->sizeHint().width(), 28);
    setBodyHeight(foot + 28 + 16 - kMargin);
    fill();
}
void JoinWindow::show(int type, int side, double seconds, double most) {
    m_type = type;
    m_side = side;
    m_most = most;
    m_length->setLimits(.1, most);
    if (!m_slider->isSliderDown() && !(m_length->hasFocus() && m_length->isModified())) m_length->setQuiet(seconds);      // набирают — не мешаем; отменили — показываем
    fill();
}
void JoinWindow::fill() {
    if (!m_slider->isSliderDown()) { const QSignalBlocker quiet(m_slider); m_slider->setValue(qRound(1000 * (m_length->value() - .1) / qMax(.01, m_most - .1))); }
    const bool any = m_type >= 0;
    for (QWidget *w : std::initializer_list<QWidget *>{m_play, m_drop, m_slider, m_length}) w->setEnabled(any);
    update();
}
void JoinWindow::setPlaying(bool on) {
    m_play->setIconName(on ? QStringLiteral("stop") : QStringLiteral("play"));
    m_play->setText(tx(on ? "one.stop" : "join.play"));
    m_play->resize(m_play->sizeHint().width(), 28);
}
QRect JoinWindow::cell(int i) const {
    if (i < kSides) return {kMargin + kJoinSide + i % kCells * (kCellW + 6), kMargin + kJoinTop + i / kCells * (kCellH + 6), kCellW, kCellH};
    return {kMargin + kJoinSide + 112 + (i - kSides) * 32, kMargin + kJoinFoot, 28, 28};
}
int JoinWindow::at(const QPoint &p) const {
    const bool side = m_type >= 0 && core::sided(core::JoinType(m_type));
    for (int i = 0; i < kDrop; ++i) if (cell(i).contains(p)) return i < kSides || side ? i : -1;
    return -1;
}
void JoinWindow::paintEvent(QPaintEvent *e) {
    Dialog::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    for (int i = 0; i < core::kJoins; ++i) {
        const QRect r = cell(i);
        round(p, r, 6, i == m_hot ? QColor(0x4b, 0x4b, 0x4b) : QColor(0x3a, 0x3a, 0x3a));
        drawJoin(p, QRectF(r.x() + 4, r.y() + 4, r.width() - 8, 42), core::JoinType(i));
        theme::text(p, QRectF(r.x(), r.y() + 47, r.width(), 20), Qt::AlignCenter, joinName(core::JoinType(i)), inter(11.5), QColor(i == m_type ? kWhite : kText));
        if (i == m_type) { p.setPen(QPen(QColor(kBlue), 2)); p.setBrush(Qt::NoBrush); p.drawRoundedRect(QRectF(r).adjusted(1, 1, -1, -1), 6, 6); }
    }
    // Сторона: стрелки; у вида без стороны — серые
    const bool can = m_type >= 0 && core::sided(core::JoinType(m_type));
    const int x = kMargin + kJoinSide;
    p.setOpacity(can ? 1 : kDisabled);
    theme::text(p, QRectF(x, kMargin + kJoinFoot, 90, 28), Qt::AlignLeft | Qt::AlignVCenter, tx("fx.side"), inter(), QColor(kGray));
    for (int i = 0; i < 4; ++i) {
        const QRect r = cell(kSides + i);
        round(p, r, 4, can && i == m_side ? QColor(kCalm) : can && m_hot == kSides + i ? QColor(0x4b, 0x4b, 0x4b) : QColor(0x3a, 0x3a, 0x3a));
        p.save();
        p.translate(QRectF(r).center());
        p.rotate(i == 0 ? 0 : i == 1 ? 180 : i == 2 ? 90 : -90);
        p.setPen(QPen(QColor(can && i == m_side ? kWhite : kText), 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(QPointF(-5, 0), QPointF(5, 0));
        p.drawPolyline(QPolygonF{QPointF(1.5, -3.5), QPointF(5, 0), QPointF(1.5, 3.5)});
        p.restore();
    }
    p.setOpacity(m_type >= 0 ? 1 : kDisabled);
    theme::text(p, QRectF(x, kMargin + kJoinFoot + 34, 110, 28), Qt::AlignLeft | Qt::AlignVCenter, tx("join.length"), inter(), QColor(kGray));
}
void JoinWindow::mouseMoveEvent(QMouseEvent *e) { if (const int i = at(e->position().toPoint()); i != m_hot) { m_hot = i; update(); } Dialog::mouseMoveEvent(e); }
void JoinWindow::mousePressEvent(QMouseEvent *e) {
    const int i = at(e->position().toPoint());
    Dialog::mousePressEvent(e);                                // заодно записывается начатое число
    if (i >= 0 && e->button() == Qt::LeftButton) choose(i);
}
void JoinWindow::choose(int i) {
    if (i == kDrop) {
        const auto drop = onDrop;
        close();
        if (drop) drop();
        return;
    }
    if (i < 0 || i > kDrop) return;
    const bool side = i >= kSides;
    if (side && (m_type < 0 || !core::sided(core::JoinType(m_type)))) return;
    if (side) m_side = i - kSides; else if (i != m_type) { m_type = i; m_side = int(core::usualSide(core::JoinType(i))); }
    fill();
    if (onPick) onPick(core::JoinType(m_type), side ? std::optional(core::JoinSide(m_side)) : std::nullopt, m_length->value());
}
void JoinWindow::keyPressEvent(QKeyEvent *e) {
    if (e->key() == Qt::Key_Delete && m_type >= 0) return choose(kDrop);
    Dialog::keyPressEvent(e);
}
