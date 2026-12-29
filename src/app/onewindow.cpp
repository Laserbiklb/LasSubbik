#include "onewindow.h"
#include "player.h"
#include <QCloseEvent>
#include <QKeyEvent>
#include <cmath>

using namespace theme;

QString oneName(core::SoundEdit t) {
    static const char *const all[] = {"one.amplify", "one.normalize", "one.fadein", "one.fadeout", "one.clicks", "one.clipping", "one.gate"};
    return tx(all[int(t)]);
}

OneListen::OneListen(QObject *parent) : QObject(parent) {
    m_look.setInterval(30);
    connect(&m_look, &QTimer::timeout, this, [this] { if (!playing() || m_transport->now() >= m_to) stop(); });
}
void OneListen::play(const core::Project &p, std::shared_ptr<sound::EditStore> store, std::int64_t from, std::int64_t to, double volume) {
    stop();
    m_transport = std::make_unique<sound::Transport>(Player::makeOutput());
    m_transport->mixer().edits = std::move(store);
    m_transport->setVolume(volume);
    m_transport->setProject(p);
    m_to = to;
    m_transport->play(from);
    m_look.start();
}
void OneListen::stop() {
    if (!m_transport) return;
    m_look.stop();
    m_transport->stop();
    m_transport.reset();
    if (onEnd) onEnd();
}

namespace {
const char *aboutOf(core::SoundEdit t) { static const char *const all[] = {"one.about.amplify", "one.about.normalize", "", "", "one.about.clicks", "one.about.clipping", "one.about.gate"}; return all[int(t)]; }
Button *plain(const QString &t, const QString &icon, QWidget *p) { auto *b = new Button(Button::Normal, t, icon, p); b->setFill(QColor(0x3d, 0x3d, 0x3d)); b->setPadding(11, 11); return b; }
}  // namespace

OneWindow::OneWindow(QWidget *owner, const core::EditStep &step, bool part) : Dialog(owner, oneName(step.type), 400), m_step(step), m_part(part) {
    m_about = new Label(tx(aboutOf(step.type)), 13, 400, kGray, this);
    m_about->setWrap(1.45);
    using T = core::SoundEdit;
    using namespace core::ed;
    switch (step.type) {
    case T::Amplify: addLine("fx.loud", 0, "unit.db", .5, 1); break;
    case T::Normalize: addLine("one.peak", Peak, "unit.db", .5, 1); break;
    case T::Clicks: addLine("fx.threshold", core::ed::Threshold, "", 10, 0); addLine("fx.wide", Width, "", 1, 0); break;
    case T::Clipping: addLine("fx.threshold", Part, "unit.percent", 1, 0); addLine("one.lower", Lower, "unit.db", .5, 1); break;
    case T::Gate:
        addLine("fx.threshold", Level, "unit.db", 1, 0);
        addLine("one.reduction", Reduction, "unit.db", 1, 0);
        addLine("one.opens", Attack, "unit.ms", 1, 0);
        addLine("one.holds", Hold, "unit.ms", 10, 0);
        addLine("one.closes", Release, "unit.ms", 10, 0);
        break;
    default: break;
    }
    if (step.type == T::Amplify || step.type == T::Normalize) {
        const QString words = tx(step.type == T::Amplify ? "one.over" : "one.center");
        m_switchText = new Label(words, 13, 400, kGray, this);
        m_switch = new Switch(words, this);
        m_switch->setChecked(step.type == T::Normalize && step.v[Center] >= .5);
        connect(m_switch, &QAbstractButton::clicked, this, [this](bool on) { if (m_step.type == core::SoundEdit::Normalize) m_step.v[Center] = on; changed(); });
    }
    m_listen = plain(tx("one.listen"), QStringLiteral("play"), this);
    m_listen->setIconSize(13);
    m_cancel = plain(tx("cancel"), {}, this);
    m_apply = new Button(Button::Primary, tx("one.apply"), {}, this);
    m_apply->setFontSize(13, 600);
    m_bar = new ProgressBar(0, this);
    m_bar->hide();
    connect(m_listen, &QAbstractButton::clicked, this, [this] { if (m_playing) { if (onStop) onStop(); } else if (onListen) onListen(m_step); });
    connect(m_cancel, &QAbstractButton::clicked, this, [this] { close(); });
    connect(m_apply, &QAbstractButton::clicked, this, [this] { const auto run = onApply; const core::EditStep s = m_step; close(); if (run) run(s); });
    changed();
}

void OneWindow::addLine(const char *name, int setting, const char *unit, double step, int decimals) {
    const auto &k = core::editKind(m_step.type).settings[std::size_t(setting)];
    const QString words = tx(name);
    Line l{new Label(words, 13, 400, kGray, this), new Slider(words, 0, 1000, this), new NumberField(words, m_step.v[std::size_t(setting)], k.min, k.max, decimals, this), setting};
    if (*unit) l.field->setUnit(tx(unit));
    l.field->setStep(step);
    const double d = std::pow(10., decimals);
    connect(l.slider, &QSlider::valueChanged, this, [this, k, d, setting](int at) { m_step.v[std::size_t(setting)] = std::round((k.min + (k.max - k.min) * at / 1000.) * d) / d; m_touched = true; changed(); });
    l.field->onChange = [this, setting](double x) { m_step.v[std::size_t(setting)] = x; m_touched = true; changed(); };
    m_lines << l;
}

