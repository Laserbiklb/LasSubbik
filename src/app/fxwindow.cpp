#include "fxwindow.h"
#include "popup.h"
#include "units.h"
#include <QCloseEvent>
#include <QJsonArray>
#include <QJsonObject>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainterPath>
#include <cmath>
#include <windows.h>

using namespace theme;

namespace {
constexpr int kLineH = 34;
QColor back() { return QColor(0x15, 0x15, 0x15); }
QString keyOf(core::SoundFx t) { return QString::fromLatin1(core::soundFxKind(t).name); }
Button *plain(const QString &t, QWidget *p) { auto *b = new Button(Button::Normal, t, {}, p); b->setFill(QColor(0x3d, 0x3d, 0x3d)); b->setPadding(11, 11); return b; }
const char *about(core::SoundFx t) { static const char *const all[] = {"fx.about.equalizer", "fx.about.compressor", "fx.about.denoise", "fx.about.deess", "fx.about.gain", "fx.about.limiter", "fx.about.balance", "fx.about.plugin"}; return all[int(t)]; }
const char *fxName(core::SoundFx t) { static const char *const all[] = {"fx.equalizer", "fx.compressor", "fx.denoise", "fx.deess", "fx.gain", "fx.limiter", "fx.balance", "fx.plugin"}; return all[int(t)]; }
int wideOf(core::SoundFx t) { return t == core::SoundFx::Equalizer || t == core::SoundFx::Compressor ? 620 : t == core::SoundFx::Denoise ? 480 : t == core::SoundFx::Plugin ? 520 : 420; }
}  // namespace

// ---------------------------------------------------------------- наборы

namespace fxsets {
// У плагина набор — его собственные данные, отдельно для каждого плагина
static QString plugKey(const core::SoundEffect &e) { return QStringLiteral("vst3:") + QString::fromStdString(e.plugin ? e.plugin->cid : std::string()); }
static QString keyFor(const core::SoundEffect &e) { return e.type == core::SoundFx::Plugin ? plugKey(e) : keyOf(e.type); }
QStringList names(const Settings &s, const core::SoundEffect &e) { return s.value(QStringLiteral("soundSets")).toObject()[keyFor(e)].toObject().keys(); }
QStringList names(const Settings &s, core::SoundFx t) { return s.value(QStringLiteral("soundSets")).toObject()[keyOf(t)].toObject().keys(); }
bool use(const Settings &s, core::SoundEffect &e, const QString &name) {
    const QJsonValue v = s.value(QStringLiteral("soundSets")).toObject()[keyFor(e)].toObject()[name];
    if (!v.isObject()) return false;
    if (e.plugin) {
        auto n = std::make_shared<core::PluginUse>(*e.plugin);
        n->state = QByteArray::fromBase64(v["state"].toString().toLatin1()).toStdString();
        n->view = QByteArray::fromBase64(v["view"].toString().toLatin1()).toStdString();
        e.plugin = n;
        return true;
    }
    const auto &k = core::soundFxKind(e.type).settings;
    for (std::size_t i = 0; i < k.size(); ++i) core::setSound(e, int(i), v[QLatin1String(k[i].name)].toDouble(k[i].usual));
    return true;
}
void save(Settings &s, const core::SoundEffect &e, const QString &name) {
    QJsonObject all = s.value(QStringLiteral("soundSets")).toObject(), mine = all[keyFor(e)].toObject(), v;
    if (e.plugin) { v["state"] = QString::fromLatin1(QByteArray::fromStdString(e.plugin->state).toBase64()); v["view"] = QString::fromLatin1(QByteArray::fromStdString(e.plugin->view).toBase64()); }
    const auto &k = core::soundFxKind(e.type).settings;
    for (std::size_t i = 0; i < k.size(); ++i) v[QLatin1String(k[i].name)] = e.v[i];
    mine[name] = v;
    all[keyFor(e)] = mine;
    s.set(QStringLiteral("soundSets"), all);
}
void drop(Settings &s, const core::SoundEffect &e, const QString &name) {
    QJsonObject all = s.value(QStringLiteral("soundSets")).toObject(), mine = all[keyFor(e)].toObject();
    mine.remove(name);
    all[keyFor(e)] = mine;
    s.set(QStringLiteral("soundSets"), all);
}
QStringList usual(core::SoundFx t) {
    QStringList l;
    if (t == core::SoundFx::Plugin) return {tx("fxset.usual")};
    const char *const words[] = {"fxset.usual", "fxset.voice", t == core::SoundFx::Equalizer ? "fxset.room" : "fxset.quiet"};
    for (int i = 0; i < 3; ++i) { core::SoundEffect e = core::usualSound(t); if (core::useSet(e, core::SoundSet(i))) l << tx(words[i]); }
    return l;
}
bool useUsual(core::SoundEffect &e, const QString &name) {
    if (e.plugin) {
        if (name != tx("fxset.usual")) return false;
        auto n = std::make_shared<core::PluginUse>(*e.plugin);
        n->state.clear();
        n->view.clear();
        e.plugin = n;
        return true;
    }
    const char *const words[] = {"fxset.usual", "fxset.voice", e.type == core::SoundFx::Equalizer ? "fxset.room" : "fxset.quiet"};
    for (int i = 0; i < 3; ++i) if (name == tx(words[i])) return core::useSet(e, core::SoundSet(i));
    return false;
}
QString nameOf(const Settings &s, const core::SoundEffect &e) {
    const auto same = [&](core::SoundEffect n) { if (e.plugin) return n.plugin->state == e.plugin->state; const auto &k = core::soundFxKind(e.type).settings; for (std::size_t i = 0; i < k.size(); ++i) if (std::abs(n.v[i] - e.v[i]) > 1e-9) return false; return true; };
    for (const QString &n : usual(e.type)) { core::SoundEffect x = e; if (useUsual(x, n) && same(x)) return n; }
    for (const QString &n : names(s, e)) { core::SoundEffect x = e; if (use(s, x, n) && same(x)) return n; }
    return {};
}
}  // namespace fxsets

