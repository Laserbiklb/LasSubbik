// Маски: запись, край по точкам, мягкий край, ключи, новая маска, карандаш, углы, сетка, мышь, размер кадра.
#include "keyrules.h"
#include "lsub.h"
#include "mask.h"
#include "montage.h"
#include "reframe.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace core;
static int total = 0, failed = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
static std::int64_t sec(double s) { return std::int64_t(std::llround(s * double(kFlicks))); }
static bool near_(double a, double b, double by = 1e-4) { return std::abs(a - b) <= by; }
static const Id kClip{4, 1};

static Project project(double clip = 10) {
    Project p;
    ProjectSettings s; s.fpsNum = 25; s.fpsDen = 1; p.put(s);
    const Id video = addTrack(p, TrackType::Video, "Видео", true);
    Media m; m.id = {3, 1}; m.path = "a.mp4"; m.duration = sec(20); p.put(m);
    Clip c; c.id = kClip; c.track = video; c.media = m.id; c.length = sec(clip); p.put(c);
    return p;
}
static Id mask(Project &p, double x0 = .25, double y0 = .25, double x1 = .75, double y1 = .75, double at = 0, MaskForm f = MaskForm::Rect) { return addMask(p, {f, {x0, y0}, {x1, y1}, {}}, sec(at)); }
static MaskLook look(const Project &p, const Id &id) { return lookOf(*p.get<Mask>(id)); }
static MaskBox box(const Project &p, const Id &id, double at = 0) { const auto m = p.get<Mask>(id); return maskBox(*m, lookOf(*m), sec(at), 1920, 1080); }
static double area(const MaskCover &c) { double s = 0; for (const auto v : c.a) s += v / 65535.; return s * c.step * c.step; }
static bool same(const MaskBox &a, const MaskBox &b, double by = .05) { for (std::size_t i = 0; i < 4; ++i) if (!near_(a.at[i].x, b.at[i].x, by) || !near_(a.at[i].y, b.at[i].y, by)) return false; return true; }

static void record() {
    MaskLook l;
    l.form = MaskForm::Poly;
    l.points = {{0, 0}, {1, .5}, {.3, 1}};
    l.middle = {.4, .6};
    l.size = {.3, .1};
    l.turn = 725.5;
    l.strokes = {{true, .1, .2, {{.5, .5}, {.6, .7}}}};
    l.mesh.split(.4, .5);
    l.way = MaskWay::Color;
    l.color = "#11223344";
    l.soft = 6;
    l.on = false;
    l.hides = false;
    l.text = "Привет";
    l.number = 3;
    Mask m;
    setLook(m, l);
    const MaskLook r = lookOf(m);
    CHECK(r.form == l.form && r.points == l.points && r.middle == l.middle && r.size == l.size && r.turn == 725.5 && r.strokes == l.strokes && r.mesh.us.size() == 3);
    CHECK(r.way == l.way && r.color == l.color && r.soft == 6 && !r.on && !r.hides && r.text == l.text && r.number == 3 && r.strength == 30);
    // Испорченная запись — обычная маска
    Json bad;
    CHECK(Json::parse(R"({"form":"poly","points":[1],"x":"а","w":-5,"corners":[1,2],"strokes":[{"rx":1}],"mesh":7})", bad));
    m.shape = bad;
    Json::parse(R"({"strength":1e9,"color":"красный","way":5})", m.fill);
    const MaskLook b = lookOf(m);
    CHECK(b.form == MaskForm::Rect && b.size.x == .01 && !b.corners && b.strokes.empty() && b.strength == 400 && b.color == "#000000" && b.way == MaskWay::Blur && b.on);
}

