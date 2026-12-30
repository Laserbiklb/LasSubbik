#include "colorpopup.h"
#include "settings.h"
#include <QApplication>
#include <QHelpEvent>
#include <QJsonArray>
#include <QKeyEvent>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainterPath>
#include <QRegularExpression>
#include <QScreen>
#include <QTimer>
#include <QToolTip>

using namespace theme;

namespace {
constexpr int kWide = 270, kPad = 12, kSquare = 128, kCell = 22, kStep = 28, kInRow = 9, kMost = 30;
const char *const kUsual[] = {"#ffffff", "#000000", "#ffd54a", "#ff3b8a", "#4d94ff", "#45b8ad", "#f0875a", "#7dff8a"};
QString codeOf(const QColor &c, int part) { const QString s = c.name().toLower(); return part >= 100 ? s : s + QStringLiteral("%1").arg(qRound(part * 255 / 100.), 2, 16, QLatin1Char('0')); }
QColor solid(const QString &s) { return QColor(s.left(7)); }
int partOf(const QString &s) { return s.size() >= 9 ? qRound(s.mid(7, 2).toInt(nullptr, 16) * 100 / 255.) : 100; }

// Снимок всех экранов, лупа у мыши. Щелчок берёт цвет, Esc и другие кнопки — отмена
class Pipette : public QWidget {
public:
    Pipette(QScreen *screen, std::function<void(const QColor &)> done) : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::NoDropShadowWindowHint), m_done(std::move(done)) {
        setAttribute(Qt::WA_DeleteOnClose);
        setMouseTracking(true);
        setCursor(Qt::CrossCursor);
        setGeometry(screen->geometry());
        m_shot = screen->grabWindow(0).toImage();
        m_at = mapFromGlobal(QCursor::pos());
    }

protected:
    QPoint dot() const { return {qBound(0, int(m_at.x() * m_shot.devicePixelRatio()), m_shot.width() - 1), qBound(0, int(m_at.y() * m_shot.devicePixelRatio()), m_shot.height() - 1)}; }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.drawImage(QPoint(0, 0), m_shot);
        if (!rect().contains(m_at) || m_shot.isNull()) return;
        p.setRenderHint(QPainter::Antialiasing);
        // Круг 118, девять клеток по 13; у края экрана — с другой стороны
        const QPointF c(m_at.x() + (m_at.x() > width() - 160 ? -90 : 90), qBound(70., double(m_at.y()), height() - 110.));
        const QRectF ring(c.x() - 59, c.y() - 59, 118, 118);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(kWhite));
        p.drawEllipse(ring.adjusted(-3, -3, 3, 3));
        QPainterPath clip;
        clip.addEllipse(ring);
        p.save();
        p.setClipPath(clip);
        p.setRenderHint(QPainter::Antialiasing, false);
        const QPoint d = dot();
        for (int y = -5; y <= 5; ++y) for (int x = -5; x <= 5; ++x) {
            const QPoint q = d + QPoint(x, y);
            const QRectF cell(c.x() - 6.5 + x * 13, c.y() - 6.5 + y * 13, 13, 13);
            p.fillRect(cell, m_shot.rect().contains(q) ? m_shot.pixelColor(q) : QColor(Qt::black));
            p.fillRect(QRectF(cell.left(), cell.top(), 1, 13), QColor(0, 0, 0, 30));
            p.fillRect(QRectF(cell.left(), cell.top(), 13, 1), QColor(0, 0, 0, 30));
        }
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(Qt::black, 1));
        p.drawRect(QRectF(c.x() - 9, c.y() - 9, 18, 18));
        p.setPen(QPen(Qt::white, 2));
        p.drawRect(QRectF(c.x() - 7.5, c.y() - 7.5, 15, 15));
        p.restore();
        const QColor now = m_shot.pixelColor(d);
        const QRectF tag(c.x() - 41, c.y() + 69, 82, 26);
        round(p, tag, 5, QColor(0x2a, 0x2a, 0x2a));
        round(p, {tag.left() + 8, tag.top() + 7, 12, 12}, 3, now);
        theme::text(p, tag.adjusted(26, 0, -4, 0), Qt::AlignLeft | Qt::AlignVCenter, now.name().mid(1).toUpper(), inter(12.5), QColor(kText));
    }
    void mouseMoveEvent(QMouseEvent *e) override { m_at = e->position().toPoint(); update(); }
    void leaveEvent(QEvent *) override { m_at = {-1000, -1000}; update(); }
    void mousePressEvent(QMouseEvent *e) override { m_at = e->position().toPoint(); finish(e->button() == Qt::LeftButton ? m_shot.pixelColor(dot()) : QColor()); }
    void keyPressEvent(QKeyEvent *e) override { if (e->key() == Qt::Key_Escape) finish({}); }