NameDialog::NameDialog(QWidget *owner, const QString &title, const QString &field) : Dialog(owner, title, 360) {
    const QRect b = body();
    m_field = new TextField(field, this);
    m_field->setMaxLength(60);
    m_field->setGeometry(b.left() + 20, b.top() + kHeader + 4, 320, 28);
    m_ok = new Button(Button::Primary, tx("menu.save"), {}, this);
    m_ok->setFontSize(13, 600);
    m_cancel = plain(tx("cancel"), this);
    const int y = b.top() + kHeader + 4 + 28 + 18, w = m_ok->sizeHint().width(), c = m_cancel->sizeHint().width();
    m_ok->setGeometry(b.right() + 1 - 20 - w, y, w, 28);
    m_cancel->setGeometry(b.right() + 1 - 20 - w - 8 - c, y, c, 28);
    setBodyHeight(y + 28 + 18 - b.top());
    m_ok->setEnabled(false);
    connect(m_field, &QLineEdit::textChanged, this, [this](const QString &t) { m_ok->setEnabled(!t.trimmed().isEmpty()); });
    connect(m_field, &QLineEdit::returnPressed, this, [this] { m_ok->click(); });
    connect(m_cancel, &QAbstractButton::clicked, this, [this] { close(); });
    connect(m_ok, &QAbstractButton::clicked, this, [this] { const QString n = m_field->text().trimmed(); const auto run = onName; close(); if (run) run(n); });
}
void NameDialog::ask() {
    const QSize o = parentWidget()->size(), b = body().size();
    openAt({(o.width() - b.width()) / 2, qMax(0, (o.height() - b.height()) / 2)}, true, true);
    m_field->setFocus();
}

// ---------------------------------------------------------------- графики