static void edges() {
    MaskLook l;
    l.middle = {.5, .5};
    l.size = {100.5 / 1920, 50.25 / 1080};
    Mask m;
    const MaskBox b = maskBox(m, l, 0, 1920, 1080);
    MaskCover c = coverOf(l, b, 1920, 1080, false);
    CHECK(c.straight() && near_(area(c), 100.5 * 50.25, .05) && c.at(960, 540) == 1 && c.at(908.5, 540.5) == 0 && near_(c.at(909.5, 540.5), .25, .001));
    l.form = MaskForm::Oval;
    c = coverOf(l, b, 1920, 1080, false);
    CHECK(near_(area(c), 3.14159265 * 100.5 * 50.25 / 4, 4));
    // Поворот площади не меняет, а край на каждой строке — по площади, без лесенки
    l.form = MaskForm::Rect;
    l.turn = 33;
    c = coverOf(l, maskBox(m, l, 0, 1920, 1080), 1920, 1080, false);
    CHECK(near_(area(c), 100.5 * 50.25, .2));
    int half = 0;
    for (const auto v : c.a) half += v > 0 && v < 65535;
    CHECK(half > 200 && half < 700);
    // За кадром ничего не считается
    l.turn = 0;
    l.middle = {0, 0};
    c = coverOf(l, maskBox(m, l, 0, 1920, 1080), 1920, 1080, false);
    CHECK(c.w == 51 && c.h == 26 && near_(area(c), 100.5 * 50.25 / 4, .05));
    l.middle = {-3, 0};
    CHECK(coverOf(l, maskBox(m, l, 0, 1920, 1080), 1920, 1080, false).a.empty() && coverOf(l, maskBox(m, l, 0, 1920, 1080), 1920, 1080, true).a.empty());
    // Контур-восьмёрка закрыт в обеих половинах
    l.middle = {.5, .5};
    l.size = {.1, .1};
    l.form = MaskForm::Poly;
    l.points = {{0, 0}, {1, 1}, {1, 0}, {0, 1}};
    c = coverOf(l, maskBox(m, l, 0, 1920, 1080), 1920, 1080, false);
    CHECK(near_(area(c), 192 * 108 / 2., 3));
}

static void soft() {
    MaskLook l;
    l.size = {400. / 1920, 200. / 1080};
    l.soft = 20;
    Mask m;
    const MaskBox b = maskBox(m, l, 0, 1920, 1080);
    const MaskCover c = coverOf(l, b, 1920, 1080, true);
    CHECK(near_(softDots(l, 1920, 1080), 20) && near_(softDots(l, 960, 540), 10) && near_(softDots(l, 1080, 1920), 20));
    CHECK(near_(c.at(960, 540), 1) && c.at(760 + 20, 540) > .45 && c.at(760 + 20, 540) < .55 && c.at(761, 540) < .05 && c.at(758, 540) == 0);        // наружу не расползается
    double was = 0;
    bool up = true;
    for (int x = 760; x < 860; ++x) { const double v = c.at(x + .5, 540); up = up && v >= was - 1e-4; was = v; }
    CHECK(up);
    // Повёрнутая — тот же край в своей рамке
    MaskLook t = l;
    t.turn = 90;
    const MaskCover d = coverOf(t, maskBox(m, t, 0, 1920, 1080), 1920, 1080, true);
    CHECK(d.a == c.a && near_(d.at(960, 540 - 200 + 20), c.at(780, 540), .02));
    // Очень мягкий край считается мельче, но так же
    l.size = {1, 1};
    l.soft = 200;
    const MaskCover e = coverOf(l, maskBox(m, l, 0, 1920, 1080), 1920, 1080, true);
    CHECK(e.step > 8 && e.at(960, 540) > .99 && near_(e.at(200, 540), .5, .03));
    l.corners = Corners{Spot{.2, .2}, {.8, .3}, {.7, .9}, {.1, .8}};
    l.soft = 10;
    const MaskCover f = coverOf(l, maskBox(m, l, 0, 1920, 1080), 1920, 1080, true);
    CHECK(f.turn == 0 && near_(f.at(860, 600), 1) && f.at(200, 230) < .01);
}

