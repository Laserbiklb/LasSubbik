#include "gradientpopup.h"
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <cmath>

using namespace theme;

namespace {
constexpr int kWide = 300, kPad = 12, kStrip = kPad + 34, kSpot = kStrip + 42 + 8, kRows = kSpot + 28 + 21, kNote = kRows + 4 * 34 - 6 + 10;
constexpr int kAway = 20;                                      // утянули ниже — точка удалена
constexpr std::size_t kMost = 10;
QColor colorOf(const std::string &s) {
    const QColor c(QString::fromStdString(s.substr(0, 7)));
    return s.size() == 9 ? QColor(c.red(), c.green(), c.blue(), std::stoi(s.substr(7), nullptr, 16)) : c;
}
// Цвет полоски в этом месте
QColor between(const core::Gradient &g, double at) {
    const auto &d = g.dots;
    if (at <= d.front().at) return colorOf(d.front().color);
    for (std::size_t i = 1; i < d.size(); ++i) if (at <= d[i].at) {
        const double k = d[i].at > d[i - 1].at ? (at - d[i - 1].at) / (d[i].at - d[i - 1].at) : 1;
        const QColor a = colorOf(d[i - 1].color), b = colorOf(d[i].color);
        const auto mix = [k](int x, int y) { return int(std::lround(x + (y - x) * k)); };
        return QColor(mix(a.red(), b.red()), mix(a.green(), b.green()), mix(a.blue(), b.blue()), mix(a.alpha(), b.alpha()));
    }
    return colorOf(d.back().color);
}
}  // namespace

GradientPopup::GradientPopup(QWidget *parent, Settings &settings, const QString &title, const core::Gradient &now) : Popup(parent), m_settings(settings), m_title(title), m_now(now), m_was(now) {
    setAttribute(Qt::WA_DeleteOnClose);
    m_back = QColor(0x2a, 0x2a, 0x2a);
    setBodySize({kWide, kNote + 36 + kPad});
    const QPoint o = body().topLeft();
    const QColor field(0x3a, 0x3a, 0x3a);
    m_on = new Switch(tx("grad.on"), this);
    m_on->setCheckable(true);
    m_on->move(o + QPoint(kWide - kPad - 26, kPad + 4));
    connect(m_on, &QAbstractButton::clicked, this, [this] { m_now.on = !m_now.on; tell(); });
    const auto name = [&](const char *id, int y) { auto *l = new Label(tx(id), 13, 400, kGray, this); l->setGeometry(o.x() + kPad, o.y() + y, 80, 28); };
    const auto number = [&](const char *id, int y, int left, Slider *&s, NumberField *&f, double max, const QString &unit) {
        s = new Slider(tx(id), 0, 1000, this);
        f = new NumberField(tx(id), 0, 0, max, 0, this);
        f->setUnit(unit);
        f->setFill(field);
        f->setGeometry(o.x() + kWide - kPad - 54, o.y() + y, 54, 28);
        s->setGeometry(o.x() + left, o.y() + y, kWide - kPad - 54 - 8 - left, 28);
    };
    name("grad.dot", kSpot);
    m_color = new ColorButton(tx("grad.dot.color"), {}, this);
    m_color->setGeometry(o.x() + 100, o.y() + kSpot, 28, 28);
    number("grad.dot", kSpot, 136, m_place, m_placeField, 100, tx("unit.percent"));
    name("grad.kind", kRows);
    m_kind = new ComboBox(tx("grad.kind"), {tx("grad.linear"), tx("grad.radial"), tx("grad.mirror"), tx("grad.diamond"), tx("grad.angular")}, 0, this);
    m_kind->setFill(field);
    m_kind->setGeometry(o.x() + 100, o.y() + kRows, kWide - kPad - 100, 28);
    m_kind->onChange = [this](int i) { m_now.kind = i; done(); };
    name("grad.angle", kRows + 34);
    number("grad.angle", kRows + 34, 100, m_angle, m_angleField, 360, QStringLiteral("°"));
    name("grad.scale", kRows + 68);
    number("grad.scale", kRows + 68, 100, m_scale, m_scaleField, 200, tx("unit.percent"));
    m_scaleField->setLimits(10, 200);
    name("grad.back", kRows + 102);
    m_flip = new Switch(tx("grad.back"), this);
    m_flip->setCheckable(true);
    m_flip->move(o + QPoint(kWide - kPad - 26, kRows + 102 + 6));
    connect(m_flip, &QAbstractButton::clicked, this, [this] { m_now.reversed = !m_now.reversed; done(); });
    auto *note = new Label(tx("grad.note"), 12.5, 400, kGray, this);
    note->setWrap(1.45);
    note->setGeometry(o.x() + kPad, o.y() + kNote, kWide - 2 * kPad, 38);
    pair(m_place, m_placeField, 100, [this](double v) { moveDot(v / 100); });
    pair(m_angle, m_angleField, 360, [this](double v) { m_now.angle = v; });
    pair(m_scale, m_scaleField, 200, [this](double v) { m_now.scale = std::clamp(v, 10., 200.); });
    connect(m_color, &QAbstractButton::clicked, this, [this] {
        auto *c = new ColorPopup(this, m_settings, QString::fromStdString(m_now.dots[std::size_t(m_dot)].color));
        c->onLive = [this](const QString &v) { m_now.dots[std::size_t(m_dot)].color = v.toStdString(); live(); };
        c->onDone = [this](const QString &v) { m_now.dots[std::size_t(m_dot)].color = v.toStdString(); done(); };
        c->onHint = onHint;
        c->openAt(m_color);
    });
    show_();
}