// Эквалайзер: 20 Гц…20 кГц по логарифму, пять точек
class FxWindow::Graph : public QWidget {
public:
    explicit Graph(FxWindow &w) : QWidget(&w), m_w(w) { setMouseTracking(true); setAccessibleName(tx("fx.eq.graph")); }
    double x(double hz) const { return std::log10(hz / 20) / 3 * width(); }
    double hz(double px) const { return 20 * std::pow(10., px / qMax(1, width()) * 3); }
    double y(double db) const { return height() / 2. - db * (height() / 2. - 11) / 24; }
    double db(double py) const { return (height() / 2. - py) * 24 / (height() / 2. - 11); }
    static int hzOf(int band) { using namespace core::fx; static const int s[] = {CutHz, LowHz, Mid1Hz, Mid2Hz, HighHz}; return s[band]; }
    static int dbOf(int band) { using namespace core::fx; static const int s[] = {-1, LowDb, Mid1Db, Mid2Db, HighDb}; return s[band]; }
    static bool active(const core::SoundEffect &e, int band) { return band ? e.v[std::size_t(dbOf(band))] != 0 : e.v[core::fx::CutOn] >= .5; }
    QPointF point(int band) const { const auto &e = m_w.m_e; return {x(e.v[std::size_t(hzOf(band))]), y(band ? e.v[std::size_t(dbOf(band))] : active(e, 0) ? -3 : 0)}; }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QPainterPath shape;
        shape.addRoundedRect(rect(), 8, 8);
        p.fillPath(shape, back());
        p.setClipPath(shape);
        for (const double f : {50., 100., 200., 500., 1000., 2000., 5000., 10000.}) p.fillRect(QRectF(std::round(x(f)), 0, 1, height()), QColor(0x2b, 0x2b, 0x2b));
        for (const double d : {-12., 0., 12.}) p.fillRect(QRectF(0, std::round(y(d)), width(), 1), d == 0 ? QColor(0x3d, 0x3d, 0x3d) : QColor(0x2b, 0x2b, 0x2b));
        QPainterPath line;
        for (int px = 0; px <= width(); px += 2) { const QPointF q(px, qBound(-20., y(sound::equalizerDb(m_w.m_e, hz(px))), height() + 20.)); if (px) line.lineTo(q); else line.moveTo(q); }
        QPainterPath fill = line;
        fill.lineTo(width(), y(0));
        fill.lineTo(0, y(0));
        fill.closeSubpath();
        p.fillPath(fill, QColor(0x4d, 0x94, 0xff, 33));
        p.setPen(QPen(QColor(kAccent), 2));
        p.setBrush(Qt::NoBrush);
        p.drawPath(line);
        const QColor gray(0x8b, 0x8b, 0x8b);
        for (const auto &[f, s] : {std::pair(100., QStringLiteral("100")), {1000., tx("fx.eq.khz")}, {10000., QStringLiteral("10 000")}}) theme::text(p, QRectF(x(f) + 4, height() - 20, 70, 14), Qt::AlignLeft | Qt::AlignVCenter, s, inter(11), gray);
        theme::text(p, QRectF(6, y(12) - 16, 60, 14), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("+12 ") + tx("unit.db"), inter(11), gray);
        theme::text(p, QRectF(6, y(-12) - 16, 60, 14), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("−12"), inter(11), gray);
        for (int b = 0; b < 5; ++b) {
            const QPointF c = point(b);
            const bool picked = b == m_w.m_band, on = active(m_w.m_e, b);
            p.setPen(picked ? QPen(Qt::white, 2) : on ? QPen(Qt::NoPen) : QPen(QColor(0x8b, 0x8b, 0x8b), 1.5));
            p.setBrush(picked ? QColor(kAccent) : on ? QColor(kWhite) : back());
            p.drawEllipse(c, picked ? 8 : 6, picked ? 8 : 6);
        }
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() != Qt::LeftButton) return;
        m_hold = near_(e->position());
        if (m_hold < 0) return;
        m_grip = point(m_hold) - e->position();
        m_w.m_band = m_hold;
        m_w.showBand();
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (m_hold < 0) return setCursor(near_(e->position()) >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
        const QPointF q = e->position() + m_grip;
        m_moved = true;
        // Срез низа тянется только вбок и от этого включается
        if (m_hold) core::setSound(m_w.m_e, dbOf(m_hold), std::round(qBound(-24., db(q.y()), 24.) * 10) / 10);
        else core::setSound(m_w.m_e, core::fx::CutOn, 1);
        m_w.set(hzOf(m_hold), std::round(hz(qBound(0., q.x(), double(width())))), false);
    }
    void mouseReleaseEvent(QMouseEvent *) override { m_hold = -1; if (std::exchange(m_moved, false)) m_w.done(); }
    void mouseDoubleClickEvent(QMouseEvent *e) override {
        const int b = near_(e->position());
        if (b < 0) return;
        const auto &k = core::soundFxKind(core::SoundFx::Equalizer).settings;
        core::setSound(m_w.m_e, b ? dbOf(b) : int(core::fx::CutOn), 0);
        m_w.set(hzOf(b), k[std::size_t(hzOf(b))].usual, true);
    }

