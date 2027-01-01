#include "timelinepanel.h"
#include "cleantab.h"
#include "compound.h"
#include "cross.h"
#include "join.h"
#include "dialog.h"
#include "protab.h"
#include "timecode.h"
#include "onewindow.h"
#include "soundpick.h"
#include "splitting.h"
#include <QLocale>
#include <QApplication>
#include <QEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

using namespace theme;

namespace {
constexpr int kHead = 212, kRuler = 24, kScroll = 16, kStripH = 40;
constexpr int kSlider = 95, kSliderWide = 54;   // ползунок громкости в названии дорожки
constexpr int kNear = 4;                       // с какого расстояния берётся линия курсора
constexpr double kStep = 1.25;                 // масштаб за один щелчок колёсика
constexpr int kSmooth = 90, kGlide = 200;      // колёсико и подъезд к курсору, мс
}  // namespace

// ---------------------------------------------------------------- названия дорожек

void TrackHeads::set(std::shared_ptr<const core::Rows> rows, std::vector<core::Lane> lanes, int scroll) {
    m_rows = std::move(rows);
    m_lanes = std::move(lanes);
    m_scroll = scroll;
    update();
}

TrackHeads::Place TrackHeads::at(const QPoint &p) const {
    for (int i = 0; i < int(m_lanes.size()); ++i) {
        const int bottom = m_lanes[std::size_t(i)].y + m_lanes[std::size_t(i)].h - m_scroll;
        if (std::abs(p.y() - bottom) <= 3) return {i, Edge};
    }
    const int row = core::laneAt(m_lanes, p.y() + m_scroll);
    if (row < 0) return {};
    const bool sound = !m_plain && track(row) && track(row)->type == int(core::TrackType::Audio);
    return {row, p.x() >= 194 ? (sound ? Meter : None) : p.x() >= 174 ? Lock : p.x() >= 153 ? Eye : sound && p.x() >= kSlider - 6 ? Volume : Name};
}

QRect TrackHeads::curveCross() const {
    if (m_curveRow < 0 || m_curveRow >= int(m_lanes.size())) return {};
    const core::Lane &l = m_lanes[std::size_t(m_curveRow)];
    return {188, l.y + l.h - m_scroll + (core::kCurveHeight - 20) / 2, 20, 20};
}

void TrackHeads::mousePressEvent(QMouseEvent *e) {
    m_from = e->position().toPoint();
    if (e->button() == Qt::LeftButton && curveCross().contains(m_from) && onCurveClose) return onCurveClose();
    const Place p = at(m_from);
    if (e->button() == Qt::RightButton) { if (const core::Track *t = track(core::laneAt(m_lanes, m_from.y() + m_scroll)); t && onMenu) onMenu(t->id, e->globalPosition().toPoint()); return; }
    if (e->button() != Qt::LeftButton) return e->ignore();
    if (QWidget *f = QApplication::focusWidget()) f->clearFocus();
    const core::Track *t = track(p.row);
    if (!t || p.part == None) return e->ignore();      // пустое место снимает выделение
    if (onTouch) onTouch(t->id);
    if (p.part == Meter) { if (const auto i = m_needles.find(t->id); i != m_needles.end()) for (auto &n : i->second) n.clear(); update(); return; }
    if (p.part == Volume) { m_wheel = t->id; m_place = core::sliderPlace(core::decibels(t->volume)); m_live = core::decibels(t->volume); m_lastX = m_from.x(); }
    m_down = p;
    m_held = t->id;
    m_grab = Grab::Pressed;
    m_height = m_lanes[std::size_t(p.row)].h;
}

void TrackHeads::mouseMoveEvent(QMouseEvent *e) {
    const QPoint p = e->position().toPoint();
    if (m_grab == Grab::Pressed && (p - m_from).manhattanLength() >= 4 && (m_down.part == Name || m_down.part == Edge)) {
        if (refuse && refuse()) { m_grab = Grab::No; return; }
        m_grab = m_down.part == Edge ? Grab::Height : Grab::Move;
        m_baseRows = m_rows;
        m_baseLanes = m_lanes;
        m_line = -1;
    }
    if (m_grab == Grab::Pressed && m_down.part == Volume && p.x() != m_lastX) {
        if (refuse && refuse()) { m_grab = Grab::No; return; }
        m_grab = Grab::Volume;
        Tooltips::hideNow();
    }
    if (m_grab == Grab::Volume) {
        // От нынешнего места, а не прыжком под мышь; с Ctrl — вдесятеро точнее
        m_place = qBound(0., m_place + double(p.x() - m_lastX) / kSliderWide * (e->modifiers() & Qt::ControlModifier ? .1 : 1), 1.);
        m_lastX = p.x();
        m_live = core::sliderDb(m_place);
        update();
        if (onVolume) onVolume(m_held, m_live, false);
        return;
    }
    if (m_grab == Grab::Height && onHeight) return onHeight(m_held, qBound(core::kLaneMin, m_height + p.y() - m_from.y(), core::kLaneMax), false);
    if (m_grab == Grab::Move) {
        m_line = m_baseRows ? core::trackLine(*m_baseRows, m_held, core::lineAt(m_baseLanes, p.y() + m_scroll)) : -1;
        setCursor(Qt::ClosedHandCursor);
        if (onMove) onMove(m_held, m_line, false);
        return;
    }
    if (m_grab != Grab::No) return;
    const Place now = at(p);
    setCursor(now.part == Edge ? Qt::SizeVerCursor : Qt::ArrowCursor);
    if (now.part != Volume) m_wheel = {};
    if (now == m_over) return;
    m_over = now;
    const core::Track *t = track(now.row);
    const bool sound = t && t->type == int(core::TrackType::Audio);
    setToolTip(!t ? QString() : now.part == Eye ? tx(sound ? "track.mute" : "track.hide") : now.part == Lock ? tx("track.lock") : now.part == Name ? QString::fromStdString(t->name) : now.part == Volume ? volumeText(core::decibels(t->volume)) : QString());
    Tooltips::hideNow();
    update();
}

void TrackHeads::mouseReleaseEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton) return;
    const Grab was = std::exchange(m_grab, Grab::No);
    unsetCursor();
    if (was == Grab::Volume && onVolume) onVolume(m_held, m_live, true);
    else if (was == Grab::Height && onHeight) onHeight(m_held, qBound(core::kLaneMin, m_height + e->position().toPoint().y() - m_from.y(), core::kLaneMax), true);
    else if (was == Grab::Move && onMove) onMove(m_held, std::exchange(m_line, -1), true);
    else if (was == Grab::Pressed && at(e->position().toPoint()) == m_down && (m_down.part == Eye || m_down.part == Lock) && onToggle) onToggle(m_held, m_down.part == Lock);
}

void TrackHeads::mouseDoubleClickEvent(QMouseEvent *e) {
    const Place p = at(e->position().toPoint());
    const core::Track *t = track(p.row);
    if (e->button() != Qt::LeftButton || !t) return;
    if (p.part == Edge && onHeight) { if (!(refuse && refuse())) onHeight(t->id, 0, true); }
    else if (p.part == Volume) { if (t->volume != 1 && onVolume && !(refuse && refuse())) onVolume(t->id, 0, true); }
    else if (p.part == Name) rename(t->id);
    else mousePressEvent(e);                   // быстрые щелчки по глазу — каждый считается
}

bool TrackHeads::cancel() {
    if (!busy()) return false;
    const Grab was = std::exchange(m_grab, Grab::No);
    m_line = -1;
    unsetCursor();
    if (was == Grab::Volume && onVolume) onVolume(m_held, std::nan(""), false);
    if (was == Grab::Move && onMove) onMove(m_held, -1, false);
    if (was == Grab::Height && onHeight) onHeight(m_held, -1, false);
    return true;
}

void TrackHeads::wheelEvent(QWheelEvent *e) {
    // Ползунок крутится, только если по нему щёлкнули; иначе колесо, как везде, листает дорожки
    const Place p = at(e->position().toPoint());
    const core::Track *t = track(p.row);
    if (p.part == Volume && t && t->id == m_wheel && e->angleDelta().y() && !(e->modifiers() & Qt::AltModifier)) {
        e->accept();
        if (onVolumeStep && !(refuse && refuse())) onVolumeStep(t->id, e->angleDelta().y() / 120. * (e->modifiers() & Qt::ControlModifier ? .1 : .5));
        return;
    }
    if (onWheel) onWheel(e);
}

QString TrackHeads::volumeText(double db) {
    if (!std::isfinite(db)) return tx("level.db").arg(QStringLiteral("−∞"));
    return tx("level.db").arg((std::abs(db) < .05 ? QString() : db < 0 ? QStringLiteral("−") : QStringLiteral("+")) + QLocale(QLocale::Russian).toString(std::abs(db), 'f', 1));
}

bool TrackHeads::step(const std::vector<sound::TrackPeak> &peaks, double seconds, bool playing) {
    bool lit = false;
    if (m_rows) for (const auto &r : m_rows->rows) {
        const core::Track &t = *r->track;
        if (t.type != int(core::TrackType::Audio)) continue;
        const auto i = std::find_if(peaks.begin(), peaks.end(), [&](const sound::TrackPeak &x) { return x.track == t.id; });
        auto &n = m_needles[t.id];
        n[0].step(i == peaks.end() ? 0 : i->left, seconds, playing);
        n[1].step(i == peaks.end() ? 0 : i->right, seconds, playing);
        lit = lit || n[0].level() > sound::Needle::kFloor || n[1].level() > sound::Needle::kFloor;
    }
    update(197, 0, 8, height());
    return lit;
}

void TrackHeads::rename(const core::Id &id) {
    if (refuse && refuse()) return;
    closeField(true);
    for (int i = 0; m_rows && i < int(m_rows->rows.size()); ++i) {
        const core::Track *t = track(i);
        if (!(t->id == id)) continue;
        m_renaming = id;
        m_field = new TextField(tx("track.name"), this);
        m_field->setMaxLength(core::kTrackName);
        const core::Lane l = m_lanes[std::size_t(i)];
        m_field->setGeometry(5, l.y - m_scroll + (l.h - 24) / 2, 141, 24);
        m_field->setText(QString::fromStdString(t->name));
        m_field->installEventFilter(this);
        connect(m_field, &QLineEdit::returnPressed, this, [this] { closeField(true); });
        m_field->show();
        m_field->setFocus();
        m_field->selectAll();
        return;
    }
}

void TrackHeads::closeField(bool keep) {
    if (!m_field) return;
    TextField *f = m_field;
    m_field = nullptr;                         // уход фокуса придёт сюда же
    const QString text = f->text();
    f->hide();
    f->deleteLater();
    if (keep && onRename) onRename(m_renaming, text);
}

bool TrackHeads::eventFilter(QObject *o, QEvent *e) {
    if (o == m_field) {
        if (e->type() == QEvent::FocusOut && static_cast<QFocusEvent *>(e)->reason() != Qt::PopupFocusReason) closeField(true);
        else if (e->type() == QEvent::KeyPress && static_cast<QKeyEvent *>(e)->key() == Qt::Key_Escape) { closeField(false); return true; }
    }
    return QWidget::eventFilter(o, e);
}

void TrackHeads::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), QColor(kPanel));
    if (!m_rows) return;
    const auto icon = [&](std::size_t row, Part part) { return m_over == Place{int(row), part} ? QColor(kText) : QColor(0x7d, 0x7d, 0x7d); };
    for (std::size_t i = 0; i < m_rows->rows.size() && i < m_lanes.size(); ++i) {
        const core::Track &t = *m_rows->rows[i]->track;
        const QRect r(0, m_lanes[i].y - m_scroll, width(), m_lanes[i].h);
        if (r.bottom() < 0 || r.top() >= height()) continue;
        if (m_grab == Grab::Move && t.id == m_held) {      // её тянут: здесь она и останется
            p.fillRect(r, QColor(0x2b, 0x36, 0x48));
            p.fillRect(r.x(), r.y(), 3, r.height(), QColor(kAccent));
        }
        const bool sound = t.type == int(core::TrackType::Audio), on = sound ? !t.muted : t.visible;
        const bool turning = sound && m_grab == Grab::Volume && t.id == m_held;       // пока тянут, вместо имени — число
        text(p, QRectF(12, r.y(), (sound && !m_plain ? kSlider : 156) - 7 - 12, r.height()), Qt::AlignLeft | Qt::AlignVCenter, turning ? volumeText(m_live) : QString::fromStdString(t.name), inter(12.5), QColor(kText), true);
        if (sound && !m_plain) {
            const double place = core::sliderPlace(turning ? m_live : core::decibels(t.volume)), y = r.y() + r.height() / 2.;
            const double side = r.height() < 22 ? 8 : 11;
            round(p, QRectF(kSlider, y - 1.5, kSliderWide, 3), 1.5, QColor(kTrack));
            round(p, QRectF(kSlider, y - 1.5, kSliderWide * place, 3), 1.5, QColor(kTrackGray));
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(kKnob));
            p.drawEllipse(QPointF(kSlider + kSliderWide * place, y), side / 2, side / 2);
            // Уровень: два столбика, −60…+6 дБ; верх красный, если звук зашкалил
            const QRectF m(197, r.y() + 4, 7, r.height() - 8);
            p.fillRect(m, QColor(0x1b, 0x1b, 0x1b));
            if (const auto n = m_needles.find(t.id); n != m_needles.end())
                for (int c = 0; c < 2; ++c) {
                    const double x = m.left() + c * 4, h = m.height() * (n->second[std::size_t(c)].level() - sound::Needle::kFloor) / (sound::Needle::kTop - sound::Needle::kFloor);
                    p.setOpacity(on ? 1 : kDisabled);
                    p.fillRect(QRectF(x, m.bottom() - h, 3, h), QColor(0x3e, 0xcf, 0x8e));
                    p.setOpacity(1);
                    if (n->second[std::size_t(c)].over()) p.fillRect(QRectF(x, m.top(), 3, 3), QColor(0xff, 0x5a, 0x5a));
                }
        }
        bool alone = false;
        if (sound) for (const auto &x : m_rows->rows) alone = alone || x->track->solo;
        p.setOpacity(on && (!alone || t.solo) ? 1 : kDisabled);
        drawIcon(p, sound && t.solo && on ? QStringLiteral("head") : sound ? (on ? QStringLiteral("spk") : QStringLiteral("spkx")) : on ? QStringLiteral("eye") : QStringLiteral("eyex"), QRectF(156, r.y() + (r.height() - 14) / 2., 14, 14), t.solo && sound && on ? QColor(0xff, 0xd1, 0x5c) : icon(i, Eye));
        p.setOpacity(1);
        drawIcon(p, t.locked ? QStringLiteral("lock") : QStringLiteral("unlock"), QRectF(177, r.y() + (r.height() - 13) / 2., 13, 13), t.locked ? QColor(0xff, 0xd1, 0x5c) : icon(i, Lock));
    }
    if (const QRect x = curveCross(); !x.isEmpty()) {
        const int top = x.center().y() - core::kCurveHeight / 2;
        p.fillRect(0, top, width(), core::kCurveHeight, QColor(0x1f, 0x1f, 0x1f));
        text(p, QRectF(22, top, 160, core::kCurveHeight), Qt::AlignLeft | Qt::AlignVCenter, m_curveName, inter(12.5), QColor(kGray), true);
        drawIcon(p, QStringLiteral("x"), QRectF(x.center().x() - 6, x.center().y() - 6, 13, 13), QColor(kGray));
    }
}

