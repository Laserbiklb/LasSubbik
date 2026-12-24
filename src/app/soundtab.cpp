#include "soundtab.h"
#include "popup.h"
#include "sequence.h"
#include "timelinepanel.h"
#include "tracks.h"
#include <QBoxLayout>
#include <QLocale>
#include <QMouseEvent>
#include <cmath>

using namespace theme;

namespace {
constexpr int kSide = 8, kButtonW = 22;
constexpr double kNo = std::numeric_limits<double>::quiet_NaN();
QString number(double v, int decimals) { QString s = QLocale(QLocale::Russian).toString(std::abs(v), 'f', decimals); return (v < 0 && std::round(std::abs(v) * std::pow(10, decimals)) > 0 ? QStringLiteral("−") : QString()) + s; }
QString decibels(double db) { return tx("level.db").arg(!std::isfinite(db) ? QStringLiteral("−∞") : std::abs(db - std::round(db)) < .05 ? number(db, 0) : number(db, 1)); }
Button *flat(const QString &text, QWidget *parent) {
    auto *b = new Button(Button::Normal, text, {}, parent);
    b->setFill(QColor(0x2d, 0x2d, 0x2d));
    b->setFontSize(12.5, 400);
    b->setPadding(8, 8);
    b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    return b;
}
class Rule : public QWidget {
public:
    explicit Rule(int around) { setFixedHeight(around * 2 + 1); }

protected:
    void paintEvent(QPaintEvent *) override { QPainter(this).fillRect(0, height() / 2, width(), 1, QColor(kLine)); }
};
const char *effectName(core::SoundFx t) {
    static const char *const names[] = {"fx.equalizer", "fx.compressor", "fx.denoise", "fx.deess", "fx.gain", "fx.limiter", "fx.plugin"};
    return names[int(t)];
}
QString nameOf(const core::SoundEffect &e) { return e.plugin ? QString::fromStdString(e.plugin->name) : tx(effectName(e.type)); }
void clear(QLayout *l) {
    while (QLayoutItem *i = l->takeAt(0)) {
        if (QWidget *w = i->widget()) { w->hide(); w->setParent(nullptr); w->deleteLater(); }      // нажатая кнопка ещё может быть в деле
        else if (QLayout *k = i->layout()) clear(k);
        delete i;
    }
}
}  // namespace

// ---------------------------------------------------------------- полоса дорожки

SoundStrip::SoundStrip(bool output, QWidget *parent) : QWidget(parent), m_output(output) {
    setMouseTracking(true);
    setFixedHeight(64);
    if (output) m_name = tx("sound.output");
}

void SoundStrip::set(const core::Track &t, bool picked) {
    m_name = QString::fromStdString(t.name);
    m_volume = t.volume;
    m_muted = t.muted;
    m_solo = t.solo;
    m_picked = picked;
    update();
}
void SoundStrip::setOutput(double volume, bool picked) { m_volume = volume; m_picked = picked; update(); }
void SoundStrip::setLoudness(const std::optional<double> &lufs) { if (lufs != m_lufs) { m_lufs = lufs; update(); } }

bool SoundStrip::step(double left, double right, double seconds, bool playing) {
    m_needle[0].step(left, seconds, playing);
    m_needle[1].step(right, seconds, playing);
    update(0, 46, width(), 10);
    return m_needle[0].level() > sound::Needle::kFloor || m_needle[1].level() > sound::Needle::kFloor;
}

QString SoundStrip::text() const {
    if (m_drag || !m_output) return decibels(m_drag ? m_live : core::decibels(m_volume));
    return tx("sound.lufs").arg(m_lufs ? number(*m_lufs, 1) : QStringLiteral("—"));
}

QRect SoundStrip::button(Part p) const { return {width() - kSide - kButtonW - (p == Solo ? kButtonW + 5 : 0), 7, kButtonW, 20}; }

SoundStrip::Part SoundStrip::at(const QPoint &p) const {
    if (!rect().contains(p)) return None;
    if (!m_output) for (const Part b : {Solo, Mute}) if (button(b).contains(p)) return b;
    if (p.y() >= 46) return Meter;
    return p.y() >= kSlide - 3 ? Slide : Name;
}

void SoundStrip::mousePressEvent(QMouseEvent *e) {
    if (e->button() == Qt::RightButton && onMenu) return onMenu(e->globalPosition().toPoint());
    if (e->button() != Qt::LeftButton) return e->ignore();
    m_down = at(e->position().toPoint());
    m_lastX = e->position().toPoint().x();
    if (m_down == Meter) { for (auto &n : m_needle) n.clear(); update(); }
    if (m_down == Slide) { m_wheel = true; m_place = core::sliderPlace(core::decibels(m_volume)); }
    if (onPick) onPick();                                      // тронули — она и текущая
}

void SoundStrip::mouseMoveEvent(QMouseEvent *e) {
    const QPoint p = e->position().toPoint();
    if (m_down == Slide && p.x() != m_lastX) {
        if (!m_drag && refuse && refuse()) { m_down = None; return; }
        m_drag = true;
        m_place = qBound(0., m_place + double(p.x() - m_lastX) / qMax(1, width() - 2 * kSide) * (e->modifiers() & Qt::ControlModifier ? .1 : 1), 1.);
        m_lastX = p.x();
        m_live = core::sliderDb(m_place);
        update();
        if (onVolume) onVolume(m_live, false);
        return;
    }
    const Part now = at(p);
    if (now != Slide) m_wheel = false;
    if (now == m_over) return;
    m_over = now;
    setToolTip(now == Solo ? tx("track.solo") : now == Mute ? tx(m_muted ? "track.muted" : "track.mute.here") : now == Slide ? decibels(core::decibels(m_volume)) : now == Name ? m_name : QString());
    update();
}

void SoundStrip::mouseReleaseEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton) return;
    const Part was = std::exchange(m_down, None);
    if (std::exchange(m_drag, false)) { if (onVolume) onVolume(m_live, true); update(); return; }
    if (was != at(e->position().toPoint())) return;
    if (was == Mute && onMute) onMute();
    if (was == Solo && onSolo) onSolo(e->modifiers());
}

void SoundStrip::mouseDoubleClickEvent(QMouseEvent *e) {
    if (e->button() == Qt::LeftButton && at(e->position().toPoint()) == Slide) { if (m_volume != 1 && onVolume && !(refuse && refuse())) onVolume(0, true); return; }
    mousePressEvent(e);
}