private:
    int near_(const QPointF &p) const {
        int best = -1;
        double far_ = 12;
        for (int b = 0; b < 5; ++b) if (const QPointF d = point(b) - p; std::hypot(d.x(), d.y()) < far_) { far_ = std::hypot(d.x(), d.y()); best = b; }
        return best;
    }
    FxWindow &m_w;
    int m_hold = -1;
    bool m_moved = false;
    QPointF m_grip;
};

// Компрессор: что входит и что выходит, −60…0 дБ
class FxWindow::Curve : public QWidget {
public:
    explicit Curve(FxWindow &w) : QWidget(&w), m_w(w) { setAccessibleName(tx("fx.comp.graph")); }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QPainterPath shape;
        shape.addRoundedRect(rect(), 8, 8);
        p.fillPath(shape, back());
        p.setClipPath(shape);
        const double w = width(), h = height();
        p.setPen(QPen(QColor(0x3d, 0x3d, 0x3d), 1));
        p.drawLine(QPointF(0, h), QPointF(w, 0));
        QPen dash(QColor(0x3d, 0x3d, 0x3d), 1);
        dash.setDashPattern({3, 4});
        p.setPen(dash);
        const double t = (m_w.m_e.v[core::fx::Threshold] + 60) / 60 * w;
        p.drawLine(QPointF(t, 0), QPointF(t, h));
        QPainterPath line;
        for (int i = 0; i <= 60; ++i) { const double x = -60 + i, y = sound::compressedDb(m_w.m_e, x); const QPointF q((x + 60) / 60 * w, h - (y + 60) / 60 * h); if (i) line.lineTo(q); else line.moveTo(q); }
        p.setPen(QPen(QColor(kAccent), 2.2));
        p.drawPath(line);
    }

private:
    FxWindow &m_w;
};

// Шумодав: запомненный шум, 73 столбика
class FxWindow::Noise : public QWidget {
public:
    explicit Noise(FxWindow &w) : QWidget(&w), m_w(w) { setAccessibleName(tx("fx.noise.graph")); }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        round(p, rect(), 8, back());
        const auto &n = m_w.m_e.noise;
        if (!n) return;
        const int bars = width() / 6;
        for (int i = 0; i < bars; ++i) {
            // Полосы — по логарифму: внизу слышно больше
            const auto at = [&](int k) { return std::clamp(int(std::pow(double(core::kNoiseBands), double(k) / bars)), 0, core::kNoiseBands - 1); };
            double most = 0;
            for (int k = at(i); k <= qMax(at(i), at(i + 1) - 1); ++k) most = qMax(most, double(qMax((*n)[0][std::size_t(k)], (*n)[1][std::size_t(k)])));
            const double db = 20 * std::log10(qMax(most / 512, 1e-6)), h = qBound(2., (db + 100) / 100 * (height() - 4), height() - 4.);
            round(p, QRectF(i * 6, height() - 2 - h, 4, h), 1, QColor(0x6f, 0x8f, 0x83));
        }
    }

private:
    FxWindow &m_w;
};

// ---------------------------------------------------------------- окно

