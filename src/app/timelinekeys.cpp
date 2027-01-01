// Таймлайн: ромбики ключей, полоска кривой под дорожкой и переходы на стыках.
#include "keywindows.h"
#include "placepopup.h"
#include "protab.h"
#include "timelinepanel.h"
#include <cmath>

namespace {
constexpr int kRuler = 24, kStripPad = 5;
constexpr double kGem = 7, kPlus = 9, kNearJoin = 12, kIcon = 24;      // ромбик ловится с 7 точек; «+» — кружок 18; значок перехода не уже 24
double secs(std::int64_t t) { return double(t) / double(core::kFlicks); }
// Чьи это ключи: клипа, реплики или маски
template <class F> bool owner(const core::Project &p, const core::Id &id, const F &f) {
    if (const auto c = p.get<core::Clip>(id)) { f(*c); return true; }
    if (const auto c = p.get<core::Cue>(id)) { f(*c); return true; }
    if (const auto c = p.get<core::Mask>(id)) { f(*c); return true; }
    return false;
}
}  // namespace

// ---------------------------------------------------------------- что под мышью

TimelinePanel::KeySpot TimelinePanel::keyAt(const QPointF &p) const {
    if (p.y() < kRuler || m_tool != Tool::Cursor) return {};
    const int row = core::laneAt(m_lanes, int(p.y()) - kRuler + m_scroll);
    if (row < 0 || m_rows->rows[std::size_t(row)]->track->locked) return {};
    const core::Lane &l = m_lanes[std::size_t(row)];
    if (l.h < 14 || std::abs(p.y() - (kRuler + l.y - m_scroll + l.h - 8)) > kGem) return {};
    const core::TimeView v = shown();
    KeySpot best;
    double near_ = kGem;
    for (const double by : {0., -kGem, kGem}) {            // ромбик у края клипа заходит за него
        const core::Bar *b = m_rows->rows[std::size_t(row)]->at(flicks(p.x() + by));
        if (!b) continue;
        owner(m_project, b->id, [&](const auto &c) {
            if (!c.keys.empty()) for (const std::int64_t at : core::keyFrames(m_project, c)) if (const double d = std::abs(v.x(secs(c.start + at)) - p.x()); d < near_) { near_ = d; best = {c.id, at}; }
        });
    }
    return best;
}

double TimelinePanel::stripTop() const { return m_curveRow < 0 ? -1 : kRuler + m_lanes[std::size_t(m_curveRow)].y + m_lanes[std::size_t(m_curveRow)].h - m_scroll; }

int TimelinePanel::curveAt(const QPointF &p) const {
    if (m_curveRow < 0 || p.y() < kRuler || p.y() < stripTop() || p.y() >= stripTop() + core::kCurveHeight) return -2;
    int best = -1;
    double near_ = kGem + 1;
    const core::TimeView v = shown();
    core::CurveStrip s;
    std::int64_t start = 0;
    if (!owner(m_project, m_curve.clip, [&](const auto &c) { s = core::curveStrip(c, m_curve.row); start = c.start; })) return -2;
    for (std::size_t i = 0; i < s.dots.size(); ++i) {
        const double d = std::hypot(v.x(secs(start + s.dots[i].at)) - p.x(), stripY(s.dots[i].y) - p.y());
        if (d < near_) { near_ = d; best = int(i); }
    }
    return best;
}
double TimelinePanel::stripY(double part) const { return stripTop() + kStripPad + (1 - part) * (core::kCurveHeight - 2 * kStripPad); }

TimelinePanel::JoinSpot TimelinePanel::joinAt(const QPointF &p) const {
    if (p.y() < kRuler || m_tool != Tool::Cursor) return {};
    const int row = core::laneAt(m_lanes, int(p.y()) - kRuler + m_scroll);
    const core::TimeView v = shown();
    for (const auto &j : m_joins) {
        if (j.row != row) continue;
        if (j.place) {
            const double middle = v.x(j.edge), x0 = std::min(v.x(j.from), middle - 6), x1 = std::max(v.x(j.to), middle + 6);
            if (p.x() < x0 - 2 || p.x() > x1 + 2) continue;
            const bool free = !m_rows->rows[std::size_t(row)]->track->locked;
            return {j.left, !free ? 0 : p.x() < x0 + 5 ? -1 : p.x() > x1 - 5 ? 1 : 0, true};
        }
        const double a = v.x(j.from), b = v.x(j.to), middle = v.x(j.edge), x0 = std::min(a, middle - kIcon / 2), x1 = std::max(b, middle + kIcon / 2);
        if (p.x() < x0 - 2 || p.x() > x1 + 2) continue;
        const bool free = !m_rows->rows[std::size_t(row)]->track->locked;
        return {j.left, !free ? 0 : p.x() < x0 + 5 ? -1 : p.x() > x1 - 5 ? 1 : 0};
    }
    return {};
}