private:
    void finish(const QColor &c) { if (const auto f = std::exchange(m_done, {})) f(c); }
    QImage m_shot;
    QPoint m_at;
    std::function<void(const QColor &)> m_done;
};
}  // namespace

ColorPopup::ColorPopup(QWidget *parent, Settings &settings, const QString &color) : Popup(parent), m_settings(settings), m_was(codeOf(solid(color), partOf(color))) {
    m_back = QColor(0x2a, 0x2a, 0x2a);
    for (const QJsonValue &x : settings.value(QStringLiteral("myColors")).toArray()) if (solid(x.toString()).isValid()) m_mine << x.toString();
    m_pipette = new Button(Button::Tool, {}, QStringLiteral("pip"), this);
    m_pipette->setFill(QColor(0x3d, 0x3d, 0x3d));
    m_pipette->setAccessibleName(tx("color.pipette"));
    m_pipette->setToolTip(tx("color.pipette.tip"));
    connect(m_pipette, &QAbstractButton::clicked, this, [this] { pipette(); });
    m_seen = new Slider(tx("color.seen"), 100, 100, this);
    m_seen->setToolTip(tx("color.seen.tip"));
    m_part = new NumberField(tx("color.seen"), 100, 0, 100, 0, this);
    m_part->setUnit(QStringLiteral("%"));
    connect(m_seen, &QSlider::valueChanged, this, [this](int v) { if (v == m_a) return; m_a = v; show_(); changed(); });
    m_part->onChange = [this](double v) { if (int(v) == m_a) return; m_a = int(v); show_(); changed(); };
    m_code = new TextField(tx("color.code"), this);
    m_code->setToolTip(tx("color.code.tip"));
    m_code->setMaxLength(9);
    connect(m_code, &QLineEdit::textEdited, this, [this](const QString &t) {
        QString s = t.trimmed();
        if (s.startsWith(u'#')) s.remove(0, 1);
        static const QRegularExpression hex(QStringLiteral("^([0-9a-fA-F]{6}|[0-9a-fA-F]{8})$"));
        if (!hex.match(s).hasMatch()) return;                  // как только набрано 6 или 8 цифр
        const QString typed = m_code->text();
        const int at = m_code->cursorPosition();
        set(QLatin1Char('#') + s, true);
        m_code->setText(typed.toUpper());
        m_code->setCursorPosition(at);
    });
    set(color, false);
    arrange();
}

void ColorPopup::arrange() {
    // Готовые — без повторов со своими
    m_usual.clear();
    for (const char *c : kUsual) if (!m_mine.contains(QLatin1String(c))) m_usual << QLatin1String(c);
    const int rows = (cells() + kInRow - 1) / kInRow;
    setBodySize({kWide, kPad + kSquare + 10 + 28 + 6 + 28 + 6 + 28 + 12 + 16 + 7 + rows * kStep - 6 + kPad});
    const QPoint o = body().topLeft() + QPoint(kPad, kPad);
    int y = o.y() + kSquare + 10;
    m_pipette->setGeometry(o.x(), y, 28, 28);
    y += 34;
    const int word = int(std::ceil(theme::textWidth(tx("color.seen"), inter()))) + 10;        // ползунок — после слова, а не под ним
    m_seen->setGeometry(o.x() + word, y, 246 - word - 54 - 10, 28);
    m_part->setGeometry(o.x() + 246 - 54, y, 54, 28);
    y += 34;
    m_code->setGeometry(o.x() + 78, y, 246 - 78, 28);
    update();
}

QRect ColorPopup::square() const { return {body().left() + kPad, body().top() + kPad, 246, kSquare}; }
QRect ColorPopup::hue() const { return {body().left() + kPad + 38, square().bottom() + 1 + 10 + 8, 246 - 38, 12}; }
QRect ColorPopup::cell(int i) const { return {body().left() + kPad + i % kInRow * kStep, square().bottom() + 1 + 10 + 28 + 6 + 28 + 6 + 28 + 12 + 16 + 7 + i / kInRow * kStep, kCell, kCell}; }
int ColorPopup::cellAt(const QPoint &p) const { for (int i = 0; i < cells(); ++i) if (cell(i).contains(p)) return i; return -1; }
QString ColorPopup::cellColor(int i) const { return i < 1 ? QString() : i <= m_mine.size() ? m_mine[i - 1] : m_usual.value(i - 1 - int(m_mine.size())); }

