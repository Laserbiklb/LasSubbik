// Форма надписи: перспектива по углам и сетка деформации.
#include "sheet.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace core;

static int total = 0, failed = 0;
#define CHECK(x) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
static bool close_(const Spot &a, double x, double y, double by = 1e-6) { return std::hypot(a.x - x, a.y - y) < by; }

static void leaning() {
    const Frame f{100, 200, 500, 300};
    Plane p;
    CHECK(!perspective(f, Json(), 1, p) && !perspective(f, Json::Array{Json(0.), Json(0.)}, 1, p));
    CHECK(cornersJson({}).isNull() && cornersJson({Spot{.001, 0}}).isNull() && cornersJson({Spot{1.237, 0}}).array()[0].toDouble() == 1.24);
    // Углы встают ровно туда, куда их поставили, и обратно
    const Json c = Json::Array{Json(-20.), Json(10.), Json(30.), Json(-15.), Json(5.), Json(40.), Json(0.), Json(-8.)};
    CHECK(perspective(f, c, 2, p));
    CHECK(close_(p(100, 200), 60, 220) && close_(p(500, 200), 560, 170) && close_(p(500, 300), 510, 380) && close_(p(100, 300), 100, 284));
    const Plane b = p.back();
    for (const Spot s : {Spot{100, 200}, Spot{320, 270}, Spot{499, 201}}) { const Spot q = p(s.x, s.y), z = b(q.x, q.y); CHECK(close_(z, s.x, s.y)); }
    // Одинаковый сдвиг — просто перенос; прямая остаётся прямой
    CHECK(perspective(f, Json::Array{Json(5.), Json(7.), Json(5.), Json(7.), Json(5.), Json(7.), Json(5.), Json(7.)}, 1, p) && close_(p(300, 250), 305, 257) && std::abs(p.depth(300, 250) - 1) < 1e-9);
    // Вывернутая и сложенная — не годятся
    CHECK(!perspective(f, Json::Array{Json(500.), Json(0.)}, 1, p) && !perspective(f, Json::Array{Json(0.), Json(150.), Json(0.), Json(150.)}, 1, p) && !perspective(f, Json::Array{Json(300.), Json(80.)}, 1, p));
    Plane e;
    CHECK(!planeTo({0, 0, .5, 40}, {Spot{0, 0}, {10, 0}, {10, 10}, {0, 10}}, e));
}

static void bending() {
    Mesh m;
    CHECK(!m.bent() && m.json().isNull() && m.cols() == 4 && m.rows() == 4 && close_(m.at(.3, .8), .3, .8) && close_(m.at(-.2, 1.4), -.2, 1.4));
    // Лист, взятый за место, идёт точно за мышью; повторно — тоже
    m.pull(.4, .7, {.1, -.3});
    CHECK(close_(m.at(.4, .7), .5, .4));
    m.pull(.9, .1, {-.05, .2});
    const Spot was = m.at(.9, .1);
    CHECK(m.bent());
    // Место под мышью — и обратно
    for (const Spot s : {Spot{.1, .1}, Spot{.5, .5}, Spot{.95, .3}, Spot{0, 1}}) { const Spot q = m.at(s.x, s.y); double u, v; CHECK(m.inverse(q, u, v) && close_(m.at(u, v), q.x, q.y, 1e-3)); }
    { double u, v; CHECK(!m.inverse({3, 3}, u, v)); }
    // Запись
    Json j;
    CHECK(m.json().array().size() == 32 && Json::parse(m.json().dump(), j) && close_(Mesh(j).at(.9, .1), was.x, was.y, 1e-4));
    // Новые линии формы не меняют; точки на них лежат на прежнем листе
    Mesh s = m;
    CHECK(s.split(.3, .6) && s.cols() == 7 && s.rows() == 7 && !sameLines(s, m));
    for (double u = 0; u <= 1; u += .125) for (double v = 0; v <= 1; v += .125) CHECK(close_(s.at(u, v), m.at(u, v).x, m.at(u, v).y, 1e-9));
    CHECK(Json::parse(s.json().dump(), j) && sameLines(Mesh(j), s) && close_(Mesh(j).at(.5, .5), s.at(.5, .5).x, s.at(.5, .5).y, 1e-4));
    // Близко к другой линии: добавляется только та, что можно; обе нельзя — ложь
    { Mesh a = s; CHECK(a.split(.31, .2) && a.cols() == 7 && a.rows() == 10 && !a.split(.31, .21) && !a.split(.01, .99)); }
    { Mesh a; int n = 0; for (const double t : {.1, .2, .3, .4, .5, .6, .7}) n += a.split(t, t); CHECK(n == 7 && a.cols() == 25 && !a.split(.8, .8)); }
    // Убираются только точки на добавленных линиях; на пересечении — обе
    CHECK(!s.extra(0) && s.extra(3) && !s.extra(1) && s.extra(3 * 7) && s.extra(3 * 7 + 3) && !s.extra(1 * 7 + 1) && !s.extra(48));
    { Mesh a = s; CHECK(!a.drop(1) && a.drop(3) && a.cols() == 4 && a.rows() == 7 && a.drop(3 * 4) && sameLines(a, Mesh())); }
    { Mesh a = s; CHECK(a.drop(3 * 7 + 3) && sameLines(a, Mesh()) && a.off.size() == 16); }
    // Узел ведёт свои ручки, ручка идёт одна
    CHECK(m.moved(0).size() == 4 && m.moved(1).size() == 1 && m.moved(5).size() == 1 && s.moved(3 * 7 + 3).size() == 9 && s.moved(3).size() == 6);
    // Испорченная запись — ровный лист
    for (const char *bad : {"[-1,0,1]", "[-1,2,1,0,0.5]", "[-1,9,1,0,1]", "[-1,2,1,0,0.9,0.5,0,1]", "{}", "[]"}) { CHECK(Json::parse(bad, j)); const Mesh a(j); CHECK(!a.bent() && a.off.size() == 16); }
}

int main() {
#ifdef _WIN32
    std::system("chcp 65001 >nul");
#endif
    leaning(); bending();
    std::printf("Форма надписи: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