NumberField *OneWindow::field(const QString &name) const { for (const Line &l : m_lines) if (l.field->accessibleName() == name) return l.field; return nullptr; }

void OneWindow::setLevels(const core::EditLevels &l) {
    m_levels = l;
    const bool mine = m_touched;
    const double was = m_step.v[0];
    if (m_step.type == core::SoundEdit::Amplify && !mine) m_step.v[0] = core::usualGain(l);       // тронули сами — остаётся как поставили
    if (m_step.v[0] != was) return changed();
    const auto stop = std::exchange(onStop, {});               // число прежнее — послушать не мешаем
    changed();
    onStop = stop;
}

void OneWindow::changed() {
    if (onStop) onStop();                                      // звук уже не тот
    for (const Line &l : m_lines) {
        const auto &k = core::editKind(m_step.type).settings[std::size_t(l.setting)];
        const double v = m_step.v[std::size_t(l.setting)];
        if (!l.slider->isSliderDown()) { const QSignalBlocker quiet(l.slider); l.slider->setValue(qRound((v - k.min) / (k.max - k.min) * 1000)); }
        l.field->setQuiet(v);
    }
    QString words = tx(aboutOf(m_step.type));
    bool can = true;
    if (m_step.type == core::SoundEdit::Amplify) {
        const double peak = m_levels ? core::decibels(m_levels->peak()) : 0, after = peak + m_step.v[0];
        if (m_levels && std::isfinite(peak)) {
            words += u' ' + tx("one.becomes").arg((after < -.05 ? QStringLiteral("−") : after > .05 ? QStringLiteral("+") : QString()) + QLocale(QLocale::Russian).toString(std::abs(after), 'f', std::abs(after) < .05 ? 0 : 1));
            can = after <= .001 || (m_switch && m_switch->isChecked());
        } else if (m_levels) words = tx("one.silent");
    } else if (m_step.type == core::SoundEdit::Normalize && m_levels) {
        const double peak = core::decibels(m_step.v[core::ed::Center] >= .5 ? m_levels->centered() : m_levels->peak());
        if (!std::isfinite(peak)) { words = tx("one.silent"); can = false; }
    }
    m_about->setText(words);
    m_apply->setEnabled(can);
    m_apply->setToolTip(can || m_step.type != core::SoundEdit::Amplify ? QString() : tx("one.over.tip"));
    arrange();
}

void OneWindow::setPlaying(bool on) {
    m_playing = on;
    m_listen->setText(tx(on ? "one.stop" : "one.listen"));
    m_listen->setIconName(on ? QStringLiteral("stop") : QStringLiteral("play"));
    m_listen->setIconSize(on ? 10 : 13);
    arrange();
}

void OneWindow::setBusy(double part) {
    m_bar->setVisible(part >= 0);
    if (part >= 0) m_bar->setValue(part);
    m_listen->setEnabled(part < 0);
}

void OneWindow::arrange() {
    const QRect b = body();
    const int x = b.left() + 20, w = b.width() - 40;
    int y = b.top() + kHeader + 4;
    m_about->setGeometry(x, y, w, m_about->heightForWidth(w));
    y += m_about->height() + 8;
    for (const Line &l : m_lines) {
        l.name->setGeometry(x, y, 112, 28);
        l.slider->setGeometry(x + 122, y, w - 122 - 84, 28);
        l.field->setGeometry(x + w - 74, y, 74, 28);
        y += 34;
    }
    if (m_switch) {
        m_switchText->setGeometry(x, y, w - 40, 28);
        m_switch->setGeometry(x + w - 26, y + 6, 26, 16);
        y += 34;
    }
    m_bar->setGeometry(x, y + 2, w, 4);
    y += 12;
    const int a = m_apply->sizeHint().width(), c = m_cancel->sizeHint().width();
    m_listen->setGeometry(x, y, m_listen->sizeHint().width(), 28);
    m_apply->setGeometry(x + w - a, y, a, 28);
    m_cancel->setGeometry(x + w - a - 8 - c, y, c, 28);
    const int h = y + 28 + 18 - b.top();
    if (h != b.height()) setBodyHeight(h);
    update();
}

void OneWindow::open() {
    const QSize o = parentWidget()->size(), b = body().size();
    openAt({(o.width() - b.width()) / 2, qBound(0, qRound(o.height() * 220 / 768.), qMax(0, o.height() - b.height()))}, true, true);
}

void OneWindow::closeEvent(QCloseEvent *e) { if (onStop) onStop(); Dialog::closeEvent(e); }
void OneWindow::keyPressEvent(QKeyEvent *e) {
    if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && m_apply->isEnabled()) return m_apply->click();
    if (e->key() == Qt::Key_Space) return m_listen->click();
    Dialog::keyPressEvent(e);
}
