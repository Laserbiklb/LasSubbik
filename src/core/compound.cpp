#include "compound.h"
#include "lead.h"
#include "frameindex.h"
#include "join.h"
#include "level.h"
#include "mask.h"
#include "montage.h"
#include "speed.h"
#include "splitting.h"
#include <algorithm>
#include <cmath>
#include <numeric>
#include <type_traits>

namespace core {
namespace {
constexpr Kind kInner[] = {Kind::Track, Kind::Clip, Kind::Cue, Kind::Mask, Kind::Marker, Kind::Drawing};
constexpr Kind kShared[] = {Kind::Media, Kind::Person};    // общее у ролика и составных
template <class F> auto as(Kind k, const Object &o, F f) {
    switch (k) {
    case Kind::Track: return f(static_cast<const Track &>(o));
    case Kind::Clip: return f(static_cast<const Clip &>(o));
    case Kind::Cue: return f(static_cast<const Cue &>(o));
    case Kind::Mask: return f(static_cast<const Mask &>(o));
    case Kind::Drawing: return f(static_cast<const Drawing &>(o));
    default: return f(static_cast<const Marker &>(o));
    }
}
Id insideOf(Kind k, const Object &o) { return as(k, o, [](const auto &x) { return x.inside; }); }
ObjectPtr stamped(Kind k, const ObjectPtr &o, const Id &at) {
    if (insideOf(k, *o) == at) return o;
    return as(k, *o, [&](auto x) -> ObjectPtr { x.inside = at; return std::make_shared<const std::decay_t<decltype(x)>>(std::move(x)); });
}
bool any(const Project &all) { bool r = false; all.each<Media>([&](const Media &m) { r = r || isCompound(m); }); return r; }
// Отрезок для рендера, водяной знак и обложка — только у всего ролика
void cover(Project &view, const Id &at) {
    if (!at) return;
    ProjectSettings s = *view.settings();
    if (s.rangeIn < 0 && s.rangeOut < 0 && s.mark.isNull() && s.cover.isNull()) return;
    s.rangeIn = s.rangeOut = -1;
    s.mark = s.cover = {};
    view.put(s);
}
Project taken(const Whole &w, const Id &at) {
    Project v;
    v.put(*w.project.settings());
    for (const Kind k : kShared) w.project.table(k).each([&](const ObjectPtr &o) { v.putObject(o); });
    for (const Kind k : kInner) w.project.table(k).each([&](const ObjectPtr &o) { if (insideOf(k, *o) == at) v.putObject(o); });
    v.at = at;
    cover(v, at);
    return v;
}
void clean(Project &p) { p.whole.reset(); p.at = {}; }
}  // namespace

bool isCompound(const Media &m) { return m.type == int(MediaType::Compound); }
bool isCompound(const Project &p, const Clip &c) { const auto m = p.get<Media>(c.media); return m && isCompound(*m); }

// Запомненное не держит само Whole: иначе они держали бы друг друга вечно
std::shared_ptr<const Project> Whole::content(const std::shared_ptr<const Whole> &me, const Id &media) const {
    std::shared_ptr<const Project> ready;
    {
        std::lock_guard g(m_lock);
        auto &r = m_ready[media];
        if (!r) r = std::make_shared<const Project>(taken(*this, media));
        ready = r;
    }
    Project p = *ready;                                    // копия дешёвая: сами объекты общие
    p.whole = me;
    return std::make_shared<const Project>(std::move(p));
}

Project viewOf(const Project &all, const Id &at) {
    Project plain = all;
    clean(plain);
    if (!at && !any(plain)) return plain;
    auto w = std::make_shared<const Whole>(std::move(plain));
    Project v = taken(*w, at);
    v.whole = std::move(w);
    return v;
}

Project wholeOf(const Project &view) {
    if (!view.whole) { Project r = view; clean(r); return r; }
    Project r = view.whole->project;
    const Id at = view.at;
    for (const Kind k : kInner)
        Table::diff(view.whole->project.table(k), view.table(k), [&](const ObjectPtr &a, const ObjectPtr &b) {
            if (b) r.putObject(stamped(k, b, at));
            else if (insideOf(k, *a) == at) r.eraseObject(k, a->id);
        });
    for (const Kind k : kShared) Table::diff(view.whole->project.table(k), view.table(k), [&](const ObjectPtr &a, const ObjectPtr &b) { if (b) r.putObject(b); else r.eraseObject(k, a->id); });
    ProjectSettings s = *view.settings();
    if (at) { const auto &w = *r.settings(); s.rangeIn = w.rangeIn; s.rangeOut = w.rangeOut; s.mark = w.mark; s.cover = w.cover; }
    r.put(s);
    // Содержимое стало длиннее или короче: столько можно вытянуть снаружи
    if (at) if (const auto m = r.get<Media>(at)) if (const std::int64_t end = projectEnd(view); end != m->duration) { Media n = *m; n.duration = end; r.put(n); }
    return r;
}

std::shared_ptr<const Project> contentOf(const Project &view, const Id &media) {
    if (!view.whole) return nullptr;
    const auto m = view.whole->project.get<Media>(media);
    return m && isCompound(*m) ? view.whole->content(view.whole, media) : nullptr;
}

Project everythingOf(const Project &view) { return wholeOf(view); }

bool soundInside(const Project &view, const Id &media) {
    if (!view.whole) return false;
    std::set<Id> seen;
    std::vector<Id> todo{media};
    const Project &all = view.whole->project;
    while (!todo.empty()) {
        const Id m = todo.back();
        todo.pop_back();
        if (!seen.insert(m).second) continue;
        bool found = false;
        all.each<Clip>([&](const Clip &c) {
            if (!(c.inside == m)) return;
            const auto t = all.get<Track>(c.track);
            if (isCompound(all, c)) todo.push_back(c.media);
            else found = found || (t && t->type == int(TrackType::Audio));
        });
        if (found) return true;
    }
    return false;
}

bool holds(const Project &view, const Id &media, const Id &inner) {
    if (!view.whole) return false;
    std::set<Id> seen;
    std::vector<Id> todo{media};
    while (!todo.empty()) {
        const Id m = todo.back();
        todo.pop_back();
        if (m == inner) return true;
        if (!seen.insert(m).second) continue;
        view.whole->project.each<Clip>([&](const Clip &c) { if (c.inside == m && isCompound(view.whole->project, c)) todo.push_back(c.media); });
    }
    return false;
}

const Project &Viewer::look(const Project &all, const Id &at) {
    if (!m_fresh && at == m_at) {                          // спрашивают часто, а меняется редко
        bool same_ = true;
        for (int k = 0; k < kKinds; ++k) same_ = same_ && all.table(Kind(k)).shared(m_all.table(Kind(k)));
        if (same_) return m_view;
    }
    // Составных нет и не было — вид и есть сам проект
    if (m_fresh || !(at == m_at) || !m_view.whole) {
        m_all = all;
        m_at = at;
        m_view = viewOf(all, at);
        m_fresh = false;
        return m_view;
    }
    Project plain = all;
    clean(plain);
    Project v = m_view;
    bool changed = false;
    for (const Kind k : kInner)
        Table::diff(m_all.table(k), plain.table(k), [&](const ObjectPtr &a, const ObjectPtr &b) {
            changed = true;
            if (b && insideOf(k, *b) == at) v.putObject(b);
            else if (a && insideOf(k, *a) == at) v.eraseObject(k, a->id);
        });
    for (const Kind k : {Kind::Media, Kind::Person, Kind::Settings})
        Table::diff(m_all.table(k), plain.table(k), [&](const ObjectPtr &a, const ObjectPtr &b) { changed = true; if (b) v.putObject(b); else v.eraseObject(k, a->id); });
    m_all = plain;
    if (!changed) return m_view;
    if (!at && !any(plain)) { m_view = std::move(plain); return m_view; }
    cover(v, at);
    v.whole = std::make_shared<const Whole>(std::move(plain));
    v.at = at;
    m_view = std::move(v);
    return m_view;
}

// ---------------------------------------------------------------- время внутри и снаружи

std::int64_t outside(const Clip &c, std::int64_t t) {
    return c.reversed ? c.start + scaled(pieceEnd(c) - t, c.speedDen, c.speedNum) : c.start + scaled(t - c.in, c.speedDen, c.speedNum);
}

std::int64_t innerFrame(const Clip &c, const Project &content, const Grid &grid, std::int64_t time) {
    // Доля кадра на округление; дальше края содержимого стоит крайний кадр
    const std::int64_t t = insideFile(c, time), eps = kFlicks / 10000, end = projectEnd(content);
    const std::int64_t f = grid.frame(std::max<std::int64_t>(0, c.reversed ? t - eps : t + eps));
    return std::clamp<std::int64_t>(f, 0, std::max<std::int64_t>(0, grid.frame(std::max<std::int64_t>(0, end - 1))));
}

Clip carried(const Clip &i, const Clip &o) {
    Clip r = i;
    r.out = pieceEnd(i);
    const std::int64_t a = outside(o, i.start), b = outside(o, i.start + i.length);
    r.start = std::min(a, b);
    r.length = std::max<std::int64_t>(1, std::abs(b - a));
    std::int64_t n = i.speedNum * o.speedNum, d = i.speedDen * o.speedDen;
    // Дроби двух скоростей бывают длинными: вместе они не должны переполниться
    for (std::int64_t x = std::gcd(n, d); x > 1; x = std::gcd(n, d)) { n /= x; d /= x; }
    while (n > (std::int64_t(1) << 40) || d > (std::int64_t(1) << 40)) { n = std::max<std::int64_t>(1, n / 2); d = std::max<std::int64_t>(1, d / 2); }
    r.speedNum = n;
    r.speedDen = d;
    r.reversed = i.reversed != o.reversed;
    return r;
}

// ---------------------------------------------------------------- свернуть

Compounded compound(const Project &view, const Picked &picked, const std::string &name, const Names &names) {
    Compounded r{view, {}, {}};
    const Picked all = together(view, prune(view, picked));
    if (all.empty()) return r;
    const Grid g(view);
    std::vector<Piece> pieces;
    std::int64_t a = INT64_MAX, b = 0;
    bool sound = true;                                     // только звук
    std::set<Id> from;
    for (const Id &id : all) {
        const Piece x = *pieceOf(view, id);
        pieces.push_back(x);
        a = std::min(a, x.start);
        b = std::max(b, x.end);
        from.insert(x.track);
        sound = sound && view.get<Track>(x.track)->type == int(TrackType::Audio);
    }
    if (!sound) { a = g.time(g.frame(a)); if (const std::int64_t e = g.time(g.frame(b)); e < b) b = g.time(g.frame(b) + 1); }     // одиночный звук бывает между кадрами

    Project w = wholeOf(view);
    Media m;
    m.id = Id::make();
    m.type = int(MediaType::Compound);
    m.duration = b - a;
    int number = 0;
    w.each<Media>([&](const Media &x) { if (isCompound(x) && x.name.rfind(name + " ", 0) == 0) number = std::max(number, std::atoi(x.name.c_str() + name.size() + 1)); });
    m.name = name + " " + std::to_string(number + 1);
    w.put(m);
    // Дорожки внутри — такие же; звук с одной дорожки остаётся на ней, и её настройки дважды не применяются
    // Между взятыми стоит чужой клип — составной на ту же дорожку не ляжет
    bool between = false;
    if (sound) view.each<Clip>([&](const Clip &c) { between = between || (from.contains(c.track) && !all.contains(c.id) && c.start < b && c.start + c.length > a); });
    const bool plain = sound && from.size() == 1 && !between;
    std::map<Id, Id> tracks;
    for (const Id &id : from) tracks[id] = Id::make();
    std::vector<std::shared_ptr<const Track>> list;
    for (const Id &id : from) list.push_back(view.get<Track>(id));
    std::sort(list.begin(), list.end(), [](const auto &x, const auto &y) { return x->order > y->order; });       // снизу вверх: основная — нижняя
    std::set<int> main;
    for (const auto &old : list) {
        Track t = *old;
        t.id = tracks[old->id];
        t.inside = m.id;
        t.origin = old->id;
        t.solo = false;
        t.main = main.insert(t.type).second;
        if (plain) { t.volume = 1; t.balance = 0; t.muted = false; t.sounds.clear(); t.duck = {}; t.place = {}; t.voice = {}; }
        else if (t.duck.under) {
            const auto i = tracks.find(t.duck.under);
            if (i == tracks.end()) if (const auto lead = view.get<Track>(t.duck.under)) r.parted.push_back({old->name, lead->name});
            t.duck.under = i == tracks.end() ? Id{} : i->second;
        }
        w.put(t);
    }
    // Клипы уходят внутрь, их время — от начала составного
    const auto move = [&](auto x) { x.inside = m.id; x.track = tracks[x.track]; x.start -= a; if constexpr (requires { x.end; }) x.end -= a; w.put(x); };
    for (const Piece &x : pieces) {
        if (x.kind == Kind::Clip) move(*view.get<Clip>(x.id));
        else if (x.kind == Kind::Cue) move(*view.get<Cue>(x.id));
        else if (x.kind == Kind::Drawing) move(*view.get<Drawing>(x.id));
        else move(*view.get<Mask>(x.id));
    }
    {                                                      // половина перехода или пары осталась снаружи
        Project in = viewOf(w, m.id);
        settleJoins(in);
        settleLinks(in);
        settleGroups(in);
        w = wholeOf(in);
    }
    const auto split = [&](const auto &x) { if (const Bind b = bindFrom(x.bind); b && view.get<Mask>(b.mask) && all.contains(x.id) != all.contains(b.mask)) r.rides = true; };
    view.each<Clip>(split); view.each<Cue>(split); view.each<Drawing>(split); view.each<Mask>(split);
    // Дорожка снаружи тихла под ту, с которой всё ушло
    view.each<Track>([&](const Track &t) {
        if (!t.duck.under || !tracks.contains(t.duck.under) || from.contains(t.id)) return;
        bool left = false, own = false;
        view.each<Clip>([&](const Clip &c) { own = own || c.track == t.id; left = left || (c.track == t.duck.under && !all.contains(c.id)); });
        if (own && !left) r.parted.push_back({t.name, view.get<Track>(t.duck.under)->name});
    });

    Project p = viewOf(w, view.at);
    // Место снаружи: верхняя из видеодорожек, с которых взяли; занята — свободная выше, нет такой — новая
    const auto free = [&](const Track &t) {
        if (t.locked) return false;
        bool ok = true;
        p.each<Clip>([&](const Clip &c) { ok = ok && (!(c.track == t.id) || c.start >= b || c.start + c.length <= a); });
        return ok;
    };
    Clip c;
    c.id = Id::make();
    c.media = m.id;
    c.start = a;
    c.length = b - a;
    if (plain) c.track = *from.begin();
    else if (sound) {
        c.track = addTrack(p, TrackType::Audio, names.audio);
    } else {
        double top = 1e300;
        for (const auto &t : list) if (t->type == int(TrackType::Video)) top = std::min(top, t->order);
        std::vector<std::shared_ptr<const Track>> can;
        p.each<Track>([&](const Track &t) { if (t.type == int(TrackType::Video) && t.visible && t.order <= top) can.push_back(p.get<Track>(t.id)); });
        std::sort(can.begin(), can.end(), [&](const auto &x, const auto &y) { return x->order > y->order; });
        // Видео внутри не было (надписи, картинки): сначала самая верхняя видеодорожка — ниже их закрыло бы видео
        if (top > 1e200) std::reverse(can.begin(), can.end());
        for (const auto &t : can) if (free(*t)) { c.track = t->id; break; }
        if (!c.track) c.track = addTrack(p, TrackType::Video, names.video);
    }
    p.put(c);
    settleJoins(p);
    settleLinks(p);
    settleGroups(p);
    tidy(p, view);
    r.project = viewOf(wholeOf(p), view.at);
    r.clip = c.id;
    return r;
}

// ---------------------------------------------------------------- распаковать

namespace {
Ease flipped(Ease e) { return e == Ease::In ? Ease::Out : e == Ease::Out ? Ease::In : e; }
// Ключи клипа, который пошёл с другой скоростью, а может и назад
void retime(Keys &k, std::int64_t was, std::int64_t now, bool back) {
    k.each([&](Row &r) {
        for (AnimKey &x : r.keys) x.at = scaled(back ? was - x.at : x.at, now, std::max<std::int64_t>(1, was));
        if (!back) return;
        // Плавность записана у начала отрезка: пошли назад — началом стал другой край
        for (std::size_t i = r.keys.size(); i-- > 1;) {
            const Curve c = r.keys[i - 1].curve;
            r.keys[i].ease = flipped(r.keys[i - 1].ease);
            r.keys[i].curve = {1 - c[2], 1 - c[3], 1 - c[0], 1 - c[1]};
        }
        std::reverse(r.keys.begin(), r.keys.end());
    });
}
}  // namespace

Unpacked unpack(const Project &view, const Id &clip, const Names &names) {
    Unpacked r;
    r.project = view;
    const auto o = view.get<Clip>(clip);
    const auto t = o ? view.get<Track>(o->track) : nullptr;
    const auto in = o ? contentOf(view, o->media) : nullptr;
    if (!in || !t || t->locked) return r;
    const Grid g(view);
    const double speed = double(o->speedNum) / double(o->speedDen);
    bool fast = false, slow = false;
    in->each<Clip>([&](const Clip &c) {
        const auto m = in->get<Media>(c.media);
        if (m && m->type == int(MediaType::Image)) return;
        const double v = speed * double(c.speedNum) / double(c.speedDen);
        fast = fast || v > kFastest * 1.0001;
        slow = slow || v < kSlowest * .9999;
    });
    if (fast || slow) { r.result = fast ? Unpacked::Result::Fast : Unpacked::Result::Slow; return r; }

    Project p = view;
    p.erase<Clip>(clip);
    std::map<Id, std::vector<Piece>> by;                   // куски по внутренним дорожкам, время уже внешнее
    std::map<Id, ObjectPtr> made;
    std::map<Id, Id> ids, links, groups;
    const auto mark = [](std::map<Id, Id> &m, const Id &id) { if (!id) return Id{}; auto &x = m[id]; if (!x) x = Id::make(); return x; };
    const std::int64_t left = o->start, right = o->start + o->length;
    const auto exact = [&](const Id &track) { const auto x = in->get<Track>(track); return x && x->type == int(TrackType::Audio) && o->speedNum == o->speedDen && !o->reversed; };
    const auto keep = [&](Kind k, const Id &track, std::int64_t a, std::int64_t b, ObjectPtr x) { by[track].push_back({k, x->id, track, {}, {}, a, b}); made[x->id] = std::move(x); };
    in->each<Clip>([&](const Clip &c) {
        Clip n = carried(c, *o);
        // Обычный клип обычной скорости хранится просто
        if (n.speedNum == n.speedDen && !n.reversed) n.out = 0;
        if (!exact(c.track)) { const std::int64_t end = g.snap(n.start + n.length); n.start = g.snap(n.start); n.length = std::max(end - n.start, g.time(1)); }
        if (n.start >= right || n.start + n.length <= left) return;
        ids[c.id] = n.id = Id::make();
        n.link = mark(links, c.link);
        n.group = mark(groups, c.group);
        retime(n.keys, c.length, n.length, o->reversed);
        if (o->reversed) { std::swap(n.fadeIn, n.fadeOut); std::swap(n.fadeInShape, n.fadeOutShape); }
        n.fadeIn = scaled(n.fadeIn, o->speedDen, o->speedNum);
        n.fadeOut = scaled(n.fadeOut, o->speedDen, o->speedNum);
        n.inside = view.at;
        // Что за краем составного, то не видно и не слышно: подрезаем
        Project one;
        one.put(n);
        if (n.start < left) shiftEdge(one, n.id, true, left - n.start);
        if (n.start + n.length > right) shiftEdge(one, n.id, false, right - n.start - n.length);
        n = *one.get<Clip>(n.id);
        keep(Kind::Clip, c.track, n.start, n.start + n.length, std::make_shared<const Clip>(std::move(n)));
    });
    const auto span = [&](Kind k, auto c) {
        std::int64_t a = outside(*o, c.start), b = outside(*o, c.end);
        if (a > b) std::swap(a, b);
        a = g.snap(a);
        b = std::max(g.snap(b), a + g.time(1));
        if (a >= right || b <= left) return;
        const Id track = c.track;
        ids[c.id] = c.id = Id::make();
        if constexpr (std::is_same_v<decltype(c), Mask>) if (const MaskLook l = lookOf(c); l.hints) shiftHints(c, l.hints->at - scaled(o->reversed ? c.end - c.start - l.hints->at : l.hints->at, b - a, std::max<std::int64_t>(1, c.end - c.start)));
        retime(c.keys, c.end - c.start, b - a, o->reversed);
        c.start = a;
        c.end = b;
        c.group = mark(groups, c.group);
        c.inside = view.at;
        Project one;
        one.put(c);
        if (a < left) shiftEdge(one, c.id, true, left - a);
        if (b > right) shiftEdge(one, c.id, false, right - b);
        c = *one.template get<std::decay_t<decltype(c)>>(c.id);
        keep(k, track, c.start, c.end, std::make_shared<const std::decay_t<decltype(c)>>(c));
    };
    in->each<Cue>([&](const Cue &c) { span(Kind::Cue, c); });
    in->each<Mask>([&](const Mask &c) { span(Kind::Mask, c); });
    in->each<Drawing>([&](const Drawing &c) { span(Kind::Drawing, c); });

    // На прежние дорожки; нет её или занята — новая
    std::vector<std::shared_ptr<const Track>> list;
    in->each<Track>([&](const Track &x) { if (by.contains(x.id)) list.push_back(in->get<Track>(x.id)); });
    std::sort(list.begin(), list.end(), [](const auto &x, const auto &y) { return x->order > y->order; });       // снизу вверх
    const Rows rows = rowsOf(p);
    std::set<Id> used;
    std::map<Id, Id> tracks;
    double above = 1e300;                                  // слои не меняются местами: каждый следующий — выше прежнего
    for (const auto &x : list) {
        const auto old = p.get<Track>(x->origin);
        const auto free = [&](const Track &q) {
            if (q.locked || q.type != x->type || used.contains(q.id)) return false;
            for (const auto &row : rows.rows) if (row->track->id == q.id) for (const Piece &z : by[x->id]) for (const Bar &bar : row->bars) if (bar.start < z.end && bar.end > z.start) return false;
            return true;
        };
        const bool video = x->type == int(TrackType::Video);
        Id to;
        if (old && free(*old) && (!video || old->order < above)) to = old->id;
        else if (video && t->type == x->type && free(*t) && t->order < above) to = t->id;       // место самого составного
        if (!to) {
            to = addTrack(p, TrackType(x->type), names.of(TrackType(x->type)));
            Track n = *p.get<Track>(to);
            const Track &like = old ? *old : *x;           // настройки прежней дорожки, а если её нет — внутренней
            n.name = like.name;
            n.given = like.given;
            n.volume = like.volume;
            n.balance = like.balance;
            n.muted = like.muted;
            n.sounds = like.sounds;
            n.height = like.height;
            n.visible = like.visible;
            n.duck = like.duck;
            n.place = like.place;
            n.voice = like.voice;
            if (!old) n.duck.under = {};
            n.inside = view.at;
            p.put(n);
        } else {
            const Track &q = *p.get<Track>(to);
            r.lost = r.lost || (x->type == int(TrackType::Audio) && !(t->type == x->type) && (x->volume != q.volume || x->balance != q.balance || !(x->sounds == q.sounds) || !(x->place == q.place) || !(x->voice == q.voice) || x->muted != q.muted));
        }
        used.insert(to);
        tracks[x->id] = to;
        if (video) above = p.get<Track>(to)->order;
    }
    for (const auto &[from, all] : by) {
        std::vector<Piece> v = all;
        std::sort(v.begin(), v.end(), [](const Piece &x, const Piece &y) { return x.start < y.start; });
        std::int64_t last = INT64_MIN;
        for (const Piece &z : v) {
            if (z.kind == Kind::Clip) {
                Clip c = static_cast<const Clip &>(*made[z.id]);
                c.track = tracks[from];
                if (c.start < last && c.start + c.length > last) { Project one; one.put(c); shiftEdge(one, c.id, true, last - c.start); c = *one.get<Clip>(c.id); }     // округление до кадра не должно дать нахлёст
                rebind(c.bind, ids);
                c.joinTo = c.joinTo && ids.contains(c.joinTo) && !o->reversed ? ids[c.joinTo] : Id{};
                if (c.joinTo) c.joinLength = scaled(c.joinLength, o->speedDen, o->speedNum); else { c.joinType = 0; c.joinLength = 0; }
                last = c.start + c.length;
                p.put(c);
            } else if (z.kind == Kind::Cue) { Cue c = static_cast<const Cue &>(*made[z.id]); c.track = tracks[from]; rebind(c.bind, ids); p.put(c); }
            else if (z.kind == Kind::Drawing) { Drawing c = static_cast<const Drawing &>(*made[z.id]); c.track = tracks[from]; rebind(c.bind, ids); p.put(c); }
            else { Mask c = static_cast<const Mask &>(*made[z.id]); c.track = tracks[from]; rebind(c.bind, ids); p.put(c); }
            r.pieces.insert(z.id);
        }
    }
    // Кто остался снаружи и ехал за маской из составного — едет снова
    const auto again = [&](auto of) {
        using X = decltype(of);
        std::vector<X> put;
        p.each<X>([&](const X &x) { if (r.pieces.contains(x.id)) return; X n = x; rebind(n.bind, ids); if (n.bind.dump() != x.bind.dump()) put.push_back(std::move(n)); });
        for (X &x : put) p.put(std::move(x));
    };
    again(Clip()); again(Cue()); again(Drawing()); again(Mask());
    // Громкость и эффекты самого составного распаковать некуда
    r.lost = r.lost || o->volume != 1 || !o->levels.empty() || o->fadeIn || o->fadeOut || !o->sounds.empty() || o->off || !(o->place == PlaceUse()) || !(o->voice == VoiceUse()) || o->better;
    r.plain = o->size != 1 || o->turn || o->x || o->y || o->opacity != 1 || o->left || o->right || o->top || o->bottom || !o->effects.empty() || !o->look.isNull() || o->joinTo || !o->keys.empty();
    settleJoins(p);
    settleLinks(p);
    settleGroups(p);
    tidy(p, view);
    // Больше нигде не лежит — содержимое не нужно; отмена вернёт
    Project w = wholeOf(p);
    bool need = false;
    w.each<Clip>([&](const Clip &c) { need = need || c.media == o->media; });
    if (!need) {
        for (const Kind k : kInner) {
            std::vector<Id> gone;
            w.table(k).each([&](const ObjectPtr &x) { if (insideOf(k, *x) == o->media) gone.push_back(x->id); });
            for (const Id &id : gone) w.eraseObject(k, id);
        }
        w.erase<Media>(o->media);
    }
    if (Picked copies; !ids.empty()) {            // составной мог быть не один: у фона и голоса — свой номер
        for (const auto &[was, now] : ids) copies.insert(now);
        newPairs(w, copies);
    }
    r.project = viewOf(w, view.at);
    r.result = Unpacked::Result::Done;
    return r;
}

bool renameCompound(Project &p, const Id &media, const std::string &name) {
    const auto m = p.get<Media>(media);
    if (!m || !isCompound(*m) || name.empty() || name == m->name) return false;
    Media n = *m;
    n.name = name;
    p.put(n);
    return true;
}

}  // namespace core
