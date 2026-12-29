#include "placepopup.h"
#include <QKeyEvent>
#include <QScreen>

using namespace theme;

namespace {
constexpr int kWide = 356, kPad = 12, kPicW = 76, kPicH = 48, kStepY = 77, kGridTop = kPad + 28 + 12;
int column(int i) { return qRound(i * (kWide - 2 * kPad - kPicW) / 3.); }
const char *const kPlaceIds[] = {"place.auto", "place.plain", "place.radio", "place.walkie", "place.phone", "place.megaphone", "place.wall", "place.next", "place.water", "place.helmet", "place.room", "place.hall", "place.church", "place.cave", "place.corridor", "place.mind", "place.past", "place.far", "place.god", "place.scene.short"};
const char *const kPlaceTips[] = {"place.auto", "place.plain", "place.radio", "place.walkie", "place.phone", "place.megaphone.full", "place.wall", "place.next.full", "place.water", "place.helmet", "place.room.full", "place.hall.full", "place.church", "place.cave", "place.corridor", "place.mind.full", "place.past.full", "place.far.full", "place.god.full", "place.scene.short"};
const char *const kVoiceIds[] = {"place.auto", "sound.who.own", "voice.monster", "voice.giant", "voice.demon", "voice.child", "voice.chipmunk", "voice.robot", "voice.ghost", "voice.double", "voice.lower", "voice.higher", "voice.masked"};
static_assert(std::size(kPlaceIds) == core::kPlaceKinds && std::size(kPlaceTips) == core::kPlaceKinds && std::size(kVoiceIds) == core::kWhose);
}  // namespace

QString placeWords(core::Place p) { return tx(kPlaceIds[int(p)]); }
QString placeTip(core::Place p) { return tx(kPlaceTips[int(p)]); }
QString voiceWords(core::Whose v) { return tx(kVoiceIds[int(v)]); }

// ---------------------------------------------------------------- плитка

PlaceTile::PlaceTile(int kind, const QString &icon, const QString &name, const QString &tip, QWidget *parent) : Control(parent), m_kind(kind), m_icon(icon) {
    setAccessibleName(name);
    setToolTip(tip);
    resize(kPicW + 6, kPicH + 24);                             // поля — под рамку выбранной и длинное имя
}
void PlaceTile::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (!isEnabled()) p.setOpacity(kDisabled);
    const QRectF pic(3, 2, kPicW, kPicH);
    if (m_on || ring()) round(p, pic.adjusted(-2, -2, 2, 2), 8, QColor(m_on ? kAccent : kWhite));
    round(p, pic, 6, QColor(0x15, 0x15, 0x15));
    if (hot() && !m_on) innerLine(p, pic, 6, 1, QColor(kTrackGray));
    const bool none = m_icon == u"place-plain";
    iconCentered(p, m_icon, pic, none ? 20 : 32, none ? QColor(0x8b, 0x8b, 0x8b) : QColor(0xd6, 0xd6, 0xd6));
    qreal px = 11.5;                                           // длинное имя — чуть мельче, иначе налезает на соседнее
    while (px > 9 && textWidth(accessibleName(), inter(px, m_on ? 600 : 400)) > width()) px -= .25;
    theme::text(p, {0, 2. + kPicH + 4, qreal(width()), 17}, Qt::AlignCenter, accessibleName(), inter(px, m_on ? 600 : 400), m_on ? QColor(kWhite) : QColor(0xc4, 0xc4, 0xc4));
}

// ---------------------------------------------------------------- окошко

PlacePopup::PlacePopup(QWidget *parent, const Now &now, Tab first) : Popup(parent), m_now(now) {
    setAttribute(Qt::WA_DeleteOnClose);
    m_back = QColor(0x2a, 0x2a, 0x2a);
    m_tabs = new Segmented(tx("sound.where"), {tx("sound.where"), tx("sound.who")}, now.who ? int(first) : 0, this);
    m_tabs->setVisible(now.who);
    m_title = new Label(tx("sound.where"), 13, 600, kText, this);
    m_title->setVisible(!now.who);
    m_tabs->onChange = [this](int) { build(); if (onTab) onTab(tab()); };
    for (int i = 0; i < 2; ++i) {
        Line &l = m_line[i];
        l.name = new Label({}, 13, 400, kGray, this);
        l.slider = new Slider(tx("sound.strength"), 0, 100, this);
        l.field = new NumberField(tx("sound.strength"), 100, 0, 100, 0, this);
        l.field->setUnit(QStringLiteral("%"));
        connect(l.slider, &QSlider::valueChanged, this, [this, i, s = l.slider](int v) { send(i, v, s->isSliderDown()); });
        connect(l.slider, &QSlider::sliderReleased, this, [this, i, s = l.slider] { send(i, s->value(), false); });
        l.field->onChange = [this, i](double v) { send(i, qRound(v), false); };
    }
    m_tune = new Button(Button::Link, tx("voice.tune"), {}, this);
    m_tune->setPadding(0, 0);
    connect(m_tune, &QAbstractButton::clicked, this, [this] { const auto run = onTune; close(); if (run) run(); });
    build();
}

