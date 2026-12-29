#include "soundtab.h"
#include "betterwindow.h"
#include "compound.h"
#include "options.h"
#include "popup.h"
#include "sequence.h"
#include "timelinepanel.h"
#include "tracks.h"
#include "splitting.h"
#include <QBoxLayout>
#include <QLocale>
#include <QMouseEvent>
#include <QPainterPath>
#include <QScrollArea>
#include <cmath>
#include <limits>
#include <QApplication>
#include <QLineEdit>

using namespace theme;
using namespace board;

namespace {
constexpr int kSide = 8, kIn = 10, kButtonW = 24;              // kIn — поле у ползунка
QString number(double v, int decimals) { QString s = QLocale(QLocale::Russian).toString(std::abs(v), 'f', decimals); return (v < 0 && std::round(std::abs(v) * std::pow(10, decimals)) > 0 ? QStringLiteral("−") : QString()) + s; }
QString decibels(double db) { return tx("level.db").arg(!std::isfinite(db) ? QStringLiteral("−∞") : std::abs(db - std::round(db)) < .05 ? number(db, 0) : number(db, 1)); }
const char *effectName(core::SoundFx t) {
    static const char *const names[] = {"fx.equalizer", "fx.compressor", "fx.denoise", "fx.deess", "fx.gain", "fx.limiter", "fx.plugin"};
    return names[int(t)];
}
QString nameOf(const core::SoundEffect &e) { return e.plugin ? QString::fromStdString(e.plugin->name) : tx(effectName(e.type)); }
const char *const kKinds[] = {"content.voice", "content.music", "content.sounds", "content.mix"};       // по порядку SoundKind
// «0,4», «0», «1,25»: лишние нули не видны. До 0,02 с — это защита от щелчка на краю, а не вход
QString seconds(std::int64_t t) {
    if (t <= core::kFlicks / 50) return QStringLiteral("0");
    QString s = number(double(t) / double(core::kFlicks), 2);
    while (s.endsWith(u'0')) s.chop(1);
    if (s.endsWith(u',')) s.chop(1);
    return s;
}

// Кнопка во всю ширину: слева что делает, справа серым — что уже выбрано
class WideButton : public Control {
public:
    explicit WideButton(const QString &name) { setText(name); setAccessibleName(name); setFixedHeight(28); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed); }
    void setRight(const QString &s) { if (s != m_side) { m_side = s; update(); } }       // серым справа: «Диктор»
    QString right() const { return m_side; }
    void setOpened(bool on) { if (on != m_open) { m_open = on; update(); } }             // его окно открыто

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (dim()) p.setOpacity(kDisabled);
        round(p, rect(), 5, QColor(down() ? kButtonDown : hot() ? kButtonHover : kButton));
        const int side = m_side.isEmpty() ? 0 : int(textWidth(m_side, inter())) + 8;
        theme::text(p, rect().adjusted(10, 0, -10 - side, 0), Qt::AlignLeft | Qt::AlignVCenter, text(), inter(), QColor(kText), true);
        if (side) theme::text(p, rect().adjusted(10, 0, -10, 0), Qt::AlignRight | Qt::AlignVCenter, m_side, inter(), QColor(kGray));
        if (ring() || m_open) innerLine(p, rect(), 5, 1.5, QColor(kAccent));
    }

private:
    bool m_open = false;
    QString m_side;
};
}  // namespace

// ---------------------------------------------------------------- полоса дорожки

SoundStrip::SoundStrip(bool output, QWidget *parent) : QWidget(parent), m_output(output) {
    setMouseTracking(true);
    setFixedHeight(kHigh);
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
    update(0, kSlide - 3, width(), kHigh - kSlide + 3);
    return m_needle[0].level() > sound::Needle::kFloor || m_needle[1].level() > sound::Needle::kFloor;
}

QString SoundStrip::text() const {
    return decibels(m_drag ? m_live : core::decibels(m_volume));
}

QString SoundStrip::loudness() const { return tx("sound.lufs").arg(m_lufs ? number(*m_lufs, 1) : QStringLiteral("—")); }

QRect SoundStrip::button(Part p) const { return {width() - kSide - kButtonW - (p == Solo ? kButtonW + 6 : 0), 7, kButtonW, 22}; }

SoundStrip::Part SoundStrip::at(const QPoint &p) const {
    if (!rect().contains(p)) return None;
    if (!m_output) for (const Part b : {Solo, Mute}) if (button(b).contains(p)) return b;
    if (valueRect().adjusted(-6, 0, 6, 0).contains(p)) return Value;
    return p.y() >= kSlide ? Slide : Name;
}

QRect SoundStrip::valueRect() const {
    const int right = m_output ? width() - kSide : button(Solo).left() - 10, w = int(std::ceil(textWidth(text(), inter(12.5)))) + 2;
    return {right - w, 5, w, 24};
}

void SoundStrip::askValue() {
    if (m_field || (refuse && refuse())) return;
    const double db = core::decibels(m_volume);
    m_field = new NumberField(tx("sound.volume"), std::isfinite(db) ? db : -100.1, -100.1, core::kLoudest, 1, this);
    m_field->setUnit(tx("unit.db"));
    m_field->setStep(.5);
    const QRect r = valueRect();
    m_field->setGeometry(r.right() - 65, 3, 70, 24);
    m_field->onChange = [this](double v) { if (onVolume) onVolume(v <= -100.05 ? -std::numeric_limits<double>::infinity() : v, true); };
    m_field->installEventFilter(this);
    m_field->setVisible(true);
    m_field->setFocus();
    m_field->selectAll();
}

bool SoundStrip::eventFilter(QObject *o, QEvent *e) {
    if (o != m_field) return QWidget::eventFilter(o, e);
    const int key = e->type() == QEvent::KeyPress ? static_cast<QKeyEvent *>(e)->key() : 0;
    const bool enter = key == Qt::Key_Return || key == Qt::Key_Enter, out = e->type() == QEvent::FocusOut && static_cast<QFocusEvent *>(e)->reason() != Qt::PopupFocusReason;
    if (!enter && !out && key != Qt::Key_Escape) return false;
    NumberField *f = m_field;
    m_field = nullptr;                                         // уход фокуса придёт сюда же
    f->removeEventFilter(this);
    if (key != Qt::Key_Escape) f->commit();
    f->onChange = {};
    f->hide();
    f->deleteLater();
    update();
    return key != 0;
}

void SoundStrip::mousePressEvent(QMouseEvent *e) {
    if (e->button() == Qt::RightButton && onMenu) return onMenu(e->globalPosition().toPoint());
    if (e->button() != Qt::LeftButton) return e->ignore();
    if (QWidget *f = QApplication::focusWidget()) f->clearFocus();         // набранное число — тому, что выбрано сейчас
    m_down = at(e->position().toPoint());
    m_lastX = e->position().toPoint().x();
    if (m_down == Slide) {
        for (auto &n : m_needle) n.clear();                    // красный конец погас
        update();
        m_wheel = true;
        m_place = core::sliderPlace(core::decibels(m_volume));
        // Нажали мимо бегунка — он встаёт под мышь; за сам бегунок — едет от своего места
        const double wide = qMax(1, width() - 2 * kIn), want = qBound(0., (m_lastX - kIn) / wide, 1.);
        if (std::abs(want - m_place) * wide > 9 && !(refuse && refuse())) {
            m_drag = true;
            m_place = want;
            m_live = core::sliderDb(m_place);
            if (onPick) onPick();
            if (onVolume) onVolume(m_live, false);
            return;
        }
    }
    if (onPick) onPick();                                      // тронули — она и текущая
}

