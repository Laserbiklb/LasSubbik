#include "player.h"
#include "files.h"
#include "options.h"
#include "timecode.h"
#include <QApplication>
#include <QLineEdit>
#include <QMouseEvent>
#include <QWheelEvent>
#include <cmath>

std::function<std::unique_ptr<sound::Output>()> Player::makeOutput = [] { return sound::deviceOutput(); };

namespace {
constexpr int kHoldAfter = 350, kHoldEvery = 33, kHoldFrames = 4;
}

Player::Player(EngineView *view, Settings &settings, QObject *parent)
    : QObject(parent), m_view(view), m_settings(settings), m_stage(std::make_shared<player::Stage>()), m_transport(std::make_shared<sound::Transport>(makeOutput())) {
    isDown = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
    m_stage->keepFrames([this] { QMetaObject::invokeMethod(this, [this] { emit storedChanged(); }, Qt::QueuedConnection); });
    m_stage->setHooks([view] { view->refresh(); }, [this](const core::Id &m, bool missing) { QMetaObject::invokeMethod(this, [this, m, missing] { bad(m, missing); }, Qt::QueuedConnection); });
    m_stage->setHeavy([this](const core::Id &m) { QMetaObject::invokeMethod(this, [this, m] { emit heavyFile(m); }, Qt::QueuedConnection); });
    m_stage->setTight([this](player::Stage::Tight t, const core::Id &m) {
        QMetaObject::invokeMethod(this, [this, t, m] { if (t == player::Stage::Tight::Less) emit memoryTight(); else emit memoryHeavy(m); }, Qt::QueuedConnection);
    });
    m_transport->mixer().onBad = [this](const core::Id &m) { QMetaObject::invokeMethod(this, [this, m] {
        const auto x = m_project.get<core::Media>(m);
        std::error_code ec;
        if (x) bad(m, !std::filesystem::exists(core::realPath(x->path), ec));
    }, Qt::QueuedConnection); };
    m_transport->mixer().edits = m_edits;
    m_transport->mixer().speech = m_speech;
    m_speech->onChange = [this] { QMetaObject::invokeMethod(this, [this] { m_transport->setProject(m_project); emit speechFound(); }, Qt::QueuedConnection); };
    m_edits->onChange = [this] { QMetaObject::invokeMethod(this, [this] { m_transport->setProject(m_project); if (m_strips) m_strips->editsChanged(); emit editsChanged(); }, Qt::QueuedConnection); };
    m_transport->onPlug = [this](const sound::PlugEvent &e) {
        QMetaObject::invokeMethod(this, [this, e, opened = m_opened.load()] {
            using K = sound::Plug::Kind;
            if (opened != m_opened) return;            // это уже о прошлом проекте
            if (e.what.kind == K::Changed) emit plugTurned(e.owner, e.id, e.what.use);
            else if (e.what.kind == K::State) emit plugState(e.owner, e.id, e.state, QString::fromStdString(e.why));
            else if (e.what.kind == K::Late) emit plugLate(e.owner, e.id);
            else if (e.what.kind == K::Closed) emit plugClosed(e.owner, e.id, e.what.byHand);
        }, Qt::QueuedConnection);
    };
    auto s = std::get<engine::PreviewScene>(view->scene());
    s.painter = m_stage;
    view->setScene(s);
    view->installEventFilter(this);
    m_tick.setInterval(15);
    m_tick.setTimerType(Qt::PreciseTimer);
    connect(&m_tick, &QTimer::timeout, this, [this] { tick(); });
    m_demo.setTimerType(Qt::PreciseTimer);
    m_demo.setInterval(8);
    connect(&m_demo, &QTimer::timeout, this, [this] { if (m_playing || double(m_demoClock.nsecsElapsed()) / 1e6 >= m_demoEnd) stopDemo(); else m_view->refresh(); });
    m_hold.setInterval(kHoldEvery);
    m_hold.setTimerType(Qt::PreciseTimer);
    connect(&m_hold, &QTimer::timeout, this, [this] {
        const bool still = isDown(m_holdKey) && m_view->window()->isActiveWindow();
        if (!still) { m_hold.stop(); return place(m_cursor, false, false, true); }
        if (m_held.elapsed() >= kHoldAfter) place(m_grid.time(m_grid.frame(m_cursor) + m_holdStep * kHoldFrames), true, false, true);
    });
}

