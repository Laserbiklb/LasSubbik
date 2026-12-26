// Слежение «За предметом» и «За поверхностью» без нейросети: сетка точек, движение по ним, путь в ключи.
#include "surface.h"
#include "keyrules.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>

using namespace core;
static int total = 0, failed = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
static std::int64_t sec(double s) { return std::int64_t(std::llround(s * double(kFlicks))); }
static bool near_(double a, double b, double by = 1e-3) { return std::abs(a - b) <= by; }
static bool near_(const Spot &a, const Spot &b, double by) { return std::hypot(a.x - b.x, a.y - b.y) <= by; }

static Project project() {
    Project p;
    ProjectSettings s; s.fpsNum = 25; s.fpsDen = 1; p.put(s);
    const Id video = addTrack(p, TrackType::Video, "Видео", true);
    Media m; m.id = {3, 1}; m.path = "a.mp4"; m.duration = sec(20); p.put(m);
    Clip c; c.id = {4, 1}; c.track = video; c.media = m.id; c.length = sec(10); p.put(c);
    return p;
}
static Id newMask(Project &p, const NewMask &n, std::int64_t time) { const Id id = addMask(p, n, time); Mask m = *p.get<Mask>(id); m.end = sec(10); p.put(m); return id; }
static MaskBox box(const Project &p, const Id &id, double at) { const auto m = p.get<Mask>(id); return trackBox(p, *m, sec(at)); }
static Plane like(double turn, double size, Spot from, Spot to) {
    const double c = std::cos(turn * 3.14159265358979 / 180) * size, s = std::sin(turn * 3.14159265358979 / 180) * size;
    Plane r; r.m = {c, -s, to.x - c * from.x + s * from.y, s, c, to.y - s * from.x - c * from.y, 0, 0, 1};
    return r;
}

static void fits() {
    std::mt19937 dice(1);
    std::normal_distribution<double> shake(0, .4);
    std::uniform_real_distribution<double> wild(-200, 200);
    std::vector<Pair> v;
    const Plane real = like(12, 1.2, {500, 400}, {540, 380});
    Plane bent = real;
    bent.m[6] = 2e-4; bent.m[7] = -1e-4;
    for (const bool surface : {false, true}) {
        const Plane &truth = surface ? bent : real;
        v.clear();
        for (int j = 0; j < 8; ++j) for (int i = 0; i < 8; ++i) {
            const Spot s{400. + i * 25, 320. + j * 20}, t = truth(s.x, s.y);
            const bool out = (i * 3 + j * 5) % 4 == 0;     // каждая четвёртая уехала сама по себе
            v.push_back({s, out ? Spot{t.x + wild(dice) + 20, t.y + wild(dice)} : Spot{t.x + shake(dice), t.y + shake(dice)}});
        }
        const auto began = std::chrono::steady_clock::now();
        const auto m = movedAs(v, 2.5, surface);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
        CHECK(m && m->count >= 44 && m->count <= 52);
        if (!m) continue;
        double worst = 0;
        for (const Spot &c : {Spot{400, 320}, Spot{575, 320}, Spot{575, 460}, Spot{400, 460}}) { const Spot a = m->plane(c.x, c.y), b = truth(c.x, c.y); worst = std::max(worst, std::hypot(a.x - b.x, a.y - b.y)); }
        std::printf("  %s: согласны %d, худший угол %.2f точки, %.1f мс\n", surface ? "поверхность" : "предмет", m->count, worst, ms);
        CHECK(worst < (surface ? 1.2 : .5));
        if (!surface) CHECK(near_(m->turn, 12, .3) && near_(m->size, 1.2, .01));
        const auto again = movedAs(v, 2.5, surface);
        CHECK(again && again->plane == m->plane);          // то же видео — тот же ответ
    }
    CHECK(!movedAs({{{0, 0}, {0, 0}}}, 2.5, false) && !movedAs({}, 2.5, true));
    CHECK(!movedAs({{{5, 5}, {1, 1}}, {{5, 5}, {2, 2}}}, 2.5, false));           // из одного места движения не узнать
    CHECK(!movedAs({{{0, 0}, {0, 0}}, {{1, 0}, {1, 0}}, {{2, 0}, {2, 0}}, {{3, 0}, {3, 0}}}, 2.5, true));      // на одной прямой
}