// Стык двух видео без перехода; на нём можно поставить
TimelinePanel::Seam TimelinePanel::seamAt(double x, int row, double reach_) const {
    if (row < 0) return {};
    const core::TrackRow &r = *m_rows->rows[std::size_t(row)];
    if (r.track->type != int(core::TrackType::Video) || r.track->locked) return {};
    const core::TimeView v = shown();
    Seam best;
    double near_ = reach_;
    for (std::size_t i = r.from(flicks(x - reach_)); i + 1 < r.bars.size() && r.bars[i].start <= flicks(x + reach_); ++i) {
        const core::Bar &a = r.bars[i], &b = r.bars[i + 1];
        const double d = std::abs(v.x(secs(a.end)) - x);
        if (a.end != b.start || d > near_) continue;
        const auto &left = static_cast<const core::Clip &>(*a.what);
        if (!core::joinLimit(m_project, left, static_cast<const core::Clip &>(*b.what))) continue;
        near_ = d;
        best = {a.id, row, secs(a.end), bool(core::joinSpan(m_project, left))};
    }
    return best;
}

// ---------------------------------------------------------------- рисование

std::vector<engine::TimelineScene::Join> TimelinePanel::joinsOf(const core::Project &p, const core::Rows &rows) const {
    std::vector<engine::TimelineScene::Join> r;
    const core::Grid g(p);
    for (int i = 0; i < int(rows.rows.size()); ++i) {
        if (const core::TrackRow &row = *rows.rows[std::size_t(i)]; row.track->type == int(core::TrackType::Audio)) {
            std::vector<const core::Clip *> clips;
            clips.reserve(row.bars.size());
            for (const core::Bar &b : row.bars) if (b.kind == core::Kind::Clip) clips.push_back(static_cast<const core::Clip *>(b.what.get()));
            for (const core::PlaceJoint &j : core::placeJoints(*row.track, clips))
                r.push_back({j.left, i, secs(j.at - j.length / 2), secs(j.at + j.length / 2), secs(j.at), 0, 0, false, true});
        }
        if (rows.rows[std::size_t(i)]->track->type != int(core::TrackType::Video)) continue;
        for (const core::Bar &b : rows.rows[std::size_t(i)]->bars) {
            const auto &c = static_cast<const core::Clip &>(*b.what);
            if (!c.joinTo) continue;
            const core::JoinSpan s = core::joinSpan(p, c);
            if (!s) continue;
            const core::JoinStill z = core::joinStill(p, c, s);
            r.push_back({c.id, i, secs(g.time(s.from)), secs(g.time(s.from + s.count)), secs(b.end), secs(z.left), secs(z.right), false, false, joinName(core::JoinType(c.joinType)).toStdString()});
        }
    }
    return r;
}

// Подписи мест и голосов, хвосты эха
void TimelinePanel::placesOf(const core::Rows &rows) {
    auto names = std::make_shared<std::map<core::Id, std::string>>();
    m_echoes.clear();
    for (int i = 0; i < int(rows.rows.size()); ++i) {
        const core::Track &t = *rows.rows[std::size_t(i)]->track;
        if (t.type != int(core::TrackType::Audio)) continue;
        for (const core::Bar &b : rows.rows[std::size_t(i)]->bars) {
            if (b.kind != core::Kind::Clip) continue;
            const auto &c = static_cast<const core::Clip &>(*b.what);
            QStringList l;                                 // только своё у куска
            if (c.voice.kind > core::Whose::Own || (c.voice.kind == core::Whose::Own && (c.voice.changed || t.voice.kind > core::Whose::Own))) l << (c.voice.changed && c.voice.kind == core::Whose::Own ? tx("voice.title") : voiceWords(c.voice.kind));
            if (c.place.kind > core::Place::Plain || (c.place.kind == core::Place::Plain && t.place.kind > core::Place::Plain)) l << placeWords(c.place.kind);
            if (!l.isEmpty()) names->emplace(c.id, l.join(QStringLiteral(" \u00b7 ")).toStdString());
            if (const double tail = c.off ? 0 : core::placeTail(core::placeOf(c, t)); tail > 0) m_echoes.push_back({i, secs(b.end), tail, b.look});
        }
    }
    m_placed = names->empty() ? nullptr : std::move(names);
}
bool TimelinePanel::placeJoint(const core::Id &left) const {
    const auto c = m_project.get<core::Clip>(left);
    const auto t = c ? m_project.get<core::Track>(c->track) : nullptr;
    return t && t->type == int(core::TrackType::Audio);
}
void TimelinePanel::tellJoint() {
    const core::Id now = m_join && placeJoint(m_join) ? m_join : core::Id{};
    if (now == m_toldJoint) return;
    m_toldJoint = now;
    if (onJoint) onJoint(now);
}