void SoundStrip::wheelEvent(QWheelEvent *e) {
    // Крутит, только если по ползунку щёлкнули; иначе листается панель
    if (!m_wheel || at(e->position().toPoint()) != Slide || !e->angleDelta().y()) return e->ignore();
    e->accept();
    if (onStep && !(refuse && refuse())) onStep(e->angleDelta().y() / 120. * (e->modifiers() & Qt::ControlModifier ? .1 : .5));
}

void SoundStrip::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (m_picked) round(p, rect(), 5, QColor(0x1f, 0x33, 0x54));
    const int right = (m_output ? width() - kSide : button(Solo).left() - 5) - 4;
    const QString value = text();
    const qreal w = textWidth(value, inter(12));
    theme::text(p, QRectF(kSide, 7, right - w - 6 - kSide, 20), Qt::AlignLeft | Qt::AlignVCenter, m_name, inter(13, m_output ? 600 : 400), QColor(kText), true);
    theme::text(p, QRectF(right - w - 1, 7, w + 2, 20), Qt::AlignRight | Qt::AlignVCenter, value, inter(12), m_picked ? QColor(0xb3, 0xc6, 0xe8) : QColor(kGray));
    if (!m_output) for (const Part b : {Solo, Mute}) {
        const QRect r = button(b);
        round(p, r, 4, QColor(0x2d, 0x2d, 0x2d).lighter(m_over == b ? 130 : 100));
        if (b == Solo) theme::text(p, r, Qt::AlignCenter, QStringLiteral("S"), inter(11.5, 600), m_solo ? QColor(0xf0, 0xc2, 0x4a) : QColor(kText));
        else iconCentered(p, QStringLiteral("spk"), r, 13, m_muted ? QColor(0xff, 0x8a, 0x80) : QColor(kText));
    }
    const double wide = width() - 2 * kSide, place = core::sliderPlace(m_drag ? m_live : core::decibels(m_volume));
    round(p, QRectF(kSide, 35, wide, 3), 1.5, QColor(kTrack));
    round(p, QRectF(kSide, 35, wide * place, 3), 1.5, QColor(0x9a, 0x9a, 0x9a));
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(kKnob));
    p.drawEllipse(QPointF(kSide + qBound(5.5, wide * place, wide - 5.5), 36.5), 5.5, 5.5);
    for (int c = 0; c < 2; ++c) {
        const double y = 48 + c * 4, part = (m_needle[std::size_t(c)].level() - sound::Needle::kFloor) / (sound::Needle::kTop - sound::Needle::kFloor);
        round(p, QRectF(kSide, y, wide, 3), 1, QColor(0x3b, 0x3b, 0x3b));
        if (part > 0) round(p, QRectF(kSide, y, wide * part, 3), 1, QColor(0x3e, 0xcf, 0x8e));
        if (m_needle[std::size_t(c)].over()) round(p, QRectF(kSide + wide - 5, y, 5, 3), 1, QColor(0xff, 0x5a, 0x5a));
    }
}

// ---------------------------------------------------------------- раздел и строка эффекта

class SoundTab::Section : public Control {
public:
    Section(const QString &name, bool open, QWidget *parent = nullptr) : Control(parent), m_open(open) { setText(name); setAccessibleName(name); setFixedHeight(32); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed); }
    void setRight(const QString &s) { if (s != m_right) { m_right = s; update(); } }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(0, 0, width(), 1, QColor(kLine));
        const QRectF r(0, 1, width(), 31);
        theme::text(p, r, Qt::AlignLeft | Qt::AlignVCenter, text(), inter(13, m_open ? 600 : 400), QColor(hot() ? kWhite : kText));
        theme::text(p, r.adjusted(0, 0, -21, 0), Qt::AlignRight | Qt::AlignVCenter, m_right, inter(), QColor(kGray));
        p.translate(width() - 6.5, 16.5);
        if (m_open) p.rotate(180);
        drawIcon(p, QStringLiteral("dn"), QRectF(-6.5, -6.5, 13, 13), QColor(kGray));
        if (ring()) { p.resetTransform(); innerLine(p, rect(), 4, 1.5, QColor(kAccent)); }
    }

private:
    bool m_open;
    QString m_right;
};

// Выключатель, имя, шестерёнка. За имя строку переставляют, правая кнопка — меню
class SoundTab::EffectRow : public QWidget {
public:
    EffectRow(const core::SoundEffect &e, bool locked, const QString &trouble) : m_switch(new Switch(nameOf(e), this)), m_name(nameOf(e)), m_trouble(trouble), m_locked(locked) {
        setFixedHeight(28);
        setAccessibleName(m_name);
        m_switch->setChecked(e.on);
        m_switch->setEnabled(!locked);
        m_switch->setGeometry(0, 6, 26, 16);
        m_gear = new Button(Button::Tool, {}, QStringLiteral("sliders"), this);
        m_gear->setAccessibleName(tx("fx.window"));
        m_gear->setToolTip(tx("fx.window"));
        connect(m_gear, &QAbstractButton::clicked, this, [this] { if (onOpen) onOpen(); });
        if (!trouble.isEmpty()) {
            m_gear->hide();
            m_retry = new Button(Button::Link, tx("fx.retry"), {}, this);
            m_retry->setPadding(0, 0);
            connect(m_retry, &QAbstractButton::clicked, this, [this] { if (onRetry) onRetry(); });
        }
    }
    Switch *onOff() const { return m_switch; }
    std::function<void(const QPoint &)> onMenu;
    std::function<void(int by)> onMove;                        // на сколько строк
    std::function<void()> onOpen, onRetry;

protected:
    void resizeEvent(QResizeEvent *) override { m_gear->setGeometry(width() - 24, 2, 24, 24); if (m_retry) m_retry->setGeometry(width() - m_retry->sizeHint().width(), 0, m_retry->sizeHint().width(), 28); }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (m_by) { p.setOpacity(.6); innerLine(p, rect(), 4, 1, QColor(kAccent)); }
        const double wide = width() - 34 - (m_retry ? m_retry->width() + 8 : 30);
        if (m_trouble.isEmpty()) theme::text(p, QRectF(34, 0, wide, height()), Qt::AlignLeft | Qt::AlignVCenter, m_name, inter(), QColor(kText), true);
        else {
            theme::text(p, QRectF(34, -1, wide, 16), Qt::AlignLeft | Qt::AlignVCenter, m_name, inter(), QColor(0xff, 0x8a, 0x80), true);
            theme::text(p, QRectF(34, 14, wide, 14), Qt::AlignLeft | Qt::AlignVCenter, m_trouble, inter(11.5), QColor(kGray), true);
        }
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() == Qt::RightButton && onMenu && !m_locked) return onMenu(e->globalPosition().toPoint());
        m_from = e->button() == Qt::LeftButton && !m_locked ? e->globalPosition().toPoint().y() : -1;
    }
    void mouseDoubleClickEvent(QMouseEvent *e) override { if (e->button() == Qt::LeftButton && !m_retry && onOpen) onOpen(); else if (m_retry && onRetry) onRetry(); }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (m_from < 0) return;
        const int by = qRound((e->globalPosition().toPoint().y() - m_from) / 33.);
        if (by == m_by) return;
        m_by = by;
        move(x(), y() + (by - m_shift) * 33);
        m_shift = by;
        raise();
        update();
    }
    void mouseReleaseEvent(QMouseEvent *) override {
        const int by = std::exchange(m_by, 0);
        m_from = -1;
        if (by) { move(x(), y() - m_shift * 33); m_shift = 0; if (onMove) onMove(by); }
        update();
    }