void SoundStrip::mouseMoveEvent(QMouseEvent *e) {
    const QPoint p = e->position().toPoint();
    if (m_down == Slide && p.x() != m_lastX) {
        if (!m_drag && refuse && refuse()) { m_down = None; return; }
        m_drag = true;
        m_place = qBound(0., m_place + double(p.x() - m_lastX) / qMax(1, width() - 2 * kIn) * (e->modifiers() & Qt::ControlModifier ? .1 : 1), 1.);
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
    setCursor(now == Value ? Qt::IBeamCursor : Qt::ArrowCursor);
    setToolTip(now == Solo ? tx("track.solo") : now == Mute ? tx(m_muted ? "track.muted" : "track.mute.here") : now == Slide ? decibels(core::decibels(m_volume)) : now == Value ? tx("sound.value.tip") : now == Name && m_output ? tx("sound.lufs.tip") : now == Name ? m_name : QString());
    update();
}

void SoundStrip::mouseReleaseEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton) return;
    const Part was = std::exchange(m_down, None);
    if (std::exchange(m_drag, false)) { if (onVolume) onVolume(m_live, true); update(); return; }
    if (was != at(e->position().toPoint())) return;
    if (was == Value) return askValue();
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
    const QColor back = m_picked ? QColor(0x1f, 0x33, 0x54) : QColor(kPanel);
    if (m_picked) round(p, rect(), 5, back);
    const int right = m_output ? width() - kSide : button(Solo).left() - 10;
    const QString value = text();
    const qreal w = textWidth(value, inter(12.5));
    theme::text(p, QRectF(kSide, 5, right - w - 6 - kSide, 26), Qt::AlignLeft | Qt::AlignVCenter, m_name, inter(13, m_output ? 600 : 400), QColor(kText), true);
    theme::text(p, QRectF(right - w - 1, 5, w + 2, 26), Qt::AlignRight | Qt::AlignVCenter, value, inter(12.5), QColor(kGray));
    // Измеренная громкость — рядом и тише: место у децибел своё, числа не подменяют друг друга
    if (m_output && m_lufs) theme::text(p, QRectF(kSide, 5, right - w - 12 - kSide, 26), Qt::AlignRight | Qt::AlignVCenter, loudness(), inter(11.5), QColor(0x8a, 0x8a, 0x8a));
    if (!m_output) for (const Part b : {Solo, Mute}) {
        const QRect r = button(b);
        const bool on = b == Solo ? m_solo : m_muted;
        const QColor fill = !on ? QColor(kButton) : b == Solo ? QColor(0xff, 0xd1, 0x5c) : QColor(0x7a, 0x2d, 0x30), ink = !on ? QColor(kText) : b == Solo ? QColor(0x1b, 0x1b, 0x1b) : QColor(0xff, 0xc9, 0xc9);
        round(p, r, 4, m_over == b ? fill.lighter(on ? 108 : 130) : fill);
        if (b == Mute) iconCentered(p, m_muted ? QStringLiteral("spkx") : QStringLiteral("spk"), r, 14, ink);
        else if (m_letter) theme::text(p, r, Qt::AlignCenter, QStringLiteral("S"), inter(12, 600), ink);
        else iconCentered(p, QStringLiteral("head"), r, 15, ink);
    }
    // Две полоски: зелёное до −12 дБ, жёлтое до −3, дальше красное
    constexpr double kSpan = sound::Needle::kTop - sound::Needle::kFloor;
    const double wide = width() - 2 * kIn;
    const auto x = [&](double db) { return kIn + wide * qBound(0., (db - sound::Needle::kFloor) / kSpan, 1.); };
    p.setPen(Qt::NoPen);
    for (int c = 0; c < 2; ++c) {
        const auto &n = m_needle[std::size_t(c)];
        const double y = 31 + c * 4;
        round(p, QRectF(kIn, y, wide, 3), 1.5, QColor(0x3a, 0x3a, 0x3a));
        QPainterPath shape;
        shape.addRoundedRect(QRectF(kIn, y, wide, 3), 1.5, 1.5);
        p.save();
        p.setClipPath(shape);
        const double level = n.level(), stops[] = {sound::Needle::kFloor, -12, -3, sound::Needle::kTop};
        const QColor dull(0x6a, 0x6a, 0x6a), colors[] = {m_heard ? QColor(0x3e, 0xcf, 0x8e) : dull, m_heard ? QColor(0xff, 0xd1, 0x5c) : dull, m_heard ? QColor(0xf2, 0x55, 0x5a) : dull};
        for (int k = 0; k < 3; ++k) if (level > stops[k]) p.fillRect(QRectF(QPointF(x(stops[k]), y), QPointF(x(std::min(level, stops[k + 1])), y + 3)), colors[k]);
        if (n.over()) p.fillRect(QRectF(kIn + wide - 6, y, 6, 3), colors[2]);
        p.restore();
    }
    const double place = core::sliderPlace(m_drag ? m_live : core::decibels(m_volume));
    const QPointF at(kIn + wide * place + .5, 34.5);
    p.setBrush(back);
    p.drawEllipse(at, 8.5, 8.5);
    p.setBrush(QColor(kKnob));
    p.drawEllipse(at, 6.5, 6.5);
}

// ---------------------------------------------------------------- строка эффекта