static void fresh() {
    Project p = project();
    const Id a = mask(p);
    const auto m = p.get<Mask>(a);
    CHECK(m && m->start == 0 && m->end == sec(3) && near_(look(p, a).size.x, .5) && look(p, a).way == MaskWay::Blur && look(p, a).strength == 30 && look(p, a).soft == 0 && look(p, a).number == 0);
    const auto lane = p.get<Track>(m->track);
    CHECK(lane->type == int(TrackType::Mask) && lane->order < p.get<Track>(p.get<Clip>(kClip)->track)->order);
    const Id b = mask(p, .1, .1, .2, .2, 1), c = mask(p, .1, .1, .2, .2, 5);
    CHECK(!(p.get<Mask>(b)->track == m->track) && p.get<Mask>(c)->track == m->track);
    CHECK(look(p, b).number == 1 && look(p, c).number == 2 && maskNumbers(p)[c] == 2);
    // Имя без разбора формы — то же, что и с ним
    {
        Mask x = *p.get<Mask>(c);
        MaskLook l = lookOf(x);
        l.way = MaskWay::Color; l.text = "Вывеска"; l.on = false; l.number = 7;
        setLook(x, l);
        const MaskLook t = titleOf(x), whole = lookOf(x);
        CHECK(t.way == MaskWay::Color && t.text == "Вывеска" && !t.on && t.number == 7 && whole.way == t.way && whole.text == t.text && whole.on == t.on && whole.number == t.number);
    }
    CHECK(p.get<Mask>(mask(p, .1, .1, .2, .2, 8))->end == sec(10) && p.get<Mask>(mask(p, .1, .1, .2, .2, 9.8))->end == sec(12.8));
    CHECK(!mask(p, .1, .1, .105, .5) && !addMask(p, {MaskForm::Poly, {}, {}, {{0, 0}, {1, 1}}}, 0));
    const Id thin = addMask(p, {MaskForm::Poly, {}, {}, {{.1, .5}, {.5, .5}, {.9, .5}}}, 0);
    CHECK(thin && near_(look(p, thin).size.y, .01) && near_(look(p, thin).points[1].x, .5));
    // Кадр конца не закрыт; скрытая дорожка и выключенная маска не видны
    Project q = project();
    const Id x = mask(q);
    CHECK(masksAt(q, 0).size() == 1 && masksAt(q, sec(3) - 1).size() == 1 && masksAt(q, sec(3)).empty());
    changeMask(q, x, [](MaskLook &l) { l.on = false; });
    CHECK(masksAt(q, 0).empty() && masksAt(q, 0, true).size() == 1);
    changeMask(q, x, [](MaskLook &l) { l.on = true; l.way = MaskWay::Lead; l.hides = false; });
    CHECK(masksAt(q, 0).empty());
    Track t = *q.get<Track>(q.get<Mask>(x)->track);
    t.locked = true;
    q.put(t);
    changeMask(q, x, [](MaskLook &l) { l.soft = 9; });
    CHECK(look(q, x).soft == 0);
    // Копия получает свой номер
    Project z = project();
    const Id one = mask(z);
    const Pasted d = duplicate(z, {one});
    std::set<int> numbers;
    for (const auto &[id, n] : maskNumbers(d.project)) numbers.insert(n);
    CHECK(numbers == std::set<int>({0, 1}));
}

static void keys() {
    Project p = project();
    const Id a = mask(p);
    placeMask(p, a, "place", {{.4, .5}, {}}, sec(1));
    CHECK(p.get<Mask>(a)->keys.empty() && near_(look(p, a).middle.x, .4));        // ключей нет — двигается вся
    CHECK(keyHere(p, a, 0) && p.get<Mask>(a)->keys.names().size() == 3 && keyedHere(p, *p.get<Mask>(a), 0));
    placeMask(p, a, "place", {{.8, .5}, {}}, sec(2), true);
    CHECK(near_(box(p, a, 1).cx, .6 * 1920, .5) && near_(box(p, a, 0).cx, .4 * 1920, .5) && keyFrames(p, *p.get<Mask>(a)).size() == 2);
    placeMask(p, a, "place", {{.7, .5}, {}}, sec(1));                                // между ключами — сдвигаются все
    CHECK(near_(box(p, a, 0).cx, .5 * 1920, .5) && near_(box(p, a, 2).cx, .9 * 1920, .5));
    setEase(p, a, 0, Ease::Hold, {}, false);
    CHECK(near_(box(p, a, 1.9).cx, .5 * 1920, .5) && easeAt(p, *p.get<Mask>(a), 0).ease == Ease::Hold);
    CHECK(keyPlace(p, *p.get<Mask>(a), sec(99)) == sec(3));                           // и на кадре конца
    Project q = p;
    dropMaskKeys(q, a, sec(2));
    CHECK(q.get<Mask>(a)->keys.empty() && near_(box(q, a, 0).cx, .9 * 1920, .5));
    // Отдельные углы: на ключах место то же
    q = p;
    placeMask(q, a, "turn", {{30}, {}}, sec(1));
    const MaskBox b0 = box(q, a, 0), b2 = box(q, a, 2);
    freeCorners(q, a);
    CHECK(look(q, a).corners && q.get<Mask>(a)->keys.names() == std::vector<std::string>{"corners"} && same(box(q, a, 0), b0) && same(box(q, a, 2), b2) && easeAt(q, *q.get<Mask>(a), 0).ease == Ease::Hold);
    placeMask(q, a, "place", {{0, 0}, {}}, 0);
    CHECK(same(box(q, a, 0), b0));                                                       // у маски с углами своего места нет
    straighten(q, a);
    CHECK(!look(q, a).corners && box(q, a, 0).turn == 0 && near_(box(q, a, 0).cx, b0.cx, .1) && box(q, a, 0).w > b0.w && q.get<Mask>(a)->keys.names().size() == 2);
    dropKeysAt(q, a, 0);
    dropKeysAt(q, a, sec(2));
    CHECK(q.get<Mask>(a)->keys.empty() && near_(box(q, a, 0).cx, .9 * 1920, .5));
}

