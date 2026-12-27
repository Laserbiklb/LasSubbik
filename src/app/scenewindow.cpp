#include "scenewindow.h"
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainterPath>
#include <cmath>

using namespace theme;

namespace {
constexpr int kWideWindow = 356, kPad = 20, kStripHigh = 54;
QString clock_(std::int64_t t) { const auto s = t / core::kFlicks; return QStringLiteral("%1:%2").arg(s / 60, 2, 10, QLatin1Char('0')).arg(s % 60, 2, 10, QLatin1Char('0')); }
}  // namespace

SceneStrip::SceneStrip(QWidget *parent) : QWidget(parent) { setAccessibleName(tx("scene.part")); setMouseTracking(true); setFixedHeight(kStripHigh); }
SceneStrip::Part SceneStrip::at(double x) const {
    const double a = m_from * width(), b = m_to * width();
    if (std::abs(x - a) <= 7 && std::abs(x - a) <= std::abs(x - b)) return Left;
    if (std::abs(x - b) <= 7) return Right;
    return x > a && x < b ? Whole : None;
}
void SceneStrip::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = rect();
    QPainterPath clip;
    clip.addRoundedRect(r, 6, 6);
    p.setClipPath(clip);
    p.fillRect(r, QColor(0x26, 0x2d, 0x2a));
    if (!m_peaks.empty()) {
        QPainterPath wave;
        const double mid = r.height() / 2;
        const auto x = [&](std::size_t i) { return double(i) / double(std::max<std::size_t>(1, m_peaks.size() - 1)) * r.width(); };
        wave.moveTo(0, mid);
        for (std::size_t i = 0; i < m_peaks.size(); ++i) wave.lineTo(x(i), mid - std::max(.5, double(m_peaks[i]) * (mid - 4)));
        for (std::size_t i = m_peaks.size(); i-- > 0;) wave.lineTo(x(i), mid + std::max(.5, double(m_peaks[i]) * (mid - 4)));
        p.fillPath(wave, QColor(0x7d, 0x9c, 0x8e));
    }
    const double a = m_from * r.width(), b = m_to * r.width();
    p.fillRect(QRectF(0, 0, a, r.height()), QColor(20, 20, 20, 158));
    p.fillRect(QRectF(b, 0, r.width() - b, r.height()), QColor(20, 20, 20, 158));
    // Рамка: по бокам толще — за них тянут
    QPainterPath frame;
    frame.setFillRule(Qt::OddEvenFill);
    frame.addRoundedRect(QRectF(a, 0, b - a, r.height()), 5, 5);
    if (b - a > 10) frame.addRoundedRect(QRectF(a + 5, 2, b - a - 10, r.height() - 4), 2, 2);
    p.fillPath(frame, QColor(kAccent));
}
void SceneStrip::mousePressEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton) return;
    m_part = at(e->position().x());
    m_grab = e->position().x() / width();
    m_wasFrom = m_from;
    m_wasTo = m_to;
    // Мимо отрезка — он переезжает сюда
    if (m_part == None) {
        const double wide = m_to - m_from, a = std::clamp(m_grab - wide / 2, 0., 1 - wide);
        m_part = Whole;
        m_wasFrom = m_from = a;
        m_wasTo = m_to = a + wide;
        update();
        if (onSpan) onSpan(m_from, m_to, false);
    }
}
void SceneStrip::mouseMoveEvent(QMouseEvent *e) {
    if (m_part == None) { const Part p = at(e->position().x()); setCursor(p == Left || p == Right ? Qt::SizeHorCursor : p == Whole ? Qt::OpenHandCursor : Qt::ArrowCursor); return; }
    const double by = e->position().x() / width() - m_grab;
    if (m_part == Left) m_from = std::clamp(m_wasFrom + by, 0., m_to - m_least);
    else if (m_part == Right) m_to = std::clamp(m_wasTo + by, m_from + m_least, 1.);
    else { const double wide = m_wasTo - m_wasFrom; m_from = std::clamp(m_wasFrom + by, 0., 1 - wide); m_to = m_from + wide; }
    update();
    if (onSpan) onSpan(m_from, m_to, false);
}
void SceneStrip::mouseReleaseEvent(QMouseEvent *) { if (std::exchange(m_part, None) != None && onSpan) onSpan(m_from, m_to, true); }

