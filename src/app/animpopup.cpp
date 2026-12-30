#include "animpopup.h"
#include "picturelook.h"
#include <QMouseEvent>
#include <QPainterPath>
#include <QScreen>
#include <QWheelEvent>
#include <cmath>

using namespace theme;

namespace {
constexpr int kWide = 356, kPad = 12, kGridTop = kPad + 28 + 12, kPicW = 76, kPicH = 48, kStepX = 84, kStepY = 78, kSeenIn = 410, kSeenLoop = 310, kUnder = 10 + 1 + 8 + 28 + kPad;
constexpr int kOver = 3;                                       // на сколько имя шире картинки с каждой стороны: соседние не касаются
constexpr qreal kPx = 21;                                      // буквы на картинке

// Размыть белую картинку: два прохода
QImage soft(const QImage &from, qreal sigma) {
    const int n = int(std::ceil(sigma * 3)), w = from.width(), h = from.height();
    std::vector<float> k(std::size_t(n * 2 + 1)), a(std::size_t(w * h)), b(a.size());
    float all = 0;
    for (int i = -n; i <= n; ++i) all += k[std::size_t(i + n)] = float(std::exp(-.5 * i * i / (sigma * sigma)));
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) a[std::size_t(y * w + x)] = float(qAlpha(from.pixel(x, y)));
    const auto pass = [&](const std::vector<float> &s, std::vector<float> &to, int dx, int dy) {
        for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
            float v = 0;
            for (int i = -n; i <= n; ++i) { const int q = x + i * dx, r = y + i * dy; if (q >= 0 && r >= 0 && q < w && r < h) v += k[std::size_t(i + n)] * s[std::size_t(r * w + q)]; }
            to[std::size_t(y * w + x)] = v / all;
        }
    };
    pass(a, b, 1, 0);
    pass(b, a, 0, 1);
    QImage r(from.size(), QImage::Format_ARGB32_Premultiplied);
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) { const int v = qRound(a[std::size_t(y * w + x)]); r.setPixel(x, y, qRgba(v, v, v, v)); }
    r.setDevicePixelRatio(from.devicePixelRatio());
    return r;
}