private:
    Switch *m_switch;
    Button *m_gear, *m_retry = nullptr;
    const QString m_name, m_trouble;
    const bool m_locked;
    int m_from = -1, m_by = 0, m_shift = 0;
};

// ---------------------------------------------------------------- вкладка

SoundTab::SoundTab(SidePanel &left, SidePanel &right, Settings &settings, QObject *parent) : QObject(parent), m_settings(settings) {
    m_left = left.page(Tab::Sound);
    m_right = right.page(Tab::Sound);
    buildLeft();
    buildRight();
}

void SoundTab::edit(const char *title, const std::function<void(core::Project &)> &f, const QString &merge) {
    if (refuse && refuse()) return fill();
    core::Project p = m_project;
    f(p);
    if (onEdit) onEdit(std::move(p), tx(title), merge);
    else fill();
}
void SoundTab::live(const std::function<void(core::Project &)> &f) { core::Project p = m_project; f(p); if (onLive) onLive(p); }

void SoundTab::buildLeft() {
    // Кнопка записи уже стоит первой; под ней — либо «Звука пока нет», либо дорожки
    auto *v = static_cast<QVBoxLayout *>(m_left->layout());
    m_empty = m_left->findChild<QWidget *>(QStringLiteral("empty"));
    for (QAbstractButton *b : m_empty->findChildren<QAbstractButton *>()) connect(b, &QAbstractButton::clicked, this, [this] { if (onMusic) onMusic(); });
    m_list = new QWidget;
    auto *l = new QVBoxLayout(m_list);
    l->setContentsMargins(0, 2, 0, 0);
    l->setSpacing(6);
    v->addWidget(m_list, 1);
    m_output = new SoundStrip(true);
    m_output->onPick = [this] { if (onPick) onPick({core::SoundPick::Output, {}, {}}); };
    m_output->refuse = [this] { return refuse && refuse(); };
    const auto set = [](core::Project &p, double volume) { core::ProjectSettings s = *p.settings(); s.volume = volume; p.put(s); };
    m_output->onVolume = [this, set](double db, bool drop) {
        const auto f = [&](core::Project &p) { set(p, core::gainOf(db)); };
        if (drop) edit("step.output.volume", f); else live(f);
    };
    m_output->onStep = [this, set](double by) {
        const double now = core::decibels(m_project.settings()->volume), to = std::isfinite(now) ? core::raised(now, by) : by > 0 ? -60 : now;
        edit("step.output.volume", [&](core::Project &p) { set(p, to < -60 ? 0 : core::gainOf(to)); }, QStringLiteral("output volume"));
    };
    m_list->hide();
}

std::string SoundTab::signature() const {
    std::string s = std::to_string(int(m_pick.what));
    const auto chain = [&](const core::SoundChain &c) { for (const auto &e : c) s += "/" + std::to_string(e.id) + ":" + std::to_string(int(e.type)) + (e.on ? "+" : "-"); };
    if (m_pick.what == core::SoundPick::Clips) {
        s += "|" + std::to_string(m_pick.clips.size());
        for (const auto &id : m_pick.clips) if (const auto c = m_project.get<core::Clip>(id)) if (const auto t = m_project.get<core::Track>(c->track)) s += t->locked ? "L" : "l";
        if (const auto c = m_project.get<core::Clip>(m_pick.clips.front())) { s += c->id.text() + c->media.text(); chain(c->sounds); if (const auto m = m_project.get<core::Media>(c->media)) if (const auto i = m_inside.find(m->path); i != m_inside.end()) s += "s" + std::to_string(i->second.names.size()); }
    } else if (m_pick.what == core::SoundPick::Track) {
        if (const auto t = m_project.get<core::Track>(m_pick.track)) { s += t->id.text(); chain(t->sounds); s += core::leadOf(m_project, *t) ? "d" : "n"; for (const auto &id : core::leadsFor(m_project, t->id)) s += id.text() + m_project.get<core::Track>(id)->name; }
    } else if (m_pick.what == core::SoundPick::Output) { chain(m_project.settings()->sounds); s += m_measured ? "m" : "-"; }
    for (const QJsonValue &v : m_settings.value(QStringLiteral("soundOpen")).toArray()) s += "o" + v.toString().toStdString();
    return s;
}