// ---------------------------------------------------------------- окно

SceneWindow::SceneWindow(QWidget *owner, const QString &what) : Dialog(owner, tx("scene.title"), kWideWindow) {
    setAttribute(Qt::WA_DeleteOnClose);
    m_what = new Label(what, 13, 400, kGray, this);
    m_what->setElide(true);
    m_about = new Label(tx("scene.about"), 12.5, 400, kGray, this);
    m_about->setWrap(1.45);
    m_strip = new SceneStrip(this);
    m_strip->onSpan = [this](double a, double b, bool done) {
        const double all = double(m_viewTo - m_viewFrom);
        m_from = m_viewFrom + std::int64_t(a * all);
        m_to = m_viewFrom + std::int64_t(b * all);
        showRange();
        if (done && onSpan) onSpan();
    };
    m_range = new Label({}, 12, 400, kGray, this);
    m_range->setElide(true);
    m_here = new Button(Button::Link, tx("scene.here"), {}, this);
    m_here->setPadding(0, 0);
    m_here->setFontSize(12, 400);
    m_here->setToolTip(tx("scene.here.tip"));
    connect(m_here, &QAbstractButton::clicked, this, [this] { if (onHere) onHere(); });
    m_result = new Label({}, 13, 400, kText, this);
    m_result->setWrap(1.45);
    m_needText = new Label(tx("scene.need"), 12, 400, kGray, this);
    m_needText->setWrap(1.4);
    m_need = new Button(Button::Link, {}, {}, this);
    m_need->setPadding(0, 0);
    m_need->setFontSize(12, 400);
    connect(m_need, &QAbstractButton::clicked, this, [this] { if (onNeed) onNeed(); });
    m_needText->hide();
    m_need->hide();
    m_play = new Button(Button::Tool, {}, QStringLiteral("play"), this);
    m_play->setAccessibleName(tx("scene.listen"));
    m_play->setFill(QColor(0x3d, 0x3d, 0x3d));
    m_play->setIconSize(13);
    connect(m_play, &QAbstractButton::clicked, this, [this] { if (onPlay) onPlay(); });
    m_which = new Segmented(tx("scene.which"), {tx("scene.before"), tx("scene.after")}, 1, this);
    m_which->onChange = [this](int) { if (onHow) onHow(); };
    m_how = new ComboBox(tx("scene.how"), {tx("scene.only"), tx("scene.film")}, 1, this);
    m_how->onChange = [this](int) { if (onHow) onHow(); };
    m_apply = new Button(Button::Primary, tx("scene.apply"), {}, this);
    m_apply->setFontSize(13, 600);
    connect(m_apply, &QAbstractButton::clicked, this, [this] { if (onApply) onApply(); });
    setResult(Say::Working, tx("scene.listening"));
}

void SceneWindow::setSource(const QString &name, std::int64_t from, std::int64_t to) { m_name = name; m_viewFrom = from; m_viewTo = std::max(from + 1, to); }
void SceneWindow::setSpan(std::int64_t from, std::int64_t to) {
    m_from = from;
    m_to = to;
    const double all = double(m_viewTo - m_viewFrom);
    m_strip->setSpan(double(from - m_viewFrom) / all, double(to - m_viewFrom) / all, std::min(1., double(core::kSceneLeast) / all));
    showRange();
}
void SceneWindow::showRange() { m_range->setText(QStringLiteral("%1, %2 \u2013 %3").arg(m_name, clock_(m_from), clock_(m_to))); }
void SceneWindow::setResult(Say s, const QString &text, bool loud) {
    m_loud = loud;
    m_about->setText(tx(loud ? "scene.loud" : "scene.about"));
    m_about->setColor(loud ? 0xffffd98a : kGray);
    m_result->setText(text);
    m_result->setColor(s == Say::Working ? kGray : kText);
    m_apply->setEnabled(s == Say::Done);
    m_play->setEnabled(s == Say::Done);
    m_which->setEnabled(s == Say::Done);
    arrange();
}
void SceneWindow::setNeed(bool on, const QString &size) {
    m_need->setText(tx("scene.download").arg(size));
    m_need->setVisible(on);
    m_needText->setVisible(on);
    arrange();
}
void SceneWindow::setPlaying(bool on) { m_play->setIconName(on ? QStringLiteral("pause") : QStringLiteral("play")); m_play->setAccessibleName(tx(on ? "scene.stop" : "scene.listen")); }