void TimelinePanel::keyScene(engine::TimelineScene &s) const {
    s.placed = m_placed;
    s.echoes = m_echoes;
    s.key = {m_key.clip, m_key.clip ? m_key.at : -1};
    s.live = m_follow;
    s.joins = m_joins;
    for (auto &j : s.joins) j.picked = m_join && j.left == m_join;
    s.plusRow = m_seam.left ? m_seam.row : -1;
    s.plus = m_seam.at;
    s.plusHot = m_plusHot;
    s.curve = {};
    if (m_curveRow < 0) return;
    const core::Project &p = m_livePiece ? *m_livePiece : m_project;
    core::CurveStrip z;
    std::int64_t start = 0;
    if (!owner(p, m_curve.clip, [&](const auto &c) { z = core::curveStrip(c, m_curve.row, m_range); start = c.start; })) return;
    s.curve.row = m_curveRow;
    s.curve.height = core::kCurveHeight;
    s.curve.pad = kStripPad;
    for (std::size_t i = 0; i < z.lines.size(); ++i) {
        // У «Места» две линии: вбок — голубая, вниз — зелёная. До первого ключа и после последнего — ровно
        engine::TimelineScene::Curve::Line l;
        l.color = z.lines.size() == 1 ? 0x4d94ff : i == 0 ? 0x5cc8ff : 0x3ecf8e;
        for (const auto &q : z.lines[i].points) l.points.push_back({secs(start + q.first), float(q.second)});
        s.curve.lines.push_back(std::move(l));
    }
    for (const core::CurveDot &d : z.dots) s.curve.dots.push_back({secs(start + d.at), float(d.y), m_key.clip == m_curve.clip && m_key.at == d.at});
}

void TimelinePanel::openCurve(const core::Id &clip, const std::string &row) {
    if (m_curve.clip == clip && m_curve.row == row) return closeCurve();   // второй щелчок закрывает
    m_curve = {clip, row};
    m_range.reset();
    settle();
    m_heads->set(m_rows, m_lanes, m_scroll);
    push();
    if (onCurve) onCurve();
}
void TimelinePanel::closeCurve() {
    if (!m_curve.clip) return;
    m_curve = {};
    m_range.reset();
    settle();
    m_heads->set(m_rows, m_lanes, m_scroll);
    push();
    if (onCurve) onCurve();
}

// После любой правки: чего больше нет, то и не выбрано
void TimelinePanel::keysChanged() {
    m_livePiece.reset();
    m_range.reset();
    if (m_grab == Grab::Key || m_grab == Grab::Dot || m_grab == Grab::Join || m_grab == Grab::Plus) { m_grab = Grab::None; m_live = {}; }
    if (m_key.clip) {
        std::vector<std::int64_t> all;
        owner(m_project, m_key.clip, [&](const auto &c) { all = core::keyFrames(m_project, c); });
        if (std::find(all.begin(), all.end(), m_key.at) == all.end()) m_key = {};
    }
    if (m_curve.clip) {
        bool alive = false;
        owner(m_project, m_curve.clip, [&](const auto &c) { alive = c.keys.find(m_curve.row); });
        if (!alive) m_curve = {};
    }
    if (m_key.clip && shut(m_key.clip)) m_key = {};        // дорожку заперли
    if (m_join && shut(m_join)) m_join = {};
    m_seam = {};
    m_joins = joinsOf(m_project, *m_rows);
    placesOf(*m_rows);
    if (m_join && std::none_of(m_joins.begin(), m_joins.end(), [&](const auto &j) { return j.left == m_join; })) m_join = {};
    tellJoint();
}