PlaceTile *PlacePopup::tile(const QString &name) const { for (PlaceTile *t : m_tiles) if (t->accessibleName() == name) return t; return nullptr; }

void PlacePopup::send(int line, int value, bool live) {
    if (tab() == Where) {
        if (!m_now.place) return;
        core::PlaceUse &u = *m_now.place;
        (line == 0 ? u.strength : core::hasNoise(u.kind) ? u.noise : u.away) = value;
        show_();
        const core::PlaceUse now = u;
        if (onPlace) onPlace(now, live);
        if (!live && onTryPlace) onTryPlace(now);
    } else if (m_now.voice) {
        m_now.voice->strength = value;
        show_();
        const core::VoiceUse now = *m_now.voice;
        if (onVoice) onVoice(now, live);
        if (!live && onTryVoice) onTryVoice(now);
    }
}

void PlacePopup::build() {
    qDeleteAll(m_tiles);
    m_tiles.clear();
    const auto put = [this](PlaceTile *t) { t->installEventFilter(this); t->show(); m_tiles << t; };
    if (tab() == Where) {
        for (int i = 0; i < core::kPlaceKinds; ++i) {
            const auto k = core::Place(i);
            if (k == core::Place::Scene || (k == core::Place::Auto && !(m_now.clip && m_now.trackPlace))) continue;
            auto *t = new PlaceTile(i, QStringLiteral("place-") + QString::fromLatin1(core::placeName(k)), placeWords(k), placeTip(k), this);
            const auto use = [this, k] { core::PlaceUse u = m_now.place.value_or(core::PlaceUse{}); if (u.kind != k) u = {k, 100, 15, 30, nullptr}; return u; };      // у нового места — начальные числа
            connect(t, &QAbstractButton::clicked, this, [this, use] { m_now.place = use(); show_(); if (onPlace) onPlace(use(), false); });
            t->onOver = [this, use](bool on) { if (on && onTryPlace) onTryPlace(use()); else if (!on && onTryEnd) onTryEnd(); };
            put(t);
            if (k == core::Place::Plain && m_now.who) {        // «Подогнать под сцену» — только голосу
                auto *scene = new PlaceTile(int(core::Place::Scene), QStringLiteral("place-scene"), tx("place.scene"), tx("scene.title"), this);
                connect(scene, &QAbstractButton::clicked, this, [this] { const auto run = onScene; close(); if (run) run(); });
                // Уже подгоняли — слышно, как сейчас
                scene->onOver = [this](bool on) { if (!m_now.place || !m_now.place->scene) return; if (on && onTryPlace) onTryPlace(*m_now.place); else if (!on && onTryEnd) onTryEnd(); };
                put(scene);
            }
        }
    } else for (int i = 0; i < core::kWhose; ++i) {
        const auto k = core::Whose(i);
        if (k == core::Whose::Auto && !(m_now.clip && m_now.trackVoice)) continue;
        auto *t = new PlaceTile(i, k == core::Whose::Auto ? QStringLiteral("place-auto") : QStringLiteral("voice-") + QString::fromLatin1(core::voiceName(k)), voiceWords(k), k == core::Whose::Masked ? tx("voice.masked.tip") : voiceWords(k), this);
        const auto use = [this, k] { core::VoiceUse u = m_now.voice.value_or(core::VoiceUse{}); if (u.kind != k) u = {k, 100, true, false, {}}; return u; };
        connect(t, &QAbstractButton::clicked, this, [this, use] { m_now.voice = use(); show_(); if (onVoice) onVoice(use(), false); });
        t->onOver = [this, use](bool on) { if (on && onTryVoice) onTryVoice(use()); else if (!on && onTryEnd) onTryEnd(); };
        put(t);
    }
    show_();
    place();
}

void PlacePopup::setNow(const Now &n) {
    const bool same = n.clip == m_now.clip && n.trackPlace == m_now.trackPlace && n.trackVoice == m_now.trackVoice;
    m_now.place = n.place;
    m_now.voice = n.voice;
    m_now.trackPlace = n.trackPlace;
    m_now.trackVoice = n.trackVoice;
    if (same) { show_(); place(); } else build();
}