void SoundTab::show(const core::Project &p, const core::SoundPick &pick) {
    m_project = p;
    m_pick = pick;
    // Слева
    const bool any = core::hasSounds(p);
    m_empty->setVisible(!any);
    m_list->setVisible(any);
    std::vector<core::Id> tracks;
    std::vector<std::pair<double, core::Id>> order;
    p.each<core::Track>([&](const core::Track &t) { if (t.type == int(core::TrackType::Audio)) order.push_back({t.order, t.id}); });
    std::sort(order.begin(), order.end());
    for (const auto &x : order) tracks.push_back(x.second);
    if (tracks != m_tracks || m_strips.isEmpty()) {
        m_tracks = tracks;
        auto *l = static_cast<QVBoxLayout *>(m_list->layout());
        m_output->setParent(nullptr);
        clear(l);
        m_strips.clear();
        const auto wide = [&](QWidget *w) { auto *h = new QHBoxLayout; h->setContentsMargins(-4, 0, -4, 0); h->addWidget(w); l->addLayout(h); };
        for (const core::Id &id : tracks) {
            auto *s = new SoundStrip(false);
            const auto change = [this, id](const char *title, const std::function<void(core::Track &)> &f, const QString &merge = {}) { edit(title, [&](core::Project &q) { if (const auto t = q.get<core::Track>(id)) { core::Track n = *t; f(n); q.put(n); } }, merge); };
            s->refuse = [this] { return refuse && refuse(); };
            s->onPick = [this, id] { if (onPick) onPick({core::SoundPick::Track, {}, id}); };
            s->onMute = [change] { change("step.track.mute", [](core::Track &t) { t.muted = !t.muted; }); };
            s->onSolo = [this, id](Qt::KeyboardModifiers m) {
                const bool ctrl = m & Qt::ControlModifier, only = ctrl && m & Qt::AltModifier;
                const auto t = m_project.get<core::Track>(id);
                if (t && t->muted && !t->solo && !(ctrl && !only) && say) say(tx("track.solo.muted"), tx("track.solo.muted.text"));
                edit("step.track.solo", [&](core::Project &q) { core::setSolo(q, id, only, ctrl && !only); });
            };
            s->onVolume = [this, id, change](double db, bool drop) {
                if (drop) change("step.track.volume", [&](core::Track &t) { t.volume = core::gainOf(db); });
                else live([&](core::Project &q) { core::Track n = *q.get<core::Track>(id); n.volume = core::gainOf(db); q.put(n); });
            };
            s->onStep = [change, id](double by) {
                change("step.track.volume", [&](core::Track &t) { const double now = core::decibels(t.volume), to = std::isfinite(now) ? core::raised(now, by) : by > 0 ? -60 : now; t.volume = to < -60 ? 0 : core::gainOf(to); }, QStringLiteral("strip %1").arg(QString::fromStdString(id.text())));
            };
            wide(s);
            m_strips << s;
        }
        auto *music = new Button(Button::Link, tx("sound.add.music"), QStringLiteral("plus"));
        music->setIconSize(15);
        music->setPadding(4, 4);
        connect(music, &QAbstractButton::clicked, this, [this] { if (onMusic) onMusic(); });
        l->addWidget(music, 0, Qt::AlignLeft);
        l->addStretch();
        l->addWidget(new Rule(0));
        wide(m_output);
        m_output->show();
    }
    for (int i = 0; i < m_strips.size(); ++i) if (const auto t = p.get<core::Track>(m_tracks[std::size_t(i)])) m_strips[i]->set(*t, pick.what == core::SoundPick::Track && pick.track == t->id);
    m_output->setOutput(p.settings()->volume, pick.what == core::SoundPick::Output);
    // Справа: те же строки — только новые числа
    if (const std::string now = signature(); now != m_built) buildRight(); else fill();
}

void SoundTab::fill() { for (const auto &f : m_fill) f(); }

void SoundTab::openSection(const QString &key, bool on) {
    QJsonArray a = m_settings.value(QStringLiteral("soundOpen")).toArray();
    for (qsizetype i = a.size(); i-- > 0;) if (a[i].toString() == key) a.removeAt(i);
    if (on) a.append(key);
    m_settings.set(QStringLiteral("soundOpen"), a);
    buildRight();
}

QHBoxLayout *SoundTab::line(QBoxLayout *v, const QString &name) {
    auto *h = new QHBoxLayout;
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(8);
    auto *l = new Label(name, 13, 400, kGray);
    l->setFixedSize(80, 28);
    l->setObjectName(QStringLiteral("name"));
    h->addWidget(l);
    v->addLayout(h);
    return h;
}

void SoundTab::amount(QBoxLayout *v, const QString &name, const Range &r, const char *title, std::function<std::optional<double>(const core::Project &)> read, std::function<void(core::Project &, double)> write, int wide, const QString &tip) {
    auto *h = line(v, name);
    auto *s = new Slider(name, 0, 1000);
    auto *f = new NumberField(name, 0, r.min, r.max, r.decimals);
    f->setUnit(r.unit);
    f->setStep(r.step);
    f->setFixedSize(wide, 28);
    if (!tip.isEmpty()) { s->setToolTip(tip); f->setToolTip(tip); }
    h->addWidget(s, 1);
    h->addWidget(f);
    const auto place = r.place ? r.place : [r](double x) { return (x - r.min) / (r.max - r.min); };
    const auto value = r.value ? r.value : [r](double k) { return r.min + k * (r.max - r.min); };
    const auto rounded = [r](double x) { const double k = std::pow(10., r.decimals); return std::round(x * k) / k; };
    connect(s, &QSlider::valueChanged, this, [this, s, f, value, rounded, write, title, name](int at) {
        const double x = rounded(value(at / 1000.));
        if (s->isSliderDown()) { f->setQuiet(x); return live([&](core::Project &p) { write(p, x); }); }
        edit(title, [&](core::Project &p) { write(p, x); }, QStringLiteral("slider ") + name);       // стрелками
    });
    connect(s, &QSlider::sliderReleased, this, [this, s, value, rounded, write, title, read] {
        const double x = rounded(value(s->value() / 1000.));
        if (const auto was = read(m_project); was && std::abs(*was - x) < 1e-9) { if (onLive) onLive(m_project); return fill(); }
        edit(title, [&](core::Project &p) { write(p, x); });
    });
    f->onChange = [this, write, title](double x) { edit(title, [&](core::Project &p) { write(p, x); }); };
    m_fill.push_back([this, s, f, place, read] {
        const auto x = read(m_project);
        if (!s->isSliderDown()) { const QSignalBlocker quiet(s); s->setValue(qRound(qBound(0., place(x.value_or(0)), 1.) * 1000)); }
        if (x) f->setQuiet(*x); else f->setMixed();
    });
}

QBoxLayout *SoundTab::section(QBoxLayout *v, const QString &key, const QString &name, std::function<QString(const core::Project &)> right) {
    bool open = false;
    for (const QJsonValue &x : m_settings.value(QStringLiteral("soundOpen")).toArray()) open = open || x.toString() == key;
    auto *head = new Section(name, open);
    connect(head, &QAbstractButton::clicked, this, [this, key, open] { openSection(key, !open); });
    v->addWidget(head);
    m_fill.push_back([this, head, right, open] { head->setRight(open && !right ? QString() : right ? right(m_project) : QString()); });
    if (!open) return nullptr;
    auto *in = new QVBoxLayout;
    in->setContentsMargins(0, 0, 0, 8);
    in->setSpacing(5);
    v->addLayout(in);
    return in;
}