// Выключатель, имя, настройки; под мышью — ещё точки, за которые строку переставляют, и крестик. Правая кнопка — меню
class SoundTab::EffectRow : public QWidget {
public:
    EffectRow(const core::SoundEffect &e, bool locked, const QString &trouble) : m_switch(new Switch(nameOf(e), this)), m_name(nameOf(e)), m_trouble(trouble), m_locked(locked) {
        setFixedHeight(trouble.isEmpty() ? 28 : 34);
        setAttribute(Qt::WA_Hover);
        setAccessibleName(m_name);
        m_switch->setChecked(e.on);
        m_switch->setEnabled(!locked);
        m_gear = new Button(Button::Tool, {}, QStringLiteral("sliders"), this);
        m_gear->setAccessibleName(tx("fx.window"));
        m_gear->setToolTip(tx("fx.window"));
        m_gear->setColor(QColor(kGray));
        m_cross = new Button(Button::Tool, {}, QStringLiteral("x"), this);
        m_cross->setIconSize(13);
        m_cross->setColor(QColor(kGray));
        m_cross->setAccessibleName(tx("fx.away"));
        m_cross->setToolTip(tx("fx.away"));
        m_cross->hide();
        connect(m_cross, &QAbstractButton::clicked, this, [this] { if (onDrop) onDrop(); });
        connect(m_gear, &QAbstractButton::clicked, this, [this] { if (onOpen) onOpen(); });
        if (!trouble.isEmpty()) {
            m_gear->hide();
            m_retry = new Button(Button::Link, tx("fx.retry"), {}, this);
            m_retry->setPadding(0, 0);
            connect(m_retry, &QAbstractButton::clicked, this, [this] { if (onRetry) onRetry(); });
        }
    }
    static constexpr int kPad = 6;                             // подсветка строки шире её самой
    Switch *onOff() const { return m_switch; }
    std::function<void(const QPoint &)> onMenu;
    std::function<void(int by)> onMove;                        // на сколько строк
    std::function<void()> onOpen, onRetry, onDrop;

protected:
    int shift() const { return kPad + (m_hot ? 17 : 0); }
    void place() {
        m_switch->setGeometry(shift(), (height() - 16) / 2, 26, 16);
        m_gear->setGeometry(width() - kPad - 20, (height() - 24) / 2, 24, 24);
        m_cross->setGeometry(width() - kPad - 16 - 8 - 22, (height() - 26) / 2, 22, 26);
        m_cross->setVisible(m_hot && !m_retry);
        if (m_retry) m_retry->setGeometry(width() - kPad - m_retry->sizeHint().width(), (height() - 28) / 2, m_retry->sizeHint().width(), 28);
        update();
    }
    void resizeEvent(QResizeEvent *) override { place(); }
    void enterEvent(QEnterEvent *) override { m_hot = !m_locked; place(); }
    void leaveEvent(QEvent *) override { m_hot = false; place(); }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        if (m_hot || m_held) {
            round(p, rect(), 5, m_held ? QColor(0x3a, 0x3a, 0x3a) : QColor(kButton));
            p.setBrush(QColor(0x8a, 0x8a, 0x8a));
            p.setPen(Qt::NoPen);
            for (int i = 0; i < 6; ++i) p.drawEllipse(QPointF(kPad + 1 + i % 2 * 4, height() / 2. - 4 + i / 2 * 4), 1, 1);
        }
        if (m_held) innerLine(p, rect(), 4, 1.5, QColor(kAccent));
        const double left = shift() + 26 + 8, wide = width() - left - kPad - (m_retry ? m_retry->width() + 8 : m_hot ? 16 + 8 + 22 + 4 : 16 + 8);
        if (m_locked) p.setOpacity(kDisabled);
        if (m_trouble.isEmpty()) theme::text(p, QRectF(left, 0, wide, height()), Qt::AlignLeft | Qt::AlignVCenter, m_name, inter(), QColor(kText), true);
        else {
            theme::text(p, QRectF(left, 1, wide, 16), Qt::AlignLeft | Qt::AlignVCenter, m_name, inter(), QColor(0xff, 0x8a, 0x80), true);
            theme::text(p, QRectF(left, 17, wide, 15), Qt::AlignLeft | Qt::AlignVCenter, m_trouble, inter(12), QColor(kGray), true);
        }
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() == Qt::RightButton && onMenu && !m_locked) return onMenu(e->globalPosition().toPoint());
        m_from = e->button() == Qt::LeftButton && !m_locked ? e->globalPosition().toPoint().y() : -1;
    }
    void mouseDoubleClickEvent(QMouseEvent *e) override { if (e->button() == Qt::LeftButton && !m_retry && onOpen) onOpen(); else if (m_retry && onRetry) onRetry(); }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (m_from < 0) return;
        const int by = e->globalPosition().toPoint().y() - m_from;
        if (!m_held) {
            if (std::abs(by) < 5) return;
            m_rows.clear();
            for (QObject *o : parentWidget()->children()) if (auto *r = dynamic_cast<EffectRow *>(o); r && r->isVisible()) m_rows << r;
            std::sort(m_rows.begin(), m_rows.end(), [](const EffectRow *a, const EffectRow *b) { return a->y() < b->y(); });
            m_tops.clear();
            for (const EffectRow *r : m_rows) m_tops << r->y();
            m_mine = m_to = int(m_rows.indexOf(this));
            m_held = true;
            raise();
        }
        const int top = m_tops[m_mine], low = m_tops.last() + m_rows.last()->height() - height();
        move(x(), qBound(m_tops.first(), top + by, qMax(top, low)));
        const int middle = y() + height() / 2;
        int to = 0;
        for (int i = 0; i < m_rows.size(); ++i) if (i != m_mine && m_tops[i] + m_rows[i]->height() / 2 < middle) ++to;
        if (to != m_to) {
            m_to = to;
            const int step = height() + 5;
            for (int i = 0; i < m_rows.size(); ++i) if (i != m_mine) m_rows[i]->move(m_rows[i]->x(), m_tops[i] + (i > m_mine && i <= to ? -step : i < m_mine && i >= to ? step : 0));
        }
        update();
    }
    void mouseReleaseEvent(QMouseEvent *) override {
        m_from = -1;
        if (!std::exchange(m_held, false)) return;
        for (int i = 0; i < m_rows.size(); ++i) m_rows[i]->move(m_rows[i]->x(), m_tops[i]);
        const int by = m_to - m_mine;
        m_rows.clear();
        update();
        if (by && onMove) onMove(by);
    }

private:
    Switch *m_switch;
    Button *m_gear, *m_cross, *m_retry = nullptr;
    const QString m_name, m_trouble;
    const bool m_locked;
    bool m_hot = false, m_held = false;                        // held — строку несут
    int m_from = -1, m_mine = 0, m_to = 0;                     // где стояла и куда встанет
    QList<EffectRow *> m_rows;
    QList<int> m_tops;
};

void setVoice(core::Project &p, const core::SoundPick &pick, const core::VoiceUse &u) {
    if (pick.what == core::SoundPick::Clips) core::changeClips(p, pick.clips, [&](core::Clip &c) { c.voice = u; });
    else if (const auto t = p.get<core::Track>(pick.track)) { core::Track n = *t; n.voice = u; p.put(n); }
}

// ---------------------------------------------------------------- вкладка

SoundTab::SoundTab(SidePanel &left, SidePanel &right, Settings &settings, QObject *parent) : Board(settings, QStringLiteral("soundOpen"), right.page(Tab::Sound), parent) {
    m_left = left.page(Tab::Sound);
    buildLeft();
    buildRight();
}