static void dots() {
    Project p = project();
    const Id a = newMask(p, {MaskForm::Rect, {.25, .25}, {.5, .5}, {}}, 0), b = newMask(p, {MaskForm::Oval, {.25, .25}, {.5, .5}, {}}, 0);
    const Id c = newMask(p, {MaskForm::Poly, {}, {}, {{.1, .1}, {.4, .1}, {.1, .4}}}, 0), d = newMask(p, {MaskForm::Rect, {.9, .5}, {1.1, .6}, {}}, 0);
    const auto all = [&](const Id &id) { const auto m = p.get<Mask>(id); return trackDots(lookOf(*m), box(p, id, 0), 1920, 1080); };
    CHECK(all(a).size() == 64 && all(b).size() == 64 && all(c).size() == 64 && all(d).size() == 64);
    CHECK(near_(all(a)[0], {480 + 480 * .02, 270 + 270 * .02}, 1e-6));
    for (const Spot &s : all(b)) CHECK(std::hypot((s.x - 720) / 240, (s.y - 405) / 135) <= 1.0001);
    for (const Spot &s : all(c)) CHECK((s.x / 1920 - .1) / .3 + (s.y / 1080 - .1) / .3 <= 1.0001);
    for (const Spot &s : all(d)) CHECK(s.x < 1920);
    CHECK(quadGood({Spot{0, 0}, Spot{1, 0}, Spot{1, 1}, Spot{0, 1}}) && !quadGood({Spot{0, 0}, Spot{1, 1}, Spot{1, 0}, Spot{0, 1}}) && near_(quadArea({Spot{0, 0}, Spot{2, 0}, Spot{2, 1}, Spot{0, 1}}), 2));
}

// Прямой путь: три секунды вправо, потом стоит
static std::vector<PathAt> road(int from, int to, double turn, const Spot &c) {
    std::vector<PathAt> r;
    for (int i = from; i <= to; ++i) { const double k = std::min(i - from, 50); PathAt a; a.frame = i; a.turn = turn * k / 50; a.size = 1 + .5 * k / 50; a.plane = like(a.turn, a.size, c, {c.x + 6 * k, c.y}); r.push_back(a); }
    return r;
}
static void object() {
    Project p = project();
    const Id id = newMask(p, {MaskForm::Rect, {.25, .25}, {.5, .5}, {}}, 0);
    Project q = p;
    const int n = putPath(q, id, road(25, 125, 20, {720, 405}), 25, false);
    const auto m = q.get<Mask>(id);
    CHECK(n >= 3 && n <= 8 && n == int(keyFrames(q, *m).size()) - 1);      // лишние убраны; в начале маски — ключ со старым местом
    std::printf("  предмет: кадров 101, ключей %d\n", n);
    const MaskBox a = box(q, id, 1), b = box(q, id, 2), c = box(q, id, 5), z = box(q, id, 0);
    CHECK(near_(a.cx, 720, 3) && near_(b.cx, 720 + 150, 3) && near_(b.w, 480 * 1.25, 3) && near_(b.turn, 10, .3) && near_(c.cx, 1020, 3) && near_(c.turn, 20, .1) && near_(c.w, 720, 3));
    CHECK(near_(z.cx, 720) && near_(z.turn, 0) && !lookOf(*m).corners);
    // Дрожание поворота меньше 0,6° поворотом не считается
    q = p;
    putPath(q, id, road(0, 60, .5, {720, 405}), 0, false);
    CHECK(near_(box(q, id, 2).turn, 0) && !q.get<Mask>(id)->keys.find("turn"));
    // Прежние ключи меняются только на пройденном отрезке
    q = p;
    placeMask(q, id, "place", {{.1, .1}, {}}, 0, true);
    placeMask(q, id, "place", {{.9, .9}, {}}, sec(8), true);
    putPath(q, id, road(50, 100, 0, {box(q, id, 2).cx, box(q, id, 2).cy}), 50, false);
    CHECK(near_(box(q, id, 0).cx, 192) && near_(box(q, id, 8).cx, 1728, .01) && near_(box(q, id, 3).cx, box(q, id, 2).cx + 150, 3));
    // Меньше двух кадров, чужая дорожка на замке
    q = p;
    CHECK(putPath(q, id, road(5, 5, 0, {720, 405}), 5, false) == 0 && same(p, q));
    Track t = *q.get<Track>(q.get<Mask>(id)->track); t.locked = true; q.put(t);
    CHECK(putPath(q, id, road(0, 50, 0, {720, 405}), 0, false) == 0);
    // Отдельные углы едут, растут и крутятся вместе
    q = p;
    freeCorners(q, id);
    putPath(q, id, road(0, 100, 20, {720, 405}), 0, false);
    CHECK(lookOf(*q.get<Mask>(id)).corners && near_(box(q, id, 3).cx, 1020, 3) && near_(box(q, id, 3).turn, 20, .2) && near_(box(q, id, 3).w, 720, 3));
    // Форма от нейросети: контур прежний, рамка едет; ключ на каждом кадре
    q = p;
    std::vector<FormAt> found;
    for (int i = 0; i < 3; ++i) found.push_back({i, {{.25, .25}, {.5, .5}, {.25, .5}}});
    putForms(q, id, found, 0);
    CHECK(putPath(q, id, road(0, 50, 20, {720, 405}), 0, false) == 51 && formed(*q.get<Mask>(id)));
    const auto f = q.get<Mask>(id);
    CHECK(lookAt(*f, sec(1.5)).points.size() == 3 && near_(box(q, id, 2).turn, 20, .2) && near_(box(q, id, 2).cx, 1020, 3));
}