void GradientPopup::pair(Slider *s, NumberField *f, double max, std::function<void(double)> put) {
    s->setSingleStep(int(std::ceil(1000 / max + .5)));
    connect(s, &QSlider::valueChanged, this, [this, s, max, put](int v) { put(std::round(v * max / 1000)); if (s->isSliderDown()) live(); else done(); });
    connect(s, &QSlider::sliderReleased, this, [this] { done(); });
    f->onChange = [this, put](double v) { put(v); done(); };
}
// За соседнюю точку не перетянуть: можно только встать на то же место
void GradientPopup::moveDot(double at) {
    auto &d = m_now.dots;
    const std::size_t i = std::size_t(m_dot);
    d[i].at = std::clamp(at, i ? d[i - 1].at : 0., i + 1 < d.size() ? d[i + 1].at : 1.);
}
void GradientPopup::drop() {
    if (m_now.dots.size() <= 2) return;
    m_now.dots.erase(m_now.dots.begin() + m_dot);
    m_dot = std::min(m_dot, int(m_now.dots.size()) - 1);
    done();
}
void GradientPopup::keyPressEvent(QKeyEvent *e) { if (e->key() == Qt::Key_Delete && !m_drag) drop(); else Popup::keyPressEvent(e); }

void GradientPopup::openAt(QWidget *button, QWidget *panel) {
    const QPoint low = button->mapToGlobal(QPoint(0, button->height() + 6)), edge = panel->mapToGlobal(QPoint(panel->width(), 0));
    const QRect area = button->screen()->availableGeometry();
    const QSize b = body().size();
    int y = low.y();
    if (y + b.height() > area.bottom() + 1) y = std::max(area.top(), button->mapToGlobal(QPoint(0, 0)).y() - 6 - b.height());
    placeBody({qBound(area.left(), edge.x() - b.width(), area.right() + 1 - b.width()), y});
    show();
}

QRect GradientPopup::strip() const { return {body().left() + kPad + 8, body().top() + kStrip, kWide - 2 * kPad - 16, 20}; }
QRect GradientPopup::dot(int i) const { const QRect s = strip(); return {s.left() + qRound(m_now.dots[std::size_t(i)].at * s.width()) - 8, s.top() + 24, 16, 16}; }

void GradientPopup::show_() {
    m_on->setChecked(m_now.on);
    m_flip->setChecked(m_now.reversed);
    m_kind->setCurrentQuiet(m_now.kind);
    const auto put = [](Slider *s, NumberField *f, double v, double max) { if (!s->isSliderDown()) { const QSignalBlocker quiet(s); s->setValue(qRound(v / max * 1000)); } f->setQuiet(v); };
    const core::GradientDot &d = m_now.dots[std::size_t(m_dot)];
    put(m_place, m_placeField, d.at * 100, 100);
    put(m_angle, m_angleField, m_now.angle, 360);
    put(m_scale, m_scaleField, m_now.scale, 200);
    m_angle->setEnabled(m_now.kind != core::Gradient::Radial);
    m_angleField->setEnabled(m_now.kind != core::Gradient::Radial);
    m_color->setColor(colorOf(d.color));
    update();
}