static double coverAt(const Project &p, const Id &id, double x, double y, double at = 0) { const auto m = p.get<Mask>(id); const MaskLook l = lookOf(*m); return coverOf(l, maskBox(*m, l, sec(at), 1920, 1080), 1920, 1080, false).at(x, y); }
static void pencil() {
    for (const double turn : {0., 40.}) for (const MaskForm f : {MaskForm::Rect, MaskForm::Oval}) {
        Project p = project();
        const Id a = mask(p, .4, .4, .6, .6, 0, f);
        placeMask(p, a, "turn", {{turn}, {}}, 0);
        const double inside = coverAt(p, a, 960, 540);
        CHECK(penMask(p, a, 0, {{900.5, 540.5}, {1000.5, 540.5}}, 10, true) == Penned::Yes && inside == 1 && coverAt(p, a, 950.5, 540.5) == 0 && near_(coverAt(p, a, 950.5, 549.5), 0, .02) && near_(coverAt(p, a, 950.5, 552.5), 1, .02));
        const Project was = p;
        // За рамкой: рамка расширилась, прежнее осталось на месте
        CHECK(penMask(p, a, 0, {{1300.5, 540.5}, {1400.5, 700.5}}, 20, false) == Penned::Yes && look(p, a).form == MaskForm::Poly && coverAt(p, a, 1350.5, 620.5) == 1 && near_(box(p, a).turn, turn));
        double worst = 0;
        for (int y = 420; y < 670; y += 7) for (int x = 720; x < 1180; x += 7) worst = std::max(worst, std::abs(coverAt(p, a, x + .5, y + .5) - coverAt(was, a, x + .5, y + .5)));
        CHECK(worst < (f == MaskForm::Oval ? .35 : .05));
    }
    // С ключами: рамка расширяется на каждом
    Project p = project();
    const Id a = mask(p, .4, .4, .6, .6);
    keyHere(p, a, 0);
    placeMask(p, a, "place", {{.3, .3}, {}}, sec(2), true);
    placeMask(p, a, "turn", {{90}, {}}, sec(2), true);
    penMask(p, a, 0, {{1250.5, 540.5}}, 20, false);
    CHECK(coverAt(p, a, 1250.5, 540.5) == 1 && near_(coverAt(p, a, 576.5, 324 + 290.5, 2), 1, .02));      // через 2 с повёрнута на четверть
    // Сетка
    Project q = project();
    const Id b = mask(q, .4, .4, .6, .6);
    changeMask(q, b, [](MaskLook &l) { pullPin(l.mesh, 5, .4, .45); });
    CHECK(look(q, b).mesh.bent() && penMask(q, b, 0, {{1150, 540}, {1300, 540}}, 20, false) == Penned::Clipped && coverAt(q, b, 1250, 540) == 0);
    // Далеко утянутая точка останавливается: лист цел
    changeMask(q, b, [](MaskLook &l) { pullPin(l.mesh, 0, 5, 5); });
    const Mesh m = look(q, b).mesh;
    CHECK(m.point(0).x < 1 && m.point(0).x > .05 && look(q, b).strokes.size() == 1);
    {   // За рамку — можно: чёткий и мягкий край, повёрнутая, и лист за любое место
        for (const double soft : {0., 6.}) for (const double turn : {0., 30.}) {
            Project o = project();
            const Id c = mask(o, .4, .4, .6, .6);
            changeMask(o, c, [&](MaskLook &l) { l.soft = soft; l.turn = turn; });
            const MaskBox frame = box(o, c);
            const auto spot = [&](double u, double v) { return onMask(frame, Mesh(), u, v); };
            const auto seen = [&](double u, double v) { const Spot s = spot(u, v); return coverAt(o, c, s.x, s.y); };
            CHECK(seen(1.3, .5) < .01 && !spills(look(o, c).mesh));
            changeMask(o, c, [](MaskLook &l) { for (const int i : {3, 15}) pullPin(l.mesh, i, 1.8, i == 3 ? 0. : 1.); for (const int i : {7, 11}) pullPin(l.mesh, i, 1.8, i == 7 ? 1. / 3 : 2. / 3); });
            CHECK(spills(look(o, c).mesh) && seen(1.3, .5) > .9 && seen(2.1, .5) < .01 && seen(-.2, .5) < .01);
            double u = 0, v = 0;
            CHECK(inMask(frame, look(o, c).mesh, spot(1.5, .5), u, v) && u > .5 && u < 1 && std::abs(v - .5) < .05 && !inMask(frame, look(o, c).mesh, spot(2.2, .5), u, v));
            straighten(o, c);
            changeMask(o, c, [](MaskLook &l) { pullLeaf(l.mesh, .5, 0, {0, -.4}); });
            const Spot top = look(o, c).mesh.at(.5, 0);
            CHECK(std::abs(top.x - .5) < 1e-6 && std::abs(top.y + .4) < 1e-6 && seen(.5, -.15) > .9);
            changeMask(o, c, [](MaskLook &l) { pullLeaf(l.mesh, .5, 0, {0, 50}); });       // далеко внутрь — лист цел
            CHECK(look(o, c).mesh.at(.5, 0).y < 1);
        }
        Mesh z;
        CHECK(z.knot(0) && z.knot(3) && z.knot(15) && !z.knot(1) && !z.knot(5) && z.split(.5, .5) && z.knot(24) && z.extra(24));
    }
    straighten(q, b);
    CHECK(!look(q, b).mesh.bent());
}

