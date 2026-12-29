#include "voicewindow.h"
#include "placepopup.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QKeyEvent>
#include <cmath>

using namespace theme;

namespace {
constexpr int kWideWindow = 356, kLineH = 34;
const QString kSets = QStringLiteral("voiceSets");
QJsonObject toJson(const core::VoiceTune &t) { return {{"pitch", t.pitch}, {"keep", t.keep}, {"sway", t.sway}, {"with", t.with}, {"flat", t.flat}, {"lag", t.lag}}; }
core::VoiceTune fromJson(const QJsonObject &o) {
    core::VoiceUse v;
    v.tune = {o["pitch"].toDouble(), o["keep"].toBool(true), o["sway"].toInt(), o["with"].toInt(), o["flat"].toInt(), o["lag"].toInt()};
    core::tidy(v);
    return v.tune;
}
bool alike(const core::VoiceTune &a, const core::VoiceTune &b) { return std::abs(a.pitch - b.pitch) < 1e-6 && a.keep == b.keep && a.sway == b.sway && a.with == b.with && a.flat == b.flat && a.lag == b.lag; }
}  // namespace

VoiceWindow::VoiceWindow(QWidget *owner, const core::VoiceUse &v, const QString &place, Links l) : Dialog(owner, tx("voice.title"), kWideWindow), m_v(v), m_l(std::move(l)) {
    setAttribute(Qt::WA_DeleteOnClose);
    m_place = new Label(place, 13, 400, kGray, this);
    m_place->setElide(true);
    m_about = new Label(tx("voice.about"), 13, 400, kGray, this);
    m_about->setWrap(1.45);
    m_set = new ComboBox(tx("fx.set"), {}, 0, this);
    m_more = new Button(Button::Tool, {}, QStringLiteral("more"), this);
    m_more->setAccessibleName(tx("fx.sets"));
    m_onText = new Label(tx("voice.on"), 13, 400, kGray, this);
    m_on = new Switch(tx("voice.on"), this);
    connect(m_on, &QAbstractButton::clicked, this, [this](bool on) { m_v.on = on; fill(); if (m_l.edit) m_l.edit(m_v); });
    connect(m_more, &QAbstractButton::clicked, this, [this] {
        auto *m = new Menu(m_more);
        m->setAttribute(Qt::WA_DeleteOnClose);
        for (const MenuItem &i : setsMenu()) m->add(i);
        m->popupAt(m_more->mapToGlobal(QPoint(0, m_more->height() + 4)), m_more->mapToGlobal(QPoint(0, -4)).y());
    });
    m_set->onChange = [this](int i) {
        const int own = core::kWhose - 2;                      // без «Как у дорожки» и «Своего»
        if (i < own) { m_v = {core::Whose(i + 2), m_v.strength, m_v.on, false, {}}; }
        else {
            const QString name = names().value(i);
            m_v = {core::Whose::Own, m_v.strength, m_v.on, true, fromJson(m_l.settings.value(kSets).toObject()[name].toObject())};
        }
        fill();
        if (m_l.edit) m_l.edit(m_v);
    };
    addLine("voice.pitch", "unit.none", -12, 12, .1, 1, [](const core::VoiceTune &t) { return t.pitch; }, [](core::VoiceTune &t, double x) { t.pitch = x; });
    m_keepText = new Label(tx("voice.keep"), 13, 400, kGray, this);
    m_keep = new Switch(tx("voice.keep"), this);
    m_keep->setToolTip(tx("voice.keep.tip"));
    connect(m_keep, &QAbstractButton::clicked, this, [this](bool on) { change([on](core::VoiceTune &t) { t.keep = on; }, true); });
    addLine("voice.sway", "unit.percent", 0, 100, 5, 0, [](const core::VoiceTune &t) { return double(t.sway); }, [](core::VoiceTune &t, double x) { t.sway = qRound(x); });
    addLine("voice.with", "unit.percent", 0, 100, 5, 0, [](const core::VoiceTune &t) { return double(t.with); }, [](core::VoiceTune &t, double x) { t.with = qRound(x); });
    addLine("voice.flat", "unit.percent", 0, 100, 5, 0, [](const core::VoiceTune &t) { return double(t.flat); }, [](core::VoiceTune &t, double x) { t.flat = qRound(x); });
    addLine("voice.lag", "unit.ms", 0, 40, 1, 0, [](const core::VoiceTune &t) { return double(t.lag); }, [](core::VoiceTune &t, double x) { t.lag = qRound(x); });
    fill();
    arrange();
}

