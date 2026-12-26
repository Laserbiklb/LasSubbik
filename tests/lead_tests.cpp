// «Привязать к маске»: запись, движение, что повторять, дрожание, кто за кем, разрез, копии, размер кадра, код кадра
#include "beforerender.h"
#include "cueplace.h"
#include "lead.h"
#include "montage.h"
#include "picturecode.h"
#include "reframe.h"
#include <cmath>
#include <cstdio>

using namespace core;
static int total = 0, failed = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
static std::int64_t sec(double s) { return std::int64_t(std::llround(s * double(kFlicks))); }
static bool near_(double a, double b, double by = 1e-3) { return std::abs(a - b) <= by; }
static bool at(const Spot &s, double x, double y, double by = 1e-3) { return near_(s.x, x, by) && near_(s.y, y, by); }

static Project project() {
    Project p;
    ProjectSettings s; s.fpsNum = 25; s.fpsDen = 1; p.put(s);
    const Id video = addTrack(p, TrackType::Video, "Видео", true);
    Media m; m.id = {3, 1}; m.path = "a.mp4"; m.duration = sec(20); p.put(m);
    Clip c; c.id = {4, 1}; c.track = video; c.media = m.id; c.length = sec(10); p.put(c);
    return p;
}
// Маска 480 × 270 посреди кадра, видна с from до to
static Id mask(Project &p, double from = 0, double to = 10) {
    const Id id = addMask(p, {MaskForm::Rect, {.375, .375}, {.625, .625}, {}}, sec(from));
    Mask m = *p.get<Mask>(id);
    m.start = sec(from);
    m.end = sec(to);
    p.put(m);
    return id;
}
static Id cue(Project &p, double from, double to) {
    Id track;
    p.each<Track>([&](const Track &t) { if (t.type == int(TrackType::Subs)) track = t.id; });
    if (!track) track = addTrack(p, TrackType::Subs, "Субтитры", true);
    Cue c; c.id = Id::make(); c.track = track; c.start = sec(from); c.end = sec(to); c.text = "Привет"; p.put(c);
    return c.id;
}
static Id drawing(Project &p, double from, double to) {
    Drawing d; d.id = Id::make(); d.track = addTrack(p, TrackType::Drawing, "Рисунки", true); d.start = sec(from); d.end = sec(to);
    d.strokes = std::make_shared<const Strokes>(Strokes{{"#ff0000", 10, false, false, 0, {{.5, .5, 1}, {.6, .5, 1}}}});
    p.put(d);
    return d.id;
}
static void key(Project &p, const Id &m, const char *name, std::vector<double> v, double t) { placeMask(p, m, name, {std::move(v), {}}, sec(t), true); }
static std::optional<Ride> drive(const Project &p, const Id &id, double t, const Hold &hold = {}) { return rideOf(p, bindOf(p, id), sec(t), 1920, 1080, hold); }

static void record() {
    Bind b;
    b.mask = {7, 9};
    b.was = {{{.1, .2}, {1. / 3, .2}, {.3, .4}, {.1, .4}}};
    b.turn = b.lean = false;
    b.calm = 50;
    CHECK(bindFrom(toJson(b)) == b && toJson(Bind()).isNull() && !bindFrom({}));
    Json bad;
    for (const char *t : {R"({"mask":"x"})", R"({"corners":[1,2]})", R"([1])", R"({"mask":5,"corners":[1,2,3,4,5,6,7,8]})"}) { Json::parse(t, bad); CHECK(!bindFrom(bad)); }
    // В файле проекта: у каждого вида; без привязки ничего не пишется
    Project p = project();
    const Id q = cue(p, 0, 3), m = mask(p), d = drawing(p, 0, 3), n = mask(p);
    CHECK(p.get<Cue>(q)->json()["bind"].isNull());
    WaterMark w = markOf(p); w.on = true; w.text = "Знак"; setMark(p, w);
    CHECK(bindTo(p, {q, d, n, kMark, {4, 1}}, m, 0));
    CHECK(bindOf(p, q).mask == m && bindOf(p, d).mask == m && bindOf(p, n).mask == m && bindOf(p, kMark).mask == m);
    CHECK(!bindOf(p, {4, 1}) && !canBind(p, {4, 1}));      // видео не привязывается
    CHECK(static_cast<const Cue &>(*readObject(Kind::Cue, p.get<Cue>(q)->json())).bind.dump() == p.get<Cue>(q)->bind.dump());
    CHECK(static_cast<const Mask &>(*readObject(Kind::Mask, p.get<Mask>(n)->json())).bind.dump() == p.get<Mask>(n)->bind.dump());
}