void SoundTab::buildLeft() {
    // Кнопки уже стоят первыми; под ними — либо «Звука пока нет», либо дорожки и общий выход
    auto *v = static_cast<QVBoxLayout *>(m_left->layout());
    m_empty = m_left->findChild<QWidget *>(QStringLiteral("empty"));
    m_list = new QWidget;
    auto *l = new QVBoxLayout(m_list);
    l->setContentsMargins(0, 8, 0, 0);
    l->setSpacing(6);
    addWide(v, m_list, 4, 1);
    // Дорожек много — прокручиваются они, «Общий выход» стоит на месте
    auto *scroll = new QScrollArea;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFocusPolicy(Qt::NoFocus);
    scroll->setMinimumHeight(SoundStrip::kHigh * 3 / 2);       // видно, что ниже есть ещё
    m_tracksBox = new QWidget;
    auto *t = new QVBoxLayout(m_tracksBox);
    t->setContentsMargins(0, 0, 0, 0);
    t->setSpacing(0);
    scroll->setWidget(m_tracksBox);
    l->addWidget(scroll, 1);
    auto *line = new QHBoxLayout;
    line->setContentsMargins(4, 0, 4, 0);
    line->addWidget(new Rule(0));
    l->addLayout(line);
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
    l->addWidget(m_output);
    m_list->hide();
}


std::optional<core::SoundKind> SoundTab::content() const {
    if (m_pick.what == core::SoundPick::Track) return core::trackContent(m_project, m_pick.track, speechIn);
    return core::contentOf(m_project, m_pick.clips, speechIn);
}

bool SoundTab::openDetails() const { for (const QJsonValue &v : m_settings.value(m_key).toArray()) if (v.toString() == u"duck") return true; return false; }

QString SoundTab::hint() const {
    using P = core::SoundPick;
    if (m_places) return tx("hint.sound.place");
    if (m_pick.what == P::None) return tx("hint.sound");
    if (m_pick.what == P::Output) return tx("hint.sound.output");
    if (m_pick.what == P::Joint) return tx("hint.sound.joint");
    if (m_pick.what == P::Clips && m_pick.clips.size() > 1) return tx("hint.sound.many");
    if (m_pick.what == P::Track) if (const auto t = m_project.get<core::Track>(m_pick.track); t && core::leadOf(m_project, *t)) return tx("hint.sound.duck");
    if (m_pick.what == P::Clips && content() == core::SoundKind::Mix) return tx("hint.sound.mix");
    return tx("hint.sound.clip");
}

// Из чего сейчас сложена правая панель: то же — строить заново не нужно
std::string SoundTab::signature() const {
    std::string s = std::to_string(int(m_pick.what));
    const auto chain = [&](const core::SoundChain &c) { for (const auto &e : c) s += "/" + std::to_string(e.id) + ":" + std::to_string(int(e.type)) + (e.on ? "+" : "-"); };
    const auto kind = [&] { const auto k = content(); s += "k" + std::to_string(k ? int(*k) : 0); };
    if (m_pick.what == core::SoundPick::Clips) {
        s += "|" + std::to_string(m_pick.clips.size());
        bool channels = false;
        for (const auto &id : m_pick.clips) if (const auto c = m_project.get<core::Clip>(id)) { channels = channels || c->channels != core::Channels::Both; if (const auto t = m_project.get<core::Track>(c->track)) s += t->locked ? "L" : "l"; }
        if (channels) s += "c";
        kind();
        if (const auto c = m_project.get<core::Clip>(m_pick.clips.front())) { s += c->id.text() + c->media.text(); chain(c->sounds); if (const auto m = m_project.get<core::Media>(c->media)) if (const auto i = m_inside.find(m->path); i != m_inside.end()) s += "s" + std::to_string(i->second.names.size()); }
    } else if (m_pick.what == core::SoundPick::Track) {
        if (const auto t = m_project.get<core::Track>(m_pick.track)) {
            s += t->id.text() + (t->locked ? "L" : "l") + (t->balance ? "b" : "-");
            chain(t->sounds);
            kind();
            s += core::leadOf(m_project, *t) ? "d" : "n";
            for (const auto &id : core::leadsFor(m_project, t->id)) s += id.text() + m_project.get<core::Track>(id)->name;
        }
    } else if (m_pick.what == core::SoundPick::Joint) s += m_pick.track.text();
    else if (m_pick.what == core::SoundPick::Output) { chain(m_project.settings()->sounds); s += m_measured ? "m" : "-"; }
    for (const QJsonValue &v : m_settings.value(m_key).toArray()) s += "o" + v.toString().toStdString();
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
        auto *l = static_cast<QVBoxLayout *>(m_tracksBox->layout());
        clear(l);
        m_strips.clear();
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
            l->addWidget(s);
            m_strips << s;
        }
        l->addStretch();
    }
    for (int i = 0; i < m_strips.size(); ++i) if (const auto t = p.get<core::Track>(m_tracks[std::size_t(i)])) { m_strips[i]->set(*t, pick.what == core::SoundPick::Track && pick.track == t->id); bool alone = false; p.each<core::Track>([&](const core::Track &x) { alone = alone || (x.solo && x.type == int(core::TrackType::Audio)); }); m_strips[i]->setHeard(!t->muted && (!alone || t->solo)); }
    m_output->setOutput(p.settings()->volume, pick.what == core::SoundPick::Output);
    // Справа: те же строки — только новые числа
    if (const std::string now = signature(); now != m_built) buildRight(); else fill();
}