// Рисунки плиток — с листов, числа те же
struct Art {
    QPainter &p;
    const QFont font = inter(kPx, 700);
    const QFontMetricsF m{font};
    qreal base() const { return kPicH / 2. + (m.ascent() - m.descent()) / 2; }
    qreal wide(const QString &s) const { return m.horizontalAdvance(s); }
    // Слово или буква серединой в x: сдвиг, размер, поворот — вокруг неё
    void put(const QString &s, qreal x, qreal seen, qreal dx = 0, qreal dy = 0, qreal size = 1, qreal turn = 0, const QColor &c = Qt::white) {
        QPainterPath path;
        path.addText(-wide(s) / 2, base() - kPicH / 2., font, s);
        p.save();
        p.translate(x + dx, kPicH / 2. + dy);
        p.rotate(turn);
        p.scale(size, size);
        p.setOpacity(p.opacity() * seen);
        p.fillPath(path, c);
        p.restore();
    }
    void word(qreal seen, qreal dx = 0, qreal dy = 0, qreal size = 1, qreal turn = 0) { put(tx("style.sample"), kPicW / 2., seen, dx, dy, size, turn); }
    struct One { qreal seen = 1, dx = 0, dy = 0, turn = 0; QColor color = Qt::white; };
    void two(const One &a, const One &b) {
        const QString s = tx("style.sample"), first = s.left(1), last = s.mid(1);
        const qreal wa = wide(first), wb = wide(last), x = (kPicW - wa - wb) / 2;
        put(first, x + wa / 2, a.seen, a.dx, a.dy, 1, a.turn, a.color);
        put(last, x + wa + wb / 2, b.seen, b.dx, b.dy, 1, b.turn, b.color);
    }
    QImage blurred(qreal sigma) {
        const qreal ratio = p.device()->devicePixelRatioF();
        QImage i((QSizeF(kPicW, kPicH) * ratio).toSize(), QImage::Format_ARGB32_Premultiplied);
        i.setDevicePixelRatio(ratio);
        i.fill(Qt::transparent);
        QPainter q(&i);
        q.setRenderHint(QPainter::Antialiasing);
        Art{q}.word(1);
        q.end();
        return soft(i, sigma * ratio);
    }
    void neon() {
        for (const qreal sigma : {5.5, 2.5}) {
            QImage i = blurred(sigma);
            QPainter q(&i);
            q.setCompositionMode(QPainter::CompositionMode_SourceIn);
            q.fillRect(QRect(0, 0, kPicW, kPicH), QColor(0x37, 0xd5, 0xff));
            q.end();
            p.drawImage(QPointF(0, 0), i);
        }
        word(1);
    }
    void none() {
        p.setPen(QPen(QColor(0x8b, 0x8b, 0x8b), 1.6));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(QPointF(38, 24), 7, 7);
        p.drawLine(QPointF(33.2, 28.8), QPointF(42.8, 19.2));
    }
    void loop(core::Around k) {
        using A = core::Around;
        switch (k) {
        case A::Pulse: word(.3, 0, 0, 1.25); word(1); break;
        case A::Shake: word(.35, -3, 1); word(.35, 3, -1); word(1); break;
        case A::Swing: word(.35, 0, 0, 1, -10); word(.35, 0, 0, 1, 10); word(1); break;
        case A::Bounce: word(.35, 0, -9); word(1, 0, 2); break;
        case A::Spin: word(.3, 0, 0, 1, 60); word(1); break;
        case A::Float: word(.35, 0, -4); word(.35, 0, 4); word(1); break;
        case A::Wave: two({1, 0, -4}, {1, 0, 4}); break;
        case A::Jitter: two({1, 0, 0, -9}, {1, 0, 0, 8}); break;
        case A::Blink: word(.3); break;
        case A::Glow: two({}, {.4}); break;
        case A::Rainbow: two({1, 0, 0, 0, QColor(0xff, 0x7b, 0x7b)}, {1, 0, 0, 0, QColor(0x7f, 0xd0, 0xff)}); break;
        case A::Neon: neon(); break;
        case A::Colors: two({1, 0, 0, 0, QColor(0xff, 0xd5, 0x4a)}, {1, 0, 0, 0, QColor(0x7d, 0xff, 0x8a)}); break;
        default: none(); break;
        }
    }
    void enter(core::Enter k) {
        using E = core::Enter;
        switch (k) {
        case E::Fade: word(.45); break;
        case E::Up: word(.15, 0, 13); word(.35, 0, 7); word(1, 0, -3); break;
        case E::Down: word(.15, 0, -13); word(.35, 0, -7); word(1, 0, 3); break;
        case E::Left: word(.15, -18); word(.35, -9); word(1, 4); break;
        case E::Right: word(.15, 18); word(.35, 9); word(1, -4); break;
        case E::ZoomIn: word(.25, 0, 0, .5); word(1); break;
        case E::ZoomOut: word(.22, 0, 0, 1.6); word(1, 0, 0, .9); break;
        case E::Spring: word(.2, 0, 0, 1.4); word(.3, 0, 0, 1.2); word(1, 0, 0, .95); break;
        case E::Spin: word(.2, 0, 0, 1, -40); word(.35, 0, 0, 1, -20); word(1); break;
        case E::Blur: p.drawImage(QPointF(0, 0), blurred(2.5)); break;
        case E::Type: two({}, {.18}); break;
        case E::Letters: two({}, {.35}); break;
        case E::Words: {
            const QFont f = inter(13, 700);
            const QString a = tx("style.sample") + u' ', b = tx("appear.sample");
            const qreal wa = QFontMetricsF(f).horizontalAdvance(a), x = (kPicW - wa - QFontMetricsF(f).horizontalAdvance(b)) / 2;
            theme::text(p, {x, 0, 60, kPicH}, Qt::AlignLeft | Qt::AlignVCenter, a, f, Qt::white);
            theme::text(p, {x + wa, 0, 60, kPicH}, Qt::AlignLeft | Qt::AlignVCenter, b, f, QColor(255, 255, 255, 77));
            break;
        }
        case E::Cursor: {
            const QString a = tx("style.sample").left(1);
            const QFont thin = inter(kPx, 400);
            const qreal wa = wide(a), wb = QFontMetricsF(thin).horizontalAdvance(u'|'), x = (kPicW - wa - wb) / 2;
            put(a, x + wa / 2, 1);
            QPainterPath path;
            path.addText(x + wa, base(), thin, QStringLiteral("|"));
            p.fillPath(path, QColor(kAccent));
            break;
        }
        case E::Drop: two({}, {.5, 0, -9}); break;
        case E::Fall: two({.5, 0, 9}, {}); break;               // уходит первая
        case E::Lift: two({.5, 0, -9}, {}); break;
        case E::Scatter: two({1, -7, -6, -22}, {1, 6, 5, 18}); break;
        case E::Neon: neon(); break;
        case E::Punch: word(.18, 0, 0, 1.8); word(1, 0, 0, 1.1); break;
        case E::Shuffle: two({.3}, {}); break;
        case E::Wipe: case E::WipeLeft: case E::WipeUp: case E::WipeDown: case E::WipeMiddle: {
            const qreal w = wide(tx("style.sample"));
            p.save();
            p.setClipRect(QRectF((kPicW - w) / 2 - 2, 0, w * .52 + 2, kPicH), Qt::IntersectClip);
            word(1);
            p.restore();
            break;
        }
        default: none(); break;
        }
    }
};
double &amountOf(core::CueStyle &s, core::AnimPart part) { return part == core::AnimPart::In ? s.inMs : part == core::AnimPart::Out ? s.outMs : s.loopSpeed; }
}  // namespace

