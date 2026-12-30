#include "montage.h"
#include "lead.h"
#include "frameindex.h"
#include "compound.h"
#include "join.h"
#include "level.h"
#include "splitting.h"
#include <algorithm>
#include <cmath>

namespace core {
namespace {
constexpr std::int64_t kSample = kFlicks / 48000;

bool open(const Project &p, const Id &track) { const auto t = p.get<Track>(track); return t && !t->locked; }
bool isSound(const Project &p, const Id &track) { const auto t = p.get<Track>(track); return t && t->type == int(TrackType::Audio); }
bool isVideo(const Project &p, const Id &track) { const auto t = p.get<Track>(track); return t && t->type == int(TrackType::Video); }
std::vector<Piece> pieces(const Project &p) {
    std::vector<Piece> r;
    for (const Id &id : everything(p)) r.push_back(*pieceOf(p, id));       // запертое не трогаем никогда
    return r;
}
template <class F> void change(Project &p, const Id &id, F f) {
    if (const auto c = p.get<Clip>(id)) { Clip n = *c; f(n); p.put(n); }
    else if (const auto q = p.get<Cue>(id)) { Cue n = *q; f(n); p.put(n); }
    else if (const auto m = p.get<Mask>(id)) { Mask n = *m; f(n); p.put(n); }
    else if (const auto d = p.get<Drawing>(id)) { Drawing n = *d; f(n); p.put(n); }
}
void drop(Project &p, const Id &id) { p.erase<Clip>(id); p.erase<Cue>(id); p.erase<Mask>(id); p.erase<Drawing>(id); }
void shift(Project &p, const Id &id, std::int64_t by) {
    if (!by) return;
    change(p, id, [&](auto &x) { x.start += by; if constexpr (requires { x.end; }) x.end += by; });
}
Id twin(Project &p, const Id &id) {                // ещё один такой же, со своим номером
    const Id fresh = Id::make();
    if (const auto c = p.get<Clip>(id)) { Clip n = *c; n.id = fresh; p.put(n); }
    else if (const auto q = p.get<Cue>(id)) { Cue n = *q; n.id = fresh; p.put(n); }
    else if (const auto m = p.get<Mask>(id)) { Mask n = *m; n.id = fresh; p.put(n); }
    else if (const auto d = p.get<Drawing>(id)) { Drawing n = *d; n.id = fresh; p.put(n); }
    return fresh;
}

std::int64_t snapped(const Grid &g, std::int64_t t, bool exact) { return exact ? t : g.snap(t); }

// Правые половины сцеплены между собой, а не с левыми
class Links {
public:
    void add(const Project &p, const Id &right) { if (const auto c = p.get<Clip>(right); c && c->link) m_right[c->link].push_back(right); }
    void settle(Project &p) const {
        for (const auto &[link, ids] : m_right) {
            const Id fresh = ids.size() > 1 ? Id::make() : Id{};
            for (const Id &id : ids) change(p, id, [&](auto &x) { if constexpr (requires { x.link; }) x.link = fresh; });
        }
    }
private:
    std::map<Id, std::vector<Id>> m_right;
};

// Разрезанные маски: когда всё встало на места, каждый едет за той половиной, где больше его времени
class Leads {
public:
    void add(const Project &p, const Id &left, const Id &right) { if (p.get<Mask>(left)) m_all.push_back({left, right}); }
    void settle(Project &p) const { for (const auto &[a, b] : m_all) shareRiders(p, a, b); }

private:
    std::vector<std::pair<Id, Id>> m_all;
};

// Разрезать один кусок; место строго внутри. Номер правой половины
Id halve(Project &p, const Piece &x, std::int64_t at, Leads &leads) {
    // Переход, внутри которого режут, пропадает; переход к соседу справа уходит правой половине
    if (const auto c = p.get<Clip>(x.id)) {
        const Grid g(p);
        const auto inside = [&](const JoinSpan &s) { return s && g.time(s.from) < at && at < g.time(s.from + s.count); };
        if (inside(joinSpan(p, *c))) dropJoin(p, x.id);
        Id before;
        p.each<Clip>([&](const Clip &o) { if (o.joinTo == x.id && inside(joinSpan(p, o))) before = o.id; });
        if (before) dropJoin(p, before);
    }
    const Id right = twin(p, x.id);
    leads.add(p, x.id, right);
    shiftEdge(p, x.id, false, at - x.end);
    shiftEdge(p, right, true, at - x.start);
    shareHints(p, x.id, right);
    if (p.get<Clip>(x.id)) {
        Clip l = *p.get<Clip>(x.id), r = *p.get<Clip>(right);
        l.joinTo = {};
        l.joinLength = 0;
        newFades(l, false, true);
        newFades(r, true, false);
        p.put(l);
        p.put(r);
    }
    return right;
}
void trimRight(Project &p, const Piece &x, std::int64_t to) { shiftEdge(p, x.id, false, to - x.end); change(p, x.id, [](auto &c) { if constexpr (requires { c.fadeOut; }) newFades(c, false, true); }); }
void trimLeft(Project &p, const Id &id, std::int64_t by) { shiftEdge(p, id, true, by); change(p, id, [](auto &c) { if constexpr (requires { c.fadeIn; }) newFades(c, true, false); }); }

// Вырезать кусок времени из одного клипа: его правая часть подъезжает вплотную
void cutOut(Project &p, const Piece &x, std::int64_t from, std::int64_t to, Links &links, Leads &leads) {
    const std::int64_t len = to - from;
    if (x.start >= from && x.end <= to) return drop(p, x.id);
    if (x.start < from && x.end > to) {
        const Id right = halve(p, x, from, leads);
        trimLeft(p, right, len);
        shift(p, right, -len);
        links.add(p, right);
    } else if (x.start < from) trimRight(p, x, from);
    else { trimLeft(p, x.id, to - x.start); shift(p, x.id, -len); }
}

void markers(Project &p, const std::function<std::int64_t(std::int64_t)> &to) {     // меньше нуля — маркера больше нет
    std::vector<Marker> all;
    p.each<Marker>([&](const Marker &m) { all.push_back(m); });
    for (Marker &m : all) {
        const std::int64_t t = to(m.time);
        if (t == m.time) continue;
        if (t < 0) { p.erase<Marker>(m.id); continue; }
        m.time = t;
        p.put(m);
    }
}

// Отрезок для рендера едет вместе с роликом; схлопнулся — его больше нет
void range(Project &p, const std::function<std::int64_t(std::int64_t)> &to) {
    ProjectSettings s = *p.settings();
    if (s.rangeIn < 0 && s.rangeOut < 0) return;
    if (s.rangeIn >= 0) s.rangeIn = to(s.rangeIn);
    if (s.rangeOut >= 0) s.rangeOut = to(s.rangeOut);
    if (s.rangeOut >= 0 && s.rangeOut <= std::max<std::int64_t>(0, s.rangeIn)) s.rangeIn = s.rangeOut = -1;
    p.put(s);
}

// Один клип группы или пары остался без остальных — метки снимаются
void loners(Project &p, bool links) {
    std::map<Id, std::vector<Id>> groups;
    const auto add = [&](const auto &x) { if (x.group) groups[x.group].push_back(x.id); if constexpr (requires { x.link; }) if (links && x.link) groups[x.link].push_back(x.id); };
    p.each<Clip>(add);
    p.each<Cue>(add);
    p.each<Mask>(add);
    p.each<Drawing>(add);
    for (const auto &[id, ids] : groups) {
        if (ids.size() != 1 || !open(p, pieceOf(p, ids[0])->track)) continue;
        change(p, ids[0], [&](auto &x) { if (x.group == id) x.group = {}; if constexpr (requires { x.link; }) if (x.link == id) x.link = {}; });
    }
}
}  // namespace

// ---------------------------------------------------------------- разрез

namespace {
Cut cutOne(Project &p, const Id &id, std::int64_t at, std::vector<Id> *right, Leads &leads) {
    const auto x = pieceOf(p, id);
    if (!x || !open(p, x->track)) return Cut::Nothing;
    std::vector<Piece> all{*x};
    if (x->link) p.each<Clip>([&](const Clip &c) { if (c.link == x->link && !(c.id == id) && open(p, c.track)) all.push_back(*pieceOf(p, c.id)); });
    const Grid g(p);
    const bool exact = all.size() == 1 && !x->group && isSound(p, x->track);
    at = exact ? scaled(at, 1, kSample) * kSample : g.snap(at);
    if (at <= x->start - g.time(1) || at >= x->end + g.time(1)) return Cut::Nothing;
    const std::int64_t least = exact ? kSample : std::max<std::int64_t>(1, g.time(g.frame(at) + 1) - at - 1);
    if (at - x->start < least || x->end - at < least) return Cut::Close;
    Links links;
    for (const Piece &y : all) {
        if (at - y.start < least || y.end - at < least) {      // у пары здесь уже край: она целиком остаётся слева или справа
            if (y.start >= at - least) links.add(p, y.id);
            continue;
        }
        const Id r = halve(p, y, at, leads);
        links.add(p, r);
        if (right) right->push_back(r);
    }
    links.settle(p);
    loners(p, true);
    return Cut::Done;
}
}  // namespace
bool timePiece(Project &p, const Id &id, std::int64_t start, std::int64_t end, bool carry, const Names &names) {
    const auto x = pieceOf(p, id);
    if (const auto t = x ? p.get<Track>(x->track) : nullptr; !t || t->locked) return false;
    const Grid g(p);
    start = g.snap(std::max<std::int64_t>(0, start));
    end = std::max(g.snap(end), g.time(g.nearest(start) + 1));
    if (start == x->start && end == x->end) return false;
    Project q = p;
    if (carry) { shift(q, id, start - x->start); if (end - start != x->end - x->start) shiftEdge(q, id, false, end - (start + x->end - x->start)); }
    else {
        // Сначала край, что отодвигается: кусок не схлопывается по дороге
        if (start < x->start) { shiftEdge(q, id, true, start - x->start); shiftEdge(q, id, false, end - x->end); }
        else { shiftEdge(q, id, false, end - x->end); shiftEdge(q, id, true, start - x->start); }
    }
    const auto now = pieceOf(q, id);
    std::set<Id> busy;
    for (const Kind k : {Kind::Clip, Kind::Cue, Kind::Mask, Kind::Drawing}) q.table(k).each([&](const ObjectPtr &o) { if (const auto y = pieceOf(q, o->id); y && !(y->id == id) && y->start < now->end && y->end > now->start) busy.insert(y->track); });
    if (busy.contains(now->track)) {
        const int type = q.get<Track>(now->track)->type;
        const double order = q.get<Track>(now->track)->order;
        std::shared_ptr<const Track> to;                       // ближайшая свободная: слои почти не меняются местами
        q.each<Track>([&](const Track &t) { if (t.type == type && !t.locked && t.visible && !busy.contains(t.id) && (!to || std::abs(t.order - order) < std::abs(to->order - order))) to = q.get<Track>(t.id); });
        const Id track = to ? to->id : addTrack(q, TrackType(type), names.of(TrackType(type)));
        change(q, id, [&](auto &c) { c.track = track; });
    }
    settleJoins(q);
    p = std::move(q);
    return true;
}
bool wholeFilm(Project &p, const Id &id, const Names &names) { return timePiece(p, id, 0, projectEnd(p), false, names); }

Cut cutPiece(Project &p, const Id &id, std::int64_t at, std::vector<Id> *right) {
    Leads leads;
    const Cut r = cutOne(p, id, at, right, leads);
    leads.settle(p);
    return r;
}

Cut cutAt(Project &p, const Picked &picked, std::int64_t at) {
    std::vector<Id> todo;
    if (picked.empty()) {
        std::shared_ptr<const Clip> top;
        double order = 0;
        p.each<Clip>([&](const Clip &c) {
            const auto t = p.get<Track>(c.track);
            if (!t || t->type != int(TrackType::Video) || !t->visible || t->locked || c.start > at || c.start + c.length <= at || (top && t->order >= order)) return;
            top = p.get<Clip>(c.id);
            order = t->order;
        });
        if (top) todo.push_back(top->id);
    } else
        for (const Id &id : prune(p, picked)) if (const auto x = pieceOf(p, id); x->start <= at && at < x->end) todo.push_back(id);
    Cut r = Cut::Nothing;
    Leads leads;
    std::set<Id> links;                            // видео и его звук выделены оба — режутся один раз
    for (const Id &id : todo) {
        const auto x = pieceOf(p, id);
        if (x->link && !links.insert(x->link).second) continue;
        const Cut c = cutOne(p, id, at, nullptr, leads);
        if (r != Cut::Done && c != Cut::Nothing) r = c;
    }
    leads.settle(p);
    return r;
}

// ---------------------------------------------------------------- удаление

void removeTime(Project &p, std::int64_t from, std::int64_t to) {
    if (from >= to) return;
    Links links;
    Leads leads;
    for (const Piece &x : pieces(p)) {
        if (x.end <= from) continue;
        if (x.start >= to) shift(p, x.id, from - to);
        else cutOut(p, x, from, to, links, leads);
    }
    links.settle(p);
    leads.settle(p);
    markers(p, [&](std::int64_t t) { return t < from ? t : t < to ? -1 : t - (to - from); });
    range(p, [&](std::int64_t t) { return t < from ? t : std::max(from, t - (to - from)); });
}

Erased erase(const Project &was, const Picked &picked, const EraseRules &rules) {
    Erased r{was, 0, {}};
    Project &p = r.project;
    const Picked all = together(p, picked);
    std::vector<std::pair<std::int64_t, std::int64_t>> cut;
    for (const Id &id : all) { const auto x = pieceOf(p, id); if (x->kind == Kind::Clip && isVideo(p, x->track)) cut.push_back({x->start, x->end}); }
    std::sort(cut.begin(), cut.end());
    for (const Id &id : all) drop(p, id);
    std::vector<std::pair<std::int64_t, std::int64_t>> closed;
    // Вместе с дыркой не уходит ничего чужого: лежит там субтитр, маска, картинка или музыка — место остаётся пустым
    const auto clear = [&](std::int64_t a, std::int64_t b) {
        bool r = true;
        for (const Kind k : {Kind::Clip, Kind::Cue, Kind::Mask, Kind::Drawing}) p.table(k).each([&](const ObjectPtr &o) { if (const auto x = pieceOf(p, o->id); x->start < b && x->end > a) r = false; });
        return r;
    };
    const auto close = [&](std::int64_t a, std::int64_t b) { if (!clear(a, b)) return; removeTime(p, a, b); r.shifted += b - a; closed.push_back({a, b}); };
    const auto videos = [&](auto f) { p.each<Clip>([&](const Clip &c) { if (isVideo(p, c.track)) f(c); }); };
    if (rules.closeGaps) {
        // Пересекающиеся куски — одно место; справа налево: сдвиг не трогает ещё не закрытое левее
        std::vector<std::pair<std::int64_t, std::int64_t>> gaps;
        for (const auto &c : cut) if (!gaps.empty() && c.first <= gaps.back().second) gaps.back().second = std::max(gaps.back().second, c.second); else gaps.push_back(c);
        for (auto i = gaps.rbegin(); i != gaps.rend(); ++i) {
            // Там, где ещё есть другое видео, время остаётся: вырез убрал бы и его
            std::vector<std::pair<std::int64_t, std::int64_t>> busy, free;
            videos([&](const Clip &c) { if (c.start < i->second && c.start + c.length > i->first) busy.push_back({c.start, c.start + c.length}); });
            std::sort(busy.begin(), busy.end());
            std::int64_t at = i->first;
            for (const auto &b : busy) { if (b.first > at) free.push_back({at, b.first}); at = std::max(at, b.second); }
            if (at < i->second) free.push_back({at, i->second});
            // Закрывается только целый удалённый кусок: иначе остаток разошёлся бы с субтитрами
            for (auto f = free.rbegin(); f != free.rend(); ++f)
                if (std::any_of(cut.begin(), cut.end(), [&](const auto &c) { return c.first >= f->first && c.second <= f->second; })) {
                    std::int64_t a = INT64_MAX, b = 0;
                    for (const auto &c : cut) if (c.first >= f->first && c.second <= f->second) { a = std::min(a, c.first); b = std::max(b, c.second); }
                    close(a, b);
                }
        }
    }
    if (rules.toStart && !cut.empty()) {
        std::int64_t first = INT64_MAX;
        videos([&](const Clip &c) { first = std::min(first, c.start); });
        if (first != INT64_MAX && first > 0 && cut[0].first < first) close(0, first);
    }
    settleJoins(p);
    loners(p, true);
    tidy(p, was);
    r.moved = [closed](std::int64_t t) { for (const auto &[a, b] : closed) t = t >= b ? t - (b - a) : std::min(t, std::max(a, std::int64_t(0))); return t; };
    return r;
}

// ---------------------------------------------------------------- подрезка со сдвигом

Ripple::Ripple(const Project &p, const Rows &rows, const Id &grabbed, bool left, std::int64_t cursor) : m_base(p), m_rows(rows), m_left(left) {
    Picked s;
    if (const auto x = pieceOf(p, grabbed); x && open(p, x->track)) {
        s.insert(grabbed);
        if (x->link) p.each<Clip>([&](const Clip &c) { if (c.link == x->link && open(p, c.track)) s.insert(c.id); });
    }
    m_now = {p, rows, {}, -1, s, {}};
    if (s.empty()) return;
    m_pieces.push_back(*pieceOf(p, grabbed));
    for (const Id &id : s) if (!(id == grabbed)) m_pieces.push_back(*pieceOf(p, id));
    m_edge = left ? m_pieces[0].start : m_pieces[0].end;
    m_low = INT64_MIN / 4;
    m_high = INT64_MAX / 4;
    std::int64_t room = INT64_MAX / 4;             // на сколько всё правее может уехать влево
    for (const auto &r : rows.rows) {
        if (r->track->locked) continue;
        std::int64_t before = 0;
        for (const Bar &b : r->bars) {
            if (s.contains(b.id)) { before = INT64_MIN / 4; continue; }        // за подрезанным клипом место появляется само
            if (b.start >= m_edge) { room = std::min(room, b.start - before); break; }
            if (b.end > m_edge) { room = std::min(room, left ? b.end - m_edge : m_edge - b.start); break; }
            before = b.end;
        }
    }
    for (const Piece &x : m_pieces) {
        const std::int64_t spare = std::max<std::int64_t>(0, x.end - x.start - kShortest);
        std::int64_t back = INT64_MAX / 4, on = INT64_MAX / 4;
        if (const auto c = p.get<Clip>(x.id)) {
            const auto m = p.get<Media>(c->media);
            if (m && m->type != int(MediaType::Image) && m->duration > 0) {
                back = scaled(std::max<std::int64_t>(0, c->in), c->speedDen, c->speedNum);
                on = scaled(std::max<std::int64_t>(0, m->duration - pieceEnd(*c)), c->speedDen, c->speedNum);
                if (c->reversed) std::swap(back, on);
            }
        }
        // Сосед пары, который не сдвинется, мешает и здесь
        for (const auto &r : rows.rows) if (r->track->id == x.track) for (const Bar &b : r->bars) if (!s.contains(b.id) && b.start >= x.end && b.start < m_edge) on = std::min(on, b.start - x.end);
        if (left) { m_low = std::max(m_low, -back); m_high = std::min({m_high, spare, room}); }
        else { m_low = std::max({m_low, -spare, -room}); m_high = std::min(m_high, on); }
    }
    Picked still = s;                              // цепляться за то, что само поедет, нельзя
    for (const Piece &x : pieces(p)) if (x.start >= m_edge) still.insert(x.id);
    m_magnet = Magnet(p, still, cursor);
}

const Arranged &Ripple::to(std::int64_t by, std::int64_t reach) {
    if (m_pieces.empty()) return m_now;
    const Grid g(m_base);
    std::optional<std::int64_t> caught = reach > 0 ? m_magnet.near_(m_edge + by, reach) : std::nullopt;
    if (caught) by = *caught - m_edge;
    // Всё сдвигается на целые кадры, даже за одиночным звуком
    std::int64_t n = g.nearest(std::abs(by)) * (by < 0 ? -1 : 1);
    const auto time = [&](std::int64_t k) { return k < 0 ? -g.time(-k) : g.time(k); };
    while (n < 0 && time(n) < m_low) n = std::max(n + 1, -g.frame(-m_low));
    while (n > 0 && time(n) > m_high) n = std::min(n - 1, g.frame(m_high));
    m_by = time(n);
    if (caught && std::abs(m_edge + m_by - *caught) > g.time(1)) caught.reset();
    Project p = m_base;
    const std::int64_t s = m_left ? -m_by : m_by, len = std::abs(s);
    Picked own;
    for (const Piece &x : m_pieces) own.insert(x.id);
    if (m_by) {
        Links links;
        Leads leads;
        for (const Piece &x : pieces(m_base)) {
            if (own.contains(x.id)) continue;
            if (x.start >= m_edge) shift(p, x.id, s);
            else if (x.end > m_edge) {
                if (s > 0) { const Id r = halve(p, x, m_edge, leads); shift(p, r, s); links.add(p, r); }
                else if (m_left) cutOut(p, x, m_edge, m_edge + len, links, leads);
                else cutOut(p, x, m_edge - len, m_edge, links, leads);
            }
        }
        links.settle(p);
        leads.settle(p);
        for (const Piece &x : m_pieces) { shiftEdge(p, x.id, m_left, m_by); if (m_left) shift(p, x.id, -m_by); }
        markers(p, [&](std::int64_t t) { return moved(t); });
        range(p, [&](std::int64_t t) { return moved(t); });
        settleJoins(p);
        loners(p, true);
    }
    m_now.project = std::move(p);
    m_now.rows = rowsOf(m_now.project);
    m_now.caught = caught;
    m_now.edge = m_left ? m_edge : std::max<std::int64_t>(0, g.time(g.nearest(m_edge + m_by) - 1));
    return m_now;
}

std::int64_t Ripple::moved(std::int64_t t) const {
    const std::int64_t s = m_left ? -m_by : m_by;
    if (t < m_edge) return !m_left && s < 0 ? std::min(t, m_edge + s) : t;
    return m_left && s < 0 ? std::max(m_edge, t + s) : t + s;
}

Project Ripple::drop() const { Project p = m_now.project; tidy(p, m_base); return p; }

// ---------------------------------------------------------------- буфер обмена

bool Clipboard::empty() const { return !part.table(Kind::Clip).size() && !part.table(Kind::Cue).size() && !part.table(Kind::Mask).size() && !part.table(Kind::Drawing).size(); }

Clipboard copyOut(const Project &p, const Picked &picked) {
    Clipboard c;
    c.start = INT64_MAX;
    c.part.put(*p.settings());
    for (const Id &id : together(p, picked)) {
        const auto x = pieceOf(p, id);
        c.start = std::min(c.start, x->start);
        c.part.putObject(p.table(x->kind).find(id));
        if (const auto t = p.get<Track>(x->track)) c.part.put(*t);
        if (const auto q = p.get<Cue>(id)) if (const auto who = p.get<Person>(q->speaker)) c.part.put(*who);
        if (const auto k = p.get<Clip>(id)) {
            if (const auto m = p.get<Media>(k->media)) {
                c.part.put(*m);
                if (m->source) if (const auto from = p.get<Media>(m->source)) c.part.put(*from);      // фон можно вернуть и у копии
            }
            for (const Effect &e : k->effects) if (!e.file.empty()) if (const auto m = p.get<Media>(Id::parse(e.file))) c.part.put(*m);
        }
    }
    // Составной едет вместе с тем, что внутри, на любой глубине: его могут вставить в другой проект
    if (p.whole) {
        std::vector<Id> todo;
        c.part.each<Media>([&](const Media &m) { if (isCompound(m)) todo.push_back(m.id); });
        for (std::size_t i = 0; i < todo.size(); ++i)
            if (const auto in = contentOf(p, todo[i])) in->each<Cue>([&](const Cue &q) { if (const auto who = p.get<Person>(q.speaker)) c.part.put(*who); }), in->each<Clip>([&](const Clip &k) {
                const auto add = [&](const Id &id) { if (const auto m = p.whole->project.get<Media>(id); m && !c.part.get<Media>(id)) { c.part.put(*m); if (isCompound(*m)) todo.push_back(id); } };
                add(k.media);
                for (const Effect &e : k.effects) if (!e.file.empty()) add(Id::parse(e.file));
            });
        if (!todo.empty()) c.part.whole = p.whole;
    }
    if (c.empty()) c.start = 0;
    loners(c.part, true);
    // Переход едет, только если скопированы оба клипа
    std::vector<Id> lone;
    c.part.each<Clip>([&](const Clip &k) { if (k.joinTo && !c.part.get<Clip>(k.joinTo)) lone.push_back(k.id); });
    for (const Id &id : lone) dropJoin(c.part, id);
    return c;
}

Pasted pasteIn(const Project &was, const Clipboard &c, std::int64_t at, const Names &names, bool above) {
    Pasted r{was, {}};
    if (c.empty()) return r;
    Project &p = r.project;
    const Grid g(p);
    std::vector<Piece> all;
    for (const Kind k : {Kind::Clip, Kind::Cue, Kind::Mask, Kind::Drawing}) c.part.table(k).each([&](const ObjectPtr &o) { all.push_back(*pieceOf(c.part, o->id)); });
    // Составной нельзя положить внутрь него самого
    if (was.at) std::erase_if(all, [&](const Piece &x) { const auto k = c.part.get<Clip>(x.id); return k && isCompound(c.part, *k) && holds(was.get<Media>(k->media) ? was : c.part, k->media, was.at); });
    if (all.empty()) return r;
    std::sort(all.begin(), all.end(), [](const Piece &a, const Piece &b) { return a.start != b.start ? a.start < b.start : a.id < b.id; });
    // Одиночный звук встаёт точно на курсор, остальное — по кадрам
    const bool exact = all.size() == 1 && c.part.get<Track>(all[0].track) && c.part.get<Track>(all[0].track)->type == int(TrackType::Audio);
    const std::int64_t by = (exact ? at : g.snap(at)) - c.start;
    std::map<Id, Id> media, ids, marks, tracks;
    const auto fileOf = [&](const Id &id, const auto &self) -> Id {
        if (!id) return id;
        if (const auto i = media.find(id); i != media.end()) return i->second;
        const auto m = c.part.get<Media>(id);
        if (!m) return id;
        Id there;
        if (const auto same_ = p.get<Media>(id); same_ && same_->path == m->path && same_->type == m->type) there = id;
        else if (!m->path.empty()) p.each<Media>([&](const Media &x) { if (x.path == m->path && x.type == m->type) there = x.id; });
        if (!there) { Media n = *m; if (p.get<Media>(id)) n.id = Id::make(); if (n.source) n.source = self(n.source, self); p.put(n); there = n.id; }
        return media[id] = there;
    };
    const auto mark = [&](const Id &id) { if (!id) return Id{}; auto &m = marks[id]; if (!m) m = Id::make(); return m; };
    for (const Piece &x : all) ids[x.id] = Id::make();
    c.part.each<Person>([&](const Person &x) { if (!p.get<Person>(x.id)) p.put(x); });      // тот же персонаж узнаётся по номеру
    Rows rows = rowsOf(p);
    // Клипы одной дорожки и дальше на одной: сначала своя, потом выше, потом ниже, потом новая
    std::map<Id, std::vector<Piece>> byTrack;
    for (const Piece &x : all) byTrack[x.track].push_back(x);
    std::vector<std::pair<double, Id>> order;
    for (const auto &[id, list] : byTrack) { const auto t = c.part.get<Track>(id); order.push_back({t ? t->order : 0, id}); }
    std::sort(order.begin(), order.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    std::set<Id> used;
    for (const auto &[ord, from] : order) {
        const auto was_ = c.part.get<Track>(from);
        const int type = was_ ? was_->type : int(TrackType::Video);
        const auto fits = [&](const TrackRow &row) {
            if (row.track->type != type || row.track->locked || used.contains(row.track->id)) return false;
            if (!row.track->visible && type != int(TrackType::Audio) && !(row.track->id == from)) return false;       // на скрытой копию не увидеть
            for (const Piece &x : byTrack[from]) { const std::size_t i = row.from(std::max<std::int64_t>(0, snapped(g, x.start + by, exact))); if (i < row.bars.size() && row.bars[i].start < x.end + by + (exact ? 0 : g.time(1) / 2)) return false; }
            return true;
        };
        Id to;
        int own = int(rows.rows.size());
        for (int i = 0; i < int(rows.rows.size()); ++i) if (rows.rows[std::size_t(i)]->track->id == from) own = i;
        if (own < int(rows.rows.size()) && fits(*rows.rows[std::size_t(own)])) to = from;
        for (int i = std::min(own, int(rows.rows.size())) - 1; i >= 0 && !to; --i) if (fits(*rows.rows[std::size_t(i)])) to = rows.rows[std::size_t(i)]->track->id;
        if (!above || type == int(TrackType::Audio)) for (int i = own + 1; i < int(rows.rows.size()) && !to; ++i) if (fits(*rows.rows[std::size_t(i)])) to = rows.rows[std::size_t(i)]->track->id;
        if (!to) {
            bool first = true;
            p.each<Track>([&](const Track &t) { if (t.type == type) first = false; });
            to = addTrack(p, TrackType(type), names.of(TrackType(type)), first);
        }
        used.insert(to);
        tracks[from] = to;
    }
    std::map<Id, std::int64_t> last;               // при другой частоте кадров соседи не должны наехать друг на друга
    for (const Piece &x : all) {
        const Id track = tracks[x.track], fresh = ids[x.id];
        std::int64_t a = std::max<std::int64_t>(0, snapped(g, x.start + by, exact)), b = exact ? a + x.end - x.start : g.snap(x.end + by);
        if (const auto l = last.find(track); l != last.end()) a = std::max(a, l->second);
        if (b <= a) b = a + (exact ? x.end - x.start : g.time(g.nearest(a) + 1) - a);
        last[track] = b;
        const auto common = [&](auto n) { n.id = fresh; n.track = track; n.inside = was.at; n.start = a; n.group = mark(n.group); rebind(n.bind, ids); return n; };
        if (x.kind == Kind::Clip) {
            Clip n = common(*c.part.get<Clip>(x.id));
            n.length = b - a;
            n.media = fileOf(n.media, fileOf);
            n.link = mark(n.link);
            n.joinTo = n.joinTo ? ids[n.joinTo] : Id{};
            for (Effect &e : n.effects) if (!e.file.empty()) e.file = fileOf(Id::parse(e.file), fileOf).text();
            p.put(n);
        } else if (x.kind == Kind::Cue) { Cue n = common(*c.part.get<Cue>(x.id)); n.end = b; p.put(n); }
        else if (x.kind == Kind::Drawing) { Drawing n = common(*c.part.get<Drawing>(x.id)); n.end = b; p.put(n); }
        else { Mask n = common(*c.part.get<Mask>(x.id)); n.end = b; p.put(n); }
        r.pieces.insert(fresh);
    }
    if (c.part.whole) {                            // содержимое составных, которых здесь ещё нет
        Project w = wholeOf(p);
        bool any = false;
        std::vector<Id> todo;
        for (const auto &[from, to] : media) if (from == to && !was.get<Media>(from) && isCompound(*c.part.get<Media>(from))) todo.push_back(from);
        for (std::size_t n = 0; n < todo.size(); ++n) {
            any = true;
            const Project &there = c.part.whole->project;
            for (const Kind k : {Kind::Track, Kind::Clip, Kind::Cue, Kind::Mask, Kind::Drawing})
                there.table(k).each([&](const ObjectPtr &o) {
                    const Id in = k == Kind::Track ? static_cast<const Track &>(*o).inside : k == Kind::Clip ? static_cast<const Clip &>(*o).inside : k == Kind::Cue ? static_cast<const Cue &>(*o).inside : static_cast<const Block &>(*o).inside;
                    if (!(in == todo[n])) return;
                    w.putObject(o);
                    if (k != Kind::Clip) return;
                    const auto add = [&](const Id &id) { if (w.get<Media>(id)) return; if (const auto m = c.part.get<Media>(id)) { w.put(*m); if (isCompound(*m)) todo.push_back(id); } };
                    add(static_cast<const Clip &>(*o).media);
                    for (const Effect &e : static_cast<const Clip &>(*o).effects) if (!e.file.empty()) add(Id::parse(e.file));
                });
        }
        if (any) p = viewOf(w, was.at);
    }
    newPairs(p, r.pieces);
    settleJoins(p);
    return r;
}

Pasted duplicate(const Project &p, const Picked &picked, const Names &names) {
    // На то же время, что и оригинал: на дорожку выше, звук — на соседнюю
    const Clipboard c = copyOut(p, picked);
    return pasteIn(p, c, c.start, names, true);
}

// ---------------------------------------------------------------- «Соединить»

bool canGroup(const Project &p, const Picked &picked) {
    // Видео со своим звуком и так вместе; уже одна группа — тоже
    std::set<Id> units;
    for (const Id &id : prune(p, picked)) { const auto x = pieceOf(p, id); units.insert(x->group ? x->group : x->link ? x->link : id); }
    return units.size() > 1;
}
bool canUngroup(const Project &p, const Picked &picked) {
    for (const Id &id : prune(p, picked)) if (const auto x = pieceOf(p, id); x->group || x->link) return true;
    return false;
}
void group(Project &p, const Picked &picked) {
    const Id mark = Id::make();
    for (const Id &id : together(p, picked)) change(p, id, [&](auto &x) { x.group = mark; });
    settleGroups(p);
}
void ungroup(Project &p, const Picked &picked) {
    for (const Id &id : together(p, picked)) change(p, id, [](auto &x) { x.group = {}; if constexpr (requires { x.link; }) x.link = {}; });
    loners(p, true);
}
void settleGroups(Project &p) { loners(p, false); }
void settleLinks(Project &p) { loners(p, true); }

}  // namespace core
