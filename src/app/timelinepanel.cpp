#include "timelinepanel.h"
#include "options.h"
#include <QEvent>
#include <QMouseEvent>

using namespace theme;

namespace {
constexpr int kHead = 212, kRuler = 24, kScroll = 16, kStripH = 40;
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

void TrackHeads::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), QColor(kPanel));
    if (!m_rows) return;
    const QColor icon(0x7d, 0x7d, 0x7d);
    for (std::size_t i = 0; i < m_rows->rows.size() && i < m_lanes.size(); ++i) {
        const core::Track &t = *m_rows->rows[i]->track;
        const QRect r(0, m_lanes[i].y - m_scroll, width(), m_lanes[i].h);
        if (r.bottom() < 0 || r.top() >= height()) continue;
        const bool sound = t.type == int(core::TrackType::Audio), on = sound ? !t.muted : t.visible;
        text(p, QRectF(12, r.y(), 156 - 7 - 12, r.height()), Qt::AlignLeft | Qt::AlignVCenter, QString::fromStdString(t.name), inter(12.5), QColor(kText), true);
        p.setOpacity(on ? 1 : kDisabled);
        drawIcon(p, sound ? QStringLiteral("spk") : QStringLiteral("eye"), QRectF(156, r.y() + (r.height() - 14) / 2., 14, 14), icon);
        p.setOpacity(1);
        drawIcon(p, QStringLiteral("lock"), QRectF(177, r.y() + (r.height() - 13) / 2., 13, 13), t.locked ? QColor(kText) : icon);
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
    m_heads = new TrackHeads(this);
    m_heads->onWheel = [this](QWheelEvent *e) { wheel(e, 0); };
    m_bar = new TimeBar(this);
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
    m_addTrack->setNotReady();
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
    connect(&m_ease, &QTimer::timeout, this, [this] { m_lasts = 0; push(); showBar(); });
    m_edge.setInterval(15);
    m_edge.setTimerType(Qt::PreciseTimer);
    connect(&m_edge, &QTimer::timeout, this, [this] {
        const double w = viewWidth(), out = m_mouse < 0 ? m_mouse : m_mouse > w ? m_mouse - w : 0;
        if (m_grab != Grab::Cursor || !out) return;
        core::TimeView v = m_aim;
        v.start += qBound(-40., out * .5, 40.) / v.scale;
        setView(core::boundView(v, end(), w));
        drag(m_mouse);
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
    connect(&p, &Player::stateChanged, this, [this] { playChanged(); });
    connect(&p, &Player::speedChanged, this, [this] { push(); });
}

int TimelinePanel::room() const { return qMax(0, m_view->height() - kRuler); }

void TimelinePanel::settle() {
    m_lanes = core::lanes(*m_rows, room());
    m_scroll = qBound(0, m_scroll, qMax(0, core::lanesHeight(m_lanes) - room()));
}

void TimelinePanel::setProject(const core::Project &p, const core::Id &id) {
    const bool other = !(id == m_id);
    const double before = end();
    m_rows = std::make_shared<core::Rows>(other ? core::rowsOf(p) : core::rowsOf(p, m_project, *m_rows));
    m_project = p;
    m_id = id;
    if (other) { m_aim = {}; m_lasts = 0; m_scroll = 0; m_fresh = true; m_hover = {}; m_lost.reset(); m_grab = Grab::None; m_edge.stop(); }
    // В пустой проект добавили ролик — он виден целиком; дальше масштаб выбирает человек
    if (m_fresh && (other || before <= 0) && end() > 0) m_aim = core::fitView(end(), viewWidth());
    m_aim = core::boundView(m_aim, end(), viewWidth());
    settle();
    m_heads->set(m_rows, m_lanes, m_scroll);
    push();
    showBar();
}

void TimelinePanel::setLost(std::set<core::Id> media) {
    m_lost = std::make_shared<const std::set<core::Id>>(std::move(media));
    push();
}

void TimelinePanel::setStripes(std::vector<engine::TimelineScene::Stripe> stripes) {
    auto s = scene();
    if (s.stripes == stripes) return;
    s.stripes = std::move(stripes);
    m_view->setScene(s);
}

void TimelinePanel::push() {
    auto s = scene();
    s.scale = devicePixelRatioF();
    s.view = m_aim;
    s.from = m_from;
    s.since = m_since;
    s.lasts = m_lasts;
    s.cursor = double(m_cursor) / double(core::kFlicks);
    s.bright = m_bright || m_grab == Grab::Cursor;
    s.rows = m_rows;
    s.lanes = m_lanes;
    s.scroll = m_scroll;
    s.hover = m_hover;
    s.lost = m_lost;
    s.lostText = tx("clip.lost").toStdString();
    s.clock = m_running ? m_player->clock() : std::function<double()>();
    if (m_player) { s.rate = m_player->speed(); s.line = m_player->returns(); s.open = m_player->recording(); s.strips = m_player->strips(); }
    m_view->setScene(s);
}

core::TimeView TimelinePanel::shown() const { return scene().seen(engine::nowMs(), viewWidth()); }

void TimelinePanel::setView(const core::TimeView &v, int ms) {
    m_from = shown();
    m_aim = v;
    m_fresh = false;
    m_since = engine::nowMs();
    m_lasts = ms;
    if (ms > 0) m_ease.start(ms + 20); else m_ease.stop();
    m_view->setRunning(m_running || ms > 0);
    push();
    showBar();
}

void TimelinePanel::showBar() {
    if (m_ease.isActive() == false && !m_running) m_view->setRunning(false);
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

void TimelinePanel::wheel(QWheelEvent *e, double x) {
    e->accept();
    // С Alt Windows меняет оси местами — это «высота дорожек», её время ещё не пришло
    if (e->modifiers() & Qt::AltModifier || end() <= 0) return;
    const double w = viewWidth();
    const QPoint d = e->angleDelta();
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
}

bool TimelinePanel::nearLine(const QPointF &p) const {
    if (p.y() < kRuler || end() <= 0) return false;
    const auto s = scene();
    const core::TimeView v = shown();
    return std::abs(v.x(s.cursor) - p.x()) <= kNear || (s.clock && std::abs(v.x(s.place(engine::nowMs())) - p.x()) <= kNear);
}

void TimelinePanel::hover(const QPointF &p) {
    const bool bright = nearLine(p);
    core::Id at;
    QString name;
    if (const int i = p.y() >= kRuler ? core::laneAt(m_lanes, int(p.y()) - kRuler + m_scroll) : -1; i >= 0) {
        if (const core::Bar *b = m_rows->rows[std::size_t(i)]->at(std::int64_t(shown().at(p.x()) * double(core::kFlicks)))) {
            at = b->id;
            name = QString::fromStdString(core::barName(*b));
            if (const int n = core::barKeys(*b)) name += QStringLiteral(" · ") + tx("clip.keys").arg(n);
        }
    }
    m_view->setCursor(bright ? Qt::SizeHorCursor : Qt::ArrowCursor);
    if (at == m_hover && bright == m_bright) return;
    if (!(at == m_hover)) { Tooltips::hideNow(); m_view->setToolTip(name); }
    m_hover = at;
    m_bright = bright;
    push();
}

void TimelinePanel::drag(double x) {
    m_mouse = x;
    const double w = viewWidth();
    m_player->dragCursor(std::int64_t(std::llround(qMax(0., m_aim.at(qBound(0., x - m_offset, w))) * double(core::kFlicks))));
}

void TimelinePanel::press(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton || !m_player || end() <= 0) return;
    const QPointF p = e->position();
    m_pressed = p;
    m_offset = 0;
    const int all = core::lanesHeight(m_lanes);
    if (p.y() >= kRuler && all > room() && p.x() >= m_view->width() - 11) {
        const double h = qMax(24., double(room()) * room() / all), y = kRuler + (room() - h) * m_scroll / qMax(1, all - room());
        m_offset = p.y() >= y && p.y() <= y + h ? p.y() - y : h / 2;
        m_grab = Grab::Lanes;
        return;
    }
    if (p.y() >= kRuler) { m_grab = nearLine(p) ? Grab::Near : Grab::Click; return; }
    const core::TimeView v = shown();
    if (!m_player->grabCursor()) return;       // идёт запись
    m_grab = Grab::Cursor;
    m_running = false;
    setView(v);                                // пока тянут, таймлайн не едет сам
    m_edge.start();
    drag(p.x());
}

void TimelinePanel::release(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton) return;
    const Grab was = std::exchange(m_grab, Grab::None);
    m_edge.stop();
    if (was == Grab::Cursor) {
        m_player->dropCursor();
        playChanged();
        push();
    } else if ((was == Grab::Click || was == Grab::Near) && (e->position() - m_pressed).manhattanLength() < 4) {
        const int i = core::laneAt(m_lanes, int(m_pressed.y()) - kRuler + m_scroll);
        const std::int64_t at = std::int64_t(std::llround(qMax(0., shown().at(m_pressed.x())) * double(core::kFlicks)));
        // Щелчок по пустому месту ставит курсор; по клипу — выбирает его (со следующего шага)
        if (i < 0 || !m_rows->rows[std::size_t(i)]->at(at)) m_player->go(at, true);
    }
}

bool TimelinePanel::eventFilter(QObject *, QEvent *e) {
    switch (e->type()) {
    case QEvent::Wheel: { auto *w = static_cast<QWheelEvent *>(e); wheel(w, w->position().x()); return true; }
    case QEvent::MouseButtonPress: case QEvent::MouseButtonDblClick: press(static_cast<QMouseEvent *>(e)); return false;
    case QEvent::MouseMove: {
        auto *m = static_cast<QMouseEvent *>(e);
        const QPointF p = m->position();
        if (m_grab == Grab::Near && std::abs(p.x() - m_pressed.x()) >= 3) {
            // Тянут линию: расстояние до неё сохраняется, она не прыгает
            const auto s = scene();
            const core::TimeView v = shown();
            const double red = v.x(s.cursor), line = v.x(s.place(engine::nowMs()));
            m_offset = m_pressed.x() - (std::abs(line - m_pressed.x()) < std::abs(red - m_pressed.x()) ? line : red);
            if (!m_player->grabCursor()) { m_grab = Grab::None; return false; }
            m_grab = Grab::Cursor;
            m_running = false;
            setView(v);
            m_edge.start();
        }
        if (m_grab == Grab::Cursor) { drag(p.x()); return false; }
        if (m_grab == Grab::Lanes) {
            const int all = core::lanesHeight(m_lanes);
            const double h = qMax(24., double(room()) * room() / all);
            scrollLanes(qRound((p.y() - m_offset - kRuler) / qMax(1., room() - h) * (all - room())));
            return false;
        }
        if (m_grab == Grab::None) hover(p);
        return false;
    }
    case QEvent::MouseButtonRelease: release(static_cast<QMouseEvent *>(e)); return false;
    case QEvent::Leave: if (m_grab == Grab::None) hover({-100, -100}); return false;
    default: return false;
    }
}

void TimelinePanel::resizeEvent(QResizeEvent *) {
    const int w = width(), h = height();
    const bool first = m_fresh && end() > 0;
    m_strip->setGeometry(0, 0, w, kStripH);
    m_view->setGeometry(kHead, kStripH, qMax(1, w - kHead), qMax(1, h - kStripH - kScroll));
    m_heads->setGeometry(0, kStripH + kRuler, qMin(w, kHead), qMax(0, h - kStripH - kRuler - kScroll));
    m_addTrack->setGeometry(12, kStripH, m_addTrack->sizeHint().width(), kRuler);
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