// Привязали к уже повёрнутой маске — на этом кадре ничего не сдвинулось
static void tilted() {
    Project p = project();
    const Id m = mask(p), c = cue(p, 0, 10);
    turnMask(p, m, 30, 0);
    CHECK(bindTo(p, {c}, m, sec(2)));
    const auto d = drive(p, c, 2);
    CHECK(d && d->still());
    key(p, m, "place", {.5, .5}, 2);
    key(p, m, "place", {.6, .5}, 4);
    const auto e = drive(p, c, 4);
    CHECK(e && near_(e->turn, 0) && near_(e->size, 1) && at(e->plane(960, 540), 1152, 540, .01));
}

static void motion() {
    Project p = project();
    const Id m = mask(p), q = cue(p, 0, 10);
    key(p, m, "place", {.5, .5}, 0);
    key(p, m, "place", {.6, .4}, 4);
    CHECK(!drive(p, q, 0));
    CHECK(bindTo(p, {q}, m, 0));
    CHECK(drive(p, q, 0)->still());
    auto d = *drive(p, q, 4);
    CHECK(d.level && !d.still() && at(d.plane(100, 100), 292, -8) && at(d.back({292, -8}), 100, 100) && d.size == 1 && d.turn == 0);
    // Поворот и размер — вокруг середины
    key(p, m, "size", {.25, .25}, 0);
    key(p, m, "size", {.5, .5}, 4);
    key(p, m, "turn", {0}, 0);
    key(p, m, "turn", {90}, 4);
    d = *drive(p, q, 4);
    CHECK(d.level && near_(d.size, 2) && near_(d.turn, 90) && at(d.plane(960, 540), 1152, 432) && at(d.plane(1060, 540), 1152, 632));
    // Что повторять
    const auto only = [&](bool place, bool turn, bool size) { changeBind(p, {q}, [&](Bind &b) { b.place = place; b.turn = turn; b.size = size; b.mask = {1, 1}; }); return *drive(p, q, 4); };
    d = only(true, false, false);
    CHECK(at(d.plane(1060, 540), 1252, 432) && bindOf(p, q).mask == m);
    d = only(false, true, false);
    CHECK(at(d.plane(1060, 540), 960, 640));
    d = only(false, false, true);
    CHECK(at(d.plane(1060, 540), 1160, 540));
    d = only(false, false, false);
    CHECK(d.still());
    only(true, true, true);
    // За краем маски — как на краю; маски нет — не привязан, отмена вернёт
    Project shorter = p;
    { Mask s = *p.get<Mask>(m); s.end = sec(3); shorter.put(s); }
    CHECK(at(drive(shorter, q, 9)->plane(960, 540), drive(shorter, q, 2.96)->plane(960, 540).x, drive(shorter, q, 2.96)->plane(960, 540).y));
    Project none = p;
    none.erase<Mask>(m);
    CHECK(!drive(none, q, 4) && bindOf(none, q).mask == m);
    // Замедленное видео: время маски берётся другое
    CHECK(drive(p, q, 4, [](std::int64_t, double) { return std::int64_t(0); })->still());
}

static void lean() {
    Project p = project();
    const Id m = mask(p), q = cue(p, 0, 10);
    freeCorners(p, m);
    key(p, m, "corners", {.4, .4, .6, .4, .6, .6, .4, .6}, 0);
    key(p, m, "corners", {.5, .4, .7, .45, .7, .7, .5, .6}, 4);
    CHECK(bindTo(p, {q}, m, 0));
    auto d = *drive(p, q, 4);
    CHECK(!d.level);
    const double to[]{960, 432, 1344, 486, 1344, 756, 960, 648};
    const double from[]{768, 432, 1152, 432, 1152, 648, 768, 648};
    for (int i = 0; i < 4; ++i) CHECK(at(d.plane(from[i * 2], from[i * 2 + 1]), to[i * 2], to[i * 2 + 1], .01) && at(d.back({to[i * 2], to[i * 2 + 1]}), from[i * 2], from[i * 2 + 1], .01));
    changeBind(p, {q}, [](Bind &b) { b.lean = false; });
    d = *drive(p, q, 4);
    CHECK(d.level && d.turn > 0);
    // Только перспектива: середина на месте, верхняя сторона не повёрнута и той же длины
    changeBind(p, {q}, [](Bind &b) { b.lean = true; b.place = b.turn = b.size = false; });
    d = *drive(p, q, 4);
    const Spot a = d.plane(768, 432), b = d.plane(1152, 432), c = d.plane(1152, 648), e = d.plane(768, 648);
    CHECK(!d.level && near_(a.y, b.y, .01) && near_(b.x - a.x, 384, .01) && near_((a.x + b.x + c.x + e.x) / 4, 960, .01) && near_((a.y + b.y + c.y + e.y) / 4, 540, .01));
    // Сложенная рамка: перспективы не построить, остальное повторяется
    changeBind(p, {q}, [](Bind &x) { x.place = x.turn = x.size = true; });
    key(p, m, "corners", {.5, .4, .7, .4, .5, .6, .7, .6}, 6);
    d = *drive(p, q, 6);
    CHECK(d.level && std::isfinite(d.plane(0, 0).x));
}