// ---------------------------------------------------------------- мышь

bool TimelinePanel::pressKeys(QMouseEvent *e) {
    const QPointF p = e->position();
    if (m_tool != Tool::Cursor || (m_held & Qt::AltModifier)) return false;
    const bool twice = e->type() == QEvent::MouseButtonDblClick;
    if (const int dot = curveAt(p); dot >= -1) {           // полоска кривой: клипов в ней нет
        m_join = {};
        if (dot < 0) { m_key = {}; m_grab = Grab::None; push(); return true; }
        core::CurveStrip s;
        core::Id track;
        owner(m_project, m_curve.clip, [&](const auto &c) { s = core::curveStrip(c, m_curve.row); track = c.track; });
        m_key = {m_curve.clip, s.dots[std::size_t(dot)].at};
        m_line = s.dots[std::size_t(dot)].line;
        m_range = {s.low, s.high};
        m_lined = !s.lines.empty();
        m_grab = m_project.get<core::Track>(track)->locked ? Grab::None : Grab::Dot;
        m_magnet = core::Magnet(m_project, {m_curve.clip}, m_cursor);
        push();
        return true;
    }
    if (const KeySpot k = keyAt(p); k.clip) {
        if (!m_picked.contains(k.clip)) setPicked(unit(k.clip));
        m_key = k;
        m_join = {};
        m_grab = Grab::Key;
        m_magnet = core::Magnet(m_project, {k.clip}, m_cursor);
        push();
        return true;
    }
    if (const JoinSpot j = joinAt(p); j.left) {
        setPicked({});
        m_key = {};
        m_join = j.left;
        push();
        m_grab = j.edge ? Grab::Join : Grab::None;
        m_joinEdge = j.edge;
        tellJoint();
        if (twice && !j.place && !shut(j.left)) { m_grab = Grab::None; joinMenu(j.left, m_view->mapToGlobal(p).toPoint()); }
        return true;
    }
    if (m_plusHot && m_seam.left) { m_grab = Grab::Plus; return true; }
    if (m_key.clip || m_join) { m_key = {}; m_join = {}; push(); tellJoint(); }
    return false;
}

// Показать, как будет: на таймлайне и в просмотре
void TimelinePanel::showPiece(core::Project p, std::optional<std::int64_t> at) {
    m_live.rows = std::make_shared<const core::Rows>(core::rowsOf(p, m_project, *m_rows));
    m_live.picked = m_picked;
    m_live.caught = m_caught;
    m_joins = joinsOf(p, *m_live.rows);
    placesOf(*m_live.rows);
    m_livePiece = std::make_unique<core::Project>(std::move(p));
    m_player->showLive(*m_livePiece, at);
    push();
}

