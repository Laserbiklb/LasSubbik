#include "theme.h"
#include <QApplication>
#include <QFile>
#include <QFontDatabase>
#include <QHash>
#include <QPalette>
#include <QScrollBar>
#include <QStyleOptionSlider>
#include <QSvgRenderer>

namespace theme {

void loadFonts() {
    for (const char *f : {"Regular", "Medium", "SemiBold", "Bold"})
        if (QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/Inter-%1.ttf").arg(QLatin1String(f))) < 0)
            qWarning("Шрифт Inter-%s не загрузился", f);
}

std::vector<std::vector<std::byte>> fontFiles() {
    std::vector<std::vector<std::byte>> r;
    for (const char *name : {":/fonts/Inter-Regular.ttf", ":/fonts/Inter-SemiBold.ttf"}) {
        QFile f(QString::fromLatin1(name));
        const QByteArray a = f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        r.emplace_back(reinterpret_cast<const std::byte *>(a.constData()), reinterpret_cast<const std::byte *>(a.constData()) + a.size());
    }
    return r;
}

QFont inter(qreal px, int weight) {
    static QHash<int, QFont> cache;
    QFont &f = cache[int(px * 100) * 1000 + weight];
    if (!f.resolveMask()) {
        f = QFont(QStringList{QStringLiteral("Inter"), QStringLiteral("Segoe UI")});
        f.setPointSizeF(px * 72 / 96);  // размер в точках макета, в том числе дробный: 12,5
        f.setWeight(QFont::Weight(weight));
        f.setHintingPreference(QFont::PreferNoHinting);
        f.setStyleStrategy(QFont::StyleStrategy(QFont::PreferAntialias | QFont::NoSubpixelAntialias));
        f.setFeature("tnum", 1);  // цифры одной ширины
    }
    return f;
}

void drawIcon(QPainter &p, const QString &name, const QRectF &where, const QColor &color) {
    const qreal dpr = p.device()->devicePixelRatioF();
    const QSize px = (where.size() * dpr).toSize();
    if (px.isEmpty()) return;
    static QHash<QString, QPixmap> cache;
    const QString key = QStringLiteral("%1|%2|%3|%4").arg(name, color.name(QColor::HexArgb)).arg(px.width()).arg(px.height());
    QPixmap &pm = cache[key];
    if (pm.isNull()) {
        QFile f(QStringLiteral(":/icons/%1.svg").arg(name));
        if (!f.open(QIODevice::ReadOnly)) { qWarning("Нет значка %s", qPrintable(name)); return; }
        QByteArray svg = f.readAll();
        svg.replace("currentColor", color.name().toLatin1());
        QSvgRenderer r(svg);
        pm = QPixmap(px);
        pm.fill(Qt::transparent);
        QPainter q(&pm);
        q.setOpacity(color.alphaF());
        r.render(&q, QRectF(QPointF(), QSizeF(px)));
        q.end();
        pm.setDevicePixelRatio(dpr);
    }
    // На целый пиксель экрана, иначе контур размоется
    const QPointF at(qRound(where.x() * dpr) / dpr, qRound(where.y() * dpr) / dpr);
    p.drawPixmap(at, pm);
}

void iconCentered(QPainter &p, const QString &name, const QRectF &b, qreal s, const QColor &c) {
    drawIcon(p, name, {b.center().x() - s / 2, b.center().y() - s / 2, s, s}, c);
}

void round(QPainter &p, const QRectF &r, qreal radius, const QColor &fill) {
    p.setPen(Qt::NoPen);
    p.setBrush(fill);
    p.drawRoundedRect(r, radius, radius);
}

void innerLine(QPainter &p, const QRectF &r, qreal radius, qreal width, const QColor &c) {
    p.setPen(QPen(c, width));
    p.setBrush(Qt::NoBrush);
    const qreal h = width / 2;
    p.drawRoundedRect(r.adjusted(h, h, -h, -h), radius - h, radius - h);
}

void focusRing(QPainter &p, const QRectF &r, qreal radius) {
    // 0 0 0 1.5px #151515, 0 0 0 3px #4d94ff
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(kTop), 1.5));
    p.drawRoundedRect(r.adjusted(-.75, -.75, .75, .75), radius + .75, radius + .75);
    p.setPen(QPen(QColor(kAccent), 1.5));
    p.drawRoundedRect(r.adjusted(-2.25, -2.25, 2.25, 2.25), radius + 2.25, radius + 2.25);
}

QColor brighter(const QColor &c, qreal k) {
    auto f = [k](int v) { return qBound(0, qRound(v * k), 255); };
    return QColor(f(c.red()), f(c.green()), f(c.blue()), c.alpha());
}

Style::Style() : QProxyStyle(QStringLiteral("Fusion")) {}

int Style::styleHint(StyleHint h, const QStyleOption *o, const QWidget *w, QStyleHintReturn *r) const {
    switch (h) {
    case SH_ToolTip_WakeUpDelay: return 500;
    case SH_ToolTip_FallAsleepDelay: return 200;
    case SH_ScrollBar_Transient: return 0;
    case SH_ScrollBar_LeftClickAbsolutePosition: return 0;
    case SH_Slider_AbsoluteSetButtons: return int(Qt::LeftButton);  // щелчок по дорожке ставит ползунок сразу
    case SH_Menu_SubMenuPopupDelay: return 150;
    case SH_LineEdit_PasswordCharacter: return 0x2022;            // мелкие точки, как на листе
    default: return QProxyStyle::styleHint(h, o, w, r);
    }
}

