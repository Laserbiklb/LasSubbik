#include "timelinepanel.h"
#include "options.h"
#include <QApplication>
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
    // Правка пришла со стороны, например отмена, — начатое мышью больше не к месту
    if (arranging()) { m_grab = Grab::None; m_edge.stop(); m_move.reset(); m_trim.reset(); m_live = {}; m_frame = {}; }
    if (other) { m_picked.clear(); m_aim = {}; m_lasts = 0; m_scroll = 0; m_fresh = true; m_hover = {}; m_lost.reset(); m_grab = Grab::None; m_edge.stop(); }
    // В пустой проект добавили ролик — он виден целиком; дальше масштаб выбирает человек
    if (m_fresh && (other || before <= 0) && end() > 0) m_aim = core::fitView(end(), viewWidth());
    m_aim = core::boundView(m_aim, end(), viewWidth());
    m_picked = core::prune(p, m_picked);
    measureApart(p);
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
    s.from = m_was;
    s.since = m_since;
    s.lasts = m_lasts;
    s.cursor = double(m_cursor) / double(core::kFlicks);
    s.bright = m_bright || m_grab == Grab::Cursor;
    s.rows = m_live.rows ? m_live.rows : m_rows;
    s.picked = std::make_shared<const std::set<core::Id>>(m_live.rows ? m_live.picked : m_picked);
    s.ghosts = m_live.ghosts.empty() ? nullptr : std::make_shared<const std::set<core::Id>>(m_live.ghosts);
    s.apart = m_apart;
    s.caught = m_live.rows ? m_live.caught : m_caught;
    s.insert = m_live.insert;
    s.frame = m_frame;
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
    m_was = shown();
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

void TimelinePanel::setPicked(core::Picked s) {
    s = core::prune(m_project, s);
    if (s == m_picked) return;
    m_picked = std::move(s);
    push();
}

void TimelinePanel::hover(const QPointF &p) {
    const Hit h = hitAt(p);
    const bool bright = nearLine(p) && !h.left && !h.right;      // край клипа главнее линии
    core::Id at;
    QString name;
    if (h.bar) {
        at = h.bar->id;
        name = QString::fromStdString(core::barName(*h.bar));
        if (const int n = core::barKeys(*h.bar)) name += QStringLiteral(" · ") + tx("clip.keys").arg(n);
    }
    m_view->setCursor(bright || h.left || h.right ? Qt::SizeHorCursor : Qt::ArrowCursor);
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

void TimelinePanel::press(QMouseEvent *e) {
    if (QWidget *f = QApplication::focusWidget()) f->clearFocus();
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
    if (p.y() < kRuler) return grabLine(p);
    const Hit h = hitAt(p);
    const bool free = h.bar && !m_rows->rows[std::size_t(h.row)]->track->locked;
    m_taken = free ? h.bar->id : core::Id{};
    m_left = h.left;
    if (h.left || h.right) m_grab = Grab::Trim;
    else m_grab = nearLine(p) ? Grab::Near : free ? Grab::Body : Grab::Click;
    // Клип выделяется сразу на нажатии; с Ctrl — когда ясно, что это не копия
    if (free && m_grab != Grab::Near && !(m_held & Qt::ControlModifier) && !m_picked.contains(m_taken)) setPicked({m_taken});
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
        if (y >= 0 && w.row < 0) w.row = int(m_lanes.size()) - 1;
        if (w.row >= 0) w.lower = y - m_lanes[std::size_t(w.row)].y > m_lanes[std::size_t(w.row)].h / 2.;
        w.copy = m & Qt::ControlModifier;
        w.reach = reach();
        w.fine = frame > 12;
        show(m_move->to(w), w.copy);
    } else if (m_grab == Grab::Trim) {
        show(m_trim->to(flicks(p.x()) - m_from, reach(), frame > 12), false);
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
    measureApart(a.project);
    m_player->showLive(a.project, a.edge);
    push();
}

void TimelinePanel::restore() {
    m_live = {};
    m_frame = {};
    m_move.reset();
    m_trim.reset();
    measureApart(m_project);
    push();
}

bool TimelinePanel::cancel() {
    if (!arranging()) return false;
    const bool frame = m_grab == Grab::Frame;
    m_grab = Grab::None;
    m_edge.stop();
    if (frame) m_picked = m_before;
    restore();
    if (!frame) m_player->showLive(m_project, m_player->cursor());
    return true;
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
        if (!s.erase(m_taken)) s.insert(m_taken);
        return setPicked(std::move(s));
    }
    setPicked({m_taken});
    const Hit h = hitAt(p);
    if (h.bar && onOpen) onOpen(h.bar->look);
}

void TimelinePanel::release(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton) return;
    const Grab was = std::exchange(m_grab, Grab::None);
    m_edge.stop();
    if (was == Grab::Cursor) {
        m_caught = -1;
        m_player->dropCursor();
        playChanged();
        push();
    } else if (was == Grab::Move || (was == Grab::Trim && m_trim)) {
        const bool move = was == Grab::Move, changed = move ? m_move->changed() : m_trim->changed(), copy = move && m_live.ghosts.size();
        core::Project p = move ? m_move->drop() : m_trim->drop();
        const core::Picked pieces = move ? m_move->now().pieces : m_picked;
        restore();
        if (!changed) return m_player->showLive(m_project, m_player->cursor());
        if (onEdit) onEdit(std::move(p), tx(!move ? "step.trim" : copy ? "step.copy" : "step.move"));
        m_player->showLive(m_project, m_player->cursor());
        if (copy) setPicked(pieces);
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
        if (m_grab == Grab::Near && std::abs(p.x() - m_pressed.x()) >= 3) {
            // Тянут линию: расстояние до неё сохраняется, она не прыгает
            const auto s = scene();
            const core::TimeView v = shown();
            const double red = v.x(s.cursor), line = v.x(s.place(engine::nowMs()));
            m_offset = m_pressed.x() - (std::abs(line - m_pressed.x()) < std::abs(red - m_pressed.x()) ? line : red);
            grabLine(p);
            return true;
        }
        if (pulled && ((m_grab == Grab::Trim && !m_trim) || m_grab == Grab::Body || m_grab == Grab::Click)) {
            if (m_grab != Grab::Click && refuse && refuse()) { m_grab = Grab::None; return true; }
            // С Ctrl клип ещё не выделен: тянут и его
            if (m_grab != Grab::Click && !m_picked.contains(m_taken)) { core::Picked s = m_picked; s.insert(m_taken); setPicked(m_held & Qt::ControlModifier ? std::move(s) : core::Picked{m_taken}); }
            if (m_grab == Grab::Trim) m_trim = std::make_unique<core::Trim>(m_project, *m_rows, m_picked, m_taken, m_left, m_cursor);
            else if (m_grab == Grab::Body) { m_move = std::make_unique<core::Move>(m_project, *m_rows, m_picked, m_taken, m_cursor); m_grab = Grab::Move; }
            else { m_before = m_picked; m_grab = Grab::Frame; }
            Tooltips::hideNow();
            m_edge.start();
        }
        if (m_grab == Grab::Cursor) { drag(p.x()); return true; }
        if (m_grab == Grab::Move || m_grab == Grab::Frame || (m_grab == Grab::Trim && m_trim)) { arrange(p, m->modifiers()); return true; }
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