static void calm() {
    Project p = project();
    const Id m = mask(p), q = cue(p, 0, 10);
    for (int i = 0; i <= 40; ++i) key(p, m, "place", {.5 + (i % 2 ? .01 : 0), .5}, i * .04);
    CHECK(bindTo(p, {q}, m, 0));
    const auto shake = [&](int calm) {
        changeBind(p, {q}, [&](Bind &b) { b.calm = calm; });
        double least = 1e9, most = -1e9;
        for (int i = 10; i < 30; ++i) { const double x = drive(p, q, i * .04)->plane(0, 0).x; least = std::min(least, x); most = std::max(most, x); }
        return most - least;
    };
    const double none = shake(0), weak = shake(25), middle = shake(50), strong = shake(100);
    CHECK(near_(none, 19.2, .01) && weak < none * .5 && middle < weak && strong < 1);
    // Ровное движение сглаживание не трогает
    Project q2 = project();
    const Id m2 = mask(q2), c2 = cue(q2, 0, 10);
    key(q2, m2, "place", {.3, .5}, 0);
    key(q2, m2, "place", {.7, .5}, 8);
    { Mask x = *q2.get<Mask>(m2); Row r = *x.keys.find("place"); for (AnimKey &k : r.keys) k.ease = Ease::Linear; x.keys.set("place", r); q2.put(x); }
    bindTo(q2, {c2}, m2, 0);
    const double plain = drive(q2, c2, 4)->plane(0, 0).x;
    changeBind(q2, {c2}, [](Bind &b) { b.calm = 100; });
    CHECK(near_(drive(q2, c2, 4)->plane(0, 0).x, plain, .01));
}

static void carry() {
    Project p = project();
    const Id m = mask(p), n = mask(p), d = drawing(p, 0, 10);
    key(p, m, "place", {.5, .5}, 0);
    key(p, m, "place", {.6, .5}, 4);
    key(p, m, "size", {.25, .25}, 0);
    key(p, m, "size", {.5, .5}, 4);
    key(p, m, "turn", {0}, 0);
    key(p, m, "turn", {30}, 4);
    bindTo(p, {n, d}, m, 0);
    const auto own = [&](const Id &id) { const auto x = p.get<Mask>(id); return maskBox(*x, lookOf(*x), sec(4), 1920, 1080); };
    const MaskBox b = carried(own(n), *drive(p, n, 4)), lead = own(m);
    CHECK(!b.free && near_(b.turn, 30) && near_(b.w, 960) && near_(b.cx, 1152));
    for (std::size_t i = 0; i < 4; ++i) CHECK(at(b.at[i], lead.at[i].x, lead.at[i].y, .01));       // копия ведущей лежит точно на ней
    // Рисунок: туда и обратно
    const Canvas c(p);
    const Strokes was = *p.get<Drawing>(d)->strokes, now = carried(was, *drive(p, d, 4), c), home = brought(now, *drive(p, d, 4), c);
    CHECK(near_(now[0].width, 20) && at({now[0].dots[0].x, now[0].dots[0].y}, .6, .5, 1e-6));
    CHECK(near_(home[0].width, 10) && at({home[0].dots[1].x, home[0].dots[1].y}, .6, .5, 1e-9));
}