// Настройки другой маски: без формы и вместе с ней; место и движение свои
static void dressing() {
    Project p = project();
    const Id a = mask(p, .1, .1, .3, .2, 0, MaskForm::Oval), b = mask(p, .5, .5, .9, .8);
    changeMask(p, a, [](MaskLook &l) { l.way = MaskWay::Color; l.color = "#ff0000"; l.strength = 70; l.soft = 12; l.turn = 25; pullPin(l.mesh, 0, -.3, -.2); });
    placeMask(p, b, "place", {{.4, .4}, {}}, sec(1), true);
    placeMask(p, b, "place", {{.6, .6}, {}}, sec(3), true);
    const MaskLook from = look(p, a), before = look(p, b);
    Project q = p;
    CHECK(!sameShape(from, before) && dressMask(q, b, from, false));
    MaskLook n = look(q, b);
    CHECK(n.way == MaskWay::Color && n.color == "#ff0000" && n.strength == 70 && n.soft == 12 && n.form == before.form && n.size == before.size && n.turn == before.turn && n.mesh == before.mesh && !dressMask(q, b, from, false));
    q = p;
    CHECK(dressMask(q, b, from, true));
    n = look(q, b);
    CHECK(sameShape(n, from) && n.middle == before.middle && q.get<Mask>(b)->keys.find("place") && n.way == MaskWay::Color && look(q, a) == from);
    // Отдельные углы: форма едет по тем же точкам
    MaskLook lean = from;
    lean.corners = Corners{Spot{.1, .1}, {.3, .12}, {.28, .3}, {.12, .28}};
    q = p;
    CHECK(dressMask(q, b, lean, true) && look(q, b).corners && q.get<Mask>(b)->keys.find("corners") && !q.get<Mask>(b)->keys.find("place"));
    const auto middle = [&](double at) { const MaskBox k = maskBox(*q.get<Mask>(b), lookOf(*q.get<Mask>(b)), sec(at), 1, 1); return Spot{k.cx, k.cy}; };
    CHECK(near_(middle(1).x, .4) && near_(middle(1).y, .4) && near_(middle(3).x, .6) && near_(middle(3).y, .6));
    CHECK(dressMask(q, b, from, true) && !look(q, b).corners);
    Track t = *q.get<Track>(q.get<Mask>(b)->track);
    t.locked = true;
    q.put(t);
    CHECK(!dressMask(q, b, before, true));
}