QString animName(core::AnimPart part, int kind) {
    static const char *const in[] = {"appear.none", "appear.fade", "appear.grow", "appear.shrink", "appear.spring", "appear.up", "appear.down", "appear.left", "appear.right", "appear.spin", "appear.blur", "appear.type", "appear.letters",
                                     "appear.words", "appear.cursor", "appear.drop", "appear.scatter", "appear.shuffle", "appear.neon", "appear.punch", "appear.wipe", "appear.wipe.left", "appear.wipe.up", "appear.wipe.down", "appear.wipe.middle", "appear.drop", "vanish.lift"};
    static const char *const loop[] = {"appear.none", "around.pulse", "around.shake", "around.swing", "around.bounce", "around.spin", "around.float", "around.wave", "around.jitter", "around.blink", "around.glow", "around.rainbow", "appear.neon", "around.colors"};
    if (part == core::AnimPart::Loop) return tx(kind >= 0 && kind < int(core::Around::Count) ? loop[kind] : loop[0]);
    if (part == core::AnimPart::Out) switch (core::Enter(kind)) {
    case core::Enter::Up: return tx("vanish.down");
    case core::Enter::Down: return tx("vanish.up");
    case core::Enter::Left: return tx("vanish.left");
    case core::Enter::Right: return tx("vanish.right");
    case core::Enter::ZoomIn: return tx("appear.shrink");
    case core::Enter::ZoomOut: return tx("appear.grow");
    case core::Enter::Scatter: return tx("vanish.scatter");
    default: break;
    }
    return tx(kind >= 0 && kind < int(core::Enter::Count) ? in[kind] : in[0]);
}

// ---------------------------------------------------------------- плитка

