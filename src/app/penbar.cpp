#include "penbar.h"
#include "colorpopup.h"
#include "settings.h"
#include <QJsonObject>
#include <QPainter>
#include <QSignalBlocker>

using namespace theme;

namespace {
const char *const kNames[] = {"free", "rect", "oval", "line", "arrow"};
QColor colorOf(const std::string &s) {                         // «#rrggbb» или «#rrggbbaa»
    const QString t = QString::fromStdString(s);
    QColor c(t.left(7));
    if (t.size() == 9) c.setAlpha(t.right(2).toInt(nullptr, 16));
    return c;
}
}  // namespace

PenBar::PenBar(Settings &settings, QWidget *parent) : QWidget(parent), m_settings(settings) {
    load();
    static constexpr const char *icons[] = {"free", "frect", "foval", "line", "arrow"}, *tips[] = {"pen.free", "pen.rect", "pen.oval", "pen.line", "pen.arrow"};
    for (int i = 0; i < 5; ++i) {
        auto *b = new Button(Button::Tool, {}, QString::fromLatin1(icons[i]), this);
        b->setAccessibleName(tx(tips[i]));
        b->setToolTip(tx(tips[i]));
        b->setRadius(4);
        b->setGeometry(15 + 28 * i, 8, 28, 24);
        connect(b, &QAbstractButton::clicked, this, [this, i] { setPen(core::Pen(i)); });
        m_shapes[std::size_t(i)] = b;
    }
    m_color = new ColorButton(tx("pen.color"), colorOf(m_style.color), this);
    m_color->setToolTip(tx("pen.color"));
    m_color->setGeometry(165, 6, 28, 28);
    connect(m_color, &QAbstractButton::clicked, this, [this] { pickColor(); });
    m_slider = new Slider(tx("pen.width"), 10, 60, this);
    m_slider->setRange(1, 60);
    m_slider->setToolTip(tx("pen.width.tip"));
    m_slider->setGeometry(201, 6, 70, 28);
    connect(m_slider, &QSlider::valueChanged, this, [this](int v) { m_style.width = v; refresh(); keep(); });
    m_number = new NumberField(tx("pen.width"), 10, 1, 200, 0, this);
    m_number->setToolTip(tx("pen.width.tip"));
    m_number->setGeometry(279, 6, 38, 28);
    m_number->onChange = [this](double v) { m_style.width = v; refresh(); keep(); };
    m_fill = new CheckBox(tx("pen.fill"), this);
    m_fill->setToolTip(tx("pen.fill.tip"));
    m_fill->setGeometry(325, 6, m_fill->sizeHint().width(), 28);
    connect(m_fill, &QAbstractButton::clicked, this, [this](bool on) { m_style.fill = on; keep(); });
    const auto tool = [this](const char *icon, const char *name, const char *tip, int x) {
        auto *b = new Button(Button::Tool, {}, QString::fromLatin1(icon), this);
        b->setAccessibleName(tx(name));
        b->setToolTip(tx(tip));
        b->setGeometry(x, 6, 30, 28);
        return b;
    };
    m_rubber = tool("ers", "pen.eraser", "pen.eraser.tip", 401);
    connect(m_rubber, &QAbstractButton::clicked, this, [this] { setEraser(!m_eraser); });
    m_bin = tool("bin", "pen.bin", "pen.bin", 431);
    connect(m_bin, &QAbstractButton::clicked, this, [this] { if (onBin) onBin(); });
    refresh();
}

// Перо из настроек: при запуске и после переноса
void PenBar::load() {
    const QJsonObject o = m_settings.value(QStringLiteral("pen")).toObject();
    for (int i = 0; i < 5; ++i) if (o[QStringLiteral("shape")].toString() == QLatin1String(kNames[i])) m_pen = core::Pen(i);
    if (const QString c = o[QStringLiteral("color")].toString(); (c.size() == 7 || c.size() == 9) && QColor(c.left(7)).isValid()) m_style.color = c.toStdString();
    m_style.width = qBound(1., o[QStringLiteral("width")].toDouble(10), 200.);
    m_style.fill = o[QStringLiteral("fill")].toBool();
    if (m_fill) refresh();
}

void PenBar::setPen(core::Pen p) {
    if (p == m_pen && !m_eraser) return;
    m_pen = p;
    m_eraser = false;
    refresh();
    keep();
    if (onChange) onChange();
}

void PenBar::setEraser(bool on) {
    if (on == m_eraser || (on && canErase && !canErase())) return;
    m_eraser = on;
    refresh();
    if (onChange) onChange();
}

void PenBar::refresh() {
    const auto mark = [](Button *b, bool on, bool gray) {
        b->setFill(on ? QColor(0x43, 0x43, 0x43) : QColor());
        b->setColor(on || !gray ? QColor(on ? kWhite : kText) : QColor(kGray));
    };
    for (std::size_t i = 0; i < 5; ++i) mark(m_shapes[i], core::Pen(i) == m_pen && !m_eraser, true);
    mark(m_rubber, m_eraser, false);
    { const QSignalBlocker quiet(m_slider); m_slider->setValue(qRound(m_style.width)); }
    m_number->setQuiet(m_style.width);
    m_fill->setChecked(m_style.fill);
    m_fill->setEnabled(!m_eraser && (m_pen == core::Pen::Rect || m_pen == core::Pen::Oval));
    m_color->setColor(colorOf(m_style.color));
}

void PenBar::keep() {
    m_settings.set(QStringLiteral("pen"), QJsonObject{{QStringLiteral("shape"), QLatin1String(kNames[int(m_pen)])}, {QStringLiteral("color"), QString::fromStdString(m_style.color)}, {QStringLiteral("width"), m_style.width}, {QStringLiteral("fill"), m_style.fill}});
}

void PenBar::pickColor() {
    auto *w = new ColorPopup(window(), m_settings, QString::fromStdString(m_style.color));
    w->onLive = [this](const QString &c) { m_style.color = c.toStdString(); m_color->setColor(colorOf(m_style.color)); };
    w->onDone = [this](const QString &c) { m_style.color = c.toStdString(); refresh(); keep(); };
    w->onHint = onHint;
    w->openAt(m_color);
}

void PenBar::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor line(0x3c, 0x3c, 0x3c);
    p.fillRect(6, 11, 1, 18, line);
    p.fillRect(395, 11, 1, 18, line);
    round(p, QRectF(13, 6, 144, 28), 6, QColor(kWindow));
}