// Имя, «Что в звуке» и динамик; у дорожки — «вся дорожка». Заперта — справа замок
QHBoxLayout *SoundTab::head(QBoxLayout *v, bool clip, bool locked) {
    auto *h = new QHBoxLayout;
    h->setContentsMargins(0, 0, clip && !locked ? -6 : 0, 0);
    h->setSpacing(0);
    auto *title = new Label({}, 13, 600);
    title->setFixedHeight(28);
    title->setElide(true);
    h->addWidget(title, 1);
    m_fill.push_back([this, title] { title->setText(m_title); title->setToolTip(m_title); });
    if (m_pick.what == core::SoundPick::Track) { h->addSpacing(8); h->addWidget(new Label(tx("sound.whole"), 13, 400, kGray)); }
    // У запертой обе кнопки видны, но щелчок только напомнит про замок
    const auto shut = [this, locked] { if (locked && say) say(tx("sound.locked.title"), tx("sound.locked")); return locked; };
    if (clip) {
        auto *kind = new Button(Button::Menu, {}, QStringLiteral("dn"));
        kind->setAccessibleName(tx("sound.content"));
        kind->setToolTip(tx("sound.content"));
        kind->setIconRight();
        kind->setIconSize(14);
        kind->setGap(4);
        kind->setPadding(6, 4);
        kind->setFontSize(13, 400);
        kind->setColor(QColor(kGray));
        kind->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        connect(kind, &QAbstractButton::pressed, this, [this, kind, shut] {
            if (shut()) return kind->setDown(false);
            auto *m = new Menu(kind);
            m->setAttribute(Qt::WA_DeleteOnClose);
            const auto now = content();
            for (int k = 0; k < 4; ++k) {
                const auto to = core::SoundKind(k + 1);
                MenuItem i;
                i.text = tx(kKinds[k]);
                i.checked = now == to;
                i.run = [this, to] { edit("sound.content", [&](core::Project &p) { core::changeClips(p, m_pick.clips, [&](core::Clip &c) { c.content = to; }); }); };
                m->add(i);
            }
            m->setChecks(true);
            m->setMinWidth(220);
            connect(m, &Menu::closed, kind, [kind] { kind->setDown(false); });
            m->popupAt(kind->mapToGlobal(QPoint(kind->width() - 220, kind->height() + 4)), kind->mapToGlobal(QPoint(0, -4)).y());
        });
        m_fill.push_back([this, kind] { const auto k = content(); kind->setText(k ? tx(kKinds[int(*k) - 1]) : tx("sound.differs")); kind->updateGeometry(); });
        h->addSpacing(2);
        h->addWidget(kind);
        h->addSpacing(4);
        auto *speaker = new Button(Button::Tool, {}, QStringLiteral("spk"));
        speaker->setFixedSize(28, 28);
        speaker->setAccessibleName(tx("sound.clip.off"));
        h->addWidget(speaker);
        const auto off = [this] { bool all = !m_pick.clips.empty(); for (const core::Id &id : m_pick.clips) if (const auto c = m_project.get<core::Clip>(id)) all = all && c->off; return all; };
        connect(speaker, &QAbstractButton::clicked, this, [this, off, shut] { if (!shut()) edit("step.mute", [&](core::Project &p) { core::changeClips(p, m_pick.clips, [on = off()](core::Clip &c) { c.off = !on; }); }); });
        m_fill.push_back([speaker, off] {
            const bool on = off();
            speaker->setIconName(on ? QStringLiteral("spkx") : QStringLiteral("spk"));
            speaker->setFill(on ? QColor(0x7a, 0x2d, 0x30) : QColor());
            speaker->setColor(on ? QColor(0xff, 0xc9, 0xc9) : QColor());
            speaker->setToolTip(tx(on ? "sound.clip.on" : "sound.clip.off"));
        });
    }
    if (locked) {
        h->addSpacing(clip ? 2 : 8);
        auto *lock = new Label({}, 13);
        lock->setFixedSize(16, 28);
        lock->setObjectName(QStringLiteral("lock"));
        lock->setToolTip(tx("sound.locked"));
        h->addWidget(lock);
        auto *pic = new Button(Button::Tool, {}, QStringLiteral("lock"), lock);
        pic->setColor(QColor(0xff, 0xd1, 0x5c));
        pic->setAttribute(Qt::WA_TransparentForMouseEvents);
        pic->setFocusPolicy(Qt::NoFocus);
        pic->setGeometry(0, 6, 16, 16);
    }
    v->addLayout(h);
    return h;
}

void SoundTab::buttons(QBoxLayout *v, bool locked) {
    using K = core::SoundKind;
    const auto kind = content();
    const bool track = m_pick.what == core::SoundPick::Track, one = track || m_pick.clips.size() == 1;
    const auto list = [&](const char *name, PlacePopup::Tab tab) {
        auto *b = new ComboBox(tx(name), {});
        b->onOpen = [this, b, tab] { openPlaces(b, tab); };
        b->setEnabled(!locked);
        line(v, tx(name))->addWidget(b, 1);
        m_fill.push_back([this, b, tab] {
            const PlacePopup::Now n = placeNow();
            QString text = tx("sound.differs");
            if (tab == PlacePopup::Where && n.place) text = n.place->kind != core::Place::Auto ? placeWords(n.place->kind) : n.clip && n.trackPlace ? tx("place.auto") : placeWords(core::Place::Plain);
            if (tab == PlacePopup::Who && n.voice) {
                const core::VoiceUse &x = *n.voice;
                text = x.kind == core::Whose::Auto ? n.clip && n.trackVoice ? tx("place.auto") : voiceWords(core::Whose::Own) : !x.changed ? voiceWords(x.kind) : x.kind == core::Whose::Own ? tx("fxset.own") : tx("voice.changed").arg(voiceWords(x.kind));
            }
            b->setShown(text, 0, false);
        });
    };
    if (kind == K::Mix) {
        auto *b = new WideButton(tx("sound.split"));
        b->setObjectName(QStringLiteral("split"));
        v->addWidget(b);
        const auto on = [this, track] { return track ? core::soundsOn(m_project, m_pick.track) : m_pick.clips; };
        connect(b, &QAbstractButton::clicked, this, [this, on, track] { if (onSplit) onSplit(on(), track); });
        m_fill.push_back([this, b, on, locked, one] {
            const auto all = on();
            const bool can = std::any_of(all.begin(), all.end(), [&](const core::Id &id) { return core::canSplit(m_project, id) == core::SplitCan::Yes; });
            b->setText(m_splitting >= 0 ? tx("split.now").arg(qRound(m_splitting * 100)) : tx("sound.split"));
            b->setEnabled(can && m_splitting < 0 && !(one && locked));
            b->setToolTip(can && !(one && locked) ? QString() : tx(locked ? "sound.locked" : "split.compound"));
        });
    }
    if (kind == K::Voice || kind == K::Mix) {
        auto *b = new WideButton(tx("sound.better"));
        b->setObjectName(QStringLiteral("better"));
        v->addWidget(b);
        const auto on = [this, track] { return track ? core::soundsOn(m_project, m_pick.track) : m_pick.clips; };
        connect(b, &QAbstractButton::clicked, this, [this] { if (onBetter && !(refuse && refuse())) onBetter(m_pick); });
        m_fill.push_back([this, b, on, track, locked, one] {
            const auto all = on();
            int done = 0, can = 0;
            QString name;
            bool same = true;
            for (const core::Id &id : all) if (const auto c = m_project.get<core::Clip>(id)) {
                const auto m = m_project.get<core::Media>(c->media);
                if (!m || core::isCompound(*m)) continue;
                ++can;
                if (!c->better) continue;
                const QString w = betterWords(*c->better);
                same = same && (!done++ || w == name);
                name = w;
            }
            // У дорожки видно, сколько кусков ещё не улучшено: добавленные потом сами не улучшаются
            b->setRight(m_bettering >= 0 ? QString() : !done ? QString() : done < can ? track ? tx("better.left").arg(can - done) : tx("sound.differs") : same ? name : tx("sound.differs"));
            b->setOpened(m_betterOpen);
            b->setText(m_bettering >= 0 ? tx("better.now").arg(qRound(m_bettering * 100)) : tx("sound.better"));
            b->setEnabled(can && m_bettering < 0 && !(one && locked));
            b->setToolTip(!can && !all.empty() ? tx("split.compound") : one && locked ? tx("sound.locked") : QString());
        });
    }
    list("sound.where", PlacePopup::Where);
    if (kind == K::Voice) list("sound.who", PlacePopup::Who);
    m_fill.push_back([this] { if (m_places) m_places->setNow(placeNow()); });
}

void SoundTab::setBetterOpen(bool on) { if (on != m_betterOpen) { m_betterOpen = on; fill(); } }
void SoundTab::setBettering(double part) { if (part != m_bettering) { m_bettering = part; fill(); } }