void SoundTab::improve(QBoxLayout *v) {
    v->addWidget(new Rule(4));
    auto *l = new Label(tx("sound.improve"), 12, 400, kGray);
    l->setFixedHeight(24);
    v->addWidget(l);
    auto *g = new QGridLayout;
    g->setSpacing(6);
    const auto off = [](Button *b) { b->setNotReady(); return b; };
    auto *loud = flat(tx("sound.fit"), nullptr), *duck = flat(tx("sound.duck"), nullptr);
    auto *noise = flat(tx("sound.denoise"), nullptr);
    g->addWidget(noise, 0, 0);
    g->addWidget(off(flat(tx("sound.voiceless"), nullptr)), 0, 1);
    g->addWidget(loud, 1, 0);
    g->addWidget(duck, 1, 1);
    v->addLayout(g);
    const auto clips = [this] { return m_pick.what == core::SoundPick::Track ? core::soundsOn(m_project, m_pick.track) : m_pick.clips; };
    const auto track = [this] { const auto c = m_pick.clips.empty() ? nullptr : m_project.get<core::Clip>(m_pick.clips.front()); return m_pick.what == core::SoundPick::Track ? m_pick.track : c ? c->track : core::Id{}; };
    connect(loud, &QAbstractButton::clicked, this, [this, clips] { if (onFit && !(refuse && refuse())) onFit(clips()); });
    connect(duck, &QAbstractButton::clicked, this, [this, track] {
        const core::Id id = track();
        core::Project p = m_project;
        if (!core::duckUnderFirst(p, id)) { if (say) say(tx("duck.none"), tx("duck.none.text")); return; }
        openSection(QStringLiteral("duck"), true);
        edit("step.duck", [&](core::Project &q) { core::duckUnderFirst(q, id); });
        if (onPick) onPick({core::SoundPick::Track, {}, id});
    });
    // Уже есть шумодав — открывается его окно
    connect(noise, &QAbstractButton::clicked, this, [this] {
        const bool whole = m_pick.what == core::SoundPick::Track;
        const core::Id owner = whole ? m_pick.track : m_pick.clips.empty() ? core::Id{} : m_pick.clips.front();
        int id = 0;
        for (const core::SoundEffect &e : core::chainOf(m_project, owner)) if (e.type == core::SoundFx::Denoise) id = e.id;
        const QString key = whole ? QStringLiteral("trackFx") : QStringLiteral("clipFx");
        if (!id) edit("step.fx.add", [&](core::Project &p) { auto x = core::chainOf(p, owner); id = core::addSound(x, core::SoundFx::Denoise); p = core::withChain(std::move(p), owner, std::move(x)); });
        openSection(key, true);
        if (onOpenFx) onOpenFx(owner, id);
    });
    m_fill.push_back([this, loud, noise, clips, track] {
        const auto t = m_project.get<core::Track>(track());
        loud->setEnabled(t && !t->locked && !clips().empty());
        noise->setEnabled(t && (!t->locked || m_pick.what == core::SoundPick::Track));
    });
}

void SoundTab::effects(QBoxLayout *v, const QString &key, const QString &name, const core::Id &owner) {
    const core::SoundChain chain = core::chainOf(m_project, owner);
    QBoxLayout *in = section(v, key, name, [owner](const core::Project &p) { const auto n = core::chainOf(p, owner).size(); return n ? QString::number(n) : tx("sound.no"); });
    if (!in) return;
    const auto c = m_project.get<core::Clip>(owner);
    const auto t = c ? m_project.get<core::Track>(c->track) : nullptr;
    const bool locked = t && t->locked;
    const auto change = [this, owner](const char *title, const std::function<void(core::SoundChain &)> &f) { edit(title, [&](core::Project &p) { auto x = core::chainOf(p, owner); f(x); p = core::withChain(std::move(p), owner, std::move(x)); }); };
    for (int i = 0; i < int(chain.size()); ++i) {
        const core::SoundEffect &e = chain[std::size_t(i)];
        const int id = e.id;
        auto *row = new EffectRow(e, locked, e.plugin && plugTrouble ? plugTrouble(owner, id) : QString());
        row->onRetry = [this, owner, id] { if (onRetry) onRetry(owner, id); };
        const auto turn = [change, id] { change("step.fx.toggle", [&](core::SoundChain &x) { if (auto *s = core::soundOf(x, id)) s->on = !s->on; }); };
        connect(row->onOff(), &QAbstractButton::clicked, this, turn);
        row->onMove = [change, id, i, n = int(chain.size())](int by) { change("step.fx.order", [&](core::SoundChain &x) { core::moveSound(x, id, qBound(0, i + by, n - 1)); }); };
        const auto open = [this, owner, id] { if (onOpenFx) onOpenFx(owner, id); };
        row->onOpen = open;
        row->onMenu = [this, change, id, turn, open, on = e.on](const QPoint &at) {
            QList<MenuItem> l;
            const auto item = [&](const char *text, std::function<void()> run) { MenuItem m; m.text = tx(text); m.enabled = bool(run); if (!run) m.hint = tx("not.ready"); m.run = std::move(run); l << m; };
            item("fx.open", open);
            item(on ? "fx.off" : "fx.on", turn);
            item("fx.copy", [change, id] { change("step.fx.add", [&](core::SoundChain &x) { core::copySound(x, id); }); });
            item("fx.drop", [change, id] { change("step.fx.drop", [&](core::SoundChain &x) { core::dropSound(x, id); }); });
            auto *m = new Menu(m_right->window());
            m->setAttribute(Qt::WA_DeleteOnClose);
            m->set(l);
            m->popupAt(at);
        };
        in->addWidget(row);
    }
    auto *add = new Button(Button::Link, tx("fx.add"), QStringLiteral("plus"));
    add->setIconSize(15);
    add->setPadding(0, 4);
    add->setEnabled(!locked);
    connect(add, &QAbstractButton::clicked, this, [this, add, change, owner] {
        QList<MenuItem> l;
        for (int k = 0; k < int(core::SoundFx::Plugin); ++k) { MenuItem m; m.text = tx(effectName(core::SoundFx(k))); m.run = [this, change, owner, k] { int id = 0; change("step.fx.add", [&](core::SoundChain &x) { id = core::addSound(x, core::SoundFx(k)); }); if (onOpenFx) onOpenFx(owner, id); }; l << m; }
        l << MenuItem::separator();
        MenuItem plugs, again;
        plugs.text = tx("fx.plugins");
        plugs.subWidth = 210;
        plugs.sub = [this, change, owner] { return pluginMenu ? pluginMenu([this, change, owner](const core::PluginUse &use) { int id = 0; change("step.fx.add", [&](core::SoundChain &x) { id = core::addPlugin(x, use); }); if (onOpenFx) onOpenFx(owner, id); }) : QList<MenuItem>(); };
        again.text = tx("fx.plugins.search");
        again.run = [this] { if (onSearchPlugins) onSearchPlugins(); };
        l << plugs << again;
        auto *m = new Menu(m_right->window());
        m->setAttribute(Qt::WA_DeleteOnClose);
        m->set(l);
        const QPoint at = add->mapToGlobal(QPoint(0, 0));
        m->popupAt(at + QPoint(0, add->height()), at.y());
    });
    in->addWidget(add, 0, Qt::AlignLeft);
}