bool TimelinePanel::pullKeys(const QPointF &p, Qt::KeyboardModifiers m, bool pulled) {
    if (m_grab == Grab::Plus) return true;
    if (m_grab != Grab::Key && m_grab != Grab::Dot && m_grab != Grab::Join) return false;
    if (!pulled && !m_livePiece) return true;
    if (!m_livePiece && refuse && refuse()) { m_grab = Grab::None; return true; }
    const std::int64_t by = flicks(p.x()) - m_from;
    core::Project q = m_project;
    if (m_grab == Grab::Join && placeJoint(m_join)) {
        const auto j = core::jointAt(m_project, m_join);
        if (!j) return true;
        q = core::withJoint(std::move(q), m_join, j->length ? j->length + 2 * by * m_joinEdge : 2 * std::abs(by));     // от ромбика — в любую сторону
        if (const auto n = core::jointAt(q, m_join)) m_tip.text = tx("join.tip").arg(QLocale(QLocale::Russian).toString(secs(n->length), 'f', 1)).toStdString();
        m_tip.x = p.x();
        m_tip.y = p.y();
        showPiece(std::move(q), {});
        return true;
    }
    if (m_grab == Grab::Join) {
        const auto c = m_project.get<core::Clip>(m_join);
        core::setJoin(q, m_join, core::JoinType(c->joinType), c->joinLength + 2 * by * m_joinEdge);    // стоит посередине стыка: край тянет за собой другой
        if (const auto n = q.get<core::Clip>(m_join)) m_tip.text = tx("join.tip").arg(QLocale(QLocale::Russian).toString(secs(n->joinLength), 'f', 2)).toStdString();
        m_tip.x = p.x();
        m_tip.y = p.y();
        showPiece(std::move(q), {});
        return true;
    }
    const auto start = [&] { std::int64_t t = 0; owner(m_project, m_key.clip, [&](const auto &c) { t = c.start; }); return t; }();
    // С Shift — либо время, либо значение: куда потянули сильнее
    const QPointF d = p - m_pressed;
    const bool strip = m_grab == Grab::Dot, one = strip && m & Qt::ShiftModifier, time = !one || std::abs(d.x()) >= std::abs(d.y()), value = strip && (!one || !time);
    std::int64_t to = start + m_key.at + (time ? by : 0);
    const auto n = time && reach() ? m_magnet.near_(to, reach()) : std::nullopt;
    if (n) to = *n;
    std::int64_t place = m_key.at;
    owner(m_project, m_key.clip, [&](const auto &c) { place = core::keyPlace(m_project, c, to - start); });
    m_caught = n && start + place == core::Grid(m_project).snap(*n) ? secs(*n) : -1;
    if (!strip) core::shiftKeys(q, m_key.clip, m_key.at, place);
    else {
        core::Row row;
        owner(m_project, m_key.clip, [&](const auto &c) { if (const core::Row *r = c.keys.find(m_curve.row)) row = *r; });
        if (row.keys.empty()) return true;
        core::Value v = row.keys[std::size_t(std::max(0, core::keyAt(row, m_key.at, core::Grid(m_project).time(1) / 2)))].value;
        if (value && m_lined && std::size_t(m_line) < v.n.size()) v.n[std::size_t(m_line)] -= d.y() / (core::kCurveHeight - 2 * kStripPad) * (m_range->second - m_range->first);
        core::placeKey(q, m_key.clip, m_curve.row, m_key.at, place, v);
    }
    m_keyNow = place;
    showPiece(std::move(q), start + place);
    return true;
}

bool TimelinePanel::dropKeys(Grab was) {
    if (was == Grab::Plus) {
        if (!m_seam.left || (refuse && refuse())) return true;
        core::Project q = m_project;
        const core::Id left = m_seam.left;
        if (core::setJoin(q, left, core::JoinType::Dissolve)) { edit(std::move(q), "step.join"); m_join = left; push(); }
        return true;
    }
    if (was != Grab::Key && was != Grab::Dot && was != Grab::Join) return false;
    auto q = std::exchange(m_livePiece, {});
    const KeySpot moved{m_key.clip, m_keyNow};
    m_range.reset();
    m_caught = -1;
    if (!q) {                                              // просто щёлкнули: курсор — на ключ
        if (was != Grab::Join) if (const auto x = core::pieceOf(m_project, m_key.clip)) m_player->go(x->start + m_key.at, true);
        return true;
    }
    m_still = true;
    restore();
    m_joins = joinsOf(m_project, *m_rows);
    m_quiet = true;
    if (was == Grab::Join) edit(std::move(*q), placeJoint(m_join) ? "step.place.length" : "step.join.length");
    else {
        QString title = tx("step.key.move");
        if (was == Grab::Dot) owner(m_project, m_key.clip, [&](const auto &c) { title = tx("step.key.named").arg(keyName(c, m_curve.row)); });
        if (onEdit) onEdit(std::move(*q), title, {});
        m_key = moved;
    }
    m_still = false;
    m_player->showLive(m_project, m_player->cursor());
    push();
    return true;
}

bool TimelinePanel::cancelKeys() {
    if (m_grab != Grab::Key && m_grab != Grab::Dot && m_grab != Grab::Join && m_grab != Grab::Plus) return false;
    m_grab = Grab::None;
    m_caught = -1;
    const bool pulled = bool(std::exchange(m_livePiece, {}));
    m_range.reset();
    restore();
    m_joins = joinsOf(m_project, *m_rows);
    if (pulled) m_player->showLive(m_project, m_player->cursor());
    push();
    return true;
}