void VoiceWindow::addLine(const char *name, const char *unit, double min, double max, double step, int decimals, std::function<double(const core::VoiceTune &)> read, std::function<void(core::VoiceTune &, double)> write) {
    const QString words = tx(name);
    Line l{new Label(words, 13, 400, kGray, this), new Slider(words, 0, 1000, this), new NumberField(words, 0, min, max, decimals, this), std::move(read), min, max};
    if (qstrcmp(unit, "unit.none")) l.field->setUnit(tx(unit));
    l.field->setStep(step);
    l.slider->setSingleStep(qBound(1, int(std::ceil(1000 * step / (max - min) + .5)), 100));
    const double k = std::pow(10., decimals);
    connect(l.slider, &QSlider::valueChanged, this, [this, s = l.slider, min, max, k, write](int at) { change([&](core::VoiceTune &t) { write(t, std::round((min + (max - min) * at / 1000.) * k) / k); }, !s->isSliderDown()); });
    connect(l.slider, &QSlider::sliderReleased, this, [this] { if (m_l.edit) m_l.edit(m_v); });
    l.field->onChange = [this, write](double x) { change([&](core::VoiceTune &t) { write(t, x); }, true); };
    m_lines << l;
}

NumberField *VoiceWindow::field(const QString &name) const { for (const Line &l : m_lines) if (l.field->accessibleName() == name) return l.field; return nullptr; }

void VoiceWindow::change(const std::function<void(core::VoiceTune &)> &f, bool done) {
    core::VoiceTune t = tune();
    f(t);
    // Вернули числа набора — это снова он
    m_v.changed = !alike(t, core::voiceSet(m_v.kind));
    m_v.tune = m_v.changed ? t : core::VoiceTune();
    if (m_v.kind == core::Whose::Auto) m_v.kind = core::Whose::Own;
    core::tidy(m_v);
    fill();
    if (done) { if (m_l.edit) m_l.edit(m_v); } else if (m_l.live) m_l.live(m_v);
}

void VoiceWindow::update(const core::VoiceUse &v) {
    if (v == m_v) return;
    m_v = v;
    fill();
}

QStringList VoiceWindow::names() const {
    QStringList l;
    for (int i = 2; i < core::kWhose; ++i) l << voiceWords(core::Whose(i));
    return l + m_l.settings.value(kSets).toObject().keys();
}
QString VoiceWindow::now() const {
    if (!m_v.changed && m_v.kind > core::Whose::Own) return voiceWords(m_v.kind);
    const QJsonObject own = m_l.settings.value(kSets).toObject();
    if (m_v.kind <= core::Whose::Own) for (const QString &n : own.keys()) if (alike(fromJson(own[n].toObject()), tune())) return n;
    return {};
}

void VoiceWindow::fill() {
    const core::VoiceTune t = tune();
    for (const Line &l : m_lines) {
        const double v = l.read(t);
        if (!l.slider->isSliderDown()) { const QSignalBlocker quiet(l.slider); l.slider->setValue(qRound((v - l.min) / (l.max - l.min) * 1000)); }
        l.field->setQuiet(v);
    }
    m_keep->setChecked(t.keep);
    m_on->setChecked(m_v.on);
    const QStringList all = names();
    const QString name = now();
    m_set->setItems(all, int(all.indexOf(name)));
    m_set->setShown(name.isEmpty() ? m_v.kind > core::Whose::Own ? tx("voice.changed").arg(voiceWords(m_v.kind)) : m_v.changed ? tx("fxset.own") : voiceWords(core::Whose::Own) : QString(), int(all.indexOf(name)), false);
    QWidget::update();
}