PlacePopup::Now SoundTab::placeNow() const {
    PlacePopup::Now n;
    n.clip = m_pick.what == core::SoundPick::Clips;
    n.who = content() == core::SoundKind::Voice;
    if (!n.clip) {
        if (const auto t = m_project.get<core::Track>(m_pick.track)) { n.place = t->place; n.voice = t->voice; }
        return n;
    }
    bool first = true;
    for (const core::Id &id : m_pick.clips) {
        const auto c = m_project.get<core::Clip>(id);
        const auto t = c ? m_project.get<core::Track>(c->track) : nullptr;
        if (!t) continue;
        n.trackPlace = n.trackPlace || t->place.kind > core::Place::Plain;
        n.trackVoice = n.trackVoice || t->voice.kind > core::Whose::Own || t->voice.changed;
        if (std::exchange(first, false)) { n.place = c->place; n.voice = c->voice; continue; }
        if (n.place && !(*n.place == c->place)) n.place.reset();
        if (n.voice && !(*n.voice == c->voice)) n.voice.reset();
    }
    return n;
}

void SoundTab::openPlaces(ComboBox *box, PlacePopup::Tab tab) {
    if (refuse && refuse()) return;
    auto *w = new PlacePopup(box->window(), placeNow(), tab);
    m_places = w;
    const auto place = [this](const core::PlaceUse &u) { return [this, u](core::Project &p) {
        if (m_pick.what == core::SoundPick::Clips) core::changeClips(p, m_pick.clips, [&](core::Clip &c) { c.place = u; });
        else if (const auto t = p.get<core::Track>(m_pick.track)) { core::Track n = *t; n.place = u; p.put(n); }
    }; };
    const auto voice = [this](const core::VoiceUse &u) { return [this, u](core::Project &p) { setVoice(p, m_pick, u); }; };
    const auto hear = [this](const std::function<void(core::Project &)> &f) { core::Project p = m_project; f(p); if (onTry) onTry(p, m_pick); };
    w->onPlace = [this, place](const core::PlaceUse &u, bool on) { if (on) live(place(u)); else edit("step.place", place(u)); };
    w->onVoice = [this, voice](const core::VoiceUse &u, bool on) { if (on) live(voice(u)); else edit("step.voice", voice(u)); };
    w->onPlay = [this] { if (onPlay) onPlay(); };
    w->onTryPlace = [place, hear](const core::PlaceUse &u) { hear(place(u)); };
    w->onTryVoice = [voice, hear](const core::VoiceUse &u) { hear(voice(u)); };
    w->onTryEnd = [this] { if (onTryEnd) onTryEnd(); };
    w->onTune = [this] { if (onTune) onTune(m_pick); };
    w->onScene = [this] { if (onScene) onScene(m_pick); };
    // Обведена та строка, чья вкладка открыта
    const auto lit = [this](int t) { for (const char *n : {"sound.where", "sound.who"}) if (auto *c = control<ComboBox>(tx(n))) c->setOpen(t == (qstrcmp(n, "sound.who") ? PlacePopup::Where : PlacePopup::Who)); };
    w->onTab = lit;
    lit(tab);
    connect(w, &Popup::closed, this, [this, lit] { m_places = nullptr; lit(-1); if (onTryEnd) onTryEnd(); if (onLive) onLive(m_project); if (onHint) onHint(); });
    w->openAt(box);
    if (onHint) onHint();
}

// Блок на стыке мест: что во что переходит, длина и «Послушать стык»
void SoundTab::jointPage(QBoxLayout *v) {
    const core::Id left = m_pick.track;
    m_title = tx("place.joint");
    const auto l0 = m_project.get<core::Clip>(left);
    const auto t = l0 ? m_project.get<core::Track>(l0->track) : nullptr;
    head(v, false, t && t->locked);
    auto *what = new Label({}, 13, 400, kGray);
    what->setFixedHeight(20);
    what->setObjectName(QStringLiteral("joint"));
    v->addWidget(what);
    m_fill.push_back([this, what, left] {
        const auto j = core::jointAt(m_project, left);
        if (!j) return;
        const auto a = m_project.get<core::Clip>(j->left), b = m_project.get<core::Clip>(j->right);
        const auto on = m_project.get<core::Track>(a->track);
        what->setText(placeWords(core::placeOf(*a, *on).kind) + QStringLiteral(" \u2192 ") + placeWords(core::placeOf(*b, *on).kind));
    });
    amount(v, tx("place.length"), {0, 3, .1, 1, tx("unit.s"), {}, {}}, "step.place.length", [left](const core::Project &p) -> std::optional<double> { const auto j = core::jointAt(p, left); return j ? std::optional(double(j->length) / double(core::kFlicks)) : std::nullopt; },
           [left](core::Project &p, double x) { p = core::withJoint(std::move(p), left, std::int64_t(std::llround(x * double(core::kFlicks)))); }, 58, tx("place.length.tip"));
    auto *b = new Button(Button::Normal, tx("place.hear"), QStringLiteral("play"));
    b->setIconSize(13);
    connect(b, &QAbstractButton::clicked, this, [this, left] { if (onHearJoint) onHearJoint(left); });
    v->addWidget(b, 0, Qt::AlignLeft);
    if (t && t->locked) m_fill.push_back([this] { for (QWidget *w : m_body->findChildren<QWidget *>()) if (dynamic_cast<Slider *>(w) || dynamic_cast<TextField *>(w)) w->setEnabled(false); });
}