FxWindow::FxWindow(QWidget *owner, const core::SoundEffect &e, const QString &place, Links l) : Dialog(owner, e.plugin ? QString::fromStdString(e.plugin->name) : tx(fxName(e.type)), wideOf(e.type)), m_e(e), m_l(std::move(l)) {
    m_place = new Label(place, 13, 400, kGray, this);
    m_place->setElide(true);
    m_place->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_about = new Label(tx(about(e.type)), 13, 400, kGray, this);
    m_about->setWrap(1.45);
    m_set = new ComboBox(tx("fx.set"), {}, 0, this);
    m_set->setFill(QColor(0x3d, 0x3d, 0x3d));
    m_set->onChange = [this](int i) {
        const QString name = m_set->items().value(i);
        if (fxsets::useUsual(m_e, name) || fxsets::use(m_l.settings, m_e, name)) { done(); fill(); }
    };
    m_more = new Button(Button::Tool, {}, QStringLiteral("more"), this);
    m_more->setAccessibleName(tx("fx.sets"));
    m_more->setToolTip(tx("fx.sets"));
    connect(m_more, &QAbstractButton::clicked, this, [this] {
        auto *m = new Menu(this);
        m->setAttribute(Qt::WA_DeleteOnClose);
        m->set(setsMenu());
        m->popupAt(m_more->mapToGlobal(QPoint(0, m_more->height() + 2)));
    });
    m_onText = new Label(tx("fx.enabled"), 13, 400, kGray, this);
    m_on = new Switch(tx("fx.enabled"), this);
    connect(m_on, &QAbstractButton::clicked, this, [this](bool on) { m_e.on = on; if (!on && m_learning && m_l.learn) m_l.learn(false); if (m_l.edit) m_l.edit(m_e, true); });
    using namespace core;
    switch (e.type) {
    case SoundFx::Equalizer:
        m_graph = new Graph(*this);
        m_bands = new Segmented(tx("fx.eq.band"), {tx("fx.eq.cut"), tx("fx.eq.low"), tx("fx.eq.mid1"), tx("fx.eq.mid2"), tx("fx.eq.high")}, m_band, this);
        m_bands->onChange = [this](int i) { m_band = i; showBand(); };
        for (const int k : {fx::LowDb, fx::Mid1Db, fx::Mid2Db, fx::HighDb}) addLine("fx.loud", k, "unit.db", .5, 1);
        for (const int k : {fx::CutHz, fx::LowHz, fx::Mid1Hz, fx::Mid2Hz, fx::HighHz}) addLine("fx.hz", k, "unit.hz", 10, 0, true);
        for (const int k : {fx::Mid1Wide, fx::Mid2Wide}) addLine("fx.wide", k, "unit.octave", .1, 1);
        break;
    case SoundFx::Compressor:
        m_graph = new Curve(*this);
        m_nowText = new Label(tx("fx.comp.now"), 12.5, 400, kGray, this);
        m_now = new Label({}, 13, 400, kText, this);
        m_now->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_bar = new ProgressBar(0, this);
        addLine("fx.threshold", fx::Threshold, "unit.db", 1, 1);
        addLine("fx.ratio", fx::Ratio, "unit.ratio", .5, 1);
        addLine("fx.lift", fx::Lift, "unit.db", .5, 1);
        addLine("fx.attack", fx::Attack, "unit.ms", 1, 1);
        addLine("fx.back", fx::Release, "unit.ms", 10, 0);
        addLine("fx.knee", fx::Knee, "unit.db", .5, 1);
        m_tick.setInterval(50);
        connect(&m_tick, &QTimer::timeout, this, [this] {
            const double db = std::exchange(m_most, m_most * .6);
            m_now->setText(tx("level.db").arg((db >= .05 ? QStringLiteral("−") : QString()) + QString::number(qRound(db))));
            m_bar->setValue(qBound(0., db / 12, 1.));
        });
        m_tick.start();
        break;
    case SoundFx::Denoise:
        for (int i = 0; i < 2; ++i) m_step[i] = new Label(tx(i ? "fx.noise.hold" : "fx.noise.play"), 13, 400, kText, this);
        m_learn = plain({}, this);
        m_learn->setIconName(QStringLiteral("rec"));
        connect(m_learn, &QAbstractButton::clicked, this, [this] { if (m_l.learn) m_l.learn(!m_learning); });
        m_graph = new Noise(*this);
        m_state = new Label({}, 12.5, 400, kGray, this);
        addLine("fx.strength", fx::Strength, "unit.percent", 1, 0);
        addLine("fx.smooth", fx::Smooth, "unit.percent", 1, 0);
        m_tick.setInterval(100);                               // первый шаг отмечается сам, когда звук пошёл
        connect(&m_tick, &QTimer::timeout, this, [this] { if (const bool on = m_l.playing && m_l.playing(); on != m_wasPlaying) { m_wasPlaying = on; QWidget::update(); } });
        m_tick.start();
        break;
    case SoundFx::Deess:
        addLine("fx.hz", fx::EssHz, "unit.hz", 100, 0, true);
        addLine("fx.threshold", fx::EssThreshold, "unit.db", 1, 1);
        addLine("fx.depth", fx::EssDepth, "unit.db", .5, 1);
        break;
    case SoundFx::Gain: addLine("fx.loud", 0, "unit.db", .5, 1); break;
    case SoundFx::Balance: addLine("fx.side", 0, nullptr, 1, 0); break;
    case SoundFx::Limiter:
        addLine("fx.ceiling", fx::Ceiling, "unit.db", .5, 1);
        addLine("fx.back", fx::LimitRelease, "unit.ms", 10, 0);
        break;
    case SoundFx::Plugin:
        m_delay = new Label(tx("fx.plug.loading"), 13, 400, kGray, this);
        m_delay->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        m_about->hide();
        break;
    }
    if (m_bands) showBand(); else { fill(); arrange(); }
}