void VoiceWindow::arrange() {
    const QRect b = body();
    const int x = b.left() + 20, w = b.width() - 40, head = int(textWidth(windowTitle(), inter(15, 600))) + 10;
    m_place->setGeometry(x + head, b.top() + 1, qMax(0, w - head - 28), kHeader);
    int y = b.top() + kHeader + 4;
    m_about->setGeometry(x, y, w, m_about->heightForWidth(w));
    y += m_about->height() + 12;
    m_set->setGeometry(x, y, 150, 28);
    m_more->setGeometry(x + 158, y, 28, 28);
    m_on->setGeometry(x + w - 26, y + 6, 26, 16);
    const int t = m_onText->sizeHint().width();
    m_onText->setGeometry(x + w - 26 - 8 - t, y, t, 28);
    y += 28 + 12;
    for (int i = 0; i < m_lines.size(); ++i) {
        const Line &l = m_lines[i];
        l.name->setGeometry(x, y, 142, 28);
        l.slider->setGeometry(x + 152, y, w - 152 - 80, 28);
        l.field->setGeometry(x + w - 70, y, 70, 28);
        y += kLineH;
        if (i) continue;
        m_keepText->setGeometry(x, y, 142, 28);
        m_keep->setGeometry(x + 152, y + 6, 26, 16);
        y += kLineH;
    }
    setBodyHeight(y - 6 + 18 - b.top());
}

QList<MenuItem> VoiceWindow::setsMenu() {
    MenuItem a, b;
    a.text = tx("fx.set.save");
    a.run = [this] {
        m_name = new NameDialog(this, tx("fx.set.save.title"), tx("fx.set.name"));
        m_name->onName = [this](const QString &n) {
            const auto put = [this, n] { QJsonObject all = m_l.settings.value(kSets).toObject(); all[n] = toJson(tune()); m_l.settings.set(kSets, all); fill(); };
            for (int i = 0; i < core::kWhose; ++i) if (voiceWords(core::Whose(i)) == n) { if (m_l.say) m_l.say(tx("fx.set.usual").arg(n), tx("fx.set.usual.text")); return; }
            if (!m_l.settings.value(kSets).toObject().contains(n)) return put();
            (new Question(this, tx("fx.set.there").arg(n), tx("fx.set.there.text"), {{tx("cancel"), {}}, {tx("fx.set.replace"), [put](bool) { put(); }}}))->ask();
        };
        m_name->ask();
    };
    const QString name = now();
    b.text = tx("fx.set.drop");
    b.enabled = m_l.settings.value(kSets).toObject().contains(name) && m_v.kind <= core::Whose::Own;
    if (!b.enabled) b.hint = tx("fx.set.drop.hint");
    b.run = [this, name] { QJsonObject all = m_l.settings.value(kSets).toObject(); all.remove(name); m_l.settings.set(kSets, all); fill(); };
    return {a, b};
}

void VoiceWindow::open() {
    const QJsonArray at = m_l.settings.value(QStringLiteral("fxPlace")).toObject()[QStringLiteral("voice")].toArray();
    const QSize o = parentWidget()->size(), b = body().size();
    QPoint p((o.width() - b.width()) / 2, qBound(0, qRound(o.height() * .16), qMax(0, o.height() - b.height())));
    if (at.size() == 2) p = {qBound(0, at[0].toInt(), qMax(0, o.width() - b.width())), qBound(0, at[1].toInt(), qMax(0, o.height() - 60))};
    openAt(p, false, false);
}
void VoiceWindow::closeEvent(QCloseEvent *e) {
    const QPoint p = parentWidget()->mapFromGlobal(mapToGlobal(body().topLeft()));
    QJsonObject all = m_l.settings.value(QStringLiteral("fxPlace")).toObject();
    all[QStringLiteral("voice")] = QJsonArray{p.x(), p.y()};
    m_l.settings.set(QStringLiteral("fxPlace"), all);
    Dialog::closeEvent(e);
}
void VoiceWindow::keyPressEvent(QKeyEvent *e) {
    const bool ctrl = e->modifiers() == Qt::ControlModifier;
    const char *c = e->key() == Qt::Key_Space && !e->modifiers() ? "play" : ctrl && e->key() == Qt::Key_Z ? "undo" : ctrl && e->key() == Qt::Key_Y ? "redo" : ctrl && e->key() == Qt::Key_S ? "save" : nullptr;
    if (c && m_l.command) return m_l.command(c);
    Dialog::keyPressEvent(e);
}