Player::~Player() {
    if (m_strips) m_strips->close();
    m_stage->dropFrames();
    m_stage->setHooks({}, {});
    m_stage->setHeavy({});
    m_stage->setTight({});
    m_view->setRunning(false);
    m_view->removeEventFilter(this);
    m_stage->show(0);                                  // часы больше не нужны
    auto s = std::get<engine::PreviewScene>(m_view->scene());
    s.painter.reset();
    m_view->setScene(s);
    m_transport->stop();
}

void Player::setProject(const core::Project &p, const core::Id &id) {
    const bool other = id != m_id;
    if (other) ++m_opened;
    if (other) { m_recording = false; if (m_playing) halt(); m_hold.stop(); m_cursor = 0; m_zoom = {}; m_bad.clear(); if (m_strips) m_strips->forget(); m_missing.clear(); m_grab = m_resume = false; }
    // Файлу указали другое место: прежняя жалоба больше не о нём
    if (!other && !m_bad.isEmpty())
        p.each<core::Media>([&](const core::Media &m) {
            const auto was = m_project.get<core::Media>(m.id);
            if (was && was->path != m.path) { m_bad.remove(QString::fromStdString(m.id.text())); m_missing.erase(m.id); }
        });
    const auto kept = [&](core::Kind k) { return m_project.table(k).shared(p.table(k)); };
    const bool sounds = other || !kept(core::Kind::Clip) || !kept(core::Kind::Track) || !kept(core::Kind::Media) || !kept(core::Kind::Settings) || m_project.whole != p.whole;
    const bool longer = other || !kept(core::Kind::Clip) || !kept(core::Kind::Cue) || !kept(core::Kind::Mask) || !kept(core::Kind::Drawing);
    m_id = id;
    m_project = p;
    m_grid = core::Grid(p);
    const std::int64_t was = m_end;
    if (longer) m_end = core::projectEnd(p);
    const auto size = p.settings();
    const auto &now = std::get<engine::PreviewScene>(m_view->scene());
    const bool resized = now.frameW != size->width || now.frameH != size->height;
    if (resized) m_zoom = {};
    m_stage->setProject(p);
    if (other) m_stage->forget();                      // после нового проекта: иначе прежний успел бы открыться снова
    if (sounds) {
        m_transport->setProject(p);
        m_edits->want(p);
        m_speech->want(p);
    }
    if (m_playing && empty() && !m_recording) stop();
    if (!m_playing) { if (m_showing) { m_stage->show(std::clamp<std::int64_t>(m_cursor, 0, m_end), false); m_view->refresh(); } else place(m_cursor, false, true, m_cursor > was && was > 0); }        // курсор уже стоял за концом — там и остаётся
    if (other || resized) { updateScene(); emit zoomChanged(); }
    m_view->refresh();
    emit moved();
}

// Файлы на диске другие: вернулись на место или их пересохранили
void Player::reread(const std::vector<core::Id> &media) {
    std::set<std::string> files;
    for (const core::Id &id : media) {
        m_bad.remove(QString::fromStdString(id.text()));
        m_missing.erase(id);
        if (const auto m = m_project.get<core::Media>(id)) files.insert(core::toUtf8(core::realPath(m->path)));
    }
    m_transport->reread(files);
    m_stage->reread(std::move(files));
    if (m_strips) m_strips->forget();                          // миниатюры и волна — тоже новые
    m_transport->setProject(m_project);
    m_edits->want(m_project);                                  // не вышло, потому что файла не было, — ещё раз
    m_speech->want(m_project);
    if (!m_playing) place(m_cursor, false, true, true);
}

void Player::bad(const core::Id &media, bool missing) {
    const auto m = m_project.get<core::Media>(media);
    if (!m || m_bad.contains(QString::fromStdString(media.text()))) return;
    m_bad.insert(QString::fromStdString(media.text()));
    if (missing) m_missing.insert(media);
    emit badFile(QString::fromStdString(m->path), missing);
}

std::int64_t Player::place() const { return m_playing ? std::clamp<std::int64_t>(m_transport->now(), 0, m_recording ? INT64_MAX : m_end) : m_cursor; }