FxWindow::~FxWindow() = default;

void FxWindow::addLine(const char *name, int setting, const char *unit, double step, int decimals, bool log) {
    const auto &k = core::soundFxKind(m_e.type).settings[std::size_t(setting)];
    const QString words = tx(name);
    Line l;
    l.setting = setting;
    l.name = new Label(words, 13, 400, kGray, this);
    l.slider = new Slider(words, 0, 1000, this);
    l.field = new NumberField(words, k.usual, k.min, k.max, decimals, this);
    if (unit) l.field->setUnit(tx(unit));
    l.field->setStep(step);
    l.slider->setSingleStep(log ? 10 : qBound(1, int(std::ceil(1000 * step / (k.max - k.min) + .5)), 100));
    const auto value = [k, log, decimals](int at) { const double x = log ? k.min * std::pow(k.max / k.min, at / 1000.) : k.min + (k.max - k.min) * at / 1000., d = std::pow(10., decimals); return std::round(x * d) / d; };
    connect(l.slider, &QSlider::valueChanged, this, [this, s = l.slider, value, setting](int at) { set(setting, value(at), !s->isSliderDown()); });
    connect(l.slider, &QSlider::sliderReleased, this, [this] { done(); });
    l.field->onChange = [this, setting](double x) { set(setting, x, true); };
    l.slider->installEventFilter(this);
    l.slider->setProperty("usual", k.usual);
    l.slider->setProperty("log", log);
    m_lines << l;
}

// Двойной щелчок по ползунку — обычное значение
bool FxWindow::eventFilter(QObject *o, QEvent *e) {
    if (e->type() == QEvent::MouseButtonDblClick) for (const Line &l : m_lines) if (l.slider == o && l.slider->isEnabled()) { set(l.setting, core::soundFxKind(m_e.type).settings[std::size_t(l.setting)].usual, true); return true; }
    return Dialog::eventFilter(o, e);
}

NumberField *FxWindow::field(const QString &name) const { for (const Line &l : m_lines) if (l.show && l.field->accessibleName() == name) return l.field; return nullptr; }

void FxWindow::set(int setting, double value, bool last) {
    core::setSound(m_e, setting, value);
    fill();
    if (last) done(); else if (m_l.live) m_l.live(m_e);
}

void FxWindow::update(const core::SoundEffect &e) {
    if (e == m_e) return;
    m_e = e;
    fill();
}

void FxWindow::fill() {
    for (const Line &l : m_lines) {
        const auto &k = core::soundFxKind(m_e.type).settings[std::size_t(l.setting)];
        const double v = m_e.v[std::size_t(l.setting)], place = l.slider->property("log").toBool() ? std::log(v / k.min) / std::log(k.max / k.min) : (v - k.min) / (k.max - k.min);
        if (!l.slider->isSliderDown()) { const QSignalBlocker quiet(l.slider); l.slider->setValue(qRound(qBound(0., place, 1.) * 1000)); }
        l.field->setQuiet(v);
    }
    const QStringList all = fxsets::usual(m_e.type) + fxsets::names(m_l.settings, m_e);
    const QString now = fxsets::nameOf(m_l.settings, m_e);
    m_set->setItems(all, int(all.indexOf(now)));
    m_set->setShown(now.isEmpty() ? tx("fxset.own") : QString(), int(all.indexOf(now)), false);
    m_on->setChecked(m_e.on);
    if (m_learn) {
        m_learn->setText(tx(m_learning ? "fx.noise.stop" : m_e.noise ? "fx.noise.again" : "fx.noise.learn"));
        m_learn->setFill(m_learning ? QColor(0xc9, 0x3f, 0x43) : QColor(0x3d, 0x3d, 0x3d));
        m_state->setText(tx(m_learning ? "fx.noise.now" : m_e.noise ? "fx.noise.ready" : "fx.noise.none"));
        m_state->setColor(m_learning ? 0xfff2555a : m_e.noise ? 0xff58c08a : kGray);
        arrange();
    }
    if (m_graph) m_graph->update();
    QWidget::update();
}