// ---------------------------------------------------------------- прокрутка по времени

void TimeBar::set(double from, double to) {
    if (from == m_from && to == m_to) return;
    m_from = from;
    m_to = to;
    update();
}

QRectF TimeBar::thumb() const {
    if (m_from <= 0 && m_to >= 1) return {};
    const double w = qMax(24., (m_to - m_from) * width()), part = m_to - m_from >= 1 ? 0 : m_from / (1 - (m_to - m_from));
    return {qBound(0., part, 1.) * (width() - w), (height() - 5) / 2., w, 5};
}

void TimeBar::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), QColor(kPanel));
    if (const QRectF t = thumb(); !t.isEmpty()) round(p, t, 2.5, QColor(0x55, 0x55, 0x55).lighter(underMouse() || m_drag >= 0 ? 130 : 100));
}

void TimeBar::mousePressEvent(QMouseEvent *e) {
    const QRectF t = thumb();
    if (e->button() != Qt::LeftButton || t.isEmpty()) return;
    // Мимо полоски — она встаёт серединой под мышь
    m_drag = e->position().x() >= t.left() && e->position().x() <= t.right() ? e->position().x() - t.left() : t.width() / 2;
    mouseMoveEvent(e);
}

void TimeBar::mouseMoveEvent(QMouseEvent *e) {
    const double free = width() - thumb().width();
    if (m_drag < 0 || free <= 0 || !onMove) return;
    onMove(qBound(0., (e->position().x() - m_drag) / free, 1.) * (1 - (m_to - m_from)));
}

bool TimeBar::event(QEvent *e) {
    if (e->type() == QEvent::HoverEnter || e->type() == QEvent::HoverLeave) update();
    return QWidget::event(e);
}

// ---------------------------------------------------------------- таймлайн

TimelinePanel::TimelinePanel(engine::Engine &engine, Commands &commands, QWidget *parent) : QWidget(parent) {
    m_strip = new ToolStrip(commands, this);
    m_view = new EngineView(engine, engine::TimelineScene{}, this);
    m_view->installEventFilter(this);
    m_tabs = new CompTabs(this);
    m_tabs->hide();
    m_heads = new TrackHeads(this);
    m_heads->onWheel = [this](QWheelEvent *e) { wheel(e, 0); };
    m_bar = new TimeBar(this);
    m_bar->onWheel = [this](QWheelEvent *e) {              // над полосой колесо листает время
        e->accept();
        const double turn = (e->angleDelta().y() ? e->angleDelta().y() : e->angleDelta().x()) / 120.;
        core::TimeView v = m_aim;
        v.start -= turn * 90 / v.scale;
        setView(core::boundView(v, end(), viewWidth()), kSmooth);
    };
    m_bar->onMove = [this](double from) {
        if (m_running) return;                 // во время воспроизведения таймлайн держится за линию
        core::TimeView v = shown();
        v.start = from * qMax(end(), v.start + viewWidth() / v.scale);
        setView(v);
    };
    m_addTrack = new Button(Button::Link, tx("track.add"), QStringLiteral("plus"), this);
    m_addTrack->setFontSize(12, 400);
    m_addTrack->setIconSize(13);
    m_addTrack->setGap(5);
    m_addTrack->setColor(QColor(kGray));
    connect(m_addTrack, &QAbstractButton::clicked, this, [this] { popup(kindsMenu(), m_addTrack->mapToGlobal(QPoint(0, m_addTrack->height() + 2)), m_addTrack->mapToGlobal(QPoint(0, -2)).y()); });
    m_heads->refuse = [this] { return refuse && refuse(); };
    m_heads->onCurveClose = [this] { closeCurve(); };
    m_heads->onToggle = [this](const core::Id &id, bool lock) {
        if (refuse && refuse()) return;
        core::Project p = m_project;
        core::Track t = *p.get<core::Track>(id);
        const bool sound = t.type == int(core::TrackType::Audio);
        if (lock) t.locked = !t.locked; else if (sound) t.muted = !t.muted; else t.visible = !t.visible;
        p.put(t);
        edit(std::move(p), lock ? "step.lock" : sound ? "step.track.mute" : "step.track.hide");
    };
    m_heads->onRename = [this](const core::Id &id, const QString &name) { core::Project p = m_project; if (core::renameTrack(p, id, name.toStdString())) edit(std::move(p), "step.track.name"); };
    m_heads->onMove = [this](const core::Id &id, int line, bool drop) { order(id, line, drop); };
    m_heads->onHeight = [this](const core::Id &id, int height, bool drop) {
        core::Project p = m_project;
        if (height >= 0) core::setTrackHeight(p, id, height);
        m_live.rows.reset();
        if (!drop && height >= 0) { m_live.rows = std::make_shared<const core::Rows>(core::rowsOf(p, m_project, *m_rows)); m_live.picked = m_picked; m_live.caught = -1; }
        if (drop && height != -1) { m_still = true; edit(std::move(p), "step.track.height"); m_still = false; }
        settle();
        m_heads->set(m_rows, m_lanes, m_scroll);
        push();
    };
    m_heads->onVolume = [this](const core::Id &id, double db, bool drop) {
        const auto was = m_project.get<core::Track>(id);
        if (!was) return;
        if (std::isnan(db)) return m_player->showLive(m_project, {});
        core::Track t = *was;
        t.volume = core::gainOf(db);
        core::Project p = m_project;
        p.put(t);
        if (!drop) return m_player->showLive(p, {});
        if (t.volume == was->volume) return m_player->showLive(m_project, {});
        edit(std::move(p), "step.track.volume");
    };
    m_heads->onVolumeStep = [this](const core::Id &id, double by) {
        core::Track t = *m_project.get<core::Track>(id);
        const double db = core::decibels(t.volume), to = std::isfinite(db) ? core::raised(db, by) : by > 0 ? -60 : db;      // от тишины вверх — сразу слышно
        t.volume = core::gainOf(!std::isfinite(db) || db + by >= -60 ? to : to - 100);
        if (t.volume == m_project.get<core::Track>(id)->volume) return;
        // Щелчки колеса с промежутком меньше секунды — один шаг
        const double now = engine::nowMs();
        if (!(m_turned == id) || now - m_turnedAt > 1000) ++m_turn;
        m_turned = id;
        m_turnedAt = now;
        core::Project p = m_project;
        p.put(t);
        edit(std::move(p), "step.track.volume", QStringLiteral("track volume %1").arg(m_turn));
    };
    m_meters.setInterval(33);
    connect(&m_meters, &QTimer::timeout, this, [this] {
        const double now = engine::nowMs(), passed = std::exchange(m_metered, now);
        const bool on = m_player->playing();
        const sound::Heard heard = m_player->transport().levels();
        const double seconds = qBound(0., (now - passed) / 1000, .2);
        if (onHeard) onHeard(heard, seconds, on);
        if (!m_heads->step(heard.tracks, seconds, on) && !on) m_meters.stop();
    });
    m_heads->onMenu = [this](const core::Id &id, const QPoint &at) { popup(trackMenu(id), at); };
    m_fit = new Button(Button::Link, {}, QStringLiteral("fit"), this);
    m_fit->setIconSize(14);
    m_fit->setColor(QColor(kGray));
    m_fit->setAccessibleName(tx("timeline.fit"));
    m_fit->setToolTip(tx("timeline.fit"));
    Tooltips::setKey(m_fit, commands.key("timeline.fit"));
    connect(m_fit, &QAbstractButton::clicked, this, [&commands] { commands.trigger("timeline.fit"); });
    m_scale = new Slider(tx("timeline.scale"), 0, 1000, this);
    m_scale->setGray(true);
    m_scale->setToolTip(tx("timeline.scale"));
    connect(m_scale, &QSlider::valueChanged, this, [this](int value) {
        const double w = viewWidth();
        const core::TimeView v = shown();
        // Вокруг линии, если она видна, иначе вокруг середины
        const double at = v.x(scene().place(engine::nowMs())), x = at >= 0 && at <= w ? at : w / 2;
        setView(core::zoomView(v, core::sliderToScale(value / 1000., core::lowestScale(end(), w)), x, end(), w));
    });
    m_ease.setSingleShot(true);
    connect(&m_ease, &QTimer::timeout, this, [this] { m_lasts = 0; push(); showBar(); hoverAgain(); });
    m_fading.setSingleShot(true);
    connect(&m_fading, &QTimer::timeout, this, [this] { m_fades.reset(); m_gone.reset(); push(); showBar(); });
    m_edge.setInterval(15);
    m_edge.setTimerType(Qt::PreciseTimer);
    connect(&m_edge, &QTimer::timeout, this, [this] {
        const double w = viewWidth(), band = std::abs(m_mouse - m_pressed.x()) > 4 ? 14 : 0;      // край таймлайна бывает и краем экрана: дальше мышь не уйдёт
        const double out = m_mouse < 0 ? m_mouse : m_mouse > w - band ? qMax(4., (m_mouse - w + band) * 1.5) : 0;
        // Ctrl нажали или отпустили, а мышь стоит
        const auto held = heldKeys();
        const bool turned = arranging() && (held ^ m_held) & Qt::ControlModifier && m_view->window()->isActiveWindow();
        const int over = lanesOver();
        if (!out && !over && !turned) return;
        if (out) {
            core::TimeView v = m_aim;
            v.start += qBound(-40., out * .5, 40.) / v.scale;
            setView(core::boundView(v, end(), w));
        }
        if (over) scrollLanes(m_scroll + over);
        if (m_grab == Grab::Cursor) drag(m_mouse);
        else if (arranging()) arrange(m_at, turned ? held : m_held);
        else if (out && m_grab != Grab::None && m_grab != Grab::Lanes) {           // скобка, ключ, край перехода, отрезок, уголок входа
            QMouseEvent again(QEvent::MouseMove, QPointF(m_mouse, m_at.y()), m_view->mapToGlobal(QPointF(m_mouse, m_at.y())), Qt::NoButton, Qt::LeftButton, held);
            eventFilter(m_view, &again);
        }
    });
    push();
}

void TimelinePanel::setPlayer(Player &p, Settings &s) {
    m_player = &p;
    m_settings = &s;
    m_strip->setPlayer(p, s);
    p.setStripsView(m_view);
    push();
    connect(&p, &Player::moved, this, [this] { cursorMoved(); });
    connect(&p, &Player::stateChanged, this, [this] { playChanged(); if (m_player->playing() && !m_meters.isActive()) { m_metered = engine::nowMs(); m_meters.start(); } });
    connect(&p, &Player::speedChanged, this, [this] { push(); });
}

int TimelinePanel::room() const { return qMax(0, m_view->height() - kRuler); }

void TimelinePanel::settle() {
    const core::Rows &rows = m_live.rows ? *m_live.rows : *m_rows;             // пока тянут высоту — уже по ней
    m_curveRow = -1;
    QString name;
    const auto find = [&](const auto &c) { name = keyName(*c, m_curve.row); for (int i = 0; i < int(rows.rows.size()); ++i) if (rows.rows[std::size_t(i)]->track->id == c->track) m_curveRow = i; };
    if (const auto clip = m_curve.clip ? m_project.get<core::Clip>(m_curve.clip) : nullptr) find(clip);
    else if (const auto cue = m_curve.clip ? m_project.get<core::Cue>(m_curve.clip) : nullptr) find(cue);
    else if (const auto mask = m_curve.clip ? m_project.get<core::Mask>(m_curve.clip) : nullptr) find(mask);
    m_lanes = core::lanes(rows, room() - (m_curveRow >= 0 ? core::kCurveHeight : 0));
    core::openCurve(m_lanes, m_curveRow);
    m_heads->setCurve(m_curveRow, m_curveRow >= 0 ? name : QString());
    m_scroll = qBound(0, m_scroll, qMax(0, core::lanesHeight(m_lanes) - room()));
}