static void surface() {
    Project p = project();
    const Id id = newMask(p, {MaskForm::Rect, {.25, .25}, {.5, .5}, {}}, 0);
    std::vector<PathAt> way;
    const auto bend = [](double k) { Plane r; r.m = {1, 0, 4 * k, .001 * k, 1, 0, 4e-6 * k, 0, 1}; return r; };
    for (int i = 0; i <= 100; ++i) { PathAt a; a.frame = i; a.plane = bend(i); way.push_back(a); }
    Project q = p;
    const int n = putPath(q, id, way, 0, true);
    std::printf("  поверхность: кадров 101, ключей %d\n", n);
    const auto m = q.get<Mask>(id);
    CHECK(n >= 2 && n < 30 && lookOf(*m).corners && m->keys.find("corners") && !m->keys.find("place"));
    for (const double at : {0., 1., 1.72, 3., 4.}) {
        const MaskBox b = box(q, id, at);
        const Plane t = bend(at * 25);
        const Spot want[]{t(480, 270), t(960, 270), t(960, 540), t(480, 540)};
        for (std::size_t i = 0; i < 4; ++i) CHECK(near_(b.at[i], want[i], 4));
    }
    // Контур от нейросети переносится перспективой на каждый кадр
    q = p;
    putForms(q, id, {{0, {{.25, .25}, {.5, .25}, {.5, .5}, {.25, .5}}}, {1, {{.25, .25}, {.5, .25}, {.5, .5}, {.25, .5}}}}, 0);
    CHECK(putPath(q, id, way, 0, true) == 101 && formed(*q.get<Mask>(id)) && !lookOf(*q.get<Mask>(id)).corners);
    const Spot far_ = bend(100)(960, 540);
    const MaskBox b = box(q, id, 4);
    CHECK(near_(b.cx + b.w / 2, std::max(far_.x, bend(100)(960, 270).x), 3));
}

// Маска, которая сама едет за другой: на экране встаёт там же
static void ridden() {
    Project p = project();
    const Id lead = newMask(p, {MaskForm::Rect, {.1, .1}, {.3, .3}, {}}, 0), id = newMask(p, {MaskForm::Rect, {.4, .4}, {.5, .5}, {}}, 0);
    putPath(p, lead, road(0, 100, 30, {box(p, lead, 0).cx, box(p, lead, 0).cy}), 0, false);
    CHECK(bindTo(p, {id}, lead, 0));
    const MaskBox a = box(p, id, 0);
    for (const bool lean : {false, true}) {
        Project q = p;
        putPath(q, id, road(0, 100, 10, {a.cx, a.cy}), 0, lean);
        const MaskBox b = box(q, id, 2);
        CHECK(near_(b.cx, a.cx + 300, 4) && near_(b.cy, a.cy, 4) && near_(b.w, a.w * 1.5, 4));
        if (!lean) CHECK(near_(b.turn, 10, .3));
    }
}

int main() {
    fits();
    dots();
    object();
    surface();
    ridden();
    std::printf("Слежение за предметом и поверхностью: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