void SceneWindow::arrange() {
    const QRect b = body();
    const int x = b.left() + kPad, w = b.width() - 2 * kPad, head = int(textWidth(windowTitle(), inter(15, 600))) + 10;
    m_what->setGeometry(x + head, b.top() + 1, qMax(0, w - head - 28), kHeader);
    int y = b.top() + kHeader;
    if (m_loud) {
        const int h = m_about->heightForWidth(w - 24);
        m_warn = {x, y, w, h + 16};
        m_about->setGeometry(x + 12, y + 8, w - 24, h);
        y += h + 16 + 10;
    } else {
        m_warn = {};
        const int h = m_about->heightForWidth(w);
        m_about->setGeometry(x, y, w, h);
        y += h + 10;
    }
    m_strip->setGeometry(x, y, w, kStripHigh);
    y += kStripHigh + 5;
    const int here = m_here->sizeHint().width();
    m_here->setGeometry(x + w - here, y, here, 18);
    m_range->setGeometry(x, y, w - here - 10, 18);
    y += 18 + 10;
    const int line = m_result->heightForWidth(w - 24);
    m_box = {x, y, w, line + 16};
    m_result->setGeometry(x + 12, y + 8, w - 24, line);
    y += line + 16;
    if (m_need->isVisibleTo(this)) {
        y += 8;
        const int h = m_needText->heightForWidth(w);
        m_needText->setGeometry(x, y, w, h);
        y += h + 2;
        m_need->setGeometry(x, y, m_need->sizeHint().width(), 20);
        y += 20;
    }
    m_rule = y + 10;
    y = m_rule + 1 + 8;
    m_play->setGeometry(x, y, 28, 28);
    m_which->setGeometry(x + 36, y, m_which->sizeHint().width(), 28);
    m_how->setGeometry(x + w - 122, y, 122, 28);
    y += 28 + 12;
    const int a = m_apply->sizeHint().width();
    m_apply->setGeometry(x + w - a, y, a, 28);
    setBodyHeight(y + 28 + 16 - b.top());
    update();
}
void SceneWindow::openAt_(const QPoint &panel) {
    const QSize o = parentWidget()->size(), b = body().size();
    openAt({qBound(0, panel.x() - 6 - b.width(), qMax(0, o.width() - b.width())), qBound(0, panel.y(), qMax(0, o.height() - b.height()))}, false, false);
}

void SceneWindow::paintEvent(QPaintEvent *e) {
    Dialog::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (!m_warn.isEmpty()) round(p, m_warn, 6, QColor(0x40, 0x35, 0x1f));
    round(p, m_box, 6, QColor(0x33, 0x33, 0x33));
    p.fillRect(QRect(body().left() + kPad, m_rule, body().width() - 2 * kPad, 1), QColor(0x44, 0x44, 0x44));
}
void SceneWindow::keyPressEvent(QKeyEvent *e) {
    const bool ctrl = e->modifiers() == Qt::ControlModifier;
    if (e->key() == Qt::Key_Space && !e->modifiers()) { if (m_play->isEnabled()) m_play->click(); return; }
    const char *c = ctrl && e->key() == Qt::Key_Z ? "undo" : ctrl && e->key() == Qt::Key_Y ? "redo" : ctrl && e->key() == Qt::Key_S ? "save" : nullptr;
    if (c && onCommand) return onCommand(c);
    Dialog::keyPressEvent(e);
}
void SceneWindow::closeEvent(QCloseEvent *e) { if (onClosed) onClosed(); Dialog::closeEvent(e); }