void Player::place(std::int64_t t, bool moving, bool exact, bool beyond) {
    if (m_peek) { m_peek.reset(); auto s = std::get<engine::PreviewScene>(m_view->scene()); s.grips = m_grips; m_view->setScene(s); }
    m_cursor = std::clamp<std::int64_t>(exact ? t : m_grid.snap(t), 0, beyond ? std::max(m_end, kFarthest) : m_end);
    m_stage->show(m_cursor, moving);
    m_view->refresh();
    emit moved();
}

std::function<double()> Player::clock() const { return [t = m_transport] { return double(t->now()) / double(core::kFlicks); }; }

bool Player::grabCursor() {
    if (m_recording) { emit recordRefused(); return false; }
    if (empty() || m_grab) return false;
    m_hold.stop();
    m_grab = true;
    m_resume = m_playing;
    if (m_playing) { const std::int64_t at = place(); halt(); place(at, true); }
    return true;
}

void Player::showLive(const core::Project &p, std::optional<std::int64_t> at) {
    m_showing = true;                              // это ещё не правка: стал короче — курсор ждёт на своём месте
    setProject(p, m_id);
    m_showing = false;
    if (m_playing || !at) return;
    m_stage->show(std::clamp<std::int64_t>(*at, 0, std::max<std::int64_t>(0, m_end)), true);
    m_view->refresh();
}

void Player::playDemo(const letters::Demo &d, double length) {
    if (m_playing || empty()) return;
    auto s = std::make_shared<player::Stage::Demo>();
    s->what = d;
    m_demoClock.start();
    s->ms = [t = m_demoClock] { return double(t.nsecsElapsed()) / 1e6; };
    m_demoEnd = length;
    m_stage->setDemo(s);
    m_demo.start();
    m_view->refresh();
}
void Player::stopDemo() {
    if (!m_demo.isActive()) return;
    m_demo.stop();
    m_stage->setDemo({});
    m_view->refresh();
}

void Player::dragCursor(std::int64_t to, bool exact) {
    if (!m_grab) return;
    const std::int64_t was = m_cursor;
    place(to, true, exact, true);
    if (m_cursor != was) m_transport->scrub(m_cursor);
}

void Player::dropCursor() {
    if (!std::exchange(m_grab, false)) return;
    if (std::exchange(m_resume, false) && !empty()) {
        m_back = m_cursor;
        m_playing = true;
        start(m_cursor);
    } else place(m_cursor, false, true, true);         // точный кадр
    emit stateChanged();
}

void Player::setStripsView(EngineView *timeline) {
    m_strips = std::make_shared<strips::Store>(std::shared_ptr<player::Indexes>(m_stage, &m_stage->indexes()), m_edits, [timeline] { timeline->refresh(); });
    m_strips->wait = [on = m_busy] { return on->load(); };
}

void Player::runStage() { m_stage->run([t = m_transport] { return t->now(); }, m_transport->rate()); }

void Player::record() {
    m_hold.stop();
    const bool on = m_playing;
    m_rateBefore = speed();
    const std::int64_t from = on ? place() : m_cursor;
    m_recording = true;
    if (m_rateBefore != 1) { m_transport->setRate(1); emit speedChanged(); }
    m_back = m_cursor = from;
    m_playing = true;
    if (!on || m_rateBefore != 1) start(from);         // уже играет — не прерываем
    emit stateChanged();
}

void Player::recordEnd() {
    if (!m_recording) return;
    halt();
    m_recording = false;
    if (m_rateBefore != 1) { m_transport->setRate(m_rateBefore); emit speedChanged(); }
    place(m_back);
    emit stateChanged();
}

void Player::setSpeed(double rate) {
    if (m_recording) { emit recordRefused(); emit speedChanged(); return; }
    rate = std::clamp(rate, .25, 2.);
    if (rate == speed()) return;
    m_transport->setRate(rate);
    if (m_playing) runStage();
    emit speedChanged();
}

void Player::setQuality(const QString &q) {
    using Q = player::Stage::Quality;
    m_stage->setQuality(q == QLatin1String("full") ? Q::Full : q == QLatin1String("half") ? Q::Half : q == QLatin1String("quarter") ? Q::Quarter : Q::Auto);
}