void SoundTab::clipPage(QBoxLayout *v) {
    const auto &ids = m_pick.clips;
    const auto first = m_project.get<core::Clip>(ids.front());
    const auto media = m_project.get<core::Media>(first->media);
    const bool one = ids.size() == 1;
    const auto track = m_project.get<core::Track>(first->track);
    const bool locked = track && track->locked;
    m_title = one ? QString::fromStdString(media ? media->path : std::string()).section(u'/', -1).section(u'\\', -1) : tx("sound.many").arg(ids.size());
    // Одинаково ли у всех; нет — «—»
    const auto same = [this](auto get) { return [this, get](const core::Project &p) -> std::optional<double> {
        std::optional<double> r;
        for (const core::Id &id : m_pick.clips) if (const auto c = p.get<core::Clip>(id)) { const double x = get(*c); if (r && *r != x && !(std::isinf(*r) && std::isinf(x))) return {}; r = x; }
        return r;
    }; };
    const auto all = [this](std::function<void(core::Clip &, double)> f) { return [this, f](core::Project &p, double x) { core::changeClips(p, m_pick.clips, [&](core::Clip &c) { f(c, x); }); }; };
    const Range volume{-100.1, core::kLoudest, .5, 1, tx("unit.db"), [](double db) { return core::sliderPlace(db); }, [](double k) { const double db = core::sliderDb(k); return std::isfinite(db) ? db : -100.1; }};
    amount(v, tx("sound.volume"), volume, "step.volume", same([](const core::Clip &c) { const double db = core::decibels(c.volume); return std::isfinite(db) ? std::round(db * 10) / 10 : -100.1; }), all([](core::Clip &c, double db) { c.volume = core::gainOf(db); }));
    auto *h = line(v, tx("sound.off"));
    h->addStretch();
    auto *sw = new Switch(tx("sound.off"));
    h->addWidget(sw);
    connect(sw, &QAbstractButton::clicked, this, [this](bool on) { edit("step.mute", [&](core::Project &p) { core::changeClips(p, m_pick.clips, [&](core::Clip &c) { c.off = on; }); }); });
    m_fill.push_back([this, sw] { bool off = true; for (const core::Id &id : m_pick.clips) if (const auto c = m_project.get<core::Clip>(id)) off = off && c->off; const QSignalBlocker quiet(sw); sw->setChecked(off); sw->update(); });
    if (one) {
        improve(v);
        v->addSpacing(5 - 6);
        effects(v, QStringLiteral("clipFx"), tx("sound.clip.fx"), first->id);
    } else {
        auto *l = new Label(tx("sound.one.fx"), 12.5, 400, kGray);
        l->setWrap(1.45);
        v->addWidget(l);
    }
    if (auto *in = section(v, QStringLiteral("fades"), tx("sound.fades"), [this](const core::Project &p) { bool any = false; for (const auto &id : m_pick.clips) if (const auto c = p.get<core::Clip>(id)) any = any || c->fadeIn > core::kFlicks / 50 || c->fadeOut > core::kFlicks / 50; return tx(any ? "sound.yes" : "sound.no"); })) {
        for (const bool out : {false, true}) {
            auto *r = line(in, tx(out ? "sound.fade.out" : "sound.fade.in"));
            auto *f = new NumberField(tx(out ? "sound.fade.out" : "sound.fade.in"), 0, 0, 3600, 2);
            f->setUnit(tx("unit.s"));
            f->setStep(.01);
            f->setFixedSize(58, 28);
            f->setToolTip(tx(out ? "sound.fade.out.tip" : "sound.fade.in.tip"));
            r->addWidget(f);
            auto *box = new ComboBox(tx(out ? "step.fade.out.shape" : "step.fade.in.shape"), {tx("fade.smooth.short"), tx("fade.even"), tx("fade.fast"), tx("fade.slow")});
            r->addWidget(box, 1);
            const auto write = all([out](core::Clip &c, double s) { core::setFadeLength(c, out, std::int64_t(std::llround(s * 48000)) * (core::kFlicks / 48000)); });
            const auto read = same([out](const core::Clip &c) { const core::Fades z = core::fadesOf(c); return std::round(double(out ? z.out : z.in) / double(core::kFlicks) * 100) / 100; });
            const auto shape = same([out](const core::Clip &c) { return double(int(out ? c.fadeOutShape : c.fadeInShape)); });
            f->onChange = [this, write, out](double x) { edit(out ? "step.fade.out" : "step.fade.in", [&](core::Project &p) { write(p, x); }); };
            box->onChange = [this, out](int k) { edit(out ? "step.fade.out.shape" : "step.fade.in.shape", [&](core::Project &p) { core::changeClips(p, m_pick.clips, [&](core::Clip &c) { (out ? c.fadeOutShape : c.fadeInShape) = core::Fade(k); }); }); };
            m_fill.push_back([this, f, box, read, shape] {
                if (const auto x = read(m_project)) f->setQuiet(*x); else f->setMixed();
                if (const auto k = shape(m_project)) box->setShown({}, int(*k), false); else box->setShown(QStringLiteral("—"), -1, false);
            });
        }
    }
    // Каналы: «Центр» — если он в файле есть; дорожки файла — если их несколько
    Inside inside;
    bool file = media != nullptr;
    for (const core::Id &id : ids) if (const auto c = m_project.get<core::Clip>(id)) file = file && c->media == first->media;
    if (media) {
        if (const auto i = m_inside.find(media->path); i != m_inside.end()) inside = i->second;
        else if (m_asked.insert(media->path).second && onStreams) onStreams(*media);
    }
    static const char *const words[] = {"channels.both", "channels.left", "channels.right", "channels.center", "channels.mono"};
    if (auto *in = section(v, QStringLiteral("channels"), tx("sound.channels"), [same](const core::Project &p) { const auto k = same([](const core::Clip &c) { return double(int(c.channels)); })(p); static const char *const brief[] = {"channels.both.s", "channels.left.s", "channels.right.s", "channels.center.s", "channels.mono.s"}; return k ? tx(brief[int(*k)]) : QStringLiteral("—"); })) {
        auto *r = line(in, tx("channels.heard"));
        QList<int> kinds{0, 1, 2};
        if (inside.channels > 2 || first->channels == core::Channels::Center) kinds << 3;
        kinds << 4;
        QStringList items;
        for (const int k : kinds) items << tx(words[k]);
        auto *box = new ComboBox(tx("channels.heard"), items);
        r->addWidget(box, 1);
        box->onChange = [this, kinds](int i) { edit("step.channels", [&](core::Project &p) { core::changeClips(p, m_pick.clips, [&](core::Clip &c) { c.channels = core::Channels(kinds[i]); }); }); };
        const auto now = same([](const core::Clip &c) { return double(int(c.channels)); });
        m_fill.push_back([this, box, kinds, now] { if (const auto k = now(m_project)) box->setShown({}, int(kinds.indexOf(int(*k))), false); else box->setShown(QStringLiteral("—"), -1, false); });
        if (file && inside.names.size() > 1) {
            auto *q = line(in, tx("channels.file"));
            auto *streams = new ComboBox(tx("channels.file"), inside.names);
            q->addWidget(streams, 1);
            streams->onChange = [this](int i) { edit("step.stream", [&](core::Project &p) { core::changeClips(p, m_pick.clips, [&](core::Clip &c) { c.stream = i + 1; }); }); };
            const auto which = same([](const core::Clip &c) { return double(std::max(1, c.stream)); });
            m_fill.push_back([this, streams, which] { if (const auto k = which(m_project)) streams->setShown({}, int(*k) - 1, false); else streams->setShown(QStringLiteral("—"), -1, false); });
        }
    }
    // Дорожка заперта — всё, что меняет клип, серое; разделы открываются
    if (locked) m_fill.push_back([this] {
        for (QWidget *w : m_body->findChildren<QWidget *>()) if (dynamic_cast<Slider *>(w) || dynamic_cast<TextField *>(w) || dynamic_cast<ComboBox *>(w) || dynamic_cast<Switch *>(w)) w->setEnabled(false);
    });
}

