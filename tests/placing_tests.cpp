// Место клипа в кадре: рамка, ручки, магнит, «Заменить».
#include "placing.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace core;
using Hit = GripHit;
static std::int64_t sec(double s) { return std::int64_t(std::llround(s * double(kFlicks))); }
static bool close(double a, double b, double by = 1e-6) { return std::abs(a - b) < by; }
static const Id kClip{1, 1}, kSound{1, 2};

static Project project(int w = 1920, int h = 1080) {
    Project p;
    ProjectSettings s; s.width = w; s.height = h; p.put(s);
    for (int i = 0; i < 2; ++i) { Track t; t.id = {2, std::uint64_t(i + 1)}; t.type = i; p.put(t); }
    Media m; m.id = {3, 1}; m.path = "a.mp4"; m.duration = sec(20); p.put(m);
    Clip c; c.id = kClip; c.track = {2, 1}; c.media = m.id; c.link = {4, 1}; c.start = sec(10); c.length = sec(5); c.in = sec(2); p.put(c);
    c.id = kSound; c.track = {2, 2}; p.put(c);
    return p;
}
static Clip get(const Project &p, const Id &id = kClip) { return *p.get<Clip>(id); }

static void boxes() {
    ProjectSettings s;                                     // 1920×1080
    FrameBox b = frameBox(s, {}, 16. / 9);
    CHECK(close(b.x[0], 0) && close(b.y[0], 0) && close(b.x[2], 1920) && close(b.y[2], 1080));
    b = frameBox(s, {}, 9. / 16);
    CHECK(close(b.w, 607.5) && close(b.h, 1080) && close(fillSize(s, 9. / 16), 1920 / 607.5) && close(fillSize(s, 16. / 9), 1));
    b = frameBox(s, {.5, 90, 100, -50}, 16. / 9);
    CHECK(close(b.cx, 1060) && close(b.cy, 490) && close(b.x[0], 1060 + 270) && close(b.y[0], 490 - 480));       // верхний левый ушёл вправо вверх
    Placement cut; cut.left = .25; cut.bottom = .5;
    b = frameBox(s, cut, 16. / 9);
    CHECK(close(b.x[0], 480) && close(b.y[2], 540) && close(b.cx, 960));
    CHECK(fitOf(s, {}, 1) == Fit::Whole && fitOf(s, {fillSize(s, 1)}, 1) == Fit::Fill && fitOf(s, {1, 5}, 1) == Fit::Own && fitOf(s, {1, 0, 20}, 1) == Fit::Own && fitOf(s, {1.2}, 1) == Fit::Own);
    // Ручка поворота: у полного кадра — внутри
    double x, y;
    turnGrip(frameBox(s, {}, 16. / 9), 1920, 1080, 40, x, y);
    CHECK(close(x, 960) && close(y, 40));
    b = frameBox(s, {.5}, 16. / 9);
    turnGrip(b, 1920, 1080, 40, x, y);
    CHECK(close(y, 230));
    CHECK(gripHit(b, 1920, 1080, 960, 232, 12, 40).what == Hit::Turn && gripHit(b, 1920, 1080, 485, 275, 12, 40).corner == 0 && gripHit(b, 1920, 1080, 1440, 810, 12, 40).corner == 2);
    CHECK(gripHit(b, 1920, 1080, 700, 500, 12, 40).what == Hit::Body && gripHit(b, 1920, 1080, 300, 500, 12, 40).what == Hit::None);
}

static void corners() {
    // Широкая низкая рамка: углы наискосок, а не вбок; повёрнута на 45° — вдоль осей
    const std::array<double, 4> x{0, 900, 900, 0}, y{0, 0, 40, 40};
    const Way a = cornerWay(x, y, 0), c = cornerWay(x, y, 1);
    CHECK(close(a.x, -1) && close(a.y, -1) && close(c.x, 1) && close(c.y, -1));
    const Way t = cornerWay({0, 10, 0, -10}, {-10, 0, 10, 0}, 1);
    CHECK(t.x > 1 && close(t.y, 0));
}