void TimelinePanel::setProject(const core::Project &p, const core::Id &id) {
    const bool other = !(id == m_id);
    const double before = end();
    auto rows = std::make_shared<core::Rows>(other ? core::rowsOf(p) : core::rowsOf(p, m_project, *m_rows));
    if (!other) appear(p, rows); else { m_fades.reset(); m_gone.reset(); m_undone = false; }
    m_rows = std::move(rows);
    m_project = p;
    if (m_grab == Grab::None) m_live = {};                 // показывали, пока тянули справа
    refreshJoin();
    ++m_sets;
    m_led = std::make_shared<const std::set<core::Id>>(core::led(p));
    m_id = id;
    // Клип сдвинули или подрезали — отрезок уже не о том месте
    if (m_segment.clip) if (const auto z = core::pieceOf(p, m_segment.clip); other || !z || m_segment.from < z->start || m_segment.to > z->end) m_segment = {};
    // Правка пришла со стороны, например отмена, — начатое мышью больше не к месту
    dropLeave();
    if (m_grab == Grab::Level || m_level) { m_grab = Grab::None; m_level.reset(); m_live = {}; m_tip = {}; }
    if (arranging()) { m_grab = Grab::None; m_edge.stop(); m_move.reset(); m_trim.reset(); m_pace.reset(); m_tip = {}; m_ripple.reset(); m_live = {}; m_frame = {}; }
    if (other) { m_picked.clear(); m_aim = {}; m_lasts = 0; m_scroll = 0; m_fresh = true; m_hover = {}; m_lost.reset(); m_grab = Grab::None; m_edge.stop(); }
    // В пустой проект добавили ролик — он виден целиком; дальше масштаб выбирает человек
    if (m_fresh && (other || before <= 0) && end() > 0) m_aim = core::fitView(end(), viewWidth());
    m_aim = core::boundView(m_aim, end(), viewWidth());
    m_picked = core::prune(p, m_picked);
    if (!p.get<core::Marker>(m_marker)) m_marker = {};
    if (m_grab == Grab::RangeIn || m_grab == Grab::RangeOut || m_grab == Grab::Mark || m_grab == Grab::Lane) m_grab = Grab::None;
    m_order = -1;
    m_heads->letGo();
    m_markAt = -1;
    showRange();
    measureApart(p);
    keysChanged();
    settle();
    m_heads->set(m_rows, m_lanes, m_scroll);
    push();
    showBar();
}

void TimelinePanel::setLost(std::set<core::Id> media) {
    m_lost = std::make_shared<const std::set<core::Id>>(std::move(media));
    push();
}

void TimelinePanel::setLive(const core::Id &clip, std::vector<std::int64_t> at) {
    if (m_follow.clip == clip && m_follow.at == at) return;
    m_follow = {clip, std::move(at)};
    push();
}

void TimelinePanel::setStripes(std::vector<engine::TimelineScene::Stripe> stripes) {
    auto s = scene();
    if (s.stripes == stripes) return;
    s.stripes = std::move(stripes);
    m_view->setScene(s);
}

void TimelinePanel::showLevels(const core::Project &p) {
    if (m_grab != Grab::None) return;
    m_live.rows = std::make_shared<const core::Rows>(core::rowsOf(p, m_project, *m_rows));
    m_live.picked = m_picked;
    m_live.caught = -1;
    push();
}

void TimelinePanel::push() {
    if (m_still) return;                                   // отпустили кусок: старого места показывать не надо, сейчас придёт новое
    auto s = scene();
    s.scale = devicePixelRatioF();
    s.view = m_aim;
    s.from = m_was;
    s.since = m_since;
    s.lasts = m_lasts;
    s.cursor = double(m_cursor) / double(core::kFlicks);
    s.bright = m_bright || m_grab == Grab::Cursor;
    s.rows = m_live.rows ? m_live.rows : m_rows;
    // Видео и его звук сцеплены — подсвечены вместе: видно, что двигаться и удаляться будут оба
    if (m_litOf != m_sets || m_lit != m_picked) { m_litOf = m_sets; m_lit = m_picked; m_litAll = std::make_shared<const std::set<core::Id>>(core::together(m_project, m_picked)); }
    s.picked = m_live.rows && !(m_live.picked == m_picked) ? std::make_shared<const std::set<core::Id>>(m_live.picked) : m_litAll;
    s.ghosts = m_live.ghosts.empty() ? nullptr : std::make_shared<const std::set<core::Id>>(m_live.ghosts);
    s.apart = m_apart;
    s.caught = m_live.rows ? m_live.caught : m_caught;
    s.insert = m_live.insert;
    s.frame = m_frame;
    s.tip = m_tip;
    s.take = m_take;
    s.segment = {m_segment.clip, double(m_segment.from) / double(core::kFlicks), double(m_segment.to) / double(core::kFlicks)};
    s.cut = m_cut;
    keyScene(s);
    s.marks.clear();
    m_project.each<core::Marker>([&](const core::Marker &m) { s.marks.push_back({m_markAt >= 0 && m.id == m_marker ? m_markAt : double(m.time) / double(core::kFlicks), m.id == m_marker}); });
    s.rangeFrom = m_rangeFrom;
    s.rangeTo = m_rangeTo;
    s.fades = m_fades;
    s.gone = m_gone;
    s.lanes = m_live.rows && m_live.lanes.size() == m_live.rows->rows.size() ? m_live.lanes : m_lanes;
    s.scroll = m_scroll;
    s.hover = m_hover;
    s.mouse = end() > 0 ? m_mouseLine : -1;
    s.lost = m_lost;
    s.lostText = tx("clip.lost").toStdString();
    s.led = m_led;
    s.ways = wayNames();
    s.paints = m_paints;
    s.clock = m_running ? m_player->clock() : std::function<double()>();
    if (m_player) { s.rate = m_player->speed(); s.line = m_player->returns(); s.open = m_player->recording(); s.strips = m_player->strips(); }
    m_view->setScene(s);
}

core::TimeView TimelinePanel::shown() const { return scene().seen(engine::nowMs(), viewWidth()); }

void TimelinePanel::setView(const core::TimeView &v, int ms) {
    m_was = shown();
    m_aim = v;
    m_fresh = false;
    m_since = engine::nowMs();
    if (!motion()) ms = 0;                     // «Анимация интерфейса» выключена
    m_lasts = ms;
    if (ms > 0) m_ease.start(ms + 20); else m_ease.stop();
    m_view->setRunning(m_running || ms > 0 || m_fading.isActive());
    push();
    showBar();
}

void TimelinePanel::showBar() {
    if (!m_ease.isActive() && !m_fading.isActive() && !m_running) m_view->setRunning(false);
    const core::TimeView v = m_lasts > 0 && !m_running ? m_aim : shown();
    const double w = viewWidth(), to = v.start + w / v.scale, all = qMax(end(), to);
    m_bar->set(end() > 0 ? v.start / all : 0, end() > 0 ? to / all : 1);
    const QSignalBlocker quiet(m_scale);
    m_scale->setEnabled(end() > 0);
    m_scale->setValue(qRound(core::scaleToSlider(v.scale, core::lowestScale(end(), w)) * 1000));
}

void TimelinePanel::fitAll() { setView(core::fitView(end(), viewWidth()), kGlide); }

void TimelinePanel::playChanged() {
    if (m_grab == Grab::Cursor) return;
    const bool on = m_player->playing();
    if (on == m_running) return push();
    const core::TimeView was = shown();
    m_running = on;
    if (on) {
        // Линия за серединой или за краем — таймлайн подъезжает
        m_cursor = m_player->cursor();
        const double at = double(m_player->place()) / double(core::kFlicks);
        setView(was, core::followView(was, at, qMax(end(), at), viewWidth()) == was ? 0 : kGlide);
    } else {
        setView(was);
        m_cursor = m_player->cursor();
        const double at = double(m_cursor) / double(core::kFlicks), x = was.x(at);
        if (x < 0 || x > viewWidth()) setView(core::centerView(was, at, end(), viewWidth()), kGlide);
        else push();
    }
}

void TimelinePanel::cursorMoved() {
    const std::int64_t now = m_player->cursor();
    if (now == m_cursor) { if (m_running) showBar(); return; }
    m_cursor = now;
    push();
    if (m_running || m_grab == Grab::Cursor) return showBar();
    // Курсор ушёл за край от клавиш или щелчка по реплике — таймлайн за ним
    const double at = double(now) / double(core::kFlicks), x = m_aim.x(at);
    if (x < 0 || x > viewWidth()) setView(core::centerView(m_aim, at, end(), viewWidth()), kGlide);
}

void TimelinePanel::scrollLanes(int to) {
    to = qBound(0, to, qMax(0, core::lanesHeight(m_lanes) - room()));
    if (to == m_scroll) return;
    m_scroll = to;
    m_heads->set(m_rows, m_lanes, m_scroll);
    push();
}

void TimelinePanel::revealTrack(const core::Id &track) {
    for (std::size_t i = 0; m_rows && i < m_rows->rows.size() && i < m_lanes.size(); ++i) {
        if (!(m_rows->rows[i]->track->id == track)) continue;
        const int top = m_lanes[i].y, low = top + m_lanes[i].h;
        if (low - m_scroll > room()) scrollLanes(low - room());
        else if (top < m_scroll) scrollLanes(top);
        return;
    }
}

void TimelinePanel::wheel(QWheelEvent *e, double x) {
    e->accept();
    const double w = viewWidth();
    const QPoint d = e->angleDelta();
    if (e->modifiers() & Qt::AltModifier) {    // высота всех дорожек; с Alt Windows меняет оси местами
        const int turn = d.y() ? d.y() : d.x();
        if (!turn || m_rows->rows.empty() || arranging() || (refuse && refuse())) return;
        core::Project p = m_project;
        core::stepHeights(p, m_lanes, *m_rows, qRound(turn / 120. * 6));
        return edit(std::move(p), "step.track.height", QStringLiteral("heights"));
    }
    if (end() <= 0) return;
    if (e->modifiers() & Qt::ControlModifier) {
        if (!d.y()) return;
        const core::TimeView v = shown();
        // Воспроизведение: вокруг линии, иначе она прыгнет
        if (m_running) x = v.x(scene().place(engine::nowMs()));
        return setView(core::zoomView(v, m_aim.scale * std::pow(kStep, d.y() / 120.), x, end(), w), kSmooth);
    }
    const bool pad = m_settings && optionOn(*m_settings, "touchpad"), tall = core::lanesHeight(m_lanes) > room();
    const bool alongLanes = d.y() && !(e->modifiers() & Qt::ShiftModifier) && (pad || tall);
    if (alongLanes) scrollLanes(m_scroll - qRound(d.y() / 120. * 48));
    const double turn = (alongLanes ? 0 : d.y()) + d.x();
    if (!turn || m_running) return;            // во время воспроизведения таймлайн держится за линию
    core::TimeView v = m_aim;
    v.start -= turn / 120 * w * .1 / v.scale;
    setView(core::boundView(v, end(), w), pad ? 0 : kSmooth);
    if (!m_ease.isActive()) hoverAgain();
}

double TimelinePanel::headX() const { const auto &s = scene(); return shown().x(s.clock && !s.line ? s.place(engine::nowMs()) : s.cursor); }
bool TimelinePanel::onHead(const QPointF &p) const { return end() > 0 && p.y() >= kRuler - 18 && p.y() < kRuler && std::abs(headX() - p.x()) <= 9; }
bool TimelinePanel::nearLine(const QPointF &p) const {
    if (p.y() < kRuler) return onHead(p);
    if (end() <= 0) return false;
    const auto &s = scene();
    const core::TimeView v = shown();
    return std::abs(v.x(s.cursor) - p.x()) <= kNear || (s.clock && std::abs(v.x(s.place(engine::nowMs())) - p.x()) <= kNear);
}

TimelinePanel::Hit TimelinePanel::hitAt(const QPointF &p) const {
    Hit h;
    if (p.y() < kRuler) return h;
    h.row = core::laneAt(m_lanes, int(p.y()) - kRuler + m_scroll);
    if (h.row < 0) return h;
    const core::TrackRow &row = *m_rows->rows[std::size_t(h.row)];
    h.bar = row.at(flicks(p.x()));
    if (!h.bar || row.track->locked) return h;
    const core::TimeView v = shown();
    const double a = v.x(double(h.bar->start) / double(core::kFlicks)), b = v.x(double(h.bar->end) / double(core::kFlicks));
    if (b - a > 21) { h.left = p.x() - a < 7; h.right = !h.left && b - p.x() < 7; }
    if (h.bar->kind == core::Kind::Clip && row.track->type == int(core::TrackType::Audio) && m_tool == Tool::Cursor) {
        const core::Lane &lane = m_lanes[std::size_t(h.row)];
        h.box = {a, double(kRuler + lane.y - m_scroll + 1), b - a, double(lane.h - 2)};
        h.level = core::levelHit(static_cast<const core::Clip &>(*h.bar->what), h.box, p.x(), p.y(), b - a > 21 ? 7 : 0, false);
        const auto cross = [&](bool out) -> std::optional<core::Cross> {
            const core::Clip &c = static_cast<const core::Clip &>(*h.bar->what);
            if (out) return core::crossAt(m_project, c, true);
            // Слева — сосед по дорожке: весь проект ради него не обходим
            for (const core::Bar *b = h.bar; b != row.bars.data();) if (--b; b->end <= c.start) { const core::Clip &left = static_cast<const core::Clip &>(*b->what); return left.joinTo == c.id ? core::crossAt(m_project, left, true) : std::nullopt; }
            return {};
        };
        for (const bool out : {false, true}) if (!h.level.what) if (const auto x = cross(out)) {
            const double half = double(x->length) / 2 / double(h.bar->end - h.bar->start) * (b - a);
            if (std::abs(p.x() - (out ? b - half : a + half)) <= 5) h.level.what = out ? core::LevelHit::Out : core::LevelHit::In;
        }
        if (h.level.what) h.left = h.right = false;
    }
    return h;
}

std::int64_t TimelinePanel::reach() const { return m_settings && optionOn(*m_settings, "magnet") ? std::int64_t(12 / shown().scale * double(core::kFlicks)) : 0; }

void TimelinePanel::measureApart(const core::Project &p) {
    const auto all = core::apart(p);
    if (all.empty()) { m_apart.reset(); return; }
    auto r = std::make_shared<std::map<core::Id, std::string>>();
    for (const auto &[id, n] : all) {
        const int k = std::abs(n);
        const char *word = k % 100 / 10 == 1 || k % 10 == 0 || k % 10 > 4 ? "clip.apart.many" : k % 10 == 1 ? "clip.apart.one" : "clip.apart.few";
        (*r)[id] = tx(word).arg((n > 0 ? QStringLiteral("+") : QStringLiteral("−")) + QString::number(k)).toStdString();
    }
    m_apart = std::move(r);
}