void GradientPopup::paintEvent(QPaintEvent *e) {
    Popup::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRect b = body(), s = strip();
    text(p, QRectF(b.left() + kPad, b.top() + kPad, kWide - 60, 24), Qt::AlignLeft | Qt::AlignVCenter, m_title, inter(13, 600), QColor(kText));
    p.fillRect(QRect(b.left() + kPad, b.top() + kRows - 11, kWide - 2 * kPad, 1), QColor(0x44, 0x44, 0x44));
    QPainterPath shape;
    shape.addRoundedRect(s, 5, 5);
    p.save();
    p.setClipPath(shape);
    for (int y = 0; y < s.height(); y += 5) for (int x = 0; x < s.width(); x += 5) p.fillRect(s.left() + x, s.top() + y, 5, 5, QColor((x + y) / 5 % 2 ? 0x8a8a8a : 0xc8c8c8));      // под прозрачным — клетки
    QLinearGradient g(s.topLeft(), s.topRight());
    for (int i = 0; i <= 32; ++i) g.setColorAt(i / 32., between(m_now, i / 32.));
    for (const core::GradientDot &d : m_now.dots) g.setColorAt(d.at, colorOf(d.color));
    p.fillRect(s, g);
    p.restore();
    if (!m_now.on) p.setOpacity(kDisabled);
    for (int pass = 0; pass < 2; ++pass) for (int i = 0; i < int(m_now.dots.size()); ++i) {     // выбранная — сверху
        if ((i == m_dot) != (pass == 1) || (i == m_dot && m_away)) continue;
        const QRectF r = dot(i);
        if (i == m_dot) innerLine(p, r.adjusted(-2, -2, 2, 2), 6, 2, QColor(kAccent));
        round(p, r, 4, QColor(m_now.dots[std::size_t(i)].color.substr(0, 7).c_str()));
        innerLine(p, r, 4, 2, i == m_dot ? QColor(kWhite) : QColor(0x9a, 0x9a, 0x9a));
    }
}

void GradientPopup::mousePressEvent(QMouseEvent *e) {
    if (QWidget *f = focusWidget()) f->clearFocus();       // набранное место — той точке, для которой его печатали
    const QPoint q = e->position().toPoint();
    if (e->button() != Qt::LeftButton || !strip().adjusted(-8, 0, 8, 24).contains(q)) return Popup::mousePressEvent(e);
    m_was = m_now;
    m_moved = m_away = false;
    int hit = -1;
    for (int i = 0; i < int(m_now.dots.size()); ++i) if (dot(i).adjusted(-2, -4, 2, 2).contains(q) && (hit < 0 || std::abs(dot(i).center().x() - q.x()) < std::abs(dot(hit).center().x() - q.x()))) hit = i;
    if (hit >= 0) m_dot = hit;
    else if (strip().contains(q)) {
        if (m_now.dots.size() >= kMost) return;
        const double at = std::clamp(double(q.x() - strip().left()) / strip().width(), 0., 1.);
        const QColor c = between(m_now, at);
        const auto to = std::upper_bound(m_now.dots.begin(), m_now.dots.end(), at, [](double x, const core::GradientDot &y) { return x < y.at; });
        m_dot = int(to - m_now.dots.begin());
        m_now.dots.insert(to, {(c.alpha() < 255 ? c.name() + QStringLiteral("%1").arg(c.alpha(), 2, 16, QLatin1Char('0')) : c.name()).toStdString(), at});
        m_moved = true;
    } else return;
    m_drag = true;
    if (m_moved) live(); else show_();
}
void GradientPopup::mouseMoveEvent(QMouseEvent *e) {
    if (!m_drag) return Popup::mouseMoveEvent(e);
    const QPoint q = e->position().toPoint();
    const double at = std::clamp(double(q.x() - strip().left()) / strip().width(), 0., 1.);
    if (!m_moved && std::abs(at - m_now.dots[std::size_t(m_dot)].at) * strip().width() < 2 && q.y() <= dot(m_dot).bottom() + kAway) return;
    m_moved = true;
    m_away = m_now.dots.size() > 2 && q.y() > dot(m_dot).bottom() + kAway;
    moveDot(at);
    show_();
    m_now.on = true;
    core::Gradient g = m_now;
    if (m_away) g.dots.erase(g.dots.begin() + m_dot);
    if (onLive) onLive(g);
}
void GradientPopup::mouseReleaseEvent(QMouseEvent *e) {
    if (!m_drag) return Popup::mouseReleaseEvent(e);
    m_drag = false;
    if (std::exchange(m_away, false)) return drop();
    if (m_moved && !(m_now == m_was)) done(); else show_();
}