AnimTile::AnimTile(core::AnimPart part, int kind, QWidget *parent) : Control(parent), m_part(part), m_kind(kind) {
    setAccessibleName(animName(part, kind));
    setToolTip(part == core::AnimPart::Out && kind == int(core::Enter::Cursor) ? tx("vanish.cursor.tip") : tx("appear.tip"));
    resize(kPicW + 2 * kOver, kPicH + 24);                      // поля — под рамку выбранной и длинное имя
}
void AnimTile::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF pic(kOver, 2, kPicW, kPicH);
    if (m_on || ring()) round(p, pic.adjusted(-2, -2, 2, 2), 8, QColor(m_on ? kAccent : kWhite));
    round(p, pic, 6, QColor(0x15, 0x15, 0x15));
    if (hot() && !m_on) innerLine(p, pic, 6, 1, QColor(kTrackGray));
    p.save();
    QPainterPath clip;
    clip.addRoundedRect(pic, 6, 6);
    p.setClipPath(clip);
    p.translate(pic.topLeft());
    Art art{p};
    if (m_part == core::AnimPart::Loop) art.loop(core::Around(m_kind)); else art.enter(core::Enter(m_kind));
    p.restore();
    qreal px = 11.5;                                           // длинное имя — чуть мельче, иначе налезает на соседнее
    while (px > 9 && textWidth(accessibleName(), inter(px, m_on ? 600 : 400)) > width()) px -= .25;
    const QFont f = inter(px, m_on ? 600 : 400);
    theme::text(p, {0, 2. + kPicH + 4, qreal(width()), 17}, Qt::AlignCenter, accessibleName(), f, m_on ? QColor(kWhite) : QColor(0xc4, 0xc4, 0xc4));
}

// ---------------------------------------------------------------- окно

AnimPopup::AnimPopup(QWidget *parent, const core::CueStyle &now, bool picture) : Popup(parent), m_style(now), m_picture(picture) {
    setAttribute(Qt::WA_DeleteOnClose);
    setMouseTracking(true);
    m_back = QColor(0x2a, 0x2a, 0x2a);
    m_parts = new Segmented(tx("look.appear"), {tx("look.appear"), tx("vanish.title"), tx("around.title")}, 0, this);
    m_parts->onChange = [this](int) { build(); };
    m_clip = new QWidget(this);
    m_name = new Label({}, 13, 400, kGray, this);
    m_slider = new Slider(tx("appear.lasts"), 0, 1000, this);
    m_field = new NumberField(tx("appear.lasts"), 300, 50, 5000, 0, this);
    m_play = new Button(Button::Tool, {}, QStringLiteral("play"), this);
    m_play->setAccessibleName(tx("appear.play"));
    m_play->setFill(QColor(kToolOn));
    m_play->setIconSize(13);
    connect(m_play, &QAbstractButton::clicked, this, [this] { if (onPlay) onPlay(); });
    const auto value = [this] {                                // шаг ползунка: 10 мс и 5 %
        const double low = part() == core::AnimPart::Loop ? 25 : 50, high = part() == core::AnimPart::Loop ? 300 : 2000, step = part() == core::AnimPart::Loop ? 5 : 10;
        return std::round((low + m_slider->value() / 1000. * (high - low)) / step) * step;
    };
    const auto send = [this](double v, bool live) { amountOf(m_style, part()) = v; m_field->setQuiet(v); if (onAmount) onAmount(part(), v, live); };
    connect(m_slider, &QSlider::valueChanged, this, [this, value, send] { send(value(), m_slider->isSliderDown()); });
    connect(m_slider, &QSlider::sliderReleased, this, [value, send] { send(value(), false); });
    m_field->onChange = [this, send](double v) { send(v, false); show_(); };
    build();
}

QRect AnimPopup::grid() const { return {body().left() + kPad - 1, body().top() + kGridTop, kWide - kPad - 3, part() == core::AnimPart::Loop ? kSeenLoop : kSeenIn}; }
QRectF AnimPopup::bar() const {
    const int rows = int(m_tiles.size() + 3) / 4, all = rows * kStepY - 10 + 4, seen = grid().height();
    if (all <= seen) return {};
    const qreal track = seen - 4, h = std::max(30., track * seen / all);
    return {grid().right() - 5., grid().top() + 2 + (track - h) * m_scroll / (all - seen), 5, h};
}