// Правда — мышь над чем-то из этого, остальному указатель не нужен
bool TimelinePanel::hoverKeys(const QPointF &p) {
    const Seam was = m_seam;
    const bool hot = m_plusHot;
    m_seam = {};
    m_plusHot = false;
    bool mine = false;
    if (m_tool == Tool::Cursor && p.y() >= kRuler) {
        const int dot = curveAt(p);
        const JoinSpot j = dot == -2 ? joinAt(p) : JoinSpot{};
        if (dot >= -1) { m_view->setCursor(dot >= 0 ? Qt::SizeAllCursor : Qt::ArrowCursor); mine = true; }
        else if (keyAt(p).clip) { m_view->setCursor(Qt::PointingHandCursor); mine = true; }
        else if (j.left) {
            m_view->setCursor(j.edge ? Qt::SizeHorCursor : Qt::PointingHandCursor);
            for (const auto &z : m_joins) if (z.left == j.left) {
                if (z.place) {
                    // Сколько здесь от каждого места
                    const auto at = core::jointAt(m_project, z.left);
                    const auto a = at ? m_project.get<core::Clip>(at->left) : nullptr, b = at ? m_project.get<core::Clip>(at->right) : nullptr;
                    if (!a || !b) break;
                    const core::Track &on = *m_rows->rows[std::size_t(z.row)]->track;
                    const int part = qRound(100 * core::placeShare(*at, flicks(p.x())));
                    const QString tip = QStringLiteral("%1 %2 %, %3 %4 %").arg(placeWords(core::placeOf(*a, on).kind)).arg(100 - part).arg(placeWords(core::placeOf(*b, on).kind)).arg(part);
                    if (m_view->toolTip() != tip) m_view->setToolTip(tip);
                    break;
                }
                const auto c = m_project.get<core::Clip>(z.left);
                QString tip = joinName(core::JoinType(c->joinType));
                if (const double still = std::max(z.stillLeft, z.stillRight); still > 0) tip += u'\n' + tx("join.still").arg(QLocale(QLocale::Russian).toString(still, 'f', 2));
                if (m_view->toolTip() != tip) m_view->setToolTip(tip);
            }
            mine = true;
        } else {
            const int row = core::laneAt(m_lanes, int(p.y()) - kRuler + m_scroll);
            const Seam s = seamAt(p.x(), row, kNearJoin);
            if (s.left && !s.taken) {
                m_seam = s;
                const core::Lane &l = m_lanes[std::size_t(row)];
                m_plusHot = std::hypot(p.x() - shown().x(s.at), p.y() - (kRuler + l.y - m_scroll + l.h / 2.)) <= kPlus;
                if (m_plusHot) { m_view->setCursor(Qt::PointingHandCursor); if (m_view->toolTip() != tx("join.add")) m_view->setToolTip(tx("join.add")); mine = true; }
            }
        }
    }
    if (!(was.left == m_seam.left) || hot != m_plusHot) push();
    if (mine) { m_hover = {}; m_bright = false; }
    return mine;
}

// ---------------------------------------------------------------- меню

bool TimelinePanel::shut(const core::Id &piece) const {
    bool r = true;
    owner(m_project, piece, [&](const auto &c) { const auto t = m_project.get<core::Track>(c.track); r = !t || t->locked; });
    return r;
}

bool TimelinePanel::eraseKeys() {
    if (!m_key.clip && !m_join) return false;
    if (shut(m_key.clip ? m_key.clip : m_join)) return true;
    if (refuse && refuse()) return true;
    core::Project q = m_project;
    if (m_join && placeJoint(m_join)) edit(core::withJoint(std::move(q), m_join, 0), "step.place.length");       // у места перехода нет — смена резкая
    else if (m_join) { core::dropJoin(q, m_join); m_join = {}; edit(std::move(q), "step.join.drop"); }
    else if (const KeySpot k = std::exchange(m_key, {}); k.clip) { core::dropKeysAt(q, k.clip, k.at); edit(std::move(q), "step.key.drop"); }
    return true;
}