// Соединённые выделяются все сразу
core::Picked TimelinePanel::unit(const core::Id &id) const {
    const auto x = core::pieceOf(m_project, id);
    if (!x || !x->group) return {id};
    return units({id});
}
core::Picked TimelinePanel::units(const core::Picked &all) const {
    core::Picked s = all;
    std::set<core::Id> groups;
    for (const core::Id &id : all) if (const auto x = core::pieceOf(m_project, id); x && x->group) groups.insert(x->group);
    if (groups.empty()) return s;
    for (const auto &r : m_rows->rows) for (const core::Bar &b : r->bars) if (const auto x = core::pieceOf(m_project, b.id); x && x->group && groups.contains(x->group)) s.insert(b.id);
    return s;
}

void TimelinePanel::setPicked(core::Picked s, const core::Id &main) {
    s = core::prune(m_project, s);
    if (!s.empty()) m_marker = {};
    if (main && (m_key.clip || m_join)) { m_key = {}; m_join = {}; push(); tellJoint(); }       // выбрали сам кусок, а не ключ на нём
    if (main && s.contains(main) && s == m_picked && !(m_taken == main)) { m_taken = main; push(); if (onPicked) onPicked(); return; }
    if (s == m_picked) return;
    // Набранное в поле без Enter — тому, кого выделяли, пока печатали
    if (auto *f = qobject_cast<QLineEdit *>(QApplication::focusWidget()); f && !dynamic_cast<Dialog *>(f->window())) { f->clearFocus(); s = core::prune(m_project, s); }
    // Ключ и переход, выбранные раньше, к новому выделению не относятся: «Удалить» — про него
    if (m_key.clip && !s.contains(m_key.clip)) m_key = {};
    if (m_join && !s.empty()) { m_join = {}; tellJoint(); }
    m_picked = std::move(s);
    if (main && m_picked.contains(main)) m_taken = main;
    push();
    if (onPicked) onPicked();
}

// На этом месте уже было то же самое: другой кусок того же файла — это не то же
static bool sameThere(const core::Bar &a, const core::Bar &b, std::int64_t at) {
    if (a.kind == core::Kind::Clip) return a.media == b.media && std::abs(core::insideFile(static_cast<const core::Clip &>(*a.what), at) - core::insideFile(static_cast<const core::Clip &>(*b.what), at)) < core::kFlicks / 1000;
    return a.kind != core::Kind::Cue || static_cast<const core::Cue &>(*a.what).text == static_cast<const core::Cue &>(*b.what).text;
}

// Появились и исчезли: плавно. Разрезанное, перенесённое и подрезанное и так было на глазах
void TimelinePanel::appear(const core::Project &now, const std::shared_ptr<core::Rows> &rows) {
    const bool undone = std::exchange(m_undone, false), quiet = std::exchange(m_quiet, false);
    if (!motion() || quiet) return;
    auto fades = std::make_shared<std::map<core::Id, engine::TimelineScene::Fade>>();
    auto gone = std::make_shared<std::vector<engine::TimelineScene::Gone>>();
    const double at = engine::nowMs();
    const auto look = [&](const core::Rows &here, const core::Rows &there, const core::Project &other, auto f) {
        for (std::size_t r = 0; r < here.rows.size(); ++r) {
            const core::TrackRow &row = *here.rows[r];
            const core::TrackRow *same = nullptr;
            for (const auto &x : there.rows) if (x->track->id == row.track->id) same = x.get();
            if (same == &row) continue;        // дорожку не трогали
            for (const core::Bar &b : row.bars) {
                if (other.table(b.kind).find(b.id)) continue;
                const std::int64_t middle = b.start + (b.end - b.start) / 2;
                if (same) if (const core::Bar *was = same->at(middle); was && was->kind == b.kind && sameThere(*was, b, middle)) continue;
                f(b, int(r));
            }
        }
    };
    look(*rows, *m_rows, m_project, [&](const core::Bar &b, int) { (*fades)[b.id] = {at, undone}; });
    look(*m_rows, *rows, now, [&](const core::Bar &b, int row) { gone->push_back({b, row, at}); });
    // Много сразу — например, автосубтитры: появляются все вместе, но удалённые не рисуем
    if (gone->size() > 2000) gone->clear();
    if (fades->empty() && gone->empty()) return;
    m_fades = std::move(fades);
    m_gone = std::move(gone);
    m_fading.start(int(undone ? engine::TimelineScene::kFlash : engine::TimelineScene::kAppear) + 20);
    m_view->setRunning(true);
}

// Звук сам по себе, без видео и соединённых
bool TimelinePanel::alone(const core::Id &id) const {
    if (m_aloneKey != std::pair(m_sets, id)) { m_aloneKey = {m_sets, id}; m_alone = core::together(m_project, {id}).size() == 1; }
    return m_alone;
}

std::int64_t TimelinePanel::cutPlace(double x) {
    const std::int64_t t = qMax<std::int64_t>(0, flicks(x));
    const std::int64_t pull = reach();
    if (pull > 0 && m_cutKey != std::pair(m_sets, m_cursor)) { m_cutKey = {m_sets, m_cursor}; m_cutMagnet = core::Magnet(m_project, {}, m_cursor); }
    const auto n = pull > 0 ? m_cutMagnet.near_(t, pull) : std::nullopt;
    m_caught = n ? double(*n) / double(core::kFlicks) : -1;
    return n ? *n : t;
}

void TimelinePanel::peek(const QPointF &p) {
    const bool on = m_player && !m_player->playing() && !m_player->recording() && m_grab == Grab::None && m_ease.isActive() == false && p.x() >= 0 && p.x() <= viewWidth() && p.y() >= 0 && flicks(p.x()) < m_player->end() && !QApplication::mouseButtons() && !QApplication::activePopupWidget();
    if (!on && !std::exchange(m_peeking, false)) return;
    m_peeking = on;
    m_player->peek(on ? std::optional(flicks(p.x())) : std::nullopt);
}

// Временный ползунок: показывает место под мышью, а щелчок ставит туда красный. У «Обрезки» над клипом своя линия
void TimelinePanel::followMouse(double x) {
    if (x == m_mouseLine) return;
    m_mouseLine = x;
    push();
}

// Таймлайн уехал под стоящей мышью: под ней другое место
void TimelinePanel::hoverAgain() { if (m_mouseAt.x() >= 0 && m_grab == Grab::None) hover(m_mouseAt); }

void TimelinePanel::hover(const QPointF &p) {
    m_mouseAt = p;
    peek(p);
    {
        const bool in = m_player && end() > 0 && p.x() >= 0 && p.x() <= viewWidth() && p.y() >= 0 && !nearLine(p);
        const bool knife = m_tool == Tool::Cut && hitAt(p).bar;
        followMouse(in && !knife ? p.x() : -1);
    }
    if (m_tool == Tool::Cut) {
        const Hit h = hitAt(p);
        const bool on = h.bar && !m_rows->rows[std::size_t(h.row)]->track->locked;
        const double was = m_cut, caught = m_caught;
        m_caught = -1;
        // Линия — там, где разрез и встанет: на кадре, а у одиночного звука точнее
        if (on) {
            const std::int64_t t = cutPlace(p.x());
            const bool sound = m_rows->rows[std::size_t(h.row)]->track->type == int(core::TrackType::Audio) && alone(h.bar->id);
            m_cut = double(sound ? t : core::Grid(m_project).snap(t)) / double(core::kFlicks);
        } else m_cut = -1;
        m_view->setCursor(on ? Qt::SplitHCursor : Qt::ArrowCursor);
        const core::Id at = h.bar ? h.bar->id : core::Id{};
        if (was != m_cut || caught != m_caught || !(at == m_hover) || m_bright) { m_hover = at; m_bright = false; push(); }
        return;
    }
    if (p.y() < kRuler) {                                  // маркер и скобки отрезка: видно, что за них берутся
        const core::TimeView v = shown();
        const bool head = onHead(p);
        const core::Id mark = head ? core::Id{} : markerAt(p.x());
        const bool range = !mark && m_rangeFrom >= 0 && p.y() >= 5 && (std::abs(p.x() - v.x(m_rangeFrom) - 2) <= 5 || std::abs(p.x() - v.x(m_rangeTo) + 2) <= 5);
        if (mark || range) { if (std::exchange(m_bright, false)) push(); m_view->setCursor(mark ? Qt::PointingHandCursor : Qt::SizeHorCursor); return; }
    }
    if (hoverKeys(p)) return;
    const Hit h = hitAt(p);
    using Level = core::LevelHit;
    const bool grip = h.level.what;
    const bool bright = nearLine(p) && !h.left && !h.right && !grip;      // край клипа, точка и уголок главнее линии
    core::Id at;
    QString name;
    if (h.bar) {
        at = h.bar->id;
        name = QString::fromStdString(core::barName(*h.bar, wayNames()));
        if (const int n = core::barKeys(*h.bar)) name += QStringLiteral(" · ") + tx("clip.keys").arg(n);
    }
    if (h.level.what == Level::In || h.level.what == Level::Out) m_view->setCursor(fadeCursor(h.level.what == Level::Out));
    else m_view->setCursor(bright || h.left || h.right ? Qt::SizeHorCursor : Qt::ArrowCursor);
    if (at == m_hover && bright == m_bright) return;
    if (!(at == m_hover)) { Tooltips::hideNow(); m_view->setToolTip(name); }
    m_hover = at;
    m_bright = bright;
    push();
}

void TimelinePanel::drag(double x) {
    m_mouse = x;
    const double w = viewWidth();
    std::int64_t to = std::int64_t(std::llround(qMax(0., m_aim.at(qBound(0., x - m_offset, w))) * double(core::kFlicks)));
    const auto n = m_magnet.near_(to, reach());
    m_caught = n ? double(*n) / double(core::kFlicks) : -1;
    if (n) to = *n;
    m_player->dragCursor(to, n.has_value());
    push();
}

void TimelinePanel::grabLine(const QPointF &at) {
    const core::TimeView v = shown();
    if (!m_player->grabCursor()) { m_grab = Grab::None; return; }       // идёт запись
    m_grab = Grab::Cursor;
    m_running = false;
    m_magnet = core::Magnet(m_project, {}, {});
    setView(v);                                // пока тянут, таймлайн не едет сам
    m_edge.start();
    drag(at.x());
}

int TimelinePanel::lanesOver() const {
    if (m_grab != Grab::Move && m_grab != Grab::Frame) return 0;
    const double y = m_at.y();
    if (y > m_view->height() - 8) return 6;
    return y < kRuler + 8 && m_scroll > 0 ? -6 : 0;
}

QRect TimelinePanel::barRect(const core::Id &id) const {
    const auto z = core::pieceOf(m_project, id);
    if (!z) return {};
    for (std::size_t i = 0; i < m_rows->rows.size() && i < m_lanes.size(); ++i) {
        if (!(m_rows->rows[i]->track->id == z->track)) continue;
        const core::TimeView v = shown();
        const int a = qMax(0, qRound(v.x(double(z->start) / double(core::kFlicks)))), b = qMin(m_view->width(), qRound(v.x(double(z->end) / double(core::kFlicks))));
        return {m_view->mapToGlobal(QPoint(qMin(a, m_view->width()), kRuler + m_lanes[i].y - m_scroll)), QSize(qMax(1, b - a), m_lanes[i].h)};
    }
    return {};
}

void TimelinePanel::press(QMouseEvent *e) {
    if (std::exchange(m_peeking, false) && m_player) m_player->peek({});
    followMouse(-1);
    if (onPress) onPress();
    if (QWidget *f = QApplication::focusWidget()) f->clearFocus();
    if (e->button() == Qt::RightButton && m_grab == Grab::None && m_player) return contextMenu(e->position(), e->globalPosition().toPoint());
    if (e->button() != Qt::LeftButton || !m_player || end() <= 0) return;
    const QPointF p = e->position();
    m_pressed = m_at = p;
    m_mouse = p.x();
    m_held = e->modifiers();
    m_offset = 0;
    m_from = flicks(p.x());
    m_fromY = p.y() + m_scroll;
    const int all = core::lanesHeight(m_lanes);
    if (p.y() >= kRuler && all > room() && p.x() >= m_view->width() - 11) {
        const double h = qMax(24., double(room()) * room() / all), y = kRuler + (room() - h) * m_scroll / qMax(1, all - room());
        m_offset = p.y() >= y && p.y() <= y + h ? p.y() - y : h / 2;
        m_grab = Grab::Lanes;
        return;
    }
    if (m_marker) { m_marker = {}; push(); }           // щёлкнули не по нему — уже не выбран
    if (p.y() < kRuler) {
        const bool head = onHead(p);                   // наконечник главнее маркера под ним: иначе за него не взяться
        if (const core::Id m = head ? core::Id{} : markerAt(p.x())) {      // щелчок по маркеру: выбран, и курсор на нём
            setPicked({});
            m_marker = m;
            push();
            m_grab = Grab::Mark;                       // без движения — просто щелчок
            m_rangePulled = false;
            m_offset = p.x() - shown().x(double(m_project.get<core::Marker>(m)->time) / double(core::kFlicks));
            m_magnet = core::Magnet(m_project, {}, m_cursor);
            return m_player->go(m_project.get<core::Marker>(m)->time, true);
        }
        if (m_rangeFrom >= 0) {                        // скобки отрезка
            const core::TimeView v = shown();
            const double a = v.x(m_rangeFrom), b = v.x(m_rangeTo);
            if (p.y() >= 5 && (std::abs(p.x() - a - 2) <= 5 || std::abs(p.x() - b + 2) <= 5)) {
                if (refuse && refuse()) return;
                m_grab = std::abs(p.x() - a - 2) < std::abs(p.x() - b + 2) ? Grab::RangeIn : Grab::RangeOut;
                m_magnet = core::Magnet(m_project, {}, m_cursor);
                m_rangePulled = false;
                return;
            }
        }
        if (head) m_offset = p.x() - headX();          // линия не прыгает под мышь
        return grabLine(p);
    }
    if (pressKeys(e)) return;
    if (const int row = core::laneAt(m_lanes, int(p.y()) - kRuler + m_scroll); m_tool == Tool::Cursor && !nearLine(p) && markLane(row) && p.x() <= shown().x(end())) {      // водяной знак: щёлкнуть — настройки, тянуть — на другой слой
        m_grab = Grab::Lane;
        m_order = -1;
        m_rangePulled = false;
        m_orderLanes = m_lanes;
        return;
    }
    const Hit h = hitAt(p);
    if (m_tool == Tool::Cut) {                 // курсор этим инструментом — только на линейке
        if (h.bar && !m_rows->rows[std::size_t(h.row)]->track->locked) cutHere(h.bar->id, cutPlace(p.x()));
        else { m_taken = {}; m_grab = Grab::Click; }
        return;
    }
    if (e->type() == QEvent::MouseButtonDblClick && h.bar && h.bar->look == core::Look::Compound && !h.level.what && onCompound) {
        m_grab = Grab::None;
        return onCompound(Comp::Open, h.bar->id);
    }
    if (e->type() == QEvent::MouseButtonDblClick && h.bar && h.bar->look == core::Look::Subs && !m_rows->rows[std::size_t(h.row)]->track->locked && onCueText) {
        m_grab = Grab::None;
        return onCueText(h.bar->id);
    }
    const bool free = h.bar && !m_rows->rows[std::size_t(h.row)]->track->locked;
    m_taken = free ? h.bar->id : core::Id{};
    m_left = h.left;
    if (free && m_held & Qt::AltModifier && h.box.w > 0) {      // Alt — только отрезок, что бы ни было под мышью
        m_grab = Grab::Segment;
        m_levelAt = h;
        m_levelAt.bar = nullptr;
        m_levelMagnet = core::Magnet(m_project, {}, m_cursor);
        if (!m_picked.contains(m_taken)) setPicked(unit(m_taken));
        return clearSegment();
    }
    if (m_segment.clip && !(m_segment.clip == m_taken)) clearSegment();
    if (const auto what = h.level.what; free && what) {
        m_grab = Grab::Level;
        m_levelAt = h;
        m_levelAt.bar = nullptr;
    } else if (h.left || h.right) m_grab = Grab::Trim;
    else m_grab = nearLine(p) ? Grab::Near : free ? Grab::Body : Grab::Click;
    // Клип выделяется сразу на нажатии; с Ctrl — когда ясно, что это не копия
    if (free && m_grab != Grab::Near && !(m_held & Qt::ControlModifier) && !m_picked.contains(m_taken)) setPicked(unit(m_taken));
}