void PlacePopup::show_() {
    const bool where = tab() == Where;
    int kind = -100;
    if (where && m_now.place) kind = int(m_now.place->kind);
    if (!where && m_now.voice) kind = int(m_now.voice->kind);
    // Не выбирали — это «Как у дорожки», а если у неё ничего нет — «Как есть» и «Свой»
    if (kind == 0 && !(m_now.clip && (where ? m_now.trackPlace : m_now.trackVoice))) kind = 1;
    for (PlaceTile *t : m_tiles) t->setOn(t->kind() == kind);
    const bool on = kind > 1 || (!where && m_now.voice && m_now.voice->changed);
    const auto line = [](Line &l, const QString &name, int v, bool enabled) {
        l.name->setText(name);
        l.slider->setAccessibleName(name);
        l.field->setAccessibleName(name);
        if (!l.slider->isSliderDown()) { const QSignalBlocker quiet(l.slider); l.slider->setValue(v); }
        l.field->setQuiet(v);
        l.slider->setEnabled(enabled);
        l.field->setEnabled(enabled);
    };
    line(m_line[0], tx("sound.strength"), where ? (m_now.place ? m_now.place->strength : 100) : m_now.voice ? m_now.voice->strength : 100, on);
    const bool noisy = where && m_now.place && core::hasNoise(m_now.place->kind), away = where && m_now.place && core::hasAway(m_now.place->kind);
    const bool second = noisy || away, was = m_line[1].name->isVisibleTo(this);
    if (second) line(m_line[1], tx(noisy ? "sound.noises" : "sound.away"), noisy ? m_now.place->noise : m_now.place->away, on);
    for (QWidget *w : {static_cast<QWidget *>(m_line[1].name), static_cast<QWidget *>(m_line[1].slider), static_cast<QWidget *>(m_line[1].field)}) w->setVisible(second);
    m_tune->setVisible(!where);
    if (second != was && isVisible()) place();
}

void PlacePopup::place() {
    const int rows = int(m_tiles.size() + 3) / 4, grid = rows * kStepY - 9;
    const bool second = m_line[1].name->isVisibleTo(this), who = tab() == Who;
    m_rule = kGridTop + grid + 10;
    const int lines = m_rule + 1 + 8;
    setBodySize({kWide, lines + 28 + (second ? 6 + 28 : 0) + (who ? 6 + 28 : 0) + kPad});
    const QRect b = body();
    m_tabs->setGeometry(b.left() + kPad, b.top() + kPad, kWide - 2 * kPad, 28);
    m_title->setGeometry(m_tabs->geometry());
    for (int i = 0; i < m_tiles.size(); ++i) m_tiles[i]->move(b.left() + kPad + column(i % 4) - 3, b.top() + kGridTop + i / 4 * kStepY - 2);
    for (int i = 0; i < 2; ++i) {
        const int y = b.top() + lines + i * 34, right = b.left() + kWide - kPad;
        m_line[i].name->setGeometry(b.left() + kPad, y, 62, 28);
        m_line[i].slider->setGeometry(b.left() + kPad + 72, y, kWide - 2 * kPad - 72 - 68, 28);
        m_line[i].field->setGeometry(right - 58, y, 58, 28);
    }
    m_tune->setGeometry(b.left() + kPad, b.top() + lines + 34, m_tune->sizeHint().width(), 28);
    // Как на листах: правый край — в 6 точках от панели, верх — у верха видео
    const QRect area = (parentWidget() ? parentWidget()->screen() : screen())->availableGeometry();
    const int top = parentWidget() ? parentWidget()->mapToGlobal(QPoint(0, 46)).y() : m_box.y() - 135;
    placeBody({qBound(area.left(), m_box.x() - 106 - kWide, area.right() + 1 - kWide), qBound(area.top(), top, qMax(area.top(), area.bottom() + 1 - b.height()))});
    update();
}
void PlacePopup::openAt(QWidget *box) { m_box = box->mapToGlobal(QPoint(0, 0)); place(); show(); }

void PlacePopup::paintEvent(QPaintEvent *e) {
    Popup::paintEvent(e);
    QPainter p(this);
    p.fillRect(QRect(body().left() + kPad, body().top() + m_rule, kWide - 2 * kPad, 1), QColor(0x44, 0x44, 0x44));
}

// Стрелки ходят по плиткам
bool PlacePopup::eventFilter(QObject *o, QEvent *e) {
    if (e->type() == QEvent::KeyPress) {
        if (static_cast<QKeyEvent *>(e)->key() == Qt::Key_Space && !dynamic_cast<TextField *>(o) && onPlay) { if (!static_cast<QKeyEvent *>(e)->isAutoRepeat()) onPlay(); return true; }
        const int key = static_cast<QKeyEvent *>(e)->key(), by = key == Qt::Key_Left ? -1 : key == Qt::Key_Right ? 1 : key == Qt::Key_Up ? -4 : key == Qt::Key_Down ? 4 : 0;
        if (by) for (int i = 0; i < m_tiles.size(); ++i) if (m_tiles[i] == o) {
            for (int k = i + by; k >= 0 && k < m_tiles.size(); k += by) if (m_tiles[k]->isEnabled()) { m_tiles[k]->setFocus(Qt::TabFocusReason); break; }
            return true;
        }
    }
    return Popup::eventFilter(o, e);
}