static void who() {
    Project p = project();
    const Id a = mask(p, 0, 4), b = mask(p, 1, 5), c = mask(p, 2, 6), q = cue(p, 0, 3), late = cue(p, 5, 6);
    CHECK((leadsFor(p, {q}) == std::vector<Id>{a, b, c}) && (leadsFor(p, {a}) == std::vector<Id>{b, c}));
    CHECK(bindTo(p, {b}, a, 0) && bindTo(p, {c}, b, 0) && bindTo(p, {late, q}, a, 0));
    CHECK(leadsFor(p, {a}).empty() && (leadsFor(p, {b}) == std::vector<Id>{a}) && (leadsFor(p, {c}) == std::vector<Id>{a, b}));
    CHECK(!bindTo(p, {a}, c, 0) && !bindTo(p, {a}, a, 0) && !bindOf(p, a));      // по кругу нельзя
    CHECK((ridersOf(p, a) == std::vector<Id>{q, b, late}) && riderCounts(p)[a] == 3 && riderCounts(p)[b] == 1);
    // Тот же ещё раз — ничего не сбрасывает; другой — «Что повторять» остаётся
    changeBind(p, {q}, [](Bind &x) { x.turn = false; x.calm = 25; });
    CHECK(!bindTo(p, {q}, a, sec(2)) && bindTo(p, {q}, b, sec(2)) && !bindOf(p, q).turn && bindOf(p, q).calm == 25 && bindOf(p, q).mask == b);
    CHECK(unbind(p, {q}) && !unbind(p, {q}) && !bindOf(p, q) && p.get<Cue>(q)->bind.isNull());
    // Запертая дорожка
    Track t = *p.get<Track>(p.get<Cue>(late)->track); t.locked = true; p.put(t);
    CHECK(!unbind(p, {late}) && !bindTo(p, {late}, b, 0) && bindOf(p, late).mask == a);
    // Маска едет за маской, а за ней — надпись: надпись берёт только её собственное движение
    Project z = project();
    const Id one = mask(z), two = mask(z), text = cue(z, 0, 10);
    key(z, one, "place", {.5, .5}, 0);
    key(z, one, "place", {.6, .5}, 4);
    bindTo(z, {two}, one, 0);
    bindTo(z, {text}, two, 0);
    CHECK(!drive(z, two, 4)->still() && drive(z, text, 4)->still());
}

static void cutting() {
    Project p = project();
    const Id m = mask(p), early = cue(p, 0, 2), late = cue(p, 6, 9), half = cue(p, 3, 5);
    bindTo(p, {early, late, half}, m, 0);
    Project q = p;
    std::vector<Id> right;
    CHECK(cutPiece(q, m, sec(4), &right) == Cut::Done && right.size() == 1);
    CHECK(bindOf(q, early).mask == m && bindOf(q, late).mask == right[0] && bindOf(q, half).mask == m && bindOf(q, late).was == bindOf(p, late).was);
    // Разрезаны разом и маска, и надпись: каждая половина — за своей
    q = p;
    CHECK(cutAt(q, {m, half}, sec(4)) == Cut::Done);
    Id second, tail;
    q.each<Mask>([&](const Mask &x) { if (!(x.id == m)) second = x.id; });
    q.each<Cue>([&](const Cue &x) { if (x.start == sec(4)) tail = x.id; });
    CHECK(second && tail && bindOf(q, half).mask == m && bindOf(q, tail).mask == second && bindOf(q, late).mask == second);
    // Вырезано время посреди маски
    q = p;
    removeTime(q, sec(2), sec(5));
    second = {};
    q.each<Mask>([&](const Mask &x) { if (!(x.id == m)) second = x.id; });
    CHECK(second && bindOf(q, early).mask == m && bindOf(q, late).mask == second);
}

