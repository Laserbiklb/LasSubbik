#include "arrange.h"
#include "duck.h"
#include "cross.h"
#include "frameindex.h"
#include "join.h"
#include "lead.h"
#include "level.h"
#include "splitting.h"
#include <algorithm>
#include <cmath>

namespace core {
namespace {
constexpr std::int64_t kSample = kFlicks / 48000;
constexpr Kind kKindsHere[] = {Kind::Clip, Kind::Cue, Kind::Mask, Kind::Drawing};

Piece pieceFrom(Kind k, const Object &o) {
    if (k == Kind::Clip) { const auto &c = static_cast<const Clip &>(o); return {k, c.id, c.track, c.link, c.group, c.start, c.start + c.length}; }
    if (k == Kind::Cue) { const auto &c = static_cast<const Cue &>(o); return {k, c.id, c.track, {}, c.group, c.start, c.end}; }
    const auto &c = static_cast<const Block &>(o);
    return {k, c.id, c.track, {}, c.group, c.start, c.end};
}
template <class F> void eachPiece(const Project &p, F f) { for (const Kind k : kKindsHere) p.table(k).each([&](const ObjectPtr &o) { f(pieceFrom(k, *o)); }); }
bool locked(const Project &p, const Id &track) { const auto t = p.get<Track>(track); return !t || t->locked; }
bool isSound(const Project &p, const Id &track) { const auto t = p.get<Track>(track); return t && t->type == int(TrackType::Audio); }

// Поставить кусок на дорожку и время; as — под этим номером: копия
void place(Project &p, const Piece &x, const Id &track, std::int64_t by, const Id &as, const Id &link, const Id &group) {
    const auto set = [&](auto c) { c.id = as; c.track = track; c.start += by; c.group = group; return c; };
    if (x.kind == Kind::Clip) { Clip c = set(*p.get<Clip>(x.id)); if (!(as == x.id)) { c.link = link; c.joinTo = {}; c.joinLength = 0; } p.put(c); }
    else if (x.kind == Kind::Cue) { Cue c = set(*p.get<Cue>(x.id)); c.end += by; p.put(c); }
    else if (x.kind == Kind::Drawing) { Drawing c = set(*p.get<Drawing>(x.id)); c.end += by; p.put(c); }
    else { Mask c = set(*p.get<Mask>(x.id)); c.end += by; p.put(c); }
}

// Правок много — сравнивать версии дольше, чем разложить заново
Rows shownRows(const Project &p, const Project &was, const Rows &before, std::size_t changed) { return changed > 64 ? rowsOf(p) : rowsOf(p, was, before); }

// Новая дорожка выше строки line
Id insertTrack(Project &p, const Rows &rows, TrackType type, int line, const Names &names) {
    const int n = int(rows.rows.size());
    const double above = line > 0 ? rows.rows[std::size_t(line - 1)]->track->order : line < n ? rows.rows[std::size_t(line)]->track->order - 2 : 0;
    const double below = line < n ? rows.rows[std::size_t(line)]->track->order : above + 2;
    int number = 1;
    p.each<Track>([&](const Track &t) { if (t.type == int(type)) ++number; });
    Track t;
    t.id = Id::make();
    t.type = int(type);
    t.name = names.of(type) + " " + std::to_string(number);
    t.order = (above + below) / 2;
    p.put(t);
    return t.id;
}

int groupTop(const Rows &r, int type) {
    int i = 0;
    while (i < int(r.rows.size()) && rankOf(r.rows[std::size_t(i)]->track->type) < rankOf(type) && r.rows[std::size_t(i)]->track->type != type) ++i;
    return i;
}
int firstSound(const Rows &r) { int i = 0; while (i < int(r.rows.size()) && r.rows[std::size_t(i)]->track->type != int(TrackType::Audio)) ++i; return i; }
}  // namespace

std::optional<Piece> pieceOf(const Project &p, const Id &id) {
    for (const Kind k : kKindsHere) if (const auto o = p.table(k).find(id)) return pieceFrom(k, *o);
    return {};
}

Picked prune(const Project &p, const Picked &s) {
    Picked r;
    for (const Id &id : s) if (const auto x = pieceOf(p, id); x && !locked(p, x->track)) r.insert(id);
    return r;
}

Picked everything(const Project &p) {
    Picked r;
    eachPiece(p, [&](const Piece &x) { if (!locked(p, x.track)) r.insert(x.id); });
    return r;
}

Picked inFrame(const Rows &r, int firstRow, int lastRow, std::int64_t from, std::int64_t to) {
    Picked s;
    for (int i = std::max(0, firstRow); i <= std::min(lastRow, int(r.rows.size()) - 1); ++i) {
        const TrackRow &row = *r.rows[std::size_t(i)];
        if (row.track->locked) continue;
        for (std::size_t k = row.from(from); k < row.bars.size() && row.bars[k].start < to; ++k) s.insert(row.bars[k].id);
    }
    return s;
}

Picked together(const Project &p, const Picked &s) {
    Picked r = prune(p, s);
    // Соединённый клип тянет свой звук, а тот — свою группу: пока прибавляется
    for (std::size_t before = 0; before != r.size();) {
        before = r.size();
        std::set<Id> marks;
        for (const Id &id : r) { const auto x = pieceOf(p, id); if (x->link) marks.insert(x->link); if (x->group) marks.insert(x->group); }
        if (marks.empty()) break;
        eachPiece(p, [&](const Piece &x) { if ((marks.contains(x.link) || marks.contains(x.group)) && !locked(p, x.track)) r.insert(x.id); });
    }
    return r;
}

Magnet::Magnet(const Project &p, const Picked &except, std::optional<std::int64_t> cursor) {
    m_places.push_back(0);
    if (cursor) m_places.push_back(*cursor);
    p.each<Marker>([&](const Marker &m) { m_places.push_back(m.time); });
    eachPiece(p, [&](const Piece &x) { if (!except.contains(x.id)) { m_places.push_back(x.start); m_places.push_back(x.end); } });
    std::sort(m_places.begin(), m_places.end());
    m_places.erase(std::unique(m_places.begin(), m_places.end()), m_places.end());
}

std::optional<std::int64_t> Magnet::near_(std::int64_t t, std::int64_t reach) const {
    const auto i = std::lower_bound(m_places.begin(), m_places.end(), t);
    std::optional<std::int64_t> r;
    if (i != m_places.end() && *i - t < reach) r = *i;
    if (i != m_places.begin()) if (const std::int64_t v = *std::prev(i); t - v < reach && (!r || t - v <= *r - t)) r = v;
    return r;
}

// ---------------------------------------------------------------- перенос

Move::Move(const Project &p, const Rows &rows, const Picked &picked, const Id &grabbed, std::int64_t cursor, Names names) : m_base(p), m_rows(rows), m_names(std::move(names)) {
    Picked s = picked;
    s.insert(grabbed);
    m_all = together(p, s);
    // Один — это клип, хотя бы и со своим звуком; соединённые — уже несколько
    m_single = prune(p, s).size() == 1 && !(pieceOf(p, grabbed) && pieceOf(p, grabbed)->group);
    if (const auto x = pieceOf(p, grabbed); x && m_all.contains(grabbed)) m_pieces.push_back(*x);
    for (const Id &id : m_all) if (!(id == grabbed)) m_pieces.push_back(*pieceOf(p, id));
    m_first = INT64_MAX;
    std::map<Id, int> linked, grouped;
    for (const Piece &x : m_pieces) {
        m_first = std::min(m_first, x.start);
        m_copies[x.id] = Id::make();
        if (x.link) ++linked[x.link];
        if (x.group) ++grouped[x.group];
    }
    for (const auto &[g, n] : grouped) if (n > 1) m_groups[g] = Id::make();
    for (const auto &[link, n] : linked) if (n > 1) m_links[link] = Id::make();      // скопирована половина пары — сцепки у копии нет
    m_exact = m_pieces.size() == 1 && !m_pieces[0].link && !m_pieces[0].group && isSound(p, m_pieces[0].track);
    m_magnet = Magnet(p, m_all, cursor);
    m_magnetCopy = Magnet(p, {}, cursor);
    m_now = {p, rows, {}, -1, m_all, {}};
}

bool Move::taken(const Id &track, std::int64_t from, std::int64_t to, const Picked &except) const {
    for (const auto &r : m_rows.rows) {
        if (!(r->track->id == track)) continue;
        for (std::size_t i = r->from(from); i < r->bars.size() && r->bars[i].start < to; ++i) if (!except.contains(r->bars[i].id)) return true;
        return false;
    }
    return false;
}

std::int64_t Move::onGrid(std::int64_t by, bool fine) const {
    std::int64_t start = m_pieces[0].start;
    if (!m_exact) for (const Piece &x : m_pieces) if (!isSound(m_base, x.track)) { start = x.start; break; }
    by = std::max(by, -m_first);
    if (fine && m_exact) return std::max<std::int64_t>(scaled(start + by, 1, kSample) * kSample, 0) - start;
    const Grid g(m_base);
    std::int64_t f = g.nearest(start + by);
    while (g.time(f) - start < -m_first) ++f;
    return g.time(f) - start;
}

bool Move::attempt(const Try &t, const Where &w, Arranged &out) {
    const Picked none;
    const Picked &except = w.copy ? none : m_all;
    out = {m_base, m_rows, t.caught, -1, {}, {}};
    m_moved = t.by != 0;
    // Как видно, пока держат мышь: новых дорожек ещё нет. Нужно, только если они понадобились
    struct Put { const Piece *x; Id to, as, link, group; };
    std::vector<Put> puts;
    puts.reserve(m_pieces.size());
    std::map<int, std::vector<Id>> fresh;          // вид — новые дорожки
    std::map<Id, std::map<std::int64_t, std::int64_t>> placed;     // куда уже встали другие из этой же правки
    bool planned = false;
    std::set<Id> below;                            // новые дорожки под взятым куском: они видны сразу — строки над ними не прыгают
    // Все едут по своим дорожкам: друг на друга не наедут, раз не стояли друг на друге
    bool plain = !w.copy && t.own && !t.push;
    const auto crowded = [&](const Id &track, std::int64_t from, std::int64_t to) {
        const auto t = placed.find(track);
        if (t == placed.end()) return false;
        const auto i = t->second.lower_bound(to);
        return i != t->second.begin() && std::prev(i)->second > from;
    };
    // Новая дорожка вида; на первой уже стоит кто-то из этой правки — ещё одна
    const auto anew = [&](int type, int line, std::int64_t from, std::int64_t to) {
        for (const Id &id : fresh[type]) if (!crowded(id, from, to)) return id;
        planned = true;
        fresh[type].push_back(insertTrack(out.project, m_rows, TrackType(type), line, m_names));
        return fresh[type].back();
    };
    // Несколько сразу: за взятым едут все того же вида, и сколько дорожек было между ними, столько и останется
    const int lead = m_base.get<Track>(m_pieces[0].track)->type;
    const bool onlySound = std::all_of(m_pieces.begin(), m_pieces.end(), [&](const Piece &x) { return isSound(m_base, x.track); });       // видео с ними не едет
    const bool under_ = !t.own && t.row >= int(m_rows.rows.size());        // утянули ниже всех строк
    std::vector<int> same;                                 // строки этого вида
    int shift = 0;
    if (!t.own && t.row >= 0 && !under_) {
        int was = 0, to = 0;
        for (int i = 0; i < int(m_rows.rows.size()); ++i) {
            const Track &z = *m_rows.rows[std::size_t(i)]->track;
            if (z.type != lead) continue;
            if (z.id == m_pieces[0].track) was = int(same.size());
            if (i == t.row) to = int(same.size());
            same.push_back(i);
        }
        shift = to - was;
    }
    // Дорожка этого вида, где свободно всем этим кускам: от строки at вниз; нет — новая под ней
    const auto roomy = [&](const std::vector<const Piece *> &who, std::int64_t by, int type, int at) {
        const bool sinks = type == int(TrackType::Audio) || type == lead;       // видео, что едет за взятым звуком, уходит не под свою дорожку, а над ней
        for (int i = sinks ? at + 1 : at - 1; i >= 0 && i < int(m_rows.rows.size()); i += sinks ? 1 : -1) {
            const Track &z = *m_rows.rows[std::size_t(i)]->track;
            if (z.type == type && !z.locked && std::none_of(who.begin(), who.end(), [&](const Piece *q) { return taken(z.id, q->start + by, q->end + by, except) || crowded(z.id, q->start + by, q->end + by); })) return z.id;
        }
        planned = true;
        fresh[type].push_back(insertTrack(out.project, m_rows, TrackType(type), sinks ? at + 1 : at, m_names));
        below.insert(fresh[type].back());
        return fresh[type].back();
    };
    const auto rowAt = [&](const Id &track) { int i = 0; while (i < int(m_rows.rows.size()) && !(m_rows.rows[std::size_t(i)]->track->id == track)) ++i; return i; };
    // Едущим вместе со взятым (звуку видео) на своей дорожке тесно — все они с этой дорожки уходят на другую
    std::map<Id, Id> aside;
    if (!w.copy) {
        std::map<Id, std::vector<const Piece *>> along;
        for (const Piece &x : m_pieces) if (m_base.get<Track>(x.track)->type != lead) along[x.track].push_back(&x);
        for (const auto &[track, who] : along) if (std::any_of(who.begin(), who.end(), [&](const Piece *q) { return taken(track, q->start + t.by, q->end + t.by, except); })) aside[track] = roomy(who, t.by, m_base.get<Track>(track)->type, rowAt(track));
    }
    if (!aside.empty()) plain = false;
    std::set<Id> pushed;
    std::vector<std::pair<Piece, Id>> moved;               // уступившие место: куда встали
    for (const Piece &x : m_pieces) {
        const bool main = &x == &m_pieces[0];
        const auto own = m_base.get<Track>(x.track);
        const std::int64_t from = x.start + t.by, end = x.end + t.by;
        if (from < 0) return false;
        Id to = x.track;
        if (t.row < 0 && !t.own) {                 // выше всех дорожек
            const int line = groupTop(m_rows, own->type);
            // Сцеплённый звук одного клипа остаётся на своей дорожке
            if (!m_single || main) {
                to = anew(own->type, line, from, end);
                if (main) out.line = line;
            }
        } else if (under_ && (!m_single || main)) {            // ниже всех: новая дорожка под последней своего вида
            int line = 0;
            for (int i = 0; i < int(m_rows.rows.size()); ++i) if (m_rows.rows[std::size_t(i)]->track->type == own->type) line = i + 1;
            to = anew(own->type, line, from, end);
            below.insert(to);
        } else if (!t.own && !under_ && (m_single ? main : own->type == lead)) {
            const Track &over = *m_rows.rows[std::size_t(t.row)]->track;
            if (over.type == own->type) {
                int k = 0;
                while (!(m_rows.rows[std::size_t(same[std::size_t(k)])]->track->id == x.track)) ++k;
                k += shift;
                if (k < 0 || k >= int(same.size())) {      // этому дорожки уже не хватило
                    out.line = k < 0 ? same.front() : same.back() + 1;
                    to = anew(own->type, out.line, from, end);
                } else {
                    const Track &z = *m_rows.rows[std::size_t(same[std::size_t(k)])]->track;
                    if (z.locked) return false;
                    to = z.id;
                }
            }
            else {
                int line = t.row + (w.lower ? 1 : 0);
                const int sounds = firstSound(m_rows);     // звук — под остальными, остальное — над звуком
                line = own->type == int(TrackType::Audio) ? std::max(line, sounds) : std::min(line, sounds);
                out.line = line;
                to = anew(own->type, line, from, end);
            }
        }
        if (const auto i = aside.find(x.track); i != aside.end() && to == x.track) to = i->second;
        const bool isNew = !m_base.get<Track>(to);
        // Кто стоит на этом месте, уступает: сам остаётся в то же время, но на дорожке ниже — взятый виден поверх него
        if (!isNew && t.push && !w.copy && own->type == lead) {
            const int at = rowAt(to);
            const TrackRow &row = *m_rows.rows[std::size_t(at)];
            for (std::size_t i = row.from(from); i < row.bars.size() && row.bars[i].start < end; ++i) {
                const Bar &b = row.bars[i];
                if (except.contains(b.id) || !pushed.insert(b.id).second) continue;
                if (w.reach > 0 && std::min(end, b.end) - std::max(from, b.start) < w.reach) return false;       // задели краем — просто встают рядом
                const Piece z = *pieceOf(m_base, b.id);
                const Id low = roomy({&z}, 0, own->type, at);
                place(out.project, z, low, 0, z.id, z.link, z.group);
                placed[low][z.start] = z.end;
                moved.push_back({z, low});
                m_moved = true;
            }
        }
        // Одни звуки, без видео: положили краем на соседний — перекрёстное затухание между ними, а не другая дорожка
        std::vector<Id> under;
        if (!isNew && !w.copy && onlySound && taken(to, from, end, except)) {
            const TrackRow &row = *m_rows.rows[std::size_t(rowAt(to))];
            bool edges = true;
            for (std::size_t i = row.from(from); i < row.bars.size() && row.bars[i].start < end; ++i) {
                const Bar &b = row.bars[i];
                if (except.contains(b.id) || b.end <= from) continue;
                edges = edges && ((b.start < from && b.end < end) || (b.start > from && b.end > end));
                under.push_back(b.id);
            }
            if (!edges || under.empty() || under.size() > 2) under.clear();
        }
        if (under.empty() && !isNew && ((taken(to, from, end, except) && !(t.push && !w.copy && own->type == lead)) || crowded(to, from, end))) {
            // Копия легла поверх своего оригинала — на свободную дорожку того же вида, выше
            if (!w.copy || taken(to, from, end, m_all)) return false;
            Id free;
            int at = 0;
            for (int i = 0; i < int(m_rows.rows.size()); ++i) if (m_rows.rows[std::size_t(i)]->track->id == to) at = i;
            const auto suits = [&](int i) { const Track &z = *m_rows.rows[std::size_t(i)]->track; return z.type == own->type && !z.locked && !taken(z.id, from, end, none) && !crowded(z.id, from, end); };
            for (int i = at - 1; i >= 0 && !free; --i) if (suits(i)) free = m_rows.rows[std::size_t(i)]->track->id;
            for (int i = at + 1; i < int(m_rows.rows.size()) && !free; ++i) if (suits(i)) free = m_rows.rows[std::size_t(i)]->track->id;
            if (!free) {
                const int line = own->type == int(TrackType::Audio) ? at + 1 : at;
                free = anew(own->type, line, from, end);
                if (main) out.line = line;
            }
            to = free;
        }
        if (!plain) placed[to][from] = end;
        m_moved = m_moved || !(to == x.track);
        const Id as = w.copy ? m_copies[x.id] : x.id;
        const Id link = w.copy && m_links.contains(x.link) ? m_links[x.link] : Id{};
        const Id group = !w.copy ? x.group : m_groups.contains(x.group) ? m_groups[x.group] : Id{};
        place(out.project, x, to, t.by, as, link, group);
        for (const Id &id : under) if (!crossOver(out.project, as, id)) return false;
        if (!under.empty()) m_moved = true;
        puts.push_back({&x, isNew && !below.contains(to) ? x.track : to, as, link, group});
        if (w.copy) out.pieces.insert(as);
    }
    if (!w.copy) out.pieces = m_all;
    if (w.copy) for (const auto &[from, as] : m_copies) {      // скопировали обе половины — переход между ними тоже
        const auto was = m_base.get<Clip>(from), now = out.project.get<Clip>(as);
        const auto mate = was && was->joinTo ? m_copies.find(was->joinTo) : m_copies.end();
        if (!now || mate == m_copies.end()) continue;
        Clip n = *now;
        n.joinTo = mate->second; n.joinLength = was->joinLength; n.joinType = was->joinType;
        out.project.put(std::move(n));
    }
    if (w.copy) { rebind(out.project, m_copies); newPairs(out.project, out.pieces); }
    if (planned) {
        Project shown = m_base;
        for (const Id &id : below) shown.put(*out.project.get<Track>(id));
        for (const Put &k : puts) place(shown, *k.x, k.to, t.by, k.as, k.link, k.group);
        for (const auto &[z, low] : moved) place(shown, z, low, 0, z.id, z.link, z.group);
        out.rows = shownRows(shown, m_base, m_rows, m_pieces.size() + moved.size() + below.size());
    } else out.rows = shownRows(out.project, m_base, m_rows, m_pieces.size() + moved.size());
    return true;
}

const Arranged &Move::to(const Where &w) {
    if (m_pieces.empty()) return m_now;
    const std::int64_t raw = onGrid(w.by, w.fine);
    std::int64_t caught = raw;
    std::optional<std::int64_t> place;
    if (w.reach > 0) {
        // Цепляется любой край любого клипа: ближайший
        const Magnet &m = w.copy ? m_magnetCopy : m_magnet;
        std::int64_t best = w.reach;
        for (const Piece &x : m_pieces)
            for (const std::int64_t e : {x.start, x.end})
                if (const auto n = m.near_(e + w.by, best)) if (const std::int64_t d = std::abs(*n - e - w.by); d < best) { best = d; caught = *n - e; place = *n; }
        if (place) caught = m_exact ? std::max(caught, -m_first) : onGrid(caught, false);
    }
    const bool lane = w.row >= 0 && w.row < int(m_rows.rows.size()) && !(m_rows.rows[std::size_t(w.row)]->track->id == m_pieces[0].track);
    const bool elsewhere = w.row < 0 || w.row >= int(m_rows.rows.size()) || lane;
    Arranged out;
    const auto go = [&](std::int64_t by, bool own, bool magnet, bool push = false) { return attempt({by, w.row, own, magnet ? place : std::nullopt, push}, w, out); };
    const bool good = (elsewhere && ((place && go(caught, false, true)) || go(raw, false, false) || (!w.copy && go(raw, false, false, true)))) || (place && go(caught, true, true)) || go(raw, true, false) || (!w.copy && go(raw, true, false, true));
    if (good) {
        m_now = std::move(out);
        m_changed = w.copy || m_moved;
    } else if (w.copy != m_copied) {               // копию передумали, а сюда не встаёт: всё как до тяги
        m_now = {m_base, m_rows, {}, -1, m_all, {}};
        m_changed = m_moved = false;
    }
    m_copied = w.copy;
    return m_now;
}

Project Move::drop() const {
    Project p = m_now.project;
    settleJoins(p);
    // Сами попросили новую дорожку — прежняя остаётся, даже пустая: иначе с виду ничего не произошло бы
    bool added = false;
    p.each<Track>([&](const Track &t) { added = added || !m_base.get<Track>(t.id); });
    if (!added) tidy(p, m_base);
    return p;
}

// ---------------------------------------------------------------- подрезка

void shiftEdge(Project &p, const Id &id, bool left, std::int64_t by) {
    const auto x = pieceOf(p, id);
    if (!x || !by) return;
    const auto keys = [&](Keys &k) { if (left) k.each([&](Row &r) { for (AnimKey &a : r.keys) a.at -= by; }); };
    if (x->kind == Kind::Clip) {
        Clip c = *p.get<Clip>(id);
        const std::int64_t inFile = scaled(by, c.speedNum, c.speedDen), end = pieceEnd(c);
        const bool plain = !c.out && !c.reversed && c.speedNum == c.speedDen;
        if (left) {
            if (c.reversed) c.out = end - inFile; else { c.in += inFile; if (!plain) c.out = end; }
            c.start += by;
            c.length -= by;
        } else {
            if (c.reversed) { c.in -= inFile; c.out = end; } else if (!plain) c.out = end + inFile;
            c.length += by;
        }
        c.in = std::max<std::int64_t>(0, c.in);
        keys(c.keys);
        fitFades(c);
        p.put(c);
    } else if (x->kind == Kind::Cue) {
        Cue c = *p.get<Cue>(id);
        (left ? c.start : c.end) += by;
        keys(c.keys);
        p.put(c);
    } else if (x->kind == Kind::Drawing) {
        Drawing c = *p.get<Drawing>(id);
        (left ? c.start : c.end) += by;
        p.put(c);
    } else {
        Mask c = *p.get<Mask>(id);
        (left ? c.start : c.end) += by;
        if (left) shiftHints(c, by);
        keys(c.keys);
        p.put(c);
    }
}

Trim::Trim(const Project &p, const Rows &rows, const Picked &picked, const Id &grabbed, bool left, std::int64_t cursor) : m_base(p), m_rows(rows), m_left(left) {
    const Picked s = together(p, picked.contains(grabbed) ? picked : Picked{grabbed});
    m_now = {p, rows, {}, -1, s, {}};
    if (!s.contains(grabbed)) return;
    m_pieces.push_back(*pieceOf(p, grabbed));
    for (const Id &id : s) if (!(id == grabbed)) m_pieces.push_back(*pieceOf(p, id));
    m_exact = m_pieces.size() == 1 && !m_pieces[0].link && isSound(p, m_pieces[0].track);
    m_low = INT64_MIN / 4;
    m_high = INT64_MAX / 4;
    for (const Piece &x : m_pieces) {
        const std::int64_t spare = std::max<std::int64_t>(0, x.end - x.start - kShortest);     // уже короче — укоротить нельзя, удлинить можно
        std::int64_t back = INT64_MAX / 4, on = INT64_MAX / 4;     // сколько файла есть за левым и правым краем
        if (x.kind == Kind::Clip) {
            const auto c = p.get<Clip>(x.id);
            const auto m = p.get<Media>(c->media);
            if (m && m->type != int(MediaType::Image) && m->duration > 0) {
                back = scaled(std::max<std::int64_t>(0, c->in), c->speedDen, c->speedNum);
                on = scaled(std::max<std::int64_t>(0, m->duration - pieceEnd(*c)), c->speedDen, c->speedNum);
                if (c->reversed) std::swap(back, on);
            }
        }
        for (const auto &r : rows.rows) {
            if (!(r->track->id == x.track)) continue;
            for (const Bar &b : r->bars) {
                if (b.id == x.id) continue;
                if (left && b.end <= x.start) back = std::min(back, x.start - b.end);
                if (!left && b.start >= x.end) { on = std::min(on, b.start - x.end); break; }
            }
        }
        if (left) { m_low = std::max(m_low, -std::min(back, x.start)); m_high = std::min(m_high, spare); }
        else { m_low = std::max(m_low, -spare); m_high = std::min(m_high, on); }
    }
    m_magnet = Magnet(p, s, cursor);
}

const Arranged &Trim::to(std::int64_t by, std::int64_t reach, bool fine) {
    if (m_pieces.empty()) return m_now;
    const std::int64_t edge = m_left ? m_pieces[0].start : m_pieces[0].end;
    const Grid g(m_base);
    std::optional<std::int64_t> caught = reach > 0 ? m_magnet.near_(edge + by, reach) : std::nullopt;
    std::int64_t to = caught ? *caught : edge + by;
    if (m_exact && (fine || caught)) to = std::clamp(scaled(to, 1, kSample) * kSample, edge + m_low, edge + m_high);
    else {
        // Край — на кадре, и не дальше предела
        std::int64_t f = g.nearest(to);
        const std::int64_t low = edge + m_low, high = edge + m_high;
        while (g.time(f) < low) f += std::max<std::int64_t>(1, g.frame(low) - f);
        while (g.time(f) > high) f -= std::max<std::int64_t>(1, f - g.frame(high));
        to = g.time(f) < low ? edge : g.time(f);
    }
    if (!m_exact && isSound(m_base, m_pieces[0].track)) for (const Piece &x : m_pieces) if (!isSound(m_base, x.track)) {
        const std::int64_t e = m_left ? x.start : x.end, by_ = g.time(g.nearest(e + to - edge)) - e;
        if (by_ >= m_low && by_ <= m_high) to = edge + by_;
        break;
    }
    if (caught && std::abs(to - *caught) > g.time(1)) caught.reset();       // предел не пустил
    m_by = to - edge;
    m_now.project = m_base;
    for (const Piece &x : m_pieces) shiftEdge(m_now.project, x.id, m_left, m_by);
    m_now.rows = shownRows(m_now.project, m_base, m_rows, m_pieces.size());
    m_now.caught = caught;
    m_now.edge = m_left ? to : std::max<std::int64_t>(0, g.time(g.nearest(to) - 1));
    return m_now;
}

Project Trim::drop() const {
    Project p = m_now.project;
    settleJoins(p);
    return p;
}

// ---------------------------------------------------------------- порядок

void tidy(Project &p, const Project &was) {
    std::set<Id> before, now;
    eachPiece(was, [&](const Piece &x) { before.insert(x.track); });
    eachPiece(p, [&](const Piece &x) { now.insert(x.track); });
    for (const Id &id : before) {
        const auto t = p.get<Track>(id);
        if (!t || now.contains(id) || t->main || t->locked) continue;
        if (t->type == int(TrackType::Audio) && (t->volume != 1 || t->balance || t->muted || t->solo || !t->sounds.empty() || t->duck.under || !(t->place == PlaceUse()) || !(t->voice == VoiceUse()))) continue;
        if (t->type == int(TrackType::Audio) && leads(p, id)) continue;        // под неё тихнет музыка: запись положат заново
        p.erase<Track>(id);
    }
}

std::map<Id, int> apart(const Project &p) {
    struct Pair { std::shared_ptr<const Clip> video, sound; };
    std::map<Id, Pair> pairs;
    p.each<Clip>([&](const Clip &c) {
        if (!c.link) return;
        auto &x = pairs[c.link];
        auto &half = isSound(p, c.track) ? x.sound : x.video;
        if (!half) half = p.get<Clip>(c.id);
    });
    std::map<Id, int> r;
    const Grid g(p);
    for (const auto &[link, x] : pairs) {
        if (!x.video || !x.sound || !(x.video->media == x.sound->media) || x.video->reversed != x.sound->reversed || x.video->speedNum * x.sound->speedDen != x.sound->speedNum * x.video->speedDen) continue;
        // Когда на таймлайне был бы самый первый миг файла
        const auto zero = [](const Clip &c) { return c.reversed ? c.start + scaled(pieceEnd(c), c.speedDen, c.speedNum) : c.start - scaled(c.in, c.speedDen, c.speedNum); };
        const std::int64_t d = zero(*x.sound) - zero(*x.video);
        if (const int n = int(std::llround(double(d) / double(g.time(1)))); n) r[x.video->id] = n;
    }
    return r;
}

}  // namespace core