void FxWindow::setDelay(double ms) { if (m_delay) m_delay->setText(ms < 0 ? tx("fx.plug.loading") : tx("fx.plug.delay").arg(qRound(ms))); }
QPoint FxWindow::under() const {
    // Окно плагина ставит чужой процесс: ему нужны настоящие точки
    RECT r{};
    GetWindowRect(HWND(winId()), &r);
    const double k = devicePixelRatioF();
    return {int(r.left + std::lround(body().left() * k)), int(r.top + std::lround((body().bottom() + 1) * k))};
}

void FxWindow::setLearning(bool on) { m_learning = on; fill(); }

void FxWindow::showBand() {
    using namespace core::fx;
    static const std::vector<int> shown[] = {{CutHz}, {LowDb, LowHz}, {Mid1Db, Mid1Hz, Mid1Wide}, {Mid2Db, Mid2Hz, Mid2Wide}, {HighDb, HighHz}};
    m_bands->setCurrentQuiet(m_band);
    for (Line &l : m_lines) l.show = std::find(shown[m_band].begin(), shown[m_band].end(), l.setting) != shown[m_band].end();
    fill();
    arrange();
}

void FxWindow::arrange() {
    if (!m_about) return;
    const QRect b = body();
    const int x = b.left() + 20, w = b.width() - 40;
    const int head = int(textWidth(windowTitle(), inter(15, 600))) + 10;
    m_place->setGeometry(x + head, b.top() + 1, qMax(0, w - head - 28), kHeader);
    int y = b.top() + kHeader + 4;
    if (!m_delay) { m_about->setGeometry(x, y, w, m_about->heightForWidth(w)); y += m_about->height() + 12; }
    m_set->setGeometry(x, y, 190, 28);
    m_more->setGeometry(x + 198, y, 28, 28);
    m_on->setGeometry(x + w - 26, y + 6, 26, 16);
    const int t = m_onText->sizeHint().width();
    m_onText->setGeometry(x + w - 26 - 8 - t, y, t, 28);
    if (m_delay) m_delay->setGeometry(x + 234, y, w - 234 - 26 - 8 - t - 26, 28);
    y += 28 + 14;
    int left = x, wide = w;
    const auto lines = [&](int from, int to) {
        for (int i = from; i < to; ++i) {
            Line &l = m_lines[i];
            for (QWidget *q : {l.name, static_cast<QWidget *>(l.slider), static_cast<QWidget *>(l.field)}) q->setVisible(l.show);
            if (!l.show) continue;
            l.name->setGeometry(left, y, 112, 28);
            l.slider->setGeometry(left + 122, y, wide - 122 - 84, 28);
            l.field->setGeometry(left + wide - 74, y, 74, 28);
            y += kLineH;
        }
    };
    if (m_e.type == core::SoundFx::Equalizer) {
        m_graph->setGeometry(x, y, w, 210);
        y += 210 + 12;
        m_bands->setGeometry(x, y, w, 28);
        y += 28 + 12;
        const int rows = 3 * kLineH, from = y;
        lines(0, int(m_lines.size()));
        y = from + rows;                                       // высота окна от выбранной точки не меняется
    } else if (m_e.type == core::SoundFx::Compressor) {
        const int top = y;
        m_graph->setGeometry(x, y, 170, 170);
        m_nowText->setGeometry(x, y + 170 + 11, 100, 18);
        m_now->setGeometry(x + 100, y + 170 + 11, 70, 18);
        m_bar->setGeometry(x, y + 170 + 11 + 18 + 7, 170, 5);
        left = x + 192;
        wide = w - 192;
        lines(0, 3);
        y += 11;
        lines(3, 6);
        y = qMax(y, top + 170 + 11 + 18 + 7 + 5 + 6);
    } else if (m_e.type == core::SoundFx::Denoise) {
        const int bw = m_learn->sizeHint().width();
        m_step[0]->setGeometry(x + 33, y, w - 33, 30);
        m_step[1]->setGeometry(x + 33, y + 36, w - 33 - bw - 8, 30);
        m_learn->setGeometry(x + w - bw, y + 37, bw, 28);
        y += 66 + 12;
        m_graph->setGeometry(x, y, w, 72);
        y += 72 + 6;
        m_state->setGeometry(x, y, w, 18);
        y += 18 + 8;
        lines(0, 2);
    } else lines(0, int(m_lines.size()));
    const int h = y - 6 + 18 - b.top();
    if (h != b.height()) setBodyHeight(h);
}