QString ColorPopup::color() const { return codeOf(QColor::fromHsvF(float(m_h >= 1 ? 0 : m_h), float(m_s), float(m_v)), m_a); }

void ColorPopup::set(const QString &s, bool live) {
    const QColor c = solid(s);
    if (!c.isValid()) return;
    if (c.hsvHueF() >= 0) m_h = c.hsvHueF();
    m_s = c.hsvSaturationF();
    m_v = c.valueF();
    m_a = partOf(s);
    show_();
    if (live) changed();
}
void ColorPopup::take(const QColor &c) { if (c.isValid()) set(codeOf(c, m_a), true); }
void ColorPopup::show_() {
    { const QSignalBlocker quiet(m_seen); m_seen->setValue(m_a); }
    m_part->setQuiet(m_a);
    m_code->setText(color().mid(1).toUpper());
    update();
}
void ColorPopup::changed() { if (onLive) onLive(color()); }

void ColorPopup::openAt(QWidget *b, const QRect &part) {
    const QRect at = part.isNull() ? b->rect() : part;
    const QScreen *s = b->screen();
    const QRect area = s->availableGeometry();
    const QPoint low = b->mapToGlobal(QPoint(at.right() + 1, at.bottom() + 5)), high = b->mapToGlobal(QPoint(0, at.top() - 4));
    const int w = body().width(), h = body().height();
    placeBody({qBound(area.left(), low.x() - w, area.right() + 1 - w), low.y() + h <= area.bottom() + 1 ? low.y() : std::max(area.top(), high.y() - h)});
    show();
    setFocus();
}

void ColorPopup::pipette() {
    m_picking = true;
    if (onHint) onHint(tx("color.pipette.hint"));
    // Окна, из которых открыли цвет, тоже уходят: иначе щелчок по экрану достался бы им и закрыл их вместе с этим
    QList<QPointer<Popup>> over;
    for (QWidget *w = parentWidget(); w; w = w->parentWidget()) if (auto *p = dynamic_cast<Popup *>(w); p && p->isVisible()) over.prepend(p);
    m_plain = true;
    hide();
    m_plain = false;
    for (qsizetype i = over.size(); i-- > 0;) over[i]->setAside(true);
    // Окно успевает исчезнуть с экрана, и только потом — снимок
    QTimer::singleShot(150, this, [this, over] {
        auto all = std::make_shared<QList<QPointer<QWidget>>>();
        const auto done = [this, all, over, me = QPointer<ColorPopup>(this)](const QColor &c) {
            for (const auto &w : *all) if (w) w->close();
            if (!me) return;
            for (const auto &w : over) if (w) w->setAside(false);
            m_picking = false;
            if (onHint) onHint({});
            show();
            setFocus();
            take(c);
        };
        for (QScreen *s : QGuiApplication::screens()) *all << new Pipette(s, done);
        for (const auto &w : *all) w->show();
        for (const auto &w : *all) if (w->geometry().contains(QCursor::pos())) { w->activateWindow(); w->setFocus(); }
    });
}

void ColorPopup::hideEvent(QHideEvent *e) {
    if (m_picking) return QWidget::hideEvent(e);
    Popup::hideEvent(e);
    if (const auto f = std::exchange(onDone, {}); f && color() != m_was) f(color());
    deleteLater();
}

void ColorPopup::drag(const QPoint &p) {
    if (m_grab == Grab::Square) {
        const QRect s = square();
        m_s = qBound(0., double(p.x() - s.left()) / s.width(), 1.);
        m_v = 1 - qBound(0., double(p.y() - s.top()) / s.height(), 1.);
    } else m_h = qBound(0., double(p.x() - hue().left()) / hue().width(), 1.);
    show_();
    changed();
}