void TimelinePanel::arrange(const QPointF &p, Qt::KeyboardModifiers m) {
    m_at = p;
    m_mouse = p.x();
    m_held = m;
    const double frame = shown().scale * double(core::Grid(m_project).time(1)) / double(core::kFlicks);
    if (m_grab == Grab::Move) {
        core::Move::Where w;
        w.by = flicks(p.x()) - m_from;
        const double y = p.y() - kRuler + m_scroll;
        w.row = y < 0 ? -1 : core::laneAt(m_lanes, int(y));
        if (y >= 0 && w.row < 0) w.row = int(m_lanes.size());          // ниже всех строк — новая дорожка
        if (w.row >= 0 && w.row < int(m_lanes.size())) w.lower = y - m_lanes[std::size_t(w.row)].y > m_lanes[std::size_t(w.row)].h / 2.;
        w.copy = m & Qt::ControlModifier;
        w.reach = reach();
        w.fine = frame > 12;
        show(m_move->to(w), w.copy);
    } else if (m_grab == Grab::Trim && m_pace) {
        const auto c = m_project.get<core::Clip>(m_taken);
        m_pace->to(c->start + c->length + flicks(p.x()) - m_from, reach());
        m_live.rows = std::make_shared<const core::Rows>(core::rowsOf(m_pace->now(), m_project, *m_rows));
        m_live.picked = m_picked;
        m_live.caught = m_pace->caught() ? double(*m_pace->caught()) / double(core::kFlicks) : -1;
        m_live.insert = -1;
        const double v = m_pace->speed().value();
        QString s = QString::number(v, 'f', 2);
        while (s.endsWith(u'0')) s.chop(1);
        if (s.endsWith(u'.')) s.chop(1);
        m_tip.text = (s.replace(u'.', u',') + QStringLiteral("× · ")).toStdString() + core::formatTime(double(m_pace->length()) / double(core::kFlicks));
        m_tip.x = shown().x(double(m_pace->edge()) / double(core::kFlicks));
        m_tip.y = p.y();
        // Просмотр — как будет, когда отпустят: последний кадр клипа
        const core::Paced full = core::setPace(m_project, std::span(&m_taken, 1), [&] { core::Pace x = core::paceOf(*c); x.speed = m_pace->speed(); return x; }(), paceRules ? paceRules() : core::PaceRules{});
        m_player->showLive(full.project, m_pace->edge() - core::Grid(m_project).time(1));
        push();
    } else if (m_grab == Grab::Trim) {
        show(m_ripple ? m_ripple->to(flicks(p.x()) - m_from, reach()) : m_trim->to(flicks(p.x()) - m_from, reach(), frame > 12), false);
    } else if (m_grab == Grab::Frame) {
        const double top = qMin(p.y() + m_scroll, m_fromY), bottom = qMax(p.y() + m_scroll, m_fromY);
        const std::int64_t now = flicks(p.x()), a = qMin(now, m_from), b = qMax(now, m_from);
        int first = int(m_lanes.size()), last = -1;
        for (int i = 0; i < int(m_lanes.size()); ++i) if (m_lanes[std::size_t(i)].y + m_lanes[std::size_t(i)].h > top - kRuler && m_lanes[std::size_t(i)].y < bottom - kRuler) { first = qMin(first, i); last = i; }
        core::Picked s = core::inFrame(*m_rows, first, last, a, b);
        if (m & Qt::ControlModifier) s.insert(m_before.begin(), m_before.end());
        m_picked = std::move(s);
        const core::TimeView v = shown();
        const double x0 = qBound(0., v.x(double(a) / double(core::kFlicks)), viewWidth()), x1 = qBound(0., v.x(double(b) / double(core::kFlicks)), viewWidth());
        m_frame = {x0, top - m_scroll, qMax(1., x1 - x0), qMax(1., bottom - top)};
        push();
    }
}

void TimelinePanel::show(const core::Arranged &a, bool copy) {
    m_live.rows = std::make_shared<const core::Rows>(a.rows);
    m_live.picked = copy ? a.pieces : m_picked;
    m_live.ghosts.clear();
    if (copy) for (const core::Id &id : core::together(m_project, m_picked)) m_live.ghosts.insert(id);
    m_live.caught = a.caught ? double(*a.caught) / double(core::kFlicks) : -1;
    m_live.insert = a.line < 0 ? -1 : a.line < int(m_lanes.size()) ? m_lanes[std::size_t(a.line)].y : core::lanesHeight(m_lanes);
    // Уехавшее вниз видно на своей новой дорожке: прежние строки той же высоты, новая — между ними
    const bool had = !m_live.lanes.empty();
    m_live.lanes.clear();
    if (a.rows.rows.size() > m_rows->rows.size()) {
        int y = 0;
        std::size_t was = 0;
        for (const auto &row : a.rows.rows) {
            const bool old = was < m_rows->rows.size() && was < m_lanes.size() && m_rows->rows[was]->track->id == row->track->id;
            core::Lane l = old ? m_lanes[was++] : core::Lane{0, core::kLaneSound};
            l.y = y;
            y += l.h;
            m_live.lanes.push_back(l);
        }
    }
    if (had || !m_live.lanes.empty()) m_heads->set(m_live.lanes.empty() ? m_rows : m_live.rows, m_live.lanes.empty() ? m_lanes : m_live.lanes, m_scroll);
    measureApart(a.project);
    placesOf(*m_live.rows);                                // хвост эха едет вместе с куском
    m_joins = joinsOf(a.project, *m_live.rows);
    m_player->showLive(a.project, a.edge);
    push();
}

void TimelinePanel::order(const core::Id &id, int line, bool drop) {
    if (!drop && line == m_order) return m_heads->update();
    m_order = drop ? -1 : line;
    core::Project p = m_project;
    const bool moved = line >= 0 && core::moveTrack(p, *m_rows, id, line);
    if (moved && !drop) {
        m_live = {};
        m_live.rows = std::make_shared<const core::Rows>(core::rowsOf(p, m_project, *m_rows));
        m_live.picked = m_picked;
        placesOf(*m_live.rows);
        m_joins = joinsOf(p, *m_live.rows);
        settle();
        m_heads->set(m_live.rows, m_lanes, m_scroll);
        if (m_player) m_player->showLive(p, m_player->cursor());       // и в просмотре видно, что над чем
        return push();
    }
    m_still = moved;                                       // прежнего порядка не показывать: сейчас придёт новый
    restore();
    settle();
    m_heads->set(m_rows, m_lanes, m_scroll);
    const int sets = m_sets;
    if (moved) edit(std::move(p), "step.track.order");
    m_still = false;
    push();
    if (m_player && (!moved || sets == m_sets)) m_player->showLive(m_project, m_player->cursor());
}

void TimelinePanel::restore() {
    if (!m_live.lanes.empty()) m_heads->set(m_rows, m_lanes, m_scroll);
    m_live = {};
    m_frame = {};
    m_move.reset();
    m_trim.reset();
    m_pace.reset();
    m_tip = {};
    m_ripple.reset();
    measureApart(m_project);
    placesOf(*m_rows);
    m_joins = joinsOf(m_project, *m_rows);
    push();
}

bool TimelinePanel::cancel() {
    if (m_heads->cancel()) return true;
    if (cancelKeys()) return true;
    if (m_grab == Grab::RangeIn || m_grab == Grab::RangeOut) { m_grab = Grab::None; m_caught = -1; showRange(); push(); return true; }
    if (m_grab == Grab::Lane) { m_grab = Grab::None; m_view->setCursor(Qt::ArrowCursor); order(core::kMarkTrack, -1, true); return true; }
    if (m_grab == Grab::Mark) { m_grab = Grab::None; m_caught = m_markAt = -1; push(); return true; }
    // Esc во время записи останавливает её, а не снимает отрезок
    if (m_take.row < 0 && m_segment.clip && (m_grab == Grab::Segment || m_grab == Grab::None)) { m_grab = Grab::None; clearSegment(); return true; }
    if (m_grab == Grab::Level) {
        m_grab = Grab::None;
        const bool pulled = bool(m_level);
        dropLevel();
        if (pulled) m_player->showLive(m_project, m_player->cursor());
        return pulled;
    }
    if (!arranging()) return false;
    const bool frame = m_grab == Grab::Frame;
    m_grab = Grab::None;
    m_edge.stop();
    if (frame) m_picked = m_before;
    restore();
    if (!frame) m_player->showLive(m_project, m_player->cursor());
    return true;
}

std::optional<core::DropAt> TimelinePanel::dropOver(const QPoint &global, const std::vector<core::NewFile> &files) {
    const QPoint p = m_view->mapFromGlobal(global);
    if (!m_player || end() <= 0 || m_grab != Grab::None || !isVisible() || !m_view->rect().contains(p) || p.y() < kRuler) { dropLeave(); return {}; }
    m_dropping = true;
    m_cut = -1;
    core::DropAt r{cutPlace(p.x()), {}};
    if (const int row = core::laneAt(m_lanes, p.y() - kRuler + m_scroll); row >= 0) r.track = m_rows->rows[std::size_t(row)]->track->id;
    m_live = {};
    if (files.empty()) { m_caught = double(r.at) / double(core::kFlicks); push(); return r; }
    core::Added a = core::addFilesAt(m_project, files, r);
    // Новая дорожка пока только показана линией: иначе строки прыгали бы под мышью
    const core::Rows all = core::rowsOf(a.project);
    std::set<core::Id> fresh;
    int line = 0, insert = -1;
    for (const auto &row : all.rows) {
        if (m_project.get<core::Track>(row->track->id)) { ++line; continue; }
        fresh.insert(row->track->id);
        if (insert < 0) insert = line;
    }
    core::Project shown = a.project;
    if (!fresh.empty()) {
        a.project.each<core::Clip>([&](const core::Clip &c) { if (fresh.contains(c.track)) shown.erase<core::Clip>(c.id); });
        for (const core::Id &t : fresh) shown.erase<core::Track>(t);
    }
    m_live.rows = std::make_shared<const core::Rows>(core::rowsOf(shown, m_project, *m_rows));
    m_live.picked = core::together(shown, core::prune(shown, {a.clips.begin(), a.clips.end()}));
    m_live.caught = m_caught;
    if (insert >= 0) m_live.insert = insert < int(m_lanes.size()) ? m_lanes[std::size_t(insert)].y : core::lanesHeight(m_lanes);
    push();
    return r;
}

void TimelinePanel::dropLeave() {
    if (!m_dropping) return;
    m_dropping = false;
    m_live = {};
    m_caught = -1;
    push();
}

// ---------------------------------------------------------------- громкость на клипе

void TimelinePanel::setTake(const core::Id &track, const std::string &name, std::int64_t from, std::shared_ptr<const std::vector<float>> peaks, double step) {
    const bool began = peaks && m_take.row < 0, ended = !peaks && m_take.row >= 0;
    if (!peaks) m_take = {};
    if (began) {
        core::Id id = track;
        if (!m_project.get<core::Track>(id)) {             // дорожки ещё нет: показываем её, пока пишем
            core::Project p = m_project;
            id = core::addTrack(p, core::TrackType::Audio, name);
            core::Track t = *p.get<core::Track>(id);
            t.name = name;
            p.put(t);
            m_live.rows = std::make_shared<const core::Rows>(core::rowsOf(p, m_project, *m_rows));
            m_live.picked = m_picked;
        }
        const core::Rows &rows = m_live.rows ? *m_live.rows : *m_rows;
        for (int i = 0; i < int(rows.rows.size()); ++i) if (rows.rows[std::size_t(i)]->track->id == id) m_take.row = i;
        m_take.from = double(from) / double(core::kFlicks);
        m_take.step = step;
    }
    if (ended && !arranging()) m_live = {};
    if (peaks) m_take.peaks = std::move(peaks);
    if (began || ended) {
        settle();
        if (began && m_take.row >= 0) {                    // дорожка записи — на виду
            const core::Lane &l = m_lanes[std::size_t(m_take.row)];
            if (l.y + l.h - m_scroll > room()) m_scroll = l.y + l.h - room();
            if (l.y < m_scroll) m_scroll = l.y;
        }
        m_heads->set(m_live.rows ? m_live.rows : m_rows, m_lanes, m_scroll);
    }
    push();
}