void AnimPopup::build() {
    qDeleteAll(m_tiles);
    m_tiles.clear();
    m_scroll = 0;
    for (const int kind : m_picture ? core::pictureAnims(part()) : core::animKinds(part())) {
        auto *t = new AnimTile(part(), kind, m_clip);
        t->installEventFilter(this);
        connect(t, &QAbstractButton::clicked, this, [this, kind] { core::animOf(m_style, part()) = kind; show_(); if (onPick) onPick(part(), kind); });
        t->onOver = [this, kind](bool on) { if (onTry) onTry(part(), on ? kind : -1); };
        t->show();
        m_tiles << t;
    }
    const bool loop = part() == core::AnimPart::Loop;
    m_name->setText(tx(loop ? "around.speed" : "appear.lasts"));
    m_field->setUnit(loop ? QStringLiteral("%") : tx("unit.ms"));
    m_field->setLimits(loop ? 10 : 50, loop ? 500 : 5000);
    m_field->setStep(loop ? 5 : 50);
    show_();
    place();
    // Выбранная видна сразу
    for (AnimTile *t : m_tiles) if (t->on() && t->geometry().bottom() > m_clip->height()) scrollTo(t->y() + t->height() - m_clip->height());
}

void AnimPopup::place() {
    const QSize size(kWide, kGridTop + grid().height() + kUnder);
    setBodySize(size);
    const QRect b = body(), g = grid();
    m_parts->setGeometry(b.left() + kPad, b.top() + kPad, kWide - 2 * kPad, 28);
    m_clip->setGeometry(g);
    scrollTo(m_scroll);
    const int y = b.bottom() + 1 - kPad - 28, name = m_name->sizeHint().width(), right = b.left() + kWide - kPad;
    m_name->setGeometry(b.left() + kPad, y, name, 28);
    m_play->setGeometry(right - 28, y, 28, 28);
    m_field->setGeometry(right - 28 - 10 - 62, y, 62, 28);
    m_slider->setGeometry(m_name->geometry().right() + 11, y, m_field->x() - 10 - m_name->geometry().right() - 11, 28);
    // Как на листах: правый край — в 6 точках от панели, список — против нижней трети окна
    const QRect area = (parentWidget() ? parentWidget()->screen() : screen())->availableGeometry();
    QPoint to(qBound(area.left(), m_box.x() - 106 - kWide, area.right() + 1 - kWide), qBound(area.top(), m_box.y() - (part() == core::AnimPart::Loop ? 237 : 317), area.bottom() + 1 - size.height()));
    if (avoid.isValid() && QRect(to, size).intersects(avoid)) {
        // Над надписью, под ней, справа или слева от неё — где помещается. Свой список окно не закрывает:
        // иначе вторым щелчком по нему не закрыть. На панель справа заходит, только если больше негде
        const int after = avoid.right() + 9, before = avoid.left() - 8 - kWide;
        const auto clear = [&](int x) { return !QRect(QPoint(x, to.y()), size).intersects(m_box); };
        if (avoid.top() - 8 - size.height() >= area.top()) to.setY(avoid.top() - 8 - size.height());
        else if (avoid.bottom() + 8 + size.height() <= area.bottom()) to.setY(avoid.bottom() + 9);
        else if (after + kWide <= m_box.left() - 100) to.setX(after);
        else if (before >= area.left()) to.setX(before);
        else if (after + kWide - 1 <= area.right() && clear(after)) to.setX(after);
    }
    placeBody(to);
    update();
}
void AnimPopup::openAt(QWidget *box) { m_box = {box->mapToGlobal(QPoint(0, 0)), box->size()}; place(); show(); }
void AnimPopup::setStyle(const core::CueStyle &s) { m_style = s; show_(); }