void ColorPopup::mousePressEvent(QMouseEvent *e) {
    const QPoint p = e->position().toPoint();
    if (!body().contains(p)) return Popup::mousePressEvent(e);
    if (const int i = cellAt(p); i >= 0) {
        QJsonArray a;
        if (e->button() == Qt::RightButton && i >= 1 && i <= m_mine.size()) m_mine.removeAt(i - 1);
        else if (e->button() != Qt::LeftButton) return;
        else if (i) return set(cellColor(i), true);
        else { m_mine.removeAll(color()); m_mine.prepend(color()); while (m_mine.size() > kMost) m_mine.removeLast(); }
        for (const QString &c : m_mine) a << c;
        m_settings.set(QStringLiteral("myColors"), a);
        return arrange();
    }
    if (e->button() != Qt::LeftButton) return;
    setFocus();
    m_grab = square().adjusted(-6, -6, 6, 6).contains(p) ? Grab::Square : hue().adjusted(-6, -6, 6, 6).contains(p) ? Grab::Hue : Grab::None;
    if (m_grab != Grab::None) drag(p);
}
void ColorPopup::mouseMoveEvent(QMouseEvent *e) {
    if (m_grab != Grab::None) return drag(e->position().toPoint());
    if (const int i = cellAt(e->position().toPoint()); i != m_hot) { m_hot = i; update(); }
}
void ColorPopup::mouseReleaseEvent(QMouseEvent *) { m_grab = Grab::None; }
void ColorPopup::keyPressEvent(QKeyEvent *e) { if (e->key() == Qt::Key_Escape || e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) close(); else Popup::keyPressEvent(e); }

bool ColorPopup::event(QEvent *e) {
    if (e->type() == QEvent::ToolTip) {
        const int i = cellAt(static_cast<QHelpEvent *>(e)->pos());
        setToolTip(i < 0 ? QString() : !i ? tx("color.keep") : cellColor(i).toUpper() + (i <= m_mine.size() ? QLatin1Char('\n') + tx("color.drop") : QString()));
    }
    return Popup::event(e);
}

void ColorPopup::paintEvent(QPaintEvent *e) {
    Popup::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF s = square(), h = hue();
    const auto shape = [&](const QRectF &r, qreal k) { QPainterPath x; x.addRoundedRect(r, k, k); return x; };
    QLinearGradient across(s.topLeft(), s.topRight()), down(s.topLeft(), s.bottomLeft()), tone(h.topLeft(), h.topRight());
    across.setColorAt(0, Qt::white);
    across.setColorAt(1, QColor::fromHsvF(float(m_h >= 1 ? 0 : m_h), 1, 1));
    down.setColorAt(0, QColor(0, 0, 0, 0));
    down.setColorAt(1, Qt::black);
    for (int i = 0; i <= 6; ++i) tone.setColorAt(i / 6., QColor::fromHsv(i % 6 * 60, 255, 255));
    p.fillPath(shape(s, 6), across);
    p.fillPath(shape(s, 6), down);
    p.fillPath(shape(h, 6), tone);
    const auto mark = [&](const QPointF &c, double r, double w, const QColor &in) {
        p.setPen(QPen(QColor(0, 0, 0, 160), 1));
        p.setBrush(in);
        p.drawEllipse(c, r + .5, r + .5);
        p.setPen(QPen(Qt::white, w));
        p.drawEllipse(c, r - w / 2, r - w / 2);
    };
    mark({s.left() + m_s * s.width(), s.top() + (1 - m_v) * s.height()}, 6, 2, solid(color()));
    mark({h.left() + 8 + m_h * (h.width() - 16), h.center().y()}, 8, 2.5, QColor::fromHsvF(float(m_h >= 1 ? 0 : m_h), 1, 1));
    const double x = body().left() + kPad;
    theme::text(p, QRectF(x, m_seen->y(), m_seen->x() - x, 28), Qt::AlignLeft | Qt::AlignVCenter, tx("color.seen"), inter(), QColor(kGray));
    theme::text(p, QRectF(x, m_code->y(), 68, 28), Qt::AlignLeft | Qt::AlignVCenter, tx("color.code"), inter(), QColor(kGray));
    theme::text(p, QRectF(x, m_code->geometry().bottom() + 1 + 12, 200, 16), Qt::AlignLeft | Qt::AlignVCenter, tx("color.mine"), inter(12), QColor(kGray));
    for (int i = 0; i < cells(); ++i) {
        const QRectF c = cell(i);
        if (!i) { round(p, c, 4, m_hot ? QColor(0x3d, 0x3d, 0x3d) : QColor(0x4a, 0x4a, 0x4a)); drawIcon(p, QStringLiteral("plus"), c.adjusted(4.5, 4.5, -4.5, -4.5), QColor(kText)); continue; }
        QColor q = solid(cellColor(i));
        q.setAlphaF(float(partOf(cellColor(i)) / 100.));
        round(p, c, 4, q);
        innerLine(p, c, 4, i == m_hot ? 1.5 : 1, QColor(255, 255, 255, i == m_hot ? 160 : 46));
    }
}