void TimelinePanel::editClip(const core::Id &id, const char *title, const std::function<void(core::Clip &)> &f) {
    const auto was = m_project.get<core::Clip>(id);
    if (!was) return;
    core::Clip c = *was;
    f(c);
    core::Project p = m_project;
    p.put(std::move(c));
    m_quiet = true;
    edit(std::move(p), title);
}

void TimelinePanel::pullLevel(const QPointF &p, Qt::KeyboardModifiers m) {
    if (!m_level) {
        // Сцеплённые и соединённые выделяются вместе, но это ещё не «несколько выделенных»
        core::Picked with = m_picked;
        if (with == unit(m_taken)) with = {m_taken};
        m_levelMagnet = core::Magnet(m_project, {}, m_cursor);
        m_level = std::make_unique<core::LevelDrag>(m_project, m_taken, m_levelAt.level, with, m_from, m_held & Qt::ControlModifier);
        Tooltips::hideNow();
    }
    core::LevelDrag::Where w;
    w.by = flicks(p.x()) - m_from;
    w.up = (m_pressed.y() - p.y()) / qMax(1., m_levelAt.box.h);
    w.hold = m & Qt::ShiftModifier;
    w.magnet = &m_levelMagnet;
    w.reach = reach();
    const core::Project &now = m_level->to(w);
    m_live.rows = std::make_shared<const core::Rows>(core::rowsOf(now, m_project, *m_rows));
    m_live.picked = m_picked;
    m_live.caught = m_level->caught() ? double(*m_level->caught()) / double(core::kFlicks) : -1;
    using Step = core::LevelDrag::Step;
    m_tip.text = (m_level->step() == Step::In || m_level->step() == Step::Out ? tx("level.ms").arg(qRound(double(m_level->length()) * 1000 / double(core::kFlicks)))
                  : TrackHeads::volumeText(m_level->db())).toStdString();
    m_tip.x = p.x();
    m_tip.y = p.y();
    m_player->showLive(now, {});
    push();
}

void TimelinePanel::dropLevel() {
    m_level.reset();
    m_live = {};
    m_tip = {};
    push();
}

void TimelinePanel::clickLevel(const QPointF &p) {
    if (m_held & Qt::ControlModifier) return click(p, m_held);
    const core::Id id = m_taken;
    setPicked(unit(id));
    if (onOpen) if (const Hit now = hitAt(p); now.bar) onOpen(now.bar->look);
}

// Какой переход у края: форма и «Убрать»
QList<MenuItem> TimelinePanel::fadeItems(const std::vector<core::Id> &clips, bool out) {
    QList<MenuItem> l;
    const auto change = [this, clips, out](const char *title, const std::function<void(core::Clip &)> &f) {
        if (refuse && refuse()) return;
        core::Project p = m_project;
        for (const core::Id &id : clips) if (const auto c = p.get<core::Clip>(id)) if (const auto x = core::crossAt(p, *c, out)) core::dropJoin(p, x->left);
        core::changeClips(p, clips, f);
        edit(std::move(p), title);
    };
    const auto first = m_project.get<core::Clip>(clips.front());
    const auto cross = first ? core::crossAt(m_project, *first, out) : std::nullopt;
    const bool here = first && !cross && core::fadeSeen(*first, out);
    // Рядом встык другой звук — затухание может быть общим
    if (const auto other = first && clips.size() == 1 ? core::touching(m_project, *first, out) : nullptr) {
        const core::Clip &a = out ? *first : *other, &b = out ? *other : *first;
        for (const bool hush : {false, true}) {
            MenuItem m;
            m.text = tx(hush ? "fade.hush" : "fade.cross");
            m.checked = cross && cross->hush == hush;
            m.enabled = m.checked || core::crossRoom(m_project, a, b, hush) >= core::kFlicks / 10;
            if (!m.enabled) m.hint = tx("fade.cross.no");
            m.run = [this, id = a.id, hush, length = cross ? cross->length : core::kFlicks] {
                if (refuse && refuse()) return;
                core::Project p = m_project;
                if (core::setCross(p, id, length, hush)) edit(std::move(p), hush ? "fade.hush" : "fade.cross");
            };
            l << m;
        }
        l << MenuItem::separator();
    }
    for (const auto &[name, shape] : {std::pair{"fade.smooth.short", core::Fade::Smooth}, {"fade.even", core::Fade::Even}, {"fade.fast", core::Fade::Fast}, {"fade.slow", core::Fade::Slow}, {"fade.soft", core::Fade::Soft}, {"fade.muffled", core::Fade::Muffled}, {"fade.echo", core::Fade::Echo}, {"fade.tape", core::Fade::Tape}}) {
        if (shape == core::Fade::Echo && !out) continue;
        MenuItem m;
        m.text = tx(shape == core::Fade::Tape && !out ? "fade.tape.in" : name);
        m.checked = here && (out ? first->fadeOutShape : first->fadeInShape) == shape;
        m.run = [change, out, shape = shape] { change(out ? "step.fade.out" : "step.fade.in", [out, shape](core::Clip &c) { core::putFade(c, out, shape); }); };
        l << m;
    }
    MenuItem drop;
    drop.text = tx("fade.drop");
    drop.enabled = here || cross;
    drop.run = [change, out] { change("fade.drop", [out](core::Clip &c) { core::dropFade(c, out); }); };
    return l << MenuItem::separator() << drop;
}

// ---------------------------------------------------------------- действия

void TimelinePanel::setTool(Tool t) {
    m_tool = t;
    m_strip->setTool(int(t));
    m_cut = m_caught = -1;
    m_view->setCursor(Qt::ArrowCursor);
    push();
    hoverAgain();
}

void TimelinePanel::edit(core::Project p, const char *title, const QString &merge) { if (onEdit) onEdit(std::move(p), tx(title), merge); }

void TimelinePanel::cutHere(const core::Id &id, std::int64_t at) {
    if (refuse && refuse()) return;
    core::Project p = m_project;
    std::vector<core::Id> right;
    const core::Cut r = core::cutPiece(p, id, at, &right);
    if (r == core::Cut::Close && say) say(tx("cut.close"), tx("cut.close.text"));
    if (r != core::Cut::Done) return;
    const std::int64_t place = core::pieceOf(p, right[0])->start;
    m_quiet = true;
    edit(std::move(p), "step.split");
    if (!m_player->playing()) m_player->go(place, false);      // курсор перебегает на разрез
}

void TimelinePanel::cutAtCursor() {
    if (refuse && refuse()) return;
    core::Project p = m_project;
    const core::Cut r = core::cutAt(p, m_picked, m_player->playing() ? m_player->place() : m_cursor);
    if (r == core::Cut::Close && say) say(tx("cut.close"), tx("cut.close.text"));
    if (r != core::Cut::Done) return;
    m_quiet = true;
    edit(std::move(p), "step.split");
}

void TimelinePanel::eraseMarked() {
    if (eraseKeys()) return;
    if (m_marker) {
        if (refuse && refuse()) return;
        core::Project p = m_project;
        p.erase<core::Marker>(m_marker);
        return edit(std::move(p), "step.marker.drop");
    }
    if (m_picked.empty() || (refuse && refuse())) return;
    const core::Erased e = core::erase(m_project, m_picked, {!m_settings || optionOn(*m_settings, "closeGaps"), !m_settings || optionOn(*m_settings, "toStart")});
    const std::int64_t to = e.moved(m_cursor);
    const int sets = m_sets;
    edit(e.project, "step.delete");
    if (sets == m_sets) return;
    if (to != m_cursor && !m_player->playing()) m_player->go(to, false);
    if (e.shifted && say) say(tx("erase.shifted").arg(QString::number(double(e.shifted) / double(core::kFlicks), 'f', 1).replace(QLatin1Char('.'), QLatin1Char(','))), tx("erase.shifted.text"));
}

void TimelinePanel::copyMarked() {
    if (m_picked.empty()) return;
    m_clipboard = core::copyOut(m_project, m_picked);
    if (onCopy) onCopy();
}
void TimelinePanel::cutMarked() { if (m_picked.empty() || (refuse && refuse())) return; copyMarked(); erasePicked(); }
void TimelinePanel::erasePicked() { m_marker = {}; m_key = {}; m_join = {}; tellJoint(); eraseMarked(); }

void TimelinePanel::paste(std::int64_t at) {
    if (m_clipboard.empty() || (refuse && refuse())) return;
    core::Clipboard c = m_clipboard;
    if (beforePaste) c.part = beforePaste(std::move(c.part));
    core::Pasted r = core::pasteIn(m_project, c, at);
    const core::Picked fresh = r.pieces;
    edit(std::move(r.project), "step.paste");
    setPicked(fresh);
}

void TimelinePanel::duplicateMarked() {
    if (m_picked.empty() || (refuse && refuse())) return;
    core::Pasted r = core::duplicate(m_project, m_picked);
    const core::Picked fresh = r.pieces;
    edit(std::move(r.project), "step.duplicate");
    setPicked(fresh);
}

void TimelinePanel::groupMarked(bool on) {
    if (refuse && refuse()) return;
    core::Project p = m_project;
    if (on) core::group(p, m_picked); else core::ungroup(p, m_picked);
    edit(std::move(p), on ? "step.group" : "step.ungroup");
}

// Звук выделенного: сами куски, звук выделенных видео и составные целиком
std::vector<core::Id> TimelinePanel::soundsMarked() const {
    const core::Picked open = core::prune(m_project, m_picked);
    std::vector<core::Id> r = core::soundsOf(m_project, open, {});
    for (const core::Id &id : open) if (const auto c = m_project.get<core::Clip>(id); c && core::isCompound(m_project, *c) && std::find(r.begin(), r.end(), id) == r.end()) r.push_back(id);
    return r;
}

void TimelinePanel::muteMarked() {
    if (refuse && refuse()) return;
    core::Project p = m_project;
    std::vector<core::Clip> sounds;
    for (const core::Id &id : soundsMarked()) sounds.push_back(*p.get<core::Clip>(id));
    if (sounds.empty()) return;
    const bool off = !std::all_of(sounds.begin(), sounds.end(), [](const core::Clip &c) { return c.off; });
    for (core::Clip &c : sounds) { c.off = off; p.put(c); }
    edit(std::move(p), "step.mute");
}