void SoundTab::ducking(QBoxLayout *v) {
    const core::Id id = m_pick.track;
    const auto lead = [this, id] { const auto t = m_project.get<core::Track>(id); return t ? core::leadOf(m_project, *t) : nullptr; };
    const auto put = [this, id](const char *title, const std::function<void(core::Ducking &)> &f) { edit(title, [&](core::Project &p) { core::Track t = *p.get<core::Track>(id); f(t.duck); p.put(t); }); };
    auto *h = new QHBoxLayout;
    h->setContentsMargins(0, 0, 0, 0);
    auto *name = new Label(tx("sound.duck"), 13, 600);
    name->setFixedHeight(28);
    h->addWidget(name, 1);
    auto *sw = new Switch(tx("sound.duck"));
    h->addWidget(sw);
    v->addLayout(h);
    connect(sw, &QAbstractButton::clicked, this, [this, id, lead, put](bool on) {
        if (!on) { if (const auto t = lead()) m_leads[id] = t->id; return put("step.duck", [](core::Ducking &d) { d.under = {}; }); }
        // Прежняя дорожка, а её нет — та, где голос
        const auto can = core::leadsFor(m_project, id);
        if (const auto was = m_leads.find(id); was != m_leads.end() && std::find(can.begin(), can.end(), was->second) != can.end()) return put("step.duck", [&](core::Ducking &d) { d.under = was->second; });
        if (can.empty()) { if (say) say(tx("duck.none"), tx("duck.none.text")); return fill(); }
        edit("step.duck", [&](core::Project &p) { core::duckUnderFirst(p, id, speechIn); });
    });
    m_fill.push_back([sw, lead] { const QSignalBlocker quiet(sw); sw->setChecked(bool(lead())); sw->update(); });
    if (!lead()) return;
    auto *r = line(v, tx("duck.under"));
    const std::vector<core::Id> can = core::leadsFor(m_project, id);
    QStringList names;
    for (const core::Id &k : can) names << QString::fromStdString(m_project.get<core::Track>(k)->name);
    auto *box = new ComboBox(tx("duck.under"), names);
    box->setToolTip(tx("duck.under.tip"));
    r->addWidget(box, 1);
    box->onChange = [put, can](int i) { put("step.duck", [&](core::Ducking &d) { d.under = can[std::size_t(i)]; }); };
    m_fill.push_back([box, can, lead] { const auto t = lead(); int at = 0; for (std::size_t k = 0; t && k < can.size(); ++k) if (can[k] == t->id) at = int(k); box->setShown({}, at, false); });
    const auto part = [&](const char *title, const char *tip, double max, double min, double step, int decimals, const char *unit, auto read, std::function<void(core::Ducking &, double)> write) {
        amount(v, tx(title), {min, max, step, decimals, tx(unit), {}, {}}, "step.duck.set", [id, read](const core::Project &p) -> std::optional<double> { const auto t = p.get<core::Track>(id); return t ? std::optional(double(read(t->duck))) : std::nullopt; },
               [id, write](core::Project &p, double x) { if (const auto t = p.get<core::Track>(id)) { core::Track n = *t; write(n.duck, x); p.put(n); } }, 58, tx(tip));
    };
    part("duck.by", "duck.by.tip", 40, 0, 1, 0, "unit.db", [](const core::Ducking &d) { return -d.by; }, [](core::Ducking &d, double x) { d.by = -x; });
    const bool all = openDetails();
    if (all) {
        part("duck.fall", "duck.fall.tip", 2, 0, .01, 2, "unit.s", [](const core::Ducking &d) { return d.fall / 1000.; }, [](core::Ducking &d, double x) { d.fall = qRound(x * 1000); });
        part("duck.rise", "duck.rise.tip", 3, 0, .01, 2, "unit.s", [](const core::Ducking &d) { return d.rise / 1000.; }, [](core::Ducking &d, double x) { d.rise = qRound(x * 1000); });
        part("duck.sense", "duck.sense.tip", 90, 10, 1, 0, "unit.percent", [](const core::Ducking &d) { return d.sense; }, [](core::Ducking &d, double x) { d.sense = int(x); });
        part("duck.pause", "duck.pause.tip", 3, 0, .01, 2, "unit.s", [](const core::Ducking &d) { return d.pause / 1000.; }, [](core::Ducking &d, double x) { d.pause = qRound(x * 1000); });
    }
    auto *more = new Button(Button::Link, tx(all ? "duck.less" : "duck.more"));
    more->setPadding(0, 0);
    more->setFixedHeight(26);
    connect(more, &QAbstractButton::clicked, this, [this, all] { openSection(QStringLiteral("duck"), !all); });
    v->addWidget(more, 0, Qt::AlignLeft);
}

// Разделы стоят вплотную: между ними только черта
QBoxLayout *SoundTab::sections(QBoxLayout *v) {
    auto *in = new QVBoxLayout;
    in->setContentsMargins(0, 5, 0, 0);
    in->setSpacing(0);
    v->addLayout(in);
    return in;
}