void SoundTab::trackPage(QBoxLayout *v) {
    const core::Id id = m_pick.track;
    m_title = QString::fromStdString(m_project.get<core::Track>(id)->name);
    m_fill.push_back([this, id] { if (const auto t = m_project.get<core::Track>(id)) m_title = QString::fromStdString(t->name); });
    const auto get = [id](auto f) { return [id, f](const core::Project &p) -> std::optional<double> { const auto t = p.get<core::Track>(id); return t ? std::optional(double(f(*t))) : std::nullopt; }; };
    const auto set = [id](std::function<void(core::Track &, double)> f) { return [id, f](core::Project &p, double x) { if (const auto t = p.get<core::Track>(id)) { core::Track n = *t; f(n, x); p.put(n); } }; };
    amount(v, tx("sound.balance"), {-100, 100, 1, 0, {}, {}, {}}, "step.track.balance", get([](const core::Track &t) { return t.balance; }), set([](core::Track &t, double x) { t.balance = int(x); }), 46, tx("sound.balance.tip"));
    improve(v);
    v->addSpacing(5 - 6);
    const auto lead = [id](const core::Project &p) { const auto t = p.get<core::Track>(id); return t ? core::leadOf(p, *t) : nullptr; };
    if (auto *in = section(v, QStringLiteral("duck"), tx("sound.duck"), [lead](const core::Project &p) { const auto t = lead(p); return t ? QString::fromStdString(t->name) : tx("sound.no"); })) {
        auto *r = line(in, tx("duck.under"));
        const std::vector<core::Id> can = core::leadsFor(m_project, id);
        QStringList names{tx("duck.nobody")};
        for (const core::Id &k : can) names << QString::fromStdString(m_project.get<core::Track>(k)->name);
        auto *box = new ComboBox(tx("duck.under"), names);
        box->setToolTip(tx("duck.under.tip"));
        r->addWidget(box, 1);
        box->onChange = [this, id, can](int i) { edit("step.duck", [&](core::Project &p) { core::Track t = *p.get<core::Track>(id); t.duck.under = i ? can[std::size_t(i - 1)] : core::Id{}; p.put(t); }); };
        m_fill.push_back([this, box, can, lead] { const auto t = lead(m_project); int at = 0; for (std::size_t k = 0; t && k < can.size(); ++k) if (can[k] == t->id) at = int(k) + 1; box->setShown({}, at, false); });
        if (lead(m_project)) {
            const auto part = [&](const char *name, const char *tip, double max, double min, double step, int decimals, const char *unit, auto read, std::function<void(core::Ducking &, double)> write) {
                amount(in, tx(name), {min, max, step, decimals, tx(unit), {}, {}}, "step.duck.set", get([read](const core::Track &t) { return read(t.duck); }), set([write](core::Track &t, double x) { write(t.duck, x); }), 58, tx(tip));
            };
            part("duck.by", "duck.by.tip", 40, 0, 1, 0, "unit.db", [](const core::Ducking &d) { return -d.by; }, [](core::Ducking &d, double x) { d.by = -x; });
            part("duck.fall", "duck.fall.tip", 2, 0, .01, 2, "unit.s", [](const core::Ducking &d) { return d.fall / 1000.; }, [](core::Ducking &d, double x) { d.fall = qRound(x * 1000); });
            part("duck.rise", "duck.rise.tip", 3, 0, .01, 2, "unit.s", [](const core::Ducking &d) { return d.rise / 1000.; }, [](core::Ducking &d, double x) { d.rise = qRound(x * 1000); });
            part("duck.sense", "duck.sense.tip", 90, 10, 1, 0, "unit.percent", [](const core::Ducking &d) { return d.sense; }, [](core::Ducking &d, double x) { d.sense = int(x); });
            part("duck.pause", "duck.pause.tip", 3, 0, .01, 2, "unit.s", [](const core::Ducking &d) { return d.pause / 1000.; }, [](core::Ducking &d, double x) { d.pause = qRound(x * 1000); });
        }
        auto *l = new Label(tx("duck.note"), 12.5, 400, kGray);
        l->setWrap(1.45);
        in->addWidget(l);
    }
    effects(v, QStringLiteral("trackFx"), tx("sound.fx"), id);
}