// Правая кнопка: ключ на клипе — у всех его настроек, в полоске — только у этой. Пусто — здесь ключа нет
QList<MenuItem> TimelinePanel::keyMenu(const QPointF &p) {
    KeySpot k;
    std::string only;
    if (const int dot = curveAt(p); dot >= 0) {
        only = m_curve.row;
        owner(m_project, m_curve.clip, [&](const auto &c) { k = {m_curve.clip, core::curveStrip(c, only).dots[std::size_t(dot)].at}; });
    } else k = keyAt(p);
    QList<MenuItem> l;
    if (!k.clip || shut(k.clip)) return l;
    m_key = k;
    m_join = {};
    push();
    core::EaseNow now;
    owner(m_project, k.clip, [&](const auto &c) { now = core::easeAt(m_project, c, k.at, only); });
    const auto put = [this, k, only](core::Ease e, const core::Curve &curve, bool every) {
        if (refuse && refuse()) return;
        core::Project q = m_project;
        core::setEase(q, k.clip, k.at, e, curve, every, only);
        edit(std::move(q), "step.ease");
        m_key = k;
        push();
    };
    MenuItem head;
    head.text = tx("ease.title");
    head.enabled = false;
    l << head;
    const char *const names[] = {"ease.linear", "ease.smooth", "ease.in", "ease.out", "ease.hold", "ease.custom"};
    for (int i = 0; i < 6; ++i) {
        const auto e = core::Ease(i);
        MenuItem m;
        m.text = tx(names[i]);
        m.checked = now.ease == e;
        m.picture = [e](QPainter &q, const QRectF &r, const QColor &color) { drawEase(q, r, e, color); };
        if (e != core::Ease::Custom) m.run = [put, e] { put(e, core::Curve{.25, .25, .75, .75}, false); };
        else m.run = [this, k, only, put, now] {
            if (refuse && refuse()) return;
            auto *w = new CurveWindow(window(), now.ease == core::Ease::Custom ? now.curve : core::Curve{.5, 0, .5, 1});
            m_curveWindow = w;
            const auto live = [this, k, only](const core::Curve &z) { core::Project q = m_project; core::setEase(q, k.clip, k.at, core::Ease::Custom, z, false, only); showPiece(std::move(q), m_player->cursor()); };
            w->onLive = live;
            w->onCancel = [this] { m_livePiece.reset(); restore(); m_player->showLive(m_project, m_player->cursor()); };
            w->onDone = [this, put](const core::Curve &z) { m_livePiece.reset(); restore(); put(core::Ease::Custom, z, false); };
            w->open();
        };
        l << m;
    }
    l << MenuItem::separator();
    MenuItem every, drop;
    every.text = tx("ease.every");
    every.enabled = now.ease.has_value();
    if (now.ease) every.run = [put, now] { put(*now.ease, now.curve, true); };
    drop.text = tx("step.key.drop");
    drop.right = QStringLiteral("Delete");
    drop.run = [this, k, only] {
        if (only.empty()) { m_key = k; eraseKeys(); return; }
        if (refuse && refuse()) return;
        core::Project q = m_project;
        core::dropKeysAt(q, k.clip, k.at, only);
        edit(std::move(q), "step.key.drop");
    };
    l << every;
    // Как это меняется: кривая под клипом, у неё тянут точки
    if (m_curve.clip == k.clip && !only.empty()) {
        MenuItem hide;
        hide.text = tx("curve.hide");
        hide.run = [this] { closeCurve(); };
        l << hide;
    } else if (const auto rows = movingRows(m_project, k.clip); !rows.empty()) {
        MenuItem curve;
        curve.text = tx("curve.show");
        curve.sub = [this, id = k.clip, rows] {
            QList<MenuItem> all;
            for (const auto &[row, name] : rows) {
                MenuItem m;
                m.text = name;
                m.checked = m_curve.clip == id && m_curve.row == row;
                m.run = [this, id, row = row] { openCurve(id, row); };       // второй раз — скрыть
                all << m;
            }
            return all;
        };
        l << curve;
    }
    l << drop;
    if (only.empty()) {
        MenuItem all;
        all.text = tx("step.keys.drop");
        all.run = [this, id = k.clip] {
            if (refuse && refuse()) return;
            core::Project q = m_project;
            core::dropAllKeys(q, id, m_player->playing() ? m_player->place() : m_cursor);
            edit(std::move(q), "step.keys.drop");
        };
        l << all;
    }
    return l;
}