static void mouse() {
    Project p = project();
    const Id a = mask(p, .4, .4, .6, .6), b = mask(p, .1, .1, .2, .3);
    const MaskBox k = box(p, a);
    const MaskReach r{10, 26, 1920, 1080};
    using H = MaskHit;
    CHECK(hitMask(k, 960, 540, r, false, true).what == H::Body && hitMask(k, 960, 432 - 26, r, false, true).what == H::Turn && hitMask(k, 1152, 648, r, false, true).corner == 2 && hitMask(k, 1152, 540, r, false, true).what == H::Side && hitMask(k, 1152, 540, r, false, true).corner == 1);
    CHECK(hitMask(k, 1300, 540, r, false, true).what == H::None && hitMask(k, 1152, 648, r, true, true).what == H::Lean && hitMask(k, 1152, 648, r, false, false).what == H::Body);
    {   // перенос обеих, магнит — по взятой
        MaskDrag d(p, {a, b}, a, {H::Body, -1}, 960, 540, 0);
        const Project &n = d.to({1060, 640, false, true});
        CHECK(near_(box(n, a).cx, 1060, .01) && near_(box(n, b).cx, 388, .02) && near_(box(n, b).cy, 316, .02) && !d.lineX());
        d.to({970, 700, false, true});
        CHECK(near_(box(d.now(), a).cx, 960) && d.lineX() && !d.lineY());
        d.to({1060, 560, true, false});
        CHECK(near_(box(d.now(), a).cx, 1060, .01) && near_(box(d.now(), a).cy, 540));
    }
    {   // угол: противоположный стоит и у повёрнутой
        placeMask(p, a, "turn", {{30}, {}}, 0);
        const MaskBox was = box(p, a);
        MaskDrag d(p, {a, b}, a, {H::Corner, 2}, was.at[2].x, was.at[2].y, 0);
        const MaskBox now = box(d.to({was.at[2].x + 60, was.at[2].y + 50, false, false}), a);
        CHECK(near_(now.at[0].x, was.at[0].x, .05) && near_(now.at[0].y, was.at[0].y, .05) && near_(now.at[2].x, was.at[2].x + 60, .05) && now.turn == 30);
        CHECK(near_(box(d.now(), b).cx, box(p, b).cx) && box(d.now(), b).w > box(p, b).w);
        MaskDrag s(p, {a, b}, a, {H::Side, 1}, 0, 0, 0);
        const MaskBox wide = box(s.to({std::cos(.5235987756) * 40, std::sin(.5235987756) * 40, false, false}), a);
        CHECK(near_(wide.w, was.w + 40, .05) && near_(wide.h, was.h, .05) && near_(wide.at[3].x, was.at[3].x, .05) && same(box(s.now(), b), box(p, b)));
        d.to({-9000, -9000, false, false});
        CHECK(near_(box(d.now(), a).w, 19.2, .05) && near_(box(d.now(), a).h, 10.8, .05));
        MaskDrag t(p, {a, b}, a, {H::Turn, -1}, was.cx + 100, was.cy, 0);
        t.to({was.cx, was.cy + 100, false, true});
        CHECK(near_(box(t.now(), a).turn, 120, .01) && near_(box(t.now(), b).turn, 90, .01));
        t.to({was.cx + 100, was.cy + 12, true, true});
        CHECK(near_(box(t.now(), a).turn, 30, .01));
    }
    {   // перспектива включается, только когда угол сдвинут
        const MaskBox was = box(p, b);
        MaskDrag d(p, {b}, b, {H::Lean, 1}, was.at[1].x, was.at[1].y, 0);
        CHECK(!look(d.to({was.at[1].x, was.at[1].y}), b).corners && look(d.to({was.at[1].x + 50, was.at[1].y + 20}), b).corners);
        const MaskBox now = box(d.now(), b);
        CHECK(near_(now.at[1].x, was.at[1].x + 50, .05) && near_(now.at[3].x, was.at[3].x, .05) && now.free);
        double u = 0, v = 0;
        const Spot s = onMask(now, {}, .3, .6);
        CHECK(inMask(now, {}, s, u, v) && near_(u, .3) && near_(v, .6));
        const Project q = d.now();
        MaskDrag m(q, {b}, b, {H::Body, -1}, 0, 0, 0);
        CHECK(near_(box(m.to({10, 5, false, false}), b).at[1].x, now.at[1].x + 10, .05));
    }
    Project n = p;
    CHECK(nudgeMasks(n, {b}, 0, 10, 0) && near_(box(n, b).cx, box(p, b).cx + 10, .05));
}