void SoundTab::outputPage(QBoxLayout *v) {
    m_title = tx("sound.output");
    const Range volume{-100.1, core::kLoudest, .5, 1, tx("unit.db"), [](double db) { return core::sliderPlace(db); }, [](double k) { const double db = core::sliderDb(k); return std::isfinite(db) ? db : -100.1; }};
    amount(v, tx("sound.volume"), volume, "step.output.volume", [](const core::Project &p) -> std::optional<double> { const double db = core::decibels(p.settings()->volume); return std::isfinite(db) ? std::round(db * 10) / 10 : -100.1; },
           [](core::Project &p, double db) { core::ProjectSettings s = *p.settings(); s.volume = core::gainOf(db); p.put(s); });
    if (auto *in = section(v, QStringLiteral("loudness"), tx("loudness.title"), {})) {
        const auto row = [&](const char *name, std::function<QString()> text, bool lufs) {
            auto *h = line(in, tx(name));
            auto *b = new Label({}, 13);
            b->setAlignment(Qt::AlignCenter);
            b->setObjectName(tx(name));                        // имя строки — у надписи слева
            auto *box = new QWidget;                           // серая плашка, как у полей
            box->setFixedSize(lufs ? 58 : 70, 28);
            box->setAutoFillBackground(true);
            QPalette q = box->palette();
            q.setColor(QPalette::Window, QColor(0x2d, 0x2d, 0x2d));
            box->setPalette(q);
            b->setParent(box);
            b->setGeometry(0, 0, box->width(), 28);
            h->addWidget(box);
            if (lufs) h->addWidget(new Label(QStringLiteral("LUFS"), 13, 400, kGray));
            h->addStretch();
            const auto put = [b, text] { b->setText(text()); };
            m_numbers.push_back(put);
            put();
        };
        const auto say_ = [](const std::optional<double> &x) { return x ? number(*x, 1) : QStringLiteral("—"); };
        const auto peak = [](double p) { return p > 0 ? tx("level.db").arg(number(core::decibels(p), 1)) : QStringLiteral("—"); };
        if (m_measured) {
            row(m_measured->part ? "loudness.part" : "loudness.all", [this, say_] { return m_measured ? say_(m_measured->lufs) : QString(); }, true);
            row("loudness.peak", [this, peak] { return m_measured ? peak(m_measured->peak) : QString(); }, false);
        } else {
            row("loudness.now", [this, say_] { return say_(m_now); }, true);
            row("loudness.start", [this, say_] { return say_(m_whole); }, true);
            row("loudness.peak", [this, peak] { return peak(m_peak); }, false);
        }
        auto *b = flat(tx(m_measured ? "loudness.again" : "loudness.measure"), nullptr);
        b->setFontSize(13, 400);
        connect(b, &QAbstractButton::clicked, this, [this] { if (onMeasure) onMeasure(); });
        in->addWidget(b);
    }
    effects(v, QStringLiteral("outputFx"), tx("sound.fx"), core::ProjectSettings::kId);
}

void SoundTab::buildRight() {
    auto *page = static_cast<QVBoxLayout *>(m_right->layout());
    clear(page);
    m_fill.clear();
    m_numbers.clear();
    m_title.clear();
    using P = core::SoundPick;
    const bool there = (m_pick.what == P::Clips && !m_pick.clips.empty() && m_project.get<core::Clip>(m_pick.clips.front())) || (m_pick.what == P::Track && m_project.get<core::Track>(m_pick.track)) || (m_pick.what == P::Output && core::hasSounds(m_project));
    if (!there) m_pick = {};
    m_body = new QWidget;
    auto *v = new QVBoxLayout(m_body);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(page->spacing());
    if (m_pick.what == P::None) {
        auto *l = new Label(tx("sound.right"), 13, 400, kGray);
        l->setAlignment(Qt::AlignCenter);
        l->setWrap(1.45);
        v->addStretch();
        auto *h = new QHBoxLayout;
        h->setContentsMargins(30, 0, 30, 0);
        h->addWidget(l);
        v->addLayout(h);
        v->addStretch();
    } else {
        auto *title = new Label({}, 13, 600);
        title->setFixedHeight(28);
        title->setElide(true);
        v->addWidget(title);
        if (m_pick.what == P::Clips) clipPage(v); else if (m_pick.what == P::Track) trackPage(v); else outputPage(v);
        m_fill.push_back([this, title] { title->setText(m_title); title->setToolTip(m_title); });
        v->addStretch();
    }
    page->addWidget(m_body, 1);
    m_built = signature();
    fill();
}

void SoundTab::heard(const sound::Heard &h, double seconds, bool playing) {
    for (int i = 0; i < m_strips.size(); ++i) {
        const auto t = std::find_if(h.tracks.begin(), h.tracks.end(), [&](const sound::TrackPeak &x) { return x.track == m_tracks[std::size_t(i)]; });
        m_strips[i]->step(t == h.tracks.end() ? 0 : t->left, t == h.tracks.end() ? 0 : t->right, seconds, playing);
    }
    m_output->step(h.left, h.right, seconds, playing);
    m_shownAt += seconds;
    if (m_shownAt < .1 && playing) return;                     // числа — 10 раз в секунду: чаще не прочесть
    m_shownAt = 0;
    m_now = h.now;
    m_whole = h.whole;
    m_peak = h.peak;
    m_output->setLoudness(m_whole);
    for (const auto &f : m_numbers) f();
}

void SoundTab::setMeasured(const std::optional<double> &lufs, double truePeak, bool part) {
    m_measured = truePeak < 0 ? std::nullopt : std::optional(Whole{lufs, truePeak, part});       // меньше нуля — забыть
    if (m_pick.what == core::SoundPick::Output) buildRight();
}

void SoundTab::setStreams(const std::string &path, QStringList names, int channels) {
    m_inside[path] = {std::move(names), channels};
    if (m_pick.what == core::SoundPick::Clips && signature() != m_built) buildRight();
}