void Player::start(std::int64_t from) {
    peek({});
    *m_busy = true;
    m_transport->play(from);
    runStage();
    m_view->setRunning(true);
    m_tick.start();
}

void Player::halt() {
    *m_busy = false;
    if (m_playing) m_stoppedAt = m_transport->now();
    m_transport->stop();
    m_tick.stop();
    m_playing = false;
    m_until = INT64_MAX;
    m_view->setRunning(false);
}

void Player::toggle(bool here) {
    if (m_recording) { emit recordStop(); return; }
    if (m_playing) return here || !m_return ? pause() : stop();
    if (empty() || m_grab) return;
    m_hold.stop();
    m_return = !optionOn(m_settings, "playStay");
    m_back = m_cursor;
    m_playing = true;
    // Стоит в конце — с начала
    start(m_cursor >= m_end ? 0 : m_cursor);
    emit stateChanged();
}

void Player::playPart(std::int64_t from, std::int64_t to, std::int64_t back) {
    if (m_recording || empty() || m_grab) return;
    if (m_playing) halt();
    m_hold.stop();
    m_return = true;
    m_back = std::clamp<std::int64_t>(back, 0, m_end);
    m_cursor = m_back;
    m_playing = true;
    start(std::clamp<std::int64_t>(from, 0, m_end));
    m_until = std::min(to, m_end);
    emit stateChanged();
}

void Player::pause() {
    m_resume = false;
    if (!m_playing || m_recording) return;
    const std::int64_t at = place();
    halt();
    place(at);
    emit stateChanged();
}

void Player::stop() {
    if (!m_playing || m_recording) return;
    const std::int64_t at = m_return ? m_back : place();
    halt();
    place(at, false, false, true);
    emit stateChanged();
}

void Player::tick() {
    if (!m_recording && m_transport->now() >= std::min(m_end, m_until)) {
        halt();
        place(m_return ? m_back : m_end, false, false, true);
        emit stateChanged();
        return;
    }
    if (!m_return && !m_recording) m_cursor = place();                 // красный курсор едет сам
    emit moved();
}

void Player::step(int direction, int vk) {
    if (m_recording) { emit recordRefused(); return; }
    if (empty() || m_grab) return;
    pause();
    const std::int64_t f = m_grid.frame(m_cursor);
    // Курсор бывает и посреди кадра — у края одиночного звука
    place(m_grid.time(direction > 0 ? f + 1 : m_grid.time(f) < m_cursor ? f : f - 1), false, false, true);
    m_transport->scrub(m_cursor);
    m_holdKey = vk;
    m_holdStep = direction;
    m_held.start();
    if (vk) m_hold.start();
}

void Player::go(std::int64_t to, bool sound) {
    if (m_recording) { emit recordRefused(); return; }
    if (empty() || m_grab) return;
    m_hold.stop();
    if (!m_playing) { place(to, false, false, true); if (sound) m_transport->scrub(m_cursor); return; }
    m_until = INT64_MAX;                               // перемотали — дальше играет как обычно
    m_cursor = m_back = std::clamp<std::int64_t>(m_grid.snap(to), 0, m_end);
    start(m_cursor);
    emit moved();
}

bool Player::goTo(const QString &text) {
    const auto t = core::parseTime(text.toStdString());
    if (!t) return false;
    if (m_recording) { emit recordRefused(); return true; }
    if (m_grab) return true;
    pause();
    std::int64_t to = t->frame >= 0 ? m_grid.time(t->frame) : std::int64_t(std::llround(t->seconds * double(core::kFlicks)));
    if (t->relative && t->frame >= 0) to = m_grid.time(m_grid.frame(m_cursor) + t->relative * t->frame);
    else if (t->relative) to = m_cursor + t->relative * to;
    place(to, false, false, true);
    return true;
}

// Слух громкость делит не ровно: середина ползунка — вчетверо тише, а не вдвое
void Player::setVolume(int percent) { const double v = std::clamp(percent, 0, 100) / 100.; m_transport->setVolume(v * v); }

// ---------------------------------------------------------------- приближение

QSize Player::pixels() const { const qreal k = m_view->devicePixelRatioF(); return {qMax(1, qRound(m_view->width() * k)), qMax(1, qRound(m_view->height() * k))}; }