QList<MenuItem> TimelinePanel::menuAt(const QPointF &p) {
    QList<MenuItem> l;
    const auto item = [&](const char *name, std::function<void()> run, const char *command = nullptr) {
        MenuItem m;
        m.text = tx(name);
        if (command && keyOf) m.right = keyOf(command);
        m.enabled = bool(run);
        if (!run) m.hint = tx("not.ready");
        m.run = std::move(run);
        l << m;
    };
    const std::int64_t at = qMax<std::int64_t>(0, flicks(p.x()));
    // «Убрать отрезок для рендера» — в любом меню, если он задан
    const auto ranged = [&] { if (core::hasRange(m_project)) { l << MenuItem::separator(); item("range.drop", [this] { clearRange(); }, "range.clear"); } };
    if (p.y() < kRuler) {
        if (const core::Id m = markerAt(p.x())) {
            item("marker.drop", [this, m] { m_marker = m; eraseMarked(); });
            return l;
        }
        item("marker.here", [this, at] { markAt(at); }, "marker");
        l << MenuItem::separator();
        const bool inside = bool(m_project.at);            // отрезок — у всего ролика, не у составного клипа
        item("range.start.here", inside ? std::function<void()>() : [this, at] { rangeAt(true, at); });
        if (inside) l.last().hint = tx("range.inside");
        item("range.end.here", inside ? std::function<void()>() : [this, at] { rangeAt(false, at); });
        if (inside) l.last().hint = tx("range.inside");
        if (core::hasRange(m_project)) item("range.clear", [this] { clearRange(); }, "range.clear");
        return l;
    }
    const Hit h = hitAt(p);
    if (!h.bar || m_rows->rows[std::size_t(h.row)]->track->locked) {
        const core::Id lane = h.row >= 0 && std::size_t(h.row) < m_rows->rows.size() ? m_rows->rows[std::size_t(h.row)]->track->id : core::Id();
        item("text.here", onText ? [this, at, lane] { onText(at, lane); } : std::function<void()>());
        item("menu.paste", m_clipboard.empty() ? std::function<void()>() : [this, at] { paste(core::Grid(m_project).snap(at)); }, "paste");
        if (m_clipboard.empty()) l.last().hint = tx("paste.empty");
        item("marker.here", [this, at] { markAt(at); });
        ranged();
        return l;
    }
    const core::Id id = h.bar->id;
    if (!m_picked.contains(id)) setPicked(unit(id));   // внутри выделения оно остаётся
    const core::Look look = h.bar->look;
    const bool comp = look == core::Look::Compound;
    const bool sound = look == core::Look::Voice || look == core::Look::Music || look == core::Look::Record || (comp && m_rows->rows[std::size_t(h.row)]->track->type == int(core::TrackType::Audio));
    if (comp) {
        item("comp.open", [this, id] { if (onCompound) onCompound(Comp::Open, id); });
        l.last().right = tx("comp.open.how");
        item("comp.rename", [this, id] { if (onCompound) onCompound(Comp::Rename, id); });
        item("menu.unpack", [this, id] { if (onCompound) onCompound(Comp::Unpack, id); }, "unpack");
        l << MenuItem::separator();
    }
    if (const auto k = m_project.get<core::Clip>(id); k && m_lost && m_lost->contains(k->media) && onFind) { item("clip.find", [this] { onFind(); }); l << MenuItem::separator(); }
    item("menu.cut", [this] { cutMarked(); }, "cut");
    item("menu.copy", [this] { copyMarked(); }, "copy");
    item("clip.split", [this, id, at] { cutHere(id, at); });
    l << MenuItem::separator();
    const auto joined = [&] {
        const bool can = core::canGroup(m_project, m_picked);
        if (can || !core::canUngroup(m_project, m_picked)) {
            item("clip.group", can ? std::function<void()>([this] { groupMarked(true); }) : nullptr);
            if (!can) l.last().hint = tx("clip.group.hint");
        } else item("clip.ungroup", [this] { groupMarked(false); });
    };
    if (sound) {
        // Щелчок внутри отрезка — эффект только на него
        const bool part = m_segment.clip == id && at >= m_segment.from && at <= m_segment.to;
        {
            item("clip.effect", [] {});
            l.last().sub = [this, id, part] {
                QList<MenuItem> kinds;
                for (int k = 0; k < core::kEdits; ++k) {
                    const auto type = core::SoundEdit(k);
                    if (type == core::SoundEdit::FadeIn || type == core::SoundEdit::FadeOut) continue;      // для них — уголки и «Плавный вход и выход»
                    MenuItem z;
                    z.text = oneName(type) + QStringLiteral("…");
                    z.run = [this, id, type, part] { if (onOne) onOne(id, type, part); };
                    kinds << z;
                }
                return kinds;
            };
            if (comp) { l.last().sub = {}; l.last().enabled = false; l.last().hint = tx("comp.no.effect"); }
            // Звук этого клипа ещё досчитывается после прошлого эффекта
            if (const auto k = m_project.get<core::Clip>(id)) if (const auto media = m_project.get<core::Media>(k->media); media && !k->edits.empty() && m_player->edits()->state(*k, *media) == sound::EditStore::State::Working) { l.last().enabled = false; l.last().hint = tx("one.wait"); }
            l << MenuItem::separator();
        }
        joined();
        {   // Плавное начало и конец
            std::vector<core::Id> clips;
            for (const core::Id &k : m_picked) if (const auto c = m_project.get<core::Clip>(k)) if (const auto t = m_project.get<core::Track>(c->track); t && t->type == int(core::TrackType::Audio)) clips.push_back(k);
            if (clips.empty()) clips.push_back(id);
            if (const auto mine = std::find(clips.begin(), clips.end(), id); mine != clips.end()) std::rotate(clips.begin(), mine, mine + 1);      // галочка — по тому, на котором щёлкнули
            // У края — сразу форма перехода, посередине — сначала с какой стороны
            const auto edge = [&](bool out) { const auto c = m_project.get<core::Clip>(id); const core::Fades f = core::fadesOf(*c); return std::max(40., double(out ? f.out : f.in) / double(c->length) * h.box.w + 6); };
            const double left = p.x() - h.box.x, right = h.box.x + h.box.w - p.x();
            const bool start = left <= edge(false) && left <= right, end = !start && right <= edge(true);
            item("clip.join", [] {});
            l.last().sub = [this, clips, start, end] {
                if (start || end) return fadeItems(clips, end);
                QList<MenuItem> k;
                for (const bool out : {false, true}) { MenuItem m; m.text = tx(out ? "fade.at.end" : "fade.at.start"); m.sub = [this, clips, out] { return fadeItems(clips, out); }; k << m; }
                return k;
            };
            // Точки громкости из прежних проектов: линии больше нет, но звук по ним идёт — их можно только убрать
            if (const auto c = m_project.get<core::Clip>(id); c && !c->levels.empty()) item("point.drop.all", [this, clips] {
                if (refuse && refuse()) return;
                core::Project q = m_project;
                core::changeClips(q, clips, [](core::Clip &k) { k.levels.clear(); });
                edit(std::move(q), "point.drop.all");
            });
        }
    } else {
        joined();
        if (look == core::Look::Video || comp) {
            const auto c = static_cast<const core::Clip *>(h.bar->what.get());
            if (comp) { item("clip.voice", [] {}); l.last().enabled = false; l.last().hint = tx("split.compound"); }
            else if (c->link) {
                const std::vector<core::Id> sounds = core::soundsOf(m_project, core::together(m_project, {id}), id);
                const auto can = sounds.empty() ? core::SplitCan::Nothing : core::canSplit(m_project, sounds.front());
                item("clip.voice", [this, sounds] { if (onSplit && !sounds.empty()) onSplit(sounds.front()); });
                if (can != core::SplitCan::Yes) { l.last().enabled = false; l.last().hint = tx("sound.locked"); }
            }
            if (comp) { item("clip.off", [this, id] { editClip(id, "step.mute", [](core::Clip &k) { k.off = !k.off; }); }); l.last().checked = c->off; }
            item("clip.speed", [this, id, at = m_view->mapToGlobal(p).toPoint()] {
                std::vector<core::Id> clips;
                for (const core::Id &k : m_picked) if (const auto v = m_project.get<core::Clip>(k)) if (const auto t = m_project.get<core::Track>(v->track); t && t->type == int(core::TrackType::Video)) clips.push_back(k);
                if (onSpeedMenu) onSpeedMenu(clips.empty() ? std::vector<core::Id>{id} : clips, at);
            });
            l << joinItem(id, at);
        } else item("menu.duplicate", [this] { duplicateMarked(); }, "duplicate");
        if (look == core::Look::Image || look == core::Look::Mask || look == core::Look::Drawing) item("film.whole", [this] {
            core::Project q = m_project;
            const core::Names names{.image = tx("track.images").toStdString(), .masks = tx("track.masks").toStdString(), .drawings = tx("track.drawings").toStdString()};
            bool any = false;
            for (const core::Id &k : m_picked) {
                const auto clip = q.get<core::Clip>(k);
                const auto lane = clip ? q.get<core::Track>(clip->track) : nullptr;
                if (q.get<core::Drawing>(k) || q.get<core::Mask>(k) || (lane && lane->type == int(core::TrackType::Image))) any = core::wholeFilm(q, k, names) || any;
            }
            if (any) edit(std::move(q), "film.whole");
        });
        if (look == core::Look::Image && cutBack) l << cutBack();
        if (look == core::Look::Subs && whoSpeaks) l << whoSpeaks();
        if (stick && (look == core::Look::Subs || look == core::Look::Image || look == core::Look::Mask || look == core::Look::Drawing)) l << stick();
    }
    if (presets) if (const auto m = presets(id); !m.isEmpty()) l << MenuItem::separator() << m;
    l << MenuItem::separator();
    item("menu.delete", [this] { erasePicked(); }, "delete");
    ranged();
    return l;
}