int Style::pixelMetric(PixelMetric m, const QStyleOption *o, const QWidget *w) const {
    switch (m) {
    case PM_ScrollBarExtent: return 10;
    case PM_ScrollBarSliderMin: return 30;
    case PM_ScrollView_ScrollBarSpacing: return 0;
    case PM_DefaultFrameWidth: return 0;
    case PM_TextCursorWidth: return 1;
    default: return QProxyStyle::pixelMetric(m, o, w);
    }
}

void Style::drawPrimitive(PrimitiveElement e, const QStyleOption *o, QPainter *p, const QWidget *w) const {
    if (e == PE_PanelLineEdit || e == PE_FrameLineEdit || e == PE_FrameFocusRect || e == PE_Frame) return;  // поля рисуют себя сами
    QProxyStyle::drawPrimitive(e, o, p, w);
}

QRect Style::subControlRect(ComplexControl c, const QStyleOptionComplex *o, SubControl s, const QWidget *w) const {
    const auto *b = qstyleoption_cast<const QStyleOptionSlider *>(o);
    if (c != CC_ScrollBar || !b) return QProxyStyle::subControlRect(c, o, s, w);
    // Без кнопок со стрелками
    const bool v = b->orientation == Qt::Vertical;
    const int len = v ? b->rect.height() : b->rect.width();
    const int range = b->maximum - b->minimum;
    const int knob = range > 0 ? qBound(qMin(30, len), int(qint64(len) * b->pageStep / (qint64(range) + b->pageStep)), len) : len;
    const int at = sliderPositionFromValue(b->minimum, b->maximum, b->sliderPosition, len - knob, b->upsideDown);
    auto r = [&](int from, int size) { return v ? QRect(0, from, b->rect.width(), size) : QRect(from, 0, size, b->rect.height()); };
    switch (s) {
    case SC_ScrollBarGroove: return r(0, len);
    case SC_ScrollBarSlider: return r(at, knob);
    case SC_ScrollBarSubPage: return r(0, at);
    case SC_ScrollBarAddPage: return r(at + knob, len - at - knob);
    default: return {};
    }
}

void Style::drawComplexControl(ComplexControl c, const QStyleOptionComplex *o, QPainter *p, const QWidget *w) const {
    const auto *b = qstyleoption_cast<const QStyleOptionSlider *>(o);
    if (c != CC_ScrollBar || !b) return QProxyStyle::drawComplexControl(c, o, p, w);
    if (b->maximum <= b->minimum) return;
    // Полоса 6 точек, под мышью 8 и светлее
    const bool on = o->state & State_MouseOver || (o->activeSubControls & SC_ScrollBarSlider && o->state & State_Sunken);
    const qreal size = on ? 8 : 6;
    QRectF r = subControlRect(c, o, SC_ScrollBarSlider, w);
    r = b->orientation == Qt::Vertical ? QRectF(r.center().x() - size / 2, r.y(), size, r.height())
                                       : QRectF(r.x(), r.center().y() - size / 2, r.width(), size);
    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    round(*p, r, size / 2, on ? QColor(0x7a, 0x7a, 0x7a) : QColor(kOff));
    p->restore();
}

void apply() {
    loadFonts();
    QApplication::setStyle(new Style);
    QPalette pal;
    pal.setColor(QPalette::Window, QColor(kPanel));
    pal.setColor(QPalette::Base, QColor(kTop));
    pal.setColor(QPalette::WindowText, QColor(kText));
    pal.setColor(QPalette::Text, QColor(kText));
    pal.setColor(QPalette::ButtonText, QColor(kText));
    pal.setColor(QPalette::PlaceholderText, QColor(0x8e, 0x8e, 0x8e));
    pal.setColor(QPalette::Highlight, QColor(kBlue));
    pal.setColor(QPalette::HighlightedText, QColor(kWhite));
    QApplication::setPalette(pal);
    QApplication::setFont(inter());
}

}  // namespace theme

#include <QFontMetricsF>
#include <cmath>

namespace theme {

qreal fontScale(const QFont &f) {
    const qreal px = f.pointSizeF() * 96 / 72;
    return px / qMax(1, qRound(px));
}

qreal textWidth(const QString &s, const QFont &f) { return QFontMetricsF(f).horizontalAdvance(s) * fontScale(f); }

void text(QPainter &p, const QRectF &r, Qt::Alignment align, const QString &str, const QFont &f, const QColor &c, bool elide) {
    const QFontMetricsF m(f);
    const qreal k = fontScale(f);
    const QString s = elide ? m.elidedText(str, Qt::ElideRight, (r.width() + .5) / k) : str;
    const qreal w = m.horizontalAdvance(s) * k, dpr = p.device()->devicePixelRatioF();
    qreal x = r.x();
    if (align & Qt::AlignRight) x = r.right() - w;
    if (align & Qt::AlignHCenter) x = r.x() + (r.width() - w) / 2;
    const qreal a = m.ascent() * k, h = a + m.descent() * k;
    qreal y = r.y() + (r.height() - h) / 2 + a;
    if (align & Qt::AlignTop) y = r.y() + a;
    p.setFont(f);
    p.setPen(c);
    const qreal o = p.opacity();
    p.setOpacity(o * kGrayText);
    const QPointF at(x, std::round(y * dpr) / dpr);
    if (k == 1) p.drawText(at, s);
    else {
        const QTransform was = p.transform();
        p.translate(at);
        p.scale(k, k);
        p.drawText(QPointF(), s);
        p.setTransform(was);
    }
    p.setOpacity(o);
}

}  // namespace theme