static void views() {
    ProjectSettings s;
    const Rect whole{100, 0, 960, 540};                    // кадр вдвое мельче, по бокам пусто
    FrameBox b = boxInView(frameBox(s, {}, 16. / 9), s, whole, 1160, 540, 8);
    CHECK(close(b.x[0], 100) && close(b.y[0], 8) && close(b.x[2], 1060) && close(b.y[2], 532) && close(b.cx, 580) && close(b.cy, 270));
    b = boxInView(frameBox(s, {3}, 16. / 9), s, whole, 1160, 540, 8);
    CHECK(close(b.x[0], 8) && close(b.x[2], 1152) && gripHit(b, 1160, 540, 9, 9, 9, 22).corner == 0);
    b = boxInView(frameBox(s, {1, 30}, 16. / 9), s, whole, 1160, 540, 8);
    { const FrameBox free = boxInView(frameBox(s, {3}, 16. / 9), s, whole, 1160, 540, kFree); CHECK(close(free.x[0], 580 - 1440) && close(free.y[2], 270 + 810)); }
    CHECK(b.y[1] > 270 - 540 && b.y[0] < 0);               // повёрнутая не сплющивается
}

static void edges() {
    Project p = project();
    EdgePace e(p, kClip, sec(100));
    e.to(sec(20), 0);
    CHECK(e.length() == sec(10) && close(e.speed().value(), .5) && get(e.now()).length == sec(10) && get(e.now(), kSound).length == sec(10) && e.changed());
    e.to(sec(12.5), 0);
    CHECK(close(e.speed().value(), 2) && get(e.now()).in == sec(2) && get(e.now()).out == sec(7));
    e.to(sec(9), 0);
    CHECK(close(e.speed().value(), 10) && e.length() == sec(.5));
    e.to(sec(15), 0);
    CHECK(!e.changed());
    EdgePace m(p, kClip, sec(12));
    m.to(sec(12.04), sec(.1));
    CHECK(m.caught() == sec(12) && m.length() == sec(2));
    // Соседи стоят, пока не отпустили
    Clip c = get(p); c.id = {1, 9}; c.link = {}; c.start = sec(15); p.put(c);
    EdgePace n(p, kClip, sec(100));
    n.to(sec(20), 0);
    CHECK(get(n.now(), {1, 9}).start == sec(15));
}

static void pacing() {
    Project p = project();
    Clip c = get(p); c.id = {1, 9}; c.link = {}; c.start = sec(15); c.speedNum = 2; c.length = sec(2.5); c.out = sec(7); p.put(c);
    const Id both[]{kClip, {1, 9}};
    // Развернули оба: скорости прежние
    const Project q = repace(p, both, [](Pace &x) { x.reversed = true; }).project;
    CHECK(get(q).reversed && get(q, {1, 9}).reversed && get(q).speedNum == get(q).speedDen && get(q, {1, 9}).speedNum == 2 * get(q, {1, 9}).speedDen && get(q, {1, 9}).start == sec(15));
    const Paced r = repace(p, both, [](Pace &x) { x.speed = {1, 2}; });
    CHECK(get(r.project).length == sec(10) && get(r.project, {1, 9}).start == sec(20) && get(r.project, {1, 9}).length == sec(10) && r.moved(sec(15)) == sec(20));
    CHECK(repace(p, {}, [](Pace &) {}).project.get<Clip>(kClip)->length == sec(5));
}