core::Rect Player::frameRect() const {
    const QSize s = pixels();
    const auto size = m_project.settings();
    return core::zoomedFrame(s.width(), s.height(), size->width, size->height, m_zoom);
}

void Player::overAt(const QPointF &px, Qt::KeyboardModifiers k) {
    const core::Rect m = map();
    const bool onMap = m.w > 0 && px.x() >= m.x && px.x() < m.x + m.w && px.y() >= m.y && px.y() < m.y + m.h;
    if (const auto c = !onMap && frameMouse.over ? frameMouse.over(px, k) : std::nullopt) m_view->setCursor(*c);
    else m_view->setCursor(onMap ? Qt::PointingHandCursor : Qt::ArrowCursor);
}
void Player::keysChanged() {
    if (m_mapDrag || m_frameDrag || m_drag || !m_view->isVisible() || !m_view->underMouse()) return;
    overAt(m_view->mapFromGlobal(QPointF(QCursor::pos())) * m_view->devicePixelRatioF(), QGuiApplication::queryKeyboardModifiers());
}

void Player::peek(std::optional<std::int64_t> t) {
    if (t) t = m_grid.time(m_grid.frame(std::clamp<std::int64_t>(*t, 0, m_end)));
    if (t == m_peek || (t && (m_playing || m_recording || m_grab || empty()))) return;
    const bool was = m_peek.has_value();
    m_peek = t;
    // Рамки и ручки — от кадра курсора: над чужим кадром их нет
    if (was != t.has_value()) { auto s = std::get<engine::PreviewScene>(m_view->scene()); s.grips = t ? std::nullopt : m_grips; m_view->setScene(s); }
    if (m_playing) return;
    m_stage->show(t.value_or(m_cursor), t.has_value());
    m_view->refresh();
}

void Player::setGrips(const std::optional<engine::PreviewScene::Grips> &g) {
    m_grips = g;
    if (m_peek) return;
    auto s = std::get<engine::PreviewScene>(m_view->scene());
    if (!g && !s.grips) return;
    s.grips = g;
    m_view->setScene(s);
}

core::Rect Player::map() const {
    if (m_zoom.k <= 1) return {};
    const QSize s = pixels();
    const auto size = m_project.settings();
    return core::zoomMap(s.width(), s.height(), size->width, size->height, m_view->devicePixelRatioF());
}

void Player::updateScene() {
    auto s = std::get<engine::PreviewScene>(m_view->scene());
    const auto size = m_project.settings();
    s.frameW = size->width;
    s.frameH = size->height;
    s.zoom = m_zoom;
    s.scale = m_view->devicePixelRatioF();
    s.corner = m_rounded ? 8 : 0;
    m_view->setScene(s);
}

void Player::setZoom(double k) {
    const QSize s = pixels();
    const auto size = m_project.settings();
    setZoom(core::zoomAt(s.width(), s.height(), size->width, size->height, m_zoom, k, s.width() / 2., s.height() / 2.));
}

void Player::setZoom(const core::Zoom &z) {
    const QSize s = pixels();
    const auto size = m_project.settings();
    const core::Zoom next = core::boundZoom(s.width(), s.height(), size->width, size->height, z);
    if (next == m_zoom) return;
    m_zoom = next;
    updateScene();
    emit zoomChanged();
}

void Player::mapTo(const QPointF &px) {
    const core::Rect m = map();
    setZoom({m_zoom.k, (px.x() - m.x) / m.w, (px.y() - m.y) / m.h});
}