// Без «Профи» — только если эффект уже стоит
void SoundTab::effects(QBoxLayout *v, const QString &key, const core::Id &owner) {
    const core::SoundChain chain = core::chainOf(m_project, owner);
    QBoxLayout *in = section(v, key, tx("sound.fx"), [owner](const core::Project &p) { const auto n = core::chainOf(p, owner).size(); return n ? QString::number(n) : tx("sound.no"); });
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
        const auto drop = [change, id] { change("step.fx.drop", [&](core::SoundChain &x) { core::dropSound(x, id); }); };
        row->onDrop = drop;
        const auto open = [this, owner, id] { if (onOpenFx) onOpenFx(owner, id); };
        row->onOpen = open;
        row->onMenu = [this, change, id, turn, open, drop, on = e.on](const QPoint &at) {
            QList<MenuItem> l;
            const auto item = [&](const char *text, std::function<void()> run) { MenuItem m; m.text = tx(text); m.enabled = bool(run); if (!run) m.hint = tx("not.ready"); m.run = std::move(run); l << m; };
            item("fx.open", open);
            item(on ? "fx.off" : "fx.on", turn);
            item("fx.copy", [change, id] { change("step.fx.add", [&](core::SoundChain &x) { core::copySound(x, id); }); });
            item("fx.drop", drop);
            auto *m = new Menu(m_right->window());
            m->setAttribute(Qt::WA_DeleteOnClose);
            m->set(l);
            m->popupAt(at);
        };
        addWide(in, row, EffectRow::kPad);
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
    m_title = one && media && core::isCompound(*media) ? QString::fromStdString(media->name) : one ? QString::fromStdString(media ? media->path : std::string()).section(u'/', -1).section(u'\\', -1) : tx("sound.many").arg(ids.size());
    head(v, true, locked);
    // Одинаково ли у всех; нет — «—»
    const auto same = [this](auto get) { return [this, get](const core::Project &p) -> std::optional<double> {
        std::optional<double> r;
        for (const core::Id &id : m_pick.clips) if (const auto c = p.get<core::Clip>(id)) { const double x = get(*c); if (r && *r != x && !(std::isinf(*r) && std::isinf(x))) return {}; r = x; }
        return r;
    }; };
    const auto all = [this](std::function<void(core::Clip &, double)> f) { return [this, f](core::Project &p, double x) { core::changeClips(p, m_pick.clips, [&](core::Clip &c) { f(c, x); }); }; };
    const Range volume{-100.1, core::kLoudest, .5, 1, tx("unit.db"), [](double db) { return core::sliderPlace(db); }, [](double k) { const double db = core::sliderDb(k); return std::isfinite(db) ? db : -100.1; }, false, 0.};
    amount(v, tx("sound.volume"), volume, "step.volume", same([](const core::Clip &c) { const double db = core::decibels(c.volume); return std::isfinite(db) ? std::round(db * 10) / 10 : -100.1; }), all([](core::Clip &c, double db) { c.volume = core::gainOf(db); }));
    v->addWidget(new Rule(4));
    buttons(v, locked);
    v = sections(v);
    if (one) effects(v, QStringLiteral("clipFx"), first->id);
    else {
        auto *l = new Label(tx("sound.one.fx"), 12.5, 400, kGray);
        l->setWrap(1.45);
        v->addWidget(l);
    }
    const auto fades = [this](const core::Project &p) {
        std::optional<core::Fades> all;
        for (const auto &id : m_pick.clips) if (const auto c = p.get<core::Clip>(id)) { const core::Fades z = core::fadesOf(*c); if (all && (seconds(all->in) != seconds(z.in) || seconds(all->out) != seconds(z.out))) return tx("sound.differs"); all = z; }
        const QString in = all ? seconds(all->in) : QStringLiteral("0"), out = all ? seconds(all->out) : QStringLiteral("0");
        return in == u"0" && out == u"0" ? tx("sound.no") : tx("sound.fades.now").arg(in, out);
    };
    if (auto *in = section(v, QStringLiteral("fades"), tx("sound.fades"), fades)) {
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
    const bool comp = media && core::isCompound(*media);
    if (media && !comp) {
        if (const auto i = m_inside.find(media->path); i != m_inside.end()) inside = i->second;
        else if (m_asked.insert(media->path).second && onStreams) onStreams(*media);
    }
    static const char *const words[] = {"channels.both", "channels.left", "channels.right", "channels.center", "channels.mono"};
    // Без «Профи» — только если уже выбрано не «оба» или в видео несколько звуковых дорожек
    bool changed = false;
    for (const core::Id &id : ids) if (const auto c = m_project.get<core::Clip>(id)) changed = changed || c->channels != core::Channels::Both;
    const bool shown = !comp;
    if (!shown) {} else if (auto *in = section(v, QStringLiteral("channels"), tx("sound.channels"), [same](const core::Project &p) { const auto k = same([](const core::Clip &c) { return double(int(c.channels)); })(p); static const char *const brief[] = {"channels.both.s", "channels.left.s", "channels.right.s", "channels.center.s", "channels.mono.s"}; return k ? tx(brief[int(*k)]) : QStringLiteral("—"); })) {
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
    if (locked) {
        auto *l = new Label(tx("sound.locked"), 12.5, 400, kGray);
        l->setWrap(1.45);
        v->addSpacing(6);
        v->addWidget(l);
        m_fill.push_back([this] {
            for (QWidget *w : m_body->findChildren<QWidget *>())
                if (dynamic_cast<Slider *>(w) || dynamic_cast<TextField *>(w) || dynamic_cast<ComboBox *>(w) || dynamic_cast<Switch *>(w)) w->setEnabled(false);
                else if (auto *n = dynamic_cast<Label *>(w); n && n->objectName() == u"name") n->setColor(qRgb(0x5a, 0x5a, 0x5a));
        });
    }
}

void SoundTab::trackPage(QBoxLayout *v) {
    const core::Id id = m_pick.track;
    const auto track = m_project.get<core::Track>(id);
    m_title = QString::fromStdString(track->name);
    m_fill.push_back([this, id] { if (const auto t = m_project.get<core::Track>(id)) m_title = QString::fromStdString(t->name); });      // раньше надписи: она берёт имя отсюда
    head(v, false, track->locked);
    const auto get = [id](auto f) { return [id, f](const core::Project &p) -> std::optional<double> { const auto t = p.get<core::Track>(id); return t ? std::optional(double(f(*t))) : std::nullopt; }; };
    const auto set = [id](std::function<void(core::Track &, double)> f) { return [id, f](core::Project &p, double x) { if (const auto t = p.get<core::Track>(id)) { core::Track n = *t; f(n, x); p.put(n); } }; };
    amount(v, tx("sound.balance"), {-100, 100, 1, 0, {}, {}, {}, false, 0.}, "step.track.balance", get([](const core::Track &t) { return t.balance; }), set([](core::Track &t, double x) { t.balance = int(x); }), 58, tx("sound.balance.tip"));
    v->addWidget(new Rule(4));
    // «Тише под речь» — у музыки; уже включено — видно у любой
    if (content() == core::SoundKind::Music || core::leadOf(m_project, *track)) {
        ducking(v);
        v->addWidget(new Rule(4));
    }
    buttons(v, track->locked);
    v = sections(v);
    effects(v, QStringLiteral("trackFx"), id);
}

void SoundTab::outputPage(QBoxLayout *v) {
    m_title = tx("sound.output");
    head(v, false, false);
    const auto row = [&](const char *name, std::function<QString()> text, const char *unit) {
        auto *h = line(v, tx(name));
        auto *b = new Label({}, 13);
        b->setAlignment(Qt::AlignCenter);
        b->setObjectName(tx(name));                            // имя строки — у надписи слева
        auto *box = new QWidget;                               // серая плашка, как у полей
        box->setFixedSize(58, 28);
        box->setAutoFillBackground(true);
        QPalette q = box->palette();
        q.setColor(QPalette::Window, QColor(kButton));
        box->setPalette(q);
        b->setParent(box);
        b->setGeometry(0, 0, box->width(), 28);
        h->addWidget(box);
        h->addWidget(new Label(tx(unit), 13, 400, kGray));
        h->addStretch();
        const auto put = [b, text] { b->setText(text()); };
        m_numbers.push_back(put);
        put();
    };
    const auto say_ = [](const std::optional<double> &x) { return x ? number(*x, 1) : QStringLiteral("—"); };
    const auto peak = [](double p) { return p > 0 ? number(core::decibels(p), 1) : QStringLiteral("—"); };
    if (m_measured) {
        row(m_measured->part ? "loudness.part" : "loudness.all", [this, say_] { return m_measured ? say_(m_measured->lufs) : QString(); }, "unit.lufs");
        row("loudness.peak", [this, peak] { return m_measured ? peak(m_measured->peak) : QString(); }, "unit.db");
    } else {
        row("loudness.start", [this, say_] { return say_(m_whole); }, "unit.lufs");
        row("loudness.peak", [this, peak] { return peak(m_peak); }, "unit.db");
    }
    auto *b = flat(tx(m_measured ? "loudness.again" : "loudness.measure"), nullptr);
    b->setFontSize(13, 400);
    connect(b, &QAbstractButton::clicked, this, [this] { if (onMeasure) onMeasure(); });
    v->addWidget(b);
    v = sections(v);
    effects(v, QStringLiteral("outputFx"), core::ProjectSettings::kId);
}

void SoundTab::buildRight() {
    auto *page = static_cast<QVBoxLayout *>(m_right->layout());
    clear(page);
    m_fill.clear();
    m_numbers.clear();
    m_title.clear();
    using P = core::SoundPick;
    const bool there = (m_pick.what == P::Clips && !m_pick.clips.empty() && m_project.get<core::Clip>(m_pick.clips.front())) || (m_pick.what == P::Track && m_project.get<core::Track>(m_pick.track)) || (m_pick.what == P::Output && core::hasSounds(m_project)) || (m_pick.what == P::Joint && core::jointAt(m_project, m_pick.track));
    if (!there) m_pick = {};
    m_body = new QWidget;
    auto *v = new QVBoxLayout(m_body);
    v->setContentsMargins(EffectRow::kPad, 0, EffectRow::kPad, 0);
    v->setSpacing(page->spacing());
    if (m_pick.what == P::None) {
        auto *l = new Label(tx("sound.right"), 13, 400, kGray);
        l->setAlignment(Qt::AlignCenter);
        l->setWrap(1.45);
        v->addStretch();
        auto *h = new QHBoxLayout;
        h->setContentsMargins(18, 0, 18, 40);
        h->addWidget(l);
        v->addLayout(h);
        v->addStretch();
    } else {
        if (m_pick.what == P::Clips) clipPage(v); else if (m_pick.what == P::Track) trackPage(v); else if (m_pick.what == P::Joint) jointPage(v); else outputPage(v);
        v->addStretch();
    }
    addWide(page, m_body, EffectRow::kPad, 1);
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