static void drags() {
    const Project p = project();
    const double shape = 16. / 9;
    {
        PlaceDrag d(p, kClip, {Hit::Body}, shape, 500, 500, sec(11));
        Clip c = get(d.to({800, 560, false, false}));
        CHECK(close(c.x, 300) && close(c.y, 60) && !d.lineX());
        c = get(d.to({800, 560, true, false}));
        CHECK(close(c.x, 300) && c.y == 0);
        c = get(d.to({509, 700}));                          // магнит: середина к середине
        CHECK(c.x == 0 && close(c.y, 200) && d.lineX() == 960. && !d.lineY());
        PlaceDrag small(p, kClip, {Hit::Body}, 1, 960, 540, sec(11));
        c = get(small.to({960 + 415, 540}));                // квадрат 1080: правый край к краю кадра
        CHECK(close(c.x, 420) && small.lineX() == 1920.);
    }
    {   // Выделенные вместе едут на столько же, магнит — по той, которую тянут; размер меняется у одной
        Project q = p;
        Clip k = get(q); k.id = {1, 77}; k.x = -100; k.y = 40; k.size = .3; q.put(k);
        PlaceDrag d(q, kClip, {Hit::Body}, shape, 500, 500, sec(11), false, {k.id, kClip});
        const Project now = d.to({800, 560, false, false});
        CHECK(close(get(now).x, 300) && close(get(now).y, 60) && close(get(now, k.id).x, 200) && close(get(now, k.id).y, 100));
        const Project pulled = d.to({509, 700});
        CHECK(get(pulled).x == 0 && close(get(pulled, k.id).x, -100) && close(get(pulled, k.id).y, 240));
        PlaceDrag size(q, kClip, {Hit::Corner, 2}, shape, 1920, 1080, sec(11), false, {k.id});
        CHECK(get(size.to({1440, 810, false, false}), k.id).json().dump() == k.json().dump());
    }
    {
        PlaceDrag d(p, kClip, {Hit::Corner, 2}, shape, 1920, 1080, sec(11));
        CHECK(close(get(d.to({1440, 810, false, false})).size, .5) && close(get(d.to({1925, 1083})).size, 1) && close(get(d.to({960, 540})).size, .01) && get(d.to({99999, 99999})).size == 10);
        PlaceDrag t(p, kClip, {Hit::Turn}, shape, 960, 40, sec(11));
        CHECK(close(get(t.to({1500, 540, false, false})).turn, 90) && close(get(t.to({975, 40})).turn, 0) && close(std::remainder(get(t.to({1200, 100, true})).turn, 15), 0));
        const double back = get(t.to({959, 1000, false, false})).turn;
        CHECK(back <= 180 && back > -180);
    }
    // Вертикальный кадр: единицы — от меньшей стороны
    PlaceDrag v(project(1080, 1920), kClip, {Hit::Body}, shape, 0, 0, sec(11));
    CHECK(close(get(v.to({200, 0, false, false})).x, 200));
}

static void changing() {
    Project p = project();
    const std::int64_t a = sec(11);
    changePlace(p, kClip, "size", {{2}, {}}, a);
    CHECK(get(p).size == 2 && get(p).keys.empty());
    changePlace(p, kClip, "size", {{50}, {}}, a);           // дальше предела не уходит
    CHECK(get(p).size == 10);
    changePlace(p, kClip, "turn", {{30}, {}}, a);
    changeFit(p, kClip, Fit::Fill, 1, a);
    CHECK(close(get(p).size, 1920. / 1080) && get(p).turn == 0 && fitOf(*p.settings(), placementAt(get(p), a), 1) == Fit::Fill);
    changeFit(p, kClip, Fit::Whole, 1, a);
    CHECK(get(p).size == 1 && get(p).keys.empty());
}