QList<MenuItem> FxWindow::setsMenu() {
    QList<MenuItem> l;
    MenuItem a, b;
    a.text = tx("fx.set.save");
    a.run = [this] {
        m_name = new NameDialog(this, tx("fx.set.save.title"), tx("fx.set.name"));
        m_name->onName = [this](const QString &n) {
            const auto put = [this, n] { fxsets::save(m_l.settings, m_e, n); fill(); };
            if (fxsets::usual(m_e.type).contains(n)) { if (m_l.say) m_l.say(tx("fx.set.usual").arg(n), tx("fx.set.usual.text")); return; }
            if (!fxsets::names(m_l.settings, m_e).contains(n)) return put();
            (new Question(this, tx("fx.set.there").arg(n), tx("fx.set.there.text"), {{tx("cancel"), {}}, {tx("fx.set.replace"), [put](bool) { put(); }}}))->ask();
        };
        m_name->ask();
    };
    const QString now = fxsets::nameOf(m_l.settings, m_e);
    b.text = tx("fx.set.drop");
    b.enabled = fxsets::names(m_l.settings, m_e).contains(now);
    if (!b.enabled) b.hint = tx("fx.set.drop.hint");
    b.run = [this, now] { fxsets::drop(m_l.settings, m_e, now); fill(); };
    return l << a << b;
}

void FxWindow::open() {
    // Место — своё у каждого вида эффекта
    const QJsonArray at = m_l.settings.value(QStringLiteral("fxPlace")).toObject()[keyOf(m_e.type)].toArray();
    const QSize o = parentWidget()->size(), b = body().size();
    QPoint p((o.width() - b.width()) / 2, qBound(0, qRound(o.height() * .16), qMax(0, o.height() - b.height())));
    if (at.size() == 2) p = {qBound(0, at[0].toInt(), qMax(0, o.width() - b.width())), qBound(0, at[1].toInt(), qMax(0, o.height() - 60))};
    openAt(p, false, false);
}

void FxWindow::closeEvent(QCloseEvent *e) {
    if (m_learning && m_l.learn) m_l.learn(false);
    const QPoint p = parentWidget()->mapFromGlobal(mapToGlobal(body().topLeft()));
    QJsonObject all = m_l.settings.value(QStringLiteral("fxPlace")).toObject();
    all[keyOf(m_e.type)] = QJsonArray{p.x(), p.y()};
    m_l.settings.set(QStringLiteral("fxPlace"), all);
    if (onClosed) onClosed();
    Dialog::closeEvent(e);
}

void FxWindow::paintEvent(QPaintEvent *e) {
    Dialog::paintEvent(e);
    if (m_e.type != core::SoundFx::Denoise || !m_step[0]) return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    for (int i = 0; i < 2; ++i) {
        const QRect s = m_step[i]->geometry();
        const QRectF r(s.left() - 33, s.top() + (s.height() - 20) / 2., 20, 20);
        const bool done = i ? bool(m_e.noise) : m_wasPlaying || m_learning || m_e.noise;
        round(p, r, 10, done ? QColor(0x2f, 0xbf, 0x71) : QColor(kButton));
        if (!done) { theme::text(p, r, Qt::AlignCenter, QString::number(i + 1), inter(12, 600), QColor(kText)); continue; }
        p.setPen(QPen(Qt::white, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPolyline(QPolygonF({QPointF(r.x() + 5.6, r.y() + 10.4), QPointF(r.x() + 8.8, r.y() + 13.4), QPointF(r.x() + 14.4, r.y() + 7)}));
    }
}

void FxWindow::keyPressEvent(QKeyEvent *e) {
    const bool ctrl = e->modifiers() == Qt::ControlModifier;
    const char *c = e->key() == Qt::Key_Space && !e->modifiers() ? "play" : ctrl && e->key() == Qt::Key_Z ? "undo" : ctrl && e->key() == Qt::Key_Y ? "redo" : ctrl && e->key() == Qt::Key_S ? "save" : nullptr;
    if (c && m_l.command) return m_l.command(c);
    Dialog::keyPressEvent(e);
}