// Мышь на краю перехода — не обычная двойная стрелка: под ней блок с кривой, и сразу видно, что тянется переход
QCursor TimelinePanel::fadeCursor(bool out) {
    static const auto draw = [](bool end) {
        constexpr double k = 2;                                // чётко и на крупном масштабе
        QPixmap m(int(32 * k), int(32 * k));
        m.setDevicePixelRatio(k);
        m.fill(Qt::transparent);
        QPainter p(&m);
        p.setRenderHint(QPainter::Antialiasing);
        for (const auto &[ink, wide] : {std::pair(QColor(0, 0, 0, 220), 4.2), {QColor(255, 255, 255), 1.7}}) {
            p.setPen(QPen(ink, wide, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawLine(QPointF(16, 3), QPointF(16, 15));
            p.drawPolyline(QPolygonF{QPointF(9.5, 6), QPointF(6, 9), QPointF(9.5, 12)});
            p.drawPolyline(QPolygonF{QPointF(22.5, 6), QPointF(26, 9), QPointF(22.5, 12)});
            p.drawLine(QPointF(6, 9), QPointF(12.5, 9));
            p.drawLine(QPointF(19.5, 9), QPointF(26, 9));
            p.drawRect(QRectF(9, 18.5, 14, 9.5));
            QPainterPath bow;
            if (end) { bow.moveTo(9, 18.5); bow.quadTo(19, 19, 23, 28); } else { bow.moveTo(9, 28); bow.quadTo(13, 19, 23, 18.5); }
            p.drawPath(bow);
        }
        p.end();
        return QCursor(m, 16, 9);
    };
    static const QCursor in = draw(false), last = draw(true);
    return out ? last : in;
}

void TimelinePanel::contextMenu(const QPointF &p, const QPoint &global) {
    if (end() <= 0) {                              // проект пуст: первый текст или вставка — с самого начала
        QList<MenuItem> l;
        MenuItem text, put;
        text.text = tx("text.here");
        text.run = [this] { if (onText) onText(0, {}); };
        put.text = tx("menu.paste");
        put.enabled = !m_clipboard.empty();
        put.hint = tx("paste.empty");
        put.run = [this] { paste(0); };
        l << text << put;
        return popup(l, global);
    }
    if (p.y() >= kRuler && markLane(core::laneAt(m_lanes, int(p.y()) - kRuler + m_scroll))) return popup(trackMenu(core::kMarkTrack), global);
    if (const auto keys = keyMenu(p); !keys.isEmpty()) return popup(keys, global);
    if (curveAt(p) != -2) return;
    if (const JoinSpot j = joinAt(p); j.left) {
        setPicked({});
        m_key = {};
        m_join = j.left;
        push();
        if (const auto c = m_project.get<core::Clip>(j.left); !m_project.get<core::Track>(c->track)->locked) joinMenu(j.left, global);
        return;
    }
    popup(menuAt(p), global);
}

void TimelinePanel::popup(const QList<MenuItem> &items, const QPoint &global, int otherY) {
    auto *m = new Menu(this);
    m->setAttribute(Qt::WA_DeleteOnClose);
    m->set(items);
    m->popupAt(global, otherY);
}

// ---------------------------------------------------------------- дорожки, маркеры, отрезок

QList<MenuItem> TimelinePanel::kindsMenu() {
    QList<MenuItem> l;
    const std::pair<const char *, core::TrackType> kinds[] = {{"track.video", core::TrackType::Video}, {"track.audio", core::TrackType::Audio}, {"track.subs", core::TrackType::Subs}, {"track.masks", core::TrackType::Mask}, {"track.images", core::TrackType::Image}, {"track.drawings", core::TrackType::Drawing}};
    for (const auto &[name, type] : kinds) { MenuItem m; m.text = tx(name); m.run = [this, type = type] { addTrack(type); }; l << m; }
    return l;
}

QList<MenuItem> TimelinePanel::trackMenu(const core::Id &id) {
    QList<MenuItem> l;
    MenuItem name, add, drop;
    name.text = tx("track.rename");
    name.run = [this, id] { m_heads->rename(id); };
    add.text = tx("track.new");
    add.sub = [this] { return kindsMenu(); };
    drop.text = tx("track.remove");
    drop.run = [this, id] { removeTrack(id); };
    const core::Removal can = core::canRemove(m_project, id);
    drop.enabled = can == core::Removal::Yes;
    if (can == core::Removal::Locked) drop.hint = tx("track.remove.locked");
    if (can == core::Removal::Last) drop.hint = tx("track.remove.last");
    l << name << add;
    if (presets) if (const auto m = presets(id); !m.isEmpty()) l << MenuItem::separator() << m;
    return l << MenuItem::separator() << drop;
}

void TimelinePanel::addTrack(core::TrackType t) {
    if (refuse && refuse()) return;
    core::Project p = m_project;
    bool first = true;
    p.each<core::Track>([&](const core::Track &x) { if (x.type == int(t)) first = false; });
    core::addTrack(p, t, core::Names().of(t), first && t != core::TrackType::Image && t != core::TrackType::Drawing);
    edit(std::move(p), "step.track.new");
}

void TimelinePanel::removeTrack(const core::Id &id) {
    if (refuse && refuse()) return;
    core::Project p = m_project;
    if (!core::removeTrack(p, id)) return;
    core::settleLinks(p);
    edit(std::move(p), "step.track.remove");
}

core::Id TimelinePanel::markerAt(double x) const { return core::markerAt(m_project, flicks(x - 7), flicks(x + 7)).value_or(core::Id{}); }

void TimelinePanel::markAt(std::int64_t at) {
    if (refuse && refuse()) return;
    core::Project p = m_project;
    const std::size_t was = p.table(core::Kind::Marker).size();
    core::addMarker(p, at);
    if (p.table(core::Kind::Marker).size() != was) edit(std::move(p), "step.marker");
}
void TimelinePanel::markHere() { markAt(here()); }

void TimelinePanel::rangeAt(bool start, std::int64_t at) {
    if (refuse && refuse()) return;
    core::Project p = m_project;
    if (start) core::setRangeStart(p, at); else core::setRangeEnd(p, at);
    if (p.settings()->rangeIn != m_project.settings()->rangeIn || p.settings()->rangeOut != m_project.settings()->rangeOut) edit(std::move(p), "step.range");
}
void TimelinePanel::setRange(bool start) { rangeAt(start, here()); }

void TimelinePanel::clearRange() {
    if (!core::hasRange(m_project) || (refuse && refuse())) return;
    core::Project p = m_project;
    core::clearRange(p);
    edit(std::move(p), "step.range.drop");
}

void TimelinePanel::showRange() {
    const auto s = m_project.settings();
    const bool on = core::hasRange(m_project);
    m_rangeFrom = on ? double(qMax<std::int64_t>(0, s->rangeIn)) / double(core::kFlicks) : -1;
    m_rangeTo = !on ? -1 : s->rangeOut >= 0 ? double(s->rangeOut) / double(core::kFlicks) : qMax(end(), m_rangeFrom);
}

// Щелчок без движения: по клипу — выделить и открыть его вкладку, по пустому месту — курсор
void TimelinePanel::click(const QPointF &p, Qt::KeyboardModifiers m) {
    if (!m_taken) {
        if (!(m & Qt::ControlModifier)) setPicked({});
        m_player->go(qMax<std::int64_t>(0, flicks(p.x())), true);
        return;
    }
    if (m & Qt::ControlModifier) {
        core::Picked s = m_picked;
        const bool out = s.contains(m_taken);
        for (const core::Id &id : unit(m_taken)) if (out) s.erase(id); else s.insert(id);
        return setPicked(std::move(s));
    }
    // Выделен и так — но во вкладке «Звук» могли выбрать дорожку: щелчок возвращает к куску
    const core::Picked was = m_picked;
    setPicked(unit(m_taken));
    if (was == m_picked && onPicked) onPicked();
    const Hit h = hitAt(p);
    // Составной на звуковой дорожке — звуковой клип
    if (h.bar && onOpen) onOpen(h.bar->look == core::Look::Compound && m_rows->rows[std::size_t(h.row)]->track->type == int(core::TrackType::Audio) ? core::Look::Music : h.bar->look);
}

void TimelinePanel::release(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton) return;
    const Grab was = std::exchange(m_grab, Grab::None);
    m_edge.stop();
    if (dropKeys(was)) return;
    if (was == Grab::Lane) {
        m_view->setCursor(Qt::ArrowCursor);
        if (m_rangePulled) order(core::kMarkTrack, m_order, true);
        else { setPicked({}); if (onMarkLane) onMarkLane(); }
        return;
    }
    if (was == Grab::Cursor) {
        m_caught = -1;
        m_player->dropCursor();
        playChanged();
        push();
    } else if (was == Grab::Trim && m_pace) {
        const bool changed = m_pace->changed();
        const core::Speed s = m_pace->speed();
        m_still = changed;
        restore();
        m_quiet = changed;
        if (changed && onSpeed) onSpeed(m_taken, s);
        m_still = false;
        m_player->showLive(m_project, m_player->cursor());
        push();
    } else if (was == Grab::Move || (was == Grab::Trim && (m_trim || m_ripple))) {
        const bool move = was == Grab::Move, changed = move ? m_move->changed() : m_ripple ? m_ripple->changed() : m_trim->changed(), copy = move && m_live.ghosts.size();
        core::Project p = move ? m_move->drop() : m_ripple ? m_ripple->drop() : m_trim->drop();
        const bool shifted = bool(m_ripple);
        const std::int64_t to = m_ripple ? m_ripple->moved(m_cursor) : m_cursor;
        const core::Picked pieces = move ? m_move->now().pieces : m_picked;
        m_still = changed;
        restore();
        if (!changed) return m_player->showLive(m_project, m_player->cursor());
        m_quiet = true;
        const int sets = m_sets;
        if (onEdit) onEdit(std::move(p), tx(shifted ? "step.ripple" : !move ? "step.trim" : copy ? "step.copy" : "step.move"), {});
        m_still = false;
        push();
        if (sets == m_sets) return m_player->showLive(m_project, m_player->cursor());      // правку не приняли
        if (to != m_cursor && !m_player->playing()) m_player->go(to, false);
        else m_player->showLive(m_project, m_player->cursor());
        if (copy) setPicked(pieces);
    } else if (was == Grab::Level) {
        if (!m_level) return clickLevel(m_pressed);
        using Step = core::LevelDrag::Step;
        const Step step = m_level->step();
        core::Project p = m_level->now();
        bool changed = false;
        p.each<core::Clip>([&](const core::Clip &c) { const auto o = m_project.get<core::Clip>(c.id); changed = changed || !o || o->volume != c.volume || o->levels != c.levels || o->fadeIn != c.fadeIn || o->fadeOut != c.fadeOut || o->joinLength != c.joinLength || !(o->joinTo == c.joinTo); });
        m_still = changed;
        dropLevel();
        if (!changed) return m_player->showLive(m_project, m_player->cursor());
        m_quiet = true;
        edit(std::move(p), step == Step::Volume ? "step.volume" : step == Step::Curve ? "step.curve" : step == Step::In ? "step.fade.in" : "step.fade.out");
        m_still = false;
        push();
        m_player->showLive(m_project, m_player->cursor());
    } else if (was == Grab::Mark) {
        m_caught = -1;
        const double at = std::exchange(m_markAt, -1);
        const auto mark = m_project.get<core::Marker>(m_marker);
        if (at < 0 || !mark || (refuse && refuse())) return push();
        core::Marker n = *mark;
        n.time = core::Grid(m_project).snap(std::int64_t(std::llround(at * double(core::kFlicks))));
        if (n.time == mark->time) return push();
        core::Project p = m_project;
        std::vector<core::Id> same;                            // встал на другой — остаётся один
        p.each<core::Marker>([&](const core::Marker &x) { if (x.time == n.time) same.push_back(x.id); });
        for (const core::Id &id : same) p.erase<core::Marker>(id);
        p.put(n);
        edit(std::move(p), "step.marker.move");
        push();
        if (!m_player->playing()) m_player->go(n.time, false);
    } else if (was == Grab::RangeIn || was == Grab::RangeOut) {
        m_caught = -1;
        if (!m_rangePulled) return m_player->go(qMax<std::int64_t>(0, flicks(m_pressed.x())), true);        // просто щёлкнули по линейке
        core::Project p = m_project;
        const auto t = [](double s) { return std::int64_t(std::llround(s * double(core::kFlicks))); };
        if (was == Grab::RangeIn) core::setRangeStart(p, t(m_rangeFrom)); else core::setRangeEnd(p, t(m_rangeTo));
        if (p.settings()->rangeIn != m_project.settings()->rangeIn || p.settings()->rangeOut != m_project.settings()->rangeOut) edit(std::move(p), "step.range");
        showRange();
        push();
    } else if (was == Grab::Frame) {
        m_frame = {};
        push();
    } else if (was == Grab::Click || was == Grab::Near || was == Grab::Body || was == Grab::Trim) click(m_pressed, m_held);
}

bool TimelinePanel::eventFilter(QObject *, QEvent *e) {
    switch (e->type()) {
    case QEvent::Wheel: { auto *w = static_cast<QWheelEvent *>(e); wheel(w, w->position().x()); return true; }
    case QEvent::MouseButtonPress: case QEvent::MouseButtonDblClick: press(static_cast<QMouseEvent *>(e)); return true;    // дальше событие сняло бы выделение
    case QEvent::MouseMove: {
        auto *m = static_cast<QMouseEvent *>(e);
        const QPointF p = m->position();
        const bool pulled = (p - m_pressed).manhattanLength() >= 4;
        if (pulled) m_rangePulled = true;
        else if (!m_rangePulled && (m_grab == Grab::RangeIn || m_grab == Grab::RangeOut || m_grab == Grab::Mark)) return true;      // ещё щелчок, а не тяга
        if (m_grab == Grab::Near && std::abs(p.x() - m_pressed.x()) >= 3) {
            // Тянут линию: расстояние до неё сохраняется, она не прыгает
            const auto &s = scene();
            const core::TimeView v = shown();
            const double red = v.x(s.cursor), line = v.x(s.place(engine::nowMs()));
            m_offset = m_pressed.x() - (std::abs(line - m_pressed.x()) < std::abs(red - m_pressed.x()) ? line : red);
            grabLine(p);
            return true;
        }
        if (pulled && ((m_grab == Grab::Trim && !m_trim && !m_ripple && !m_pace) || m_grab == Grab::Body || m_grab == Grab::Click)) {
            if (m_grab != Grab::Click && refuse && refuse()) { m_grab = Grab::None; return true; }
            // С Ctrl клип ещё не выделен: тянут и его
            if (m_grab != Grab::Click && !m_picked.contains(m_taken)) { core::Picked s = unit(m_taken); if (m_held & Qt::ControlModifier) s.insert(m_picked.begin(), m_picked.end()); setPicked(std::move(s)); }
            const auto taken = m_project.get<core::Clip>(m_taken);
            const auto file = taken ? m_project.get<core::Media>(taken->media) : nullptr;
            if (m_grab == Grab::Trim && m_held & Qt::ControlModifier && !m_left && file && (file->type == int(core::MediaType::Video) || core::isCompound(*file)) && m_project.get<core::Track>(taken->track)->type == int(core::TrackType::Video)) m_pace = std::make_unique<core::EdgePace>(m_project, m_taken, m_cursor);
            else if (m_grab == Grab::Trim && m_held & Qt::ShiftModifier) m_ripple = std::make_unique<core::Ripple>(m_project, *m_rows, m_taken, m_left, m_cursor);
            else if (m_grab == Grab::Trim) m_trim = std::make_unique<core::Trim>(m_project, *m_rows, m_picked, m_taken, m_left, m_cursor);
            else if (m_grab == Grab::Body) { m_move = std::make_unique<core::Move>(m_project, *m_rows, m_picked, m_taken, m_cursor); m_grab = Grab::Move; }
            else { m_before = m_picked; m_grab = Grab::Frame; }
            Tooltips::hideNow();
            m_edge.start();
        }
        if (m_grab == Grab::Mark) {
            if (!m_rangePulled) return true;
            m_edge.start();
            m_mouse = p.x();
            m_at = p;
            const std::int64_t was = m_project.get<core::Marker>(m_marker) ? m_project.get<core::Marker>(m_marker)->time : -1, t = qMax<std::int64_t>(0, flicks(p.x() - m_offset));
            auto n = m_magnet.near_(t, reach());
            if (n && *n == was) n.reset();                     // к своему прежнему месту не липнет
            m_caught = n ? double(*n) / double(core::kFlicks) : -1;
            m_markAt = double(core::Grid(m_project).snap(n ? *n : t)) / double(core::kFlicks);
            push();
            return true;
        }
        if (m_grab == Grab::RangeIn || m_grab == Grab::RangeOut) {
            if (!pulled) return true;
            std::int64_t t = qMax<std::int64_t>(0, flicks(p.x()));
            const auto n = m_magnet.near_(t, reach());
            m_caught = n ? double(*n) / double(core::kFlicks) : -1;
            const core::Grid g(m_project);
            const double at = double(g.snap(n ? *n : t)) / double(core::kFlicks), least = double(g.time(1)) / double(core::kFlicks);
            if (m_grab == Grab::RangeIn) m_rangeFrom = qMin(at, m_rangeTo - least); else m_rangeTo = qMax(at, m_rangeFrom + least);
            push();
            return true;
        }
        if (m_grab == Grab::Segment) {
            const auto z = core::pieceOf(m_project, m_taken);
            if (!z || (!pulled && !m_segment.clip)) return true;
            // По отсчётам, с магнитом, не дальше краёв клипа
            const auto place = [&](std::int64_t t) { const auto n = m_levelMagnet.near_(t, reach()); return qBound(z->start, (n ? *n : t) / 14700 * 14700, z->end); };
            const std::int64_t a = place(m_from), b = place(flicks(p.x()));
            m_segment = a == b ? Segment{} : Segment{m_taken, qMin(a, b), qMax(a, b)};
            push();
            return true;
        }
        if (m_grab == Grab::Level) {
            if (!m_level && !pulled) return true;
            if (!m_level && refuse && refuse()) { m_grab = Grab::None; return true; }
            pullLevel(p, m->modifiers());
            return true;
        }
        if (pullKeys(p, m->modifiers(), pulled)) return true;
        if (m_grab == Grab::Cursor) { drag(p.x()); return true; }
        if (m_grab == Grab::Move || m_grab == Grab::Frame || (m_grab == Grab::Trim && (m_trim || m_ripple || m_pace))) { arrange(p, m->modifiers()); return true; }
        if (m_grab == Grab::Lane) {
            if (!m_rangePulled && std::abs(p.y() - m_pressed.y()) < 4) return true;
            const auto lane = m_project.get<core::Track>(core::kMarkTrack);
            if (!lane || (!m_rangePulled && refuse && refuse())) { m_grab = Grab::None; return true; }
            m_rangePulled = true;
            m_view->setCursor(Qt::ClosedHandCursor);
            order(core::kMarkTrack, core::trackLine(*m_rows, core::kMarkTrack, core::lineAt(m_orderLanes, int(p.y()) - kRuler + m_scroll)), false);
            return true;
        }
        if (m_grab == Grab::Lanes) {
            const int all = core::lanesHeight(m_lanes);
            const double h = qMax(24., double(room()) * room() / all);
            scrollLanes(qRound((p.y() - m_offset - kRuler) / qMax(1., room() - h) * (all - room())));
            return true;
        }
        if (m_grab == Grab::None) hover(p);
        return true;
    }
    case QEvent::MouseButtonRelease: release(static_cast<QMouseEvent *>(e)); return true;
    case QEvent::Leave: if (m_grab == Grab::None) hover({-100, -100}); return false;
    default: return false;
    }
}

int TimelinePanel::top() const { return kStripH + (m_tabs->isHidden() ? 0 : CompTabs::kHeight); }

void TimelinePanel::setTabs(std::vector<CompTabs::Tab> tabs, const core::Id &now) {
    const bool on = !tabs.empty(), was = !m_tabs->isHidden();
    m_tabs->set(std::move(tabs), now);
    if (on == was) return;
    m_tabs->setVisible(on);
    resizeEvent(nullptr);
}

void TimelinePanel::resizeEvent(QResizeEvent *) {
    const int w = width(), h = height();
    const bool first = m_fresh && end() > 0;
    m_strip->setGeometry(0, 0, w, kStripH);
    m_tabs->setGeometry(0, kStripH, w, CompTabs::kHeight);
    m_view->setGeometry(kHead, top(), qMax(1, w - kHead), qMax(1, h - top() - kScroll));
    m_heads->setGeometry(0, top() + kRuler, qMin(w, kHead), qMax(0, h - top() - kRuler - kScroll));
    m_addTrack->setGeometry(12, top(), m_addTrack->sizeHint().width(), kRuler);
    m_scale->setGeometry(w - 10 - 80, h - kScroll, 80, kScroll);
    m_fit->setGeometry(w - 10 - 80 - 10 - 14, h - kScroll, 14, kScroll);
    m_bar->setGeometry(kHead, h - kScroll, qMax(0, w - kHead - 10 - 80 - 10 - 14 - 10), kScroll);
    m_aim = first ? core::fitView(end(), viewWidth()) : core::boundView(m_aim, end(), viewWidth());
    settle();
    m_heads->set(m_rows, m_lanes, m_scroll);
    push();
    showBar();
}

bool TimelinePanel::event(QEvent *e) {
    if (e->type() == QEvent::DevicePixelRatioChange || e->type() == QEvent::ParentChange || e->type() == QEvent::Show) push();
    return QWidget::event(e);
}

void TimelinePanel::paintEvent(QPaintEvent *) { QPainter(this).fillRect(rect(), QColor(kPanel)); }