void AnimPopup::show_() {
    const int kind = core::animOf(m_style, part());
    bool known = false;
    for (AnimTile *t : m_tiles) { t->setOn(t->kind() == kind); known = known || t->on(); }
    if (!known && !m_tiles.isEmpty()) m_tiles.first()->setOn(true);       // из будущей версии: здесь такой нет
    const bool loop = part() == core::AnimPart::Loop, on = known && kind;
    const double v = amountOf(m_style, part()), low = loop ? 25 : 50, high = loop ? 300 : 2000;
    if (!m_slider->isSliderDown()) { const QSignalBlocker quiet(m_slider); m_slider->setValue(qRound(qBound(0., (v - low) / (high - low), 1.) * 1000)); }
    m_field->setQuiet(v);
    m_slider->setEnabled(on);
    m_field->setEnabled(on);
}

void AnimPopup::scrollTo(int y) {
    const int rows = int(m_tiles.size() + 3) / 4, all = rows * kStepY - 10 + 4;
    m_scroll = qBound(0, y, std::max(0, all - grid().height()));
    for (int i = 0; i < m_tiles.size(); ++i) m_tiles[i]->move(i % 4 * kStepX + 2 - kOver + 1, i / 4 * kStepY - m_scroll);
    update();
}

void AnimPopup::paintEvent(QPaintEvent *e) {
    Popup::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(QRect(body().left() + kPad, body().bottom() + 1 - kPad - 28 - 9, kWide - 2 * kPad, 1), QColor(0x44, 0x44, 0x44));
    if (const QRectF r = bar(); !r.isEmpty()) round(p, r, 2.5, QColor(m_grab >= 0 ? 0x7a7a7a : 0x5a5a5a));
}
void AnimPopup::wheelEvent(QWheelEvent *e) {
    if (grid().contains(e->position().toPoint())) scrollTo(m_scroll - e->angleDelta().y() * kStepY / 120);
    e->accept();
}
void AnimPopup::mousePressEvent(QMouseEvent *e) {
    const QRectF r = bar();
    if (e->button() == Qt::LeftButton && !r.isEmpty() && r.adjusted(-4, 0, 5, 0).contains(e->position())) { m_grab = int(e->position().y() - r.top()); update(); return; }
    Popup::mousePressEvent(e);
}
void AnimPopup::mouseMoveEvent(QMouseEvent *e) {
    if (m_grab < 0) return;
    const int rows = int(m_tiles.size() + 3) / 4, all = rows * kStepY - 10 + 4, seen = grid().height();
    scrollTo(qRound((e->position().y() - m_grab - grid().top() - 2) * (all - seen) / std::max(1., seen - 4 - bar().height())));
}
void AnimPopup::mouseReleaseEvent(QMouseEvent *) { if (std::exchange(m_grab, -1) >= 0) update(); }

// Клавишами: стрелки ходят по плиткам, выбранная с клавиатуры всегда видна
bool AnimPopup::eventFilter(QObject *o, QEvent *e) {
    if (e->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent *>(e)->key(), by = key == Qt::Key_Left ? -1 : key == Qt::Key_Right ? 1 : key == Qt::Key_Up ? -4 : key == Qt::Key_Down ? 4 : 0;
        for (int i = 0; by && i < m_tiles.size(); ++i) if (m_tiles[i] == o) {
            if (i + by >= 0 && i + by < m_tiles.size()) m_tiles[i + by]->setFocus(Qt::TabFocusReason);
            return true;
        }
    } else if (e->type() == QEvent::FocusIn) {
        const auto *t = static_cast<QWidget *>(o);
        if (t->y() < 0) scrollTo(m_scroll + t->y());
        else if (t->geometry().bottom() >= m_clip->height()) scrollTo(m_scroll + t->geometry().bottom() + 1 - m_clip->height());
    }
    return Popup::eventFilter(o, e);
}