static void copies() {
    Project p = project();
    const Id m = mask(p, 0, 3), a = cue(p, 0, 2), other = mask(p, 0, 3), b = cue(p, 2, 3);
    bindTo(p, {a}, m, 0);
    bindTo(p, {b}, other, 0);
    const Pasted r = pasteIn(p, copyOut(p, {m, a, b}), sec(5), {});
    int found = 0;
    for (const Id &id : r.pieces) if (const auto c = r.project.get<Cue>(id)) {
        const Bind x = bindOf(r.project, id);
        ++found;
        if (c->start == sec(5)) CHECK(!(x.mask == m) && r.pieces.contains(x.mask));       // маска скопирована вместе с ней
        else CHECK(x.mask == other);
    }
    CHECK(found == 2);
    Project q = p;
    const auto made = copyAbove(q, {m, a}, {});
    for (const Id &id : made) if (q.get<Cue>(id)) CHECK(made.contains(bindOf(q, id).mask));
    CHECK(made.size() == 2 && bindOf(q, a).mask == m);
    // Копия с Alt
    Move move(p, rowsOf(p), {m, a}, m, 0);
    Move::Where w; w.by = sec(4); w.copy = true; w.row = -1;
    const Arranged &out = move.to(w);
    int alone = 0;
    out.project.each<Cue>([&](const Cue &c) { if (!(c.id == a) && !(c.id == b)) { ++alone; CHECK(!(bindOf(out.project, c.id).mask == m) && out.project.get<Mask>(bindOf(out.project, c.id).mask)); } });
    CHECK(alone <= 1);
}

static void frame() {
    Project p = project();
    const Id m = mask(p), d = drawing(p, 0, 10), q = cue(p, 0, 10);
    key(p, m, "place", {.3, .5}, 0);
    key(p, m, "place", {.6, .4}, 4);
    bindTo(p, {d, q}, m, 0);
    const Project z = withFrame(p, 1080, 1920, {});
    CHECK(at(rideOf(z, bindOf(z, q), 0, 1080, 1920)->plane(0, 0), 0, 0, .01));
    // Рисунок на том же месте относительно маски: сдвиг в точках тот же (меньшая сторона не изменилась)
    const Spot was = rideOf(p, bindOf(p, d), sec(4), 1920, 1080)->plane(0, 0), now = rideOf(z, bindOf(z, d), sec(4), 1080, 1920)->plane(0, 0);
    CHECK(at(now, was.x, was.y, .01));
}

static void code() {
    Project p = project();
    const Id m = mask(p), d = drawing(p, 0, 10);
    changeMask(p, m, [](MaskLook &l) { l.way = MaskWay::Lead; l.hides = false; });
    const Grid g(p);
    const Stamp stamp = [](const std::string &f) { return f; };
    const std::string was = pictureCode(p, 10, g, stamp);
    bindTo(p, {d}, m, 0);
    const std::string tied = pictureCode(p, 10, g, stamp);
    key(p, m, "place", {.5, .5}, 0);
    key(p, m, "place", {.6, .5}, 4);
    CHECK(!was.empty() && pictureCode(p, 10, g, stamp) != tied && pictureCode(p, 10, g, stamp) != pictureCode(p, 11, g, stamp));
    unbind(p, {d});
    CHECK(pictureCode(p, 10, g, stamp) == was);            // маска, которая только ведёт, картинку не меняет
}