static NewFile file(double length, bool sound) { NewFile f; f.media.path = "b.mp4"; f.media.duration = sec(length); f.sound = sound; return f; }
static void replacing() {
    Project p = project();
    { Clip c = get(p); c.size = 2; p.put(c); c = get(p, kSound); c.volume = .5; c.stream = 3; p.put(c); }
    Project q = p;
    CHECK(replaceFile(q, kClip, file(30, true)));
    CHECK(q.get<Media>(get(q).media)->path == "b.mp4" && get(q).media == get(q, kSound).media && get(q).in == sec(2) && get(q).length == sec(5) && get(q).size == 2 && get(q, kSound).volume == .5 && get(q, kSound).stream == 0 && get(q).link);
    q = p;                                                  // короче: до конца файла
    CHECK(replaceFile(q, kClip, file(4, true)) && get(q).length == sec(2) && get(q, kSound).length == sec(2) && get(q).in == sec(2));
    q = p;                                                  // начало дальше конца — с нуля
    CHECK(replaceFile(q, kClip, file(1.5, true)) && get(q).in == 0 && get(q).length == sec(1.5));
    q = p;                                                  // звука нет: прежний остаётся сам
    CHECK(replaceFile(q, kClip, file(30, false)) && !get(q).link && !get(q, kSound).link && q.get<Media>(get(q, kSound).media)->path == "a.mp4");
    q = p;                                                  // быстрее вдвое: кусок файла вдвое длиннее
    { Clip c = get(q); c.speedNum = 2; c.out = sec(12); q.put(c); }
    CHECK(replaceFile(q, kClip, file(30, true)) && get(q).length == sec(5) && get(q).out == sec(12));
    CHECK(replaceFile(q, kClip, file(6, true)) && get(q).length == sec(2) && get(q).out == sec(6));
    q = p;                                                  // разовые эффекты: величины считаются по новому звуку
    { Clip c = get(q, kSound); EditStep e = newEdit(c, SoundEdit::Normalize); e.gain = 3; e.channels = Channels::Left; c.edits = {e}; q.put(c); }
    std::map<Id, Edits> redo;
    CHECK(replaceFile(q, kClip, file(4, true), &redo) && redo.size() == 1 && redo[kSound].size() == 1 && get(q, kSound).edits.empty() && get(q, kSound).channels == Channels::Left);
    const EditStep e = refit(get(q, kSound), redo[kSound][0]);
    CHECK(e.from == 2 * 48000 && e.to == 4 * 48000 && e.atStart && e.atEnd && e.channels == Channels::Left && e.stream == 0);
    NewFile pic = file(0, false); pic.media.type = int(MediaType::Image);
    CHECK(!replaceFile(q, kClip, pic));
}

static void anything() {
    std::mt19937 g(9);
    const auto f = [&](double a, double b) { return std::uniform_real_distribution<>(a, b)(g); };
    int bad = 0;
    for (int n = 0; n < 20000; ++n) {
        Project p = project(int(f(200, 4000)), int(f(200, 4000)));
        Clip c = get(p);
        c.size = f(.05, 5); c.turn = f(-180, 180); c.x = f(-900, 900); c.y = f(-900, 900); c.left = f(0, .5); c.top = f(0, .5);
        p.put(c);
        const double shape = f(.2, 5), x = f(0, 4000), y = f(0, 4000);
        const Hit h{Hit::What(1 + g() % 3), int(g() % 4)};
        PlaceDrag d(p, kClip, h, shape, x, y, sec(11));
        const Clip r = get(d.to({x, y, false, false}));    // не сдвинули — ничего не изменилось
        bad += !close(r.size, c.size, 1e-6) || !close(std::remainder(r.turn - c.turn, 360), 0, 1e-6) || !close(r.x, c.x, 1e-6) || !close(r.y, c.y, 1e-6);
        const Clip q = get(d.to({f(-4000, 8000), f(-4000, 8000), bool(g() % 2), bool(g() % 2)}));
        bad += !(q.size >= .01 && q.size <= 10 && q.turn >= -180 && q.turn <= 180 && std::abs(q.x) <= 6000 && std::abs(q.y) <= 6000);
    }
    CHECK(!bad);
}

int main() {
#ifdef _WIN32
    std::system("chcp 65001 >nul");
#endif
    boxes(); corners(); views(); edges(); pacing(); drags(); changing(); replacing(); anything();
    std::printf("Место в кадре: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