static void frame() {
    Project p = project();
    const Id a = mask(p, .4, .4, .6, .6);
    keyHere(p, a, 0);
    placeMask(p, a, "turn", {{45}, {}}, 0);
    const MaskBox was = box(p, a);
    const Project q = withFrame(p, 1080, 1920);
    const auto m = q.get<Mask>(a);
    const MaskBox now = maskBox(*m, lookOf(*m), 0, 1080, 1920);
    CHECK(near_(now.w, was.w, .1) && near_(now.h, was.h, .1) && now.turn == 45 && near_(now.cx, 540, .1) && near_(now.cy, 960, .1));
}

static void turning() {
    Project p = project();
    const Id a = mask(p, .3, .3, .5, .6);
    turnMask(p, a, 30, 0);
    CHECK(near_(box(p, a).turn, 30, .01));
    const MaskBox b = box(p, a);
    freeCorners(p, a);
    turnMask(p, a, 90, 0);
    const MaskBox now = box(p, a);
    CHECK(now.free && near_(std::remainder(now.turn - 90, 360), 0, .05) && near_(now.cx, b.cx, .05) && near_(now.cy, b.cy, .05));
    // Полные обороты, накрученные ключами, остаются
    const Id c = mask(p, .1, .1, .2, .2);
    placeMask(p, c, "turn", {{725}, {}}, 0);
    turnMask(p, c, 10, 0);
    CHECK(near_(box(p, c).turn, 730, .01));
    CHECK(wayOf(*p.get<Mask>(c)) == MaskWay::Blur);
    changeMask(p, c, [](MaskLook &l) { l.way = MaskWay::Lead; });
    CHECK(wayOf(*p.get<Mask>(c)) == MaskWay::Lead);
}

// Ровная перспектива: сосед по верхней стороне идёт навстречу, остальные стоят
static void evenLean() {
    Project p;
    Track lane; lane.id = {8, 1}; lane.type = int(TrackType::Mask); p.put(lane);
    Mask m; m.id = {8, 3}; m.track = lane.id; m.end = kFlicks; p.put(m);
    const double w = p.settings()->width, h = p.settings()->height;
    const MaskBox b = maskBox(m, lookOf(m), 0, w, h);
    MaskDrag d(p, {m.id}, m.id, {MaskHit::Lean, 0}, b.at[0].x, b.at[0].y, 0, false);
    const Project q = d.to({b.at[0].x + 30, b.at[0].y + 4, false, false, true});
    const auto k = q.get<Mask>(m.id);
    const MaskBox z = maskBox(*k, lookOf(*k), 0, w, h);
    CHECK(std::abs(z.at[0].x - b.at[0].x - 30) < .5 && std::abs(z.at[1].x - b.at[1].x + 30) < .5 && std::abs(z.at[0].y - b.at[0].y) < .5 && std::abs(z.at[2].x - b.at[2].x) < .5 && std::abs(z.at[3].y - b.at[3].y) < .5);
}

// «Стереть» и невидимую маску под карандашом видно цветом, форма та же; остальные — как есть
static void veils() {
    Project p;
    Track lane; lane.id = {8, 1}; lane.type = int(TrackType::Mask); p.put(lane);
    for (const MaskWay w : {MaskWay::Erase, MaskWay::Lead, MaskWay::Blur, MaskWay::Color}) {
        Mask m; m.id = {8, 2}; m.track = lane.id; m.end = kFlicks;
        MaskLook l = lookOf(m); l.way = w; l.soft = 7; setLook(m, l);
        p.put(m);
        Project q = p;
        veilMask(q, m.id);
        const MaskLook z = lookOf(*q.get<Mask>(m.id));
        const bool own = w == MaskWay::Erase || w == MaskWay::Lead;
        CHECK(own ? z.way == MaskWay::Color && z.color == kVeil && z.soft == 7 && z.form == l.form : same(p, q));
    }
}

int main() {
    veils(); evenLean();
    turning();
    record();
    edges();
    soft();
    fresh();
    keys();
    pencil();
    dressing(); mouse();
    frame();
    std::printf("Проверок: %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