// Окно перехода: стоит рядом, пока не закроют; выбранное сразу проигрывается
void TimelinePanel::joinMenu(const core::Id &left, const QPoint &) {
    const auto c = m_project.get<core::Clip>(left);
    const auto next = c ? core::nextTo(m_project, *c) : nullptr;
    if (!next || !core::joinLimit(m_project, *c, *next) || (refuse && refuse())) return;
    std::optional<QPoint> was;
    if (m_joinWindow) {
        if (m_joinOf == left) { m_joinWindow->raise(); m_joinWindow->activateWindow(); return; }
        was = m_joinWindow->pos();
        m_joinWindow->close();
    }
    const bool there = bool(core::joinSpan(m_project, *c));
    const std::int64_t most = core::joinLimit(m_project, *c, *next);
    auto *w = new JoinWindow(window(), there ? c->joinType : -1, c->joinSide, secs(there ? c->joinLength : std::min(most, core::kFlicks / 2)), secs(most));
    m_joinWindow = w;
    m_joinOf = left;
    const auto change = [this, left](const char *title, const QString &merge, const std::function<void(core::Project &, const core::Clip &)> &f) {
        const auto now = m_project.get<core::Clip>(left);
        if (!now || (refuse && refuse())) return refreshJoin();
        core::Project q = m_project;
        f(q, *now);
        edit(std::move(q), title, merge);
        m_join = m_project.get<core::Clip>(left) && m_project.get<core::Clip>(left)->joinTo ? left : core::Id{};       // остаётся выбранным: Delete уберёт его
        push();
    };
    const auto flicks_ = [](double v) { return std::int64_t(std::llround(v * double(core::kFlicks))); };
    w->onPick = [this, change, left, flicks_](core::JoinType t, std::optional<core::JoinSide> side, double seconds) {
        change("step.join", {}, [&](core::Project &q, const core::Clip &) { core::setJoin(q, left, t, flicks_(seconds), side); });
        playJoin();
    };
    w->onLength = [this, change, left, flicks_](double v, bool last) {
        if (!last) return;                                     // число уже видно; переход — когда ползунок отпустят
        change("step.join.length", {}, [&](core::Project &q, const core::Clip &k) { if (k.joinTo) core::setJoin(q, left, core::JoinType(k.joinType), flicks_(v)); });
    };
    w->onDrop = [this, left] { m_join = left; m_key = {}; eraseKeys(); };
    w->onPlay = [this] { if (m_player->playing()) m_player->stop(); else playJoin(); };
    connect(m_player, &Player::stateChanged, w, [this, w] { w->setPlaying(m_player->playing()); });
    // Поверх правой панели: видео остаётся на виду
    if (was) { w->show(); w->move(*was); } else w->openAt({qMax(8, window()->width() - w->body().width() - 8), 48}, false, false);
    if (there) playJoin();
}

void TimelinePanel::playJoin() {
    const auto c = m_project.get<core::Clip>(m_joinOf);
    const core::JoinSpan s = c ? core::joinSpan(m_project, *c) : core::JoinSpan{};
    if (!s) return;
    const core::Grid g(m_project);
    const std::int64_t a = g.time(s.from), b = g.time(s.from + s.count), around = core::kFlicks * 6 / 10;
    m_player->playPart(a - around, b + around, s.right->start);
}

void TimelinePanel::refreshJoin() {
    if (!m_joinWindow) return;
    const auto c = m_project.get<core::Clip>(m_joinOf);
    const auto next = c ? core::nextTo(m_project, *c) : nullptr;
    const std::int64_t most = next ? core::joinLimit(m_project, *c, *next) : 0;
    if (!most) { m_joinWindow->close(); return; }              // видео больше не встык
    const bool there = bool(core::joinSpan(m_project, *c));
    m_joinWindow->show(there ? c->joinType : -1, c->joinSide, secs(there ? c->joinLength : std::min(most, core::kFlicks / 2)), secs(most));
}

// «Переход…» в меню видео: у ближнего стыка этого клипа
MenuItem TimelinePanel::joinItem(const core::Id &clip, std::int64_t at) {
    MenuItem m;
    m.text = tx("clip.join") + QStringLiteral("…");
    const auto c = m_project.get<core::Clip>(clip);
    core::Id left;
    if (c) {
        const auto right = core::nextTo(m_project, *c);
        std::shared_ptr<const core::Clip> before;
        m_project.each<core::Clip>([&](const core::Clip &o) { if (o.track == c->track && o.start + o.length == c->start && !(o.id == c->id)) before = m_project.get<core::Clip>(o.id); });
        const bool a = before && core::joinLimit(m_project, *before, *c), b = right && core::joinLimit(m_project, *c, *right);
        if (a && (!b || at - c->start < c->start + c->length - at)) left = before->id;
        else if (b) left = c->id;
    }
    m.enabled = bool(left);
    if (!left) { m.hint = tx("join.none"); return m; }
    m.run = [this, left] {
        const auto l = m_project.get<core::Clip>(left);
        if (!l) return;
        const QPoint at = m_view->mapToGlobal(QPoint(qRound(shown().x(secs(l->start + l->length))), kRuler));
        QTimer::singleShot(0, this, [this, left, at] { joinMenu(left, at); });       // меню сначала закроется
    };
    return m;
}