bool Player::eventFilter(QObject *, QEvent *e) {
    const qreal ratio = m_view->devicePixelRatioF();
    const auto onMap = [&](const QPointF &px) { const core::Rect m = map(); return m.w && QRectF(m.x, m.y, m.w, m.h).contains(px); };
    const auto shift = [&](double dx, double dy) {     // сдвинуть картинку на столько точек экрана
        const QSize s = pixels();
        const auto size = m_project.settings();
        const core::Rect f = core::zoomedFrame(s.width(), s.height(), size->width, size->height, m_zoom);
        setZoom({m_zoom.k, m_zoom.x - dx / f.w, m_zoom.y - dy / f.h});
    };
    switch (e->type()) {
    case QEvent::Wheel: {
        auto *w = static_cast<QWheelEvent *>(e);
        const QPointF px = w->position() * ratio;
        const QPoint d = w->angleDelta();
        const double turn = (d.y() ? d.y() : d.x()) / 120.;
        if (empty() || !turn) return true;
        if (frameMouse.wheel && frameMouse.wheel(turn, w->modifiers())) return true;
        const bool map = onMap(px);
        if (w->modifiers() & Qt::ControlModifier || map) {
            const double k = m_zoom.k * std::pow(1.25, turn);
            const QSize s = pixels();
            const auto size = m_project.settings();
            if (map) setZoom(k);
            else setZoom(core::zoomAt(s.width(), s.height(), size->width, size->height, m_zoom, k, px.x(), px.y()));
        } else if (m_zoom.k > 1) {
            const double by = turn * 60 * ratio;
            if (w->modifiers() & Qt::ShiftModifier || !d.y()) shift(by, 0); else shift(0, by);
        }
        return true;
    }
    case QEvent::TabletPress: case QEvent::TabletMove:         // за каждым таким Qt шлёт обычное событие мыши
        m_pressure = std::clamp(static_cast<QTabletEvent *>(e)->pressure(), 0., 1.);
        e->ignore();
        return false;
    case QEvent::MouseButtonPress: case QEvent::MouseButtonDblClick: {
        if (auto *f = qobject_cast<QLineEdit *>(QApplication::focusWidget())) f->clearFocus();        // число — тому, что выделено сейчас
        auto *m = static_cast<QMouseEvent *>(e);
        const QPointF px = m->position() * ratio;
        if (m->button() == Qt::LeftButton && onMap(px)) { m_mapDrag = true; mapTo(px); return true; }
        if (m->button() == Qt::LeftButton && e->type() == QEvent::MouseButtonDblClick && frameMouse.twice && frameMouse.twice(px)) return true;
        if (m_frameDrag && m->button() != m_dragButton) return true;      // другую кнопку нажали, пока ведут этой
        if (m->button() == Qt::RightButton && !onMap(px) && frameMouse.pressRight && frameMouse.pressRight(px, m->modifiers())) { m_frameDrag = true; m_dragButton = Qt::RightButton; return true; }
        if (m->button() == Qt::RightButton && !m_frameDrag && !onMap(px) && frameMouse.menu && frameMouse.menu(px, m->globalPosition().toPoint())) return true;
        if (m->button() == Qt::LeftButton && frameMouse.press && frameMouse.press(px, m->modifiers())) { m_frameDrag = true; m_dragButton = Qt::LeftButton; return true; }
        if (m->button() == Qt::LeftButton) emit pressed();
        if (m->button() == Qt::MiddleButton && m_zoom.k > 1) { m_drag = px; m_view->setCursor(Qt::ClosedHandCursor); return true; }
        break;
    }
    case QEvent::MouseMove: {
        const QPointF px = static_cast<QMouseEvent *>(e)->position() * ratio;
        if (m_mapDrag) { mapTo(px); return true; }
        if (m_frameDrag) { frameMouse.pull(px, static_cast<QMouseEvent *>(e)->modifiers()); return true; }
        if (m_drag) { const QPointF d = px - *m_drag; m_drag = px; shift(d.x(), d.y()); return true; }
        overAt(px, static_cast<QMouseEvent *>(e)->modifiers());
        break;
    }
    case QEvent::MouseButtonRelease: {
        auto *m = static_cast<QMouseEvent *>(e);
        if (m->button() == Qt::LeftButton && m_mapDrag) { m_mapDrag = false; return true; }
        if (m->button() == m_dragButton && m_frameDrag) { m_frameDrag = false; frameMouse.drop(m->position() * ratio); m_pressure = 1; return true; }
        if (m->button() == Qt::MiddleButton && m_drag) { m_drag.reset(); m_view->unsetCursor(); return true; }
        break;
    }
    case QEvent::Leave: if (!m_frameDrag && frameMouse.leave) frameMouse.leave(); break;
    case QEvent::Resize: case QEvent::DevicePixelRatioChange:
        // Середина вида остаётся; край кадра не отрывается от окна
        QTimer::singleShot(0, this, [this] { setZoom(core::Zoom(m_zoom)); updateScene(); });
        break;
    default: break;
    }
    return false;
}