// Мышь: тянут там, где видно, — на экране уезжает ровно за мышью
static void mouse() {
    for (const bool lean : {false, true}) {
        Project p = project();
        const Id m = mask(p), n = mask(p), other = mask(p), d = drawing(p, 0, 10);
        Media pic; pic.id = {3, 7}; pic.type = int(MediaType::Image); pic.path = "a.png"; p.put(pic);
        Clip k; k.id = {4, 7}; k.track = addTrack(p, TrackType::Image, "Картинки", true); k.media = pic.id; k.length = sec(10); p.put(k);
        CHECK(bindTo(p, {n, d, k.id}, m, 0));
        if (lean) { freeCorners(p, m); key(p, m, "corners", {.375, .375, .625, .375, .625, .625, .375, .625}, 0); key(p, m, "corners", {.4, .3, .75, .36, .7, .7, .38, .6}, 4); }
        else { key(p, m, "place", {.5, .5}, 0); key(p, m, "place", {.55, .45}, 4); key(p, m, "size", {.25, .25}, 0); key(p, m, "size", {.375, .375}, 4); key(p, m, "turn", {0}, 0); key(p, m, "turn", {30}, 4); }
        const std::int64_t t = sec(4);
        const Ride r = *drive(p, n, 4);
        CHECK(r.level != lean && !r.still());
        const Spot own{1000, 500}, seen = r.plane(1000, 500), by = r.shift(own, {30, -20}), moved = r.plane(1000 + by.x, 500 + by.y);
        CHECK(at(moved, seen.x + 30, seen.y - 20) && rideNow(p, p.get<Mask>(other)->bind, t).still() && rideNow(p, p.get<Mask>(n)->bind, t) == r);
        // Маска: рамка видна там, куда её увело; угол и середина идут за мышью; вторая едет на столько же
        const auto box = [&](const Project &q, const Id &id) { const auto x = q.get<Mask>(id); return shownBox(maskBox(*x, lookOf(*x), t, 1920, 1080), rideNow(q, x->bind, t)); };
        const auto middle = [](const MaskBox &b) { Spot s; for (const Spot &c : b.at) { s.x += c.x / 4; s.y += c.y / 4; } return s; };
        const MaskBox b = box(p, n), b2 = box(p, other);
        const MaskReach reach{10, 26, 1920, 1080};
        CHECK(!b.free && hitMask(b, b.at[2].x + 3, b.at[2].y, reach, false, true).what == MaskHit::Corner && hitMask(b, b.at[2].x + 3, b.at[2].y, reach, false, true).corner == 2 && hitMask(b, b.cx, b.cy, reach, false, true).what == MaskHit::Body);
        {
            const Spot c = r.plane(960, 540);
            MaskDrag g(p, {n, other}, n, {MaskHit::Body, -1}, c.x, c.y, t);
            const Project q = g.to({c.x + 60, c.y - 40, false, true});
            const auto x = q.get<Mask>(n);
            const Spot now = rideNow(q, x->bind, t).plane(lookOf(*x).middle.x * 1920, lookOf(*x).middle.y * 1080);
            CHECK(at(now, c.x + 60, c.y - 40, .02) && !g.lineX() && at(middle(box(q, other)), middle(b2).x + 60, middle(b2).y - 40, .02));
            g.to({c.x + 60, c.y - 5, true, true});
            CHECK(at(rideNow(p, p.get<Mask>(n)->bind, t).plane(lookOf(*g.now().get<Mask>(n)).middle.x * 1920, lookOf(*g.now().get<Mask>(n)).middle.y * 1080), c.x + 60, c.y, .02));
            CHECK(same(g.to({c.x, c.y, false, true}), p) || at(middle(box(g.now(), n)), middle(b).x, middle(b).y, .02));
        }
        { MaskDrag g(p, {n}, n, {MaskHit::Corner, 2}, b.at[2].x, b.at[2].y, t); const MaskBox q = box(g.to({b.at[2].x + 25, b.at[2].y + 15}), n); CHECK(at(q.at[2], b.at[2].x + 25, b.at[2].y + 15, .05) && at(q.at[0], b.at[0].x, b.at[0].y, .05)); }
        { MaskDrag g(p, {n}, n, {MaskHit::Lean, 1}, b.at[1].x, b.at[1].y, t); const MaskBox q = box(g.to({b.at[1].x + 25, b.at[1].y - 15}), n); CHECK(q.free && at(q.at[1], b.at[1].x + 25, b.at[1].y - 15, .05) && at(q.at[3], b.at[3].x, b.at[3].y, .05)); }
        if (!lean) { MaskDrag g(p, {n}, n, {MaskHit::Turn, -1}, b.cx + 100, b.cy, t); CHECK(near_(box(g.to({b.cx, b.cy + 100}), n).turn, b.turn + 90, .01)); }
        { Project q = p; CHECK(nudgeMasks(q, {n}, t, 7, -3)); const auto x = q.get<Mask>(n); CHECK(at(r.plane(lookOf(*x).middle.x * 1920, lookOf(*x).middle.y * 1080), r.plane(960, 540).x + 7, r.plane(960, 540).y - 3, .02)); }
        // Карандаш красит там, где видно; за рамку маски, за которой едут, не выходит
        { Project q = p; const Spot dot = r.plane(900, 500); CHECK(penMask(q, n, t, {dot}, 5, true) == Penned::Yes); const auto &s = lookOf(*q.get<Mask>(n)).strokes; CHECK(s.size() == 1 && at(s[0].dots[0], (900 - 720.) / 480, (500 - 405.) / 270, .002)); }
        { Project q = p; const MaskBox a = box(p, m); const auto was = lookOf(*q.get<Mask>(m)).size; CHECK(penMask(q, m, t, {{a.at[2].x + 30, a.at[2].y + 30}}, 20, false) == Penned::Led && lookOf(*q.get<Mask>(m)).size == was); }
        { Project q = p; const MaskBox a = box(p, other); CHECK(penMask(q, other, t, {{a.at[2].x + 30, a.at[2].y + 30}}, 20, false) == Penned::Yes && !(lookOf(*q.get<Mask>(other)).size == lookOf(*p.get<Mask>(other)).size)); }
        // Рисунок
        const auto stroke = [&](const Project &q, int i) { const Dot x = q.get<Drawing>(d)->strokes->front().dots[std::size_t(i)]; return rideNow(q, q.get<Drawing>(d)->bind, t).plane(x.x * 1920, x.y * 1080); };
        const Spot a0 = stroke(p, 0), a1 = stroke(p, 1), mid{(a0.x + a1.x) / 2, (a0.y + a1.y) / 2};
        CHECK(hitDrawing(p, {d}, d, t, mid.x, mid.y, 5).drawing == d && !hitDrawing(p, {d}, d, t, mid.x + 60, mid.y - 90, 5).drawing);
        { Project q = p; CHECK(moveDrawings(q, {d}, d, t, a0.x, a0.y, 40, 25) && at(stroke(q, 0), a0.x + 40, a0.y + 25, .2)); }
        { Project q = p; const InkBox i = shownInk(p, *p.get<Drawing>(d), t); const Dot c3 = cornerOf(i, 3), c0 = cornerOf(i, 0); const Spot from{c3.x, c3.y}, to{2 * c3.x - c0.x, 2 * c3.y - c0.y};
          CHECK(hitDrawing(p, {d}, d, t, from.x, from.y, 5).corner == 3 && growDrawings(q, {d}, d, 3, t, from.x, from.y, to.x, to.y));
          const auto &z = q.get<Drawing>(d)->strokes->front().dots; CHECK(near_(z[1].x - z[0].x, .2, .002) && (lean || (near_(stroke(q, 1).x - c0.x, 2 * (a1.x - c0.x), .5) && near_(stroke(q, 1).y - c0.y, 2 * (a1.y - c0.y), .5)))); }
        { Project q = p; CHECK(eraseAt(q, a1.x / 1920, a1.y / 1080, 12, t) && at(stroke(q, 0), a0.x, a0.y, .2)); Project z = p; CHECK(!eraseAt(z, .52, .5, 5, t)); }
        { Project q = p; const Spot s = r.plane(700, 300); CHECK(!addStrokes(q, {{"#00ff00", 10, false, false, 0, {{s.x / 1920, s.y / 1080, 1}, {s.x / 1920, s.y / 1080, 1}}}}, d, t).made); const Dot x = q.get<Drawing>(d)->strokes->back().dots[0]; CHECK(near_(x.x * 1920, 700, .1) && near_(x.y * 1080, 300, .1)); }
        // Знак: там, где маски нет, — на своём месте
        { Project q = p; Mask x = *q.get<Mask>(m); x.start = sec(2); x.end = sec(6); q.put(x); WaterMark w = markOf(q); w.on = true; w.text = "Знак"; setMark(q, w); bindTo(q, {kMark}, m, sec(2)); w = markOf(q);
          CHECK(markRides(q, w, sec(2)) && markRides(q, w, t) && !markRides(q, w, sec(1)) && !markRides(q, w, sec(6)) && led(q).contains(kMark) && led(q).contains(n) && !led(q).contains(m));
          w.corners = true; CHECK(!markRides(q, w, t)); }
        // Картинка
        const auto frame = [&](const Project &q) { const auto c = q.get<Clip>(k.id); return carried(frameBox(*q.settings(), placementAt(*c, t), 1), rideNow(q, c->bind, t)); };
        const FrameBox f = frame(p);
        { PlaceDrag g(p, k.id, {GripHit::Body, -1}, 1, f.cx, f.cy, t); const FrameBox q = frame(g.to({f.cx + 33, f.cy + 12, false, true})); CHECK(near_(q.cx, f.cx + 33, .05) && near_(q.cy, f.cy + 12, .05) && !g.lineX()); }
        { PlaceDrag g(p, k.id, {GripHit::Corner, 2}, 1, f.x[2], f.y[2], t); const Spot half = r.plane((r.back({f.x[2], f.y[2]}).x + 960) / 2, (r.back({f.x[2], f.y[2]}).y + 540) / 2); const FrameBox q = frame(g.to({half.x, half.y, false, false})); CHECK(near_(q.x[2], half.x, .1) && near_(q.y[2], half.y, .1)); }
    }
}

int main() {
    record();
    motion();
    tilted();
    lean();
    calm();
    carry();
    who();
    cutting();
    copies();
    frame();
    code();
    mouse();
    std::printf("Проверок: %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
