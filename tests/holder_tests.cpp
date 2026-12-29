#pragma warning(disable : 4996)
// Слежение по точкам: ход по кадрам с подставной нейросетью; с настоящей — holder_tests помощник папка [--cpu]; LAS_ONE=023 — только эти сцены
#include "holder.h"
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace neuro;
using core::Spot;
static int total = 0, failed = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)

// Сцена 960 × 540: пёстрая плашка едет, крутится, растёт (или наклоняется) поверх пёстрого фона; за столбом её не видно
static double noise(double x, double y, unsigned seed) {
    const auto at = [seed](int i, int j) { unsigned h = unsigned(i) * 374761393u + unsigned(j) * 668265263u + seed * 2246822519u; h = (h ^ (h >> 13)) * 1274126177u; return double((h ^ (h >> 16)) & 1023) / 1023; };
    const int i = int(std::floor(x)), j = int(std::floor(y));
    const double u = x - i, v = y - j;
    return (at(i, j) * (1 - u) + at(i + 1, j) * u) * (1 - v) + (at(i, j + 1) * (1 - u) + at(i + 1, j + 1) * u) * v;
}
struct Scene {
    bool lean = false, post = false, plain = false, leaves = false;
    core::Plane at(double t) const {
        const double a = .008 * t, s = 1 + .004 * t, x = 300 + 4 * t, y = 270 + 40 * std::sin(t / 12), c = std::cos(a) * s, d = std::sin(a) * s;
        core::Plane p;
        p.m = {c, -d, x, d, c, y, 0, 0, 1};
        if (lean) { p.m[6] = 1.2e-5 * t; p.m[7] = -6e-6 * t; for (std::size_t i = 0; i < 3; ++i) { p.m[i] += x * p.m[6 + i] * (i < 2); p.m[3 + i] += y * p.m[6 + i] * (i < 2); } }
        return p;
    }
    core::Corners box(double t) const { const auto p = at(t); return {p(-90, -60), p(90, -60), p(90, 60), p(-90, 60)}; }
    std::shared_ptr<const core::Dots> picture(double t) const {
        auto r = std::make_shared<core::Dots>();
        r->w = 960; r->h = 540;
        r->rgb.resize(960 * 540 * 3);
        const auto back = at(t).back();
        for (int y = 0; y < 540; ++y) for (int x = 0; x < 960; ++x) {
            const Spot s = back(x + .5, y + .5);
            std::uint8_t *q = r->rgb.data() + (y * 960 + x) * 3;
            const bool in = std::abs(s.x) < 90 && std::abs(s.y) < 60 && !(leaves && t >= 30), hidden = post && x > 470 && x < 570;
            if (hidden) { q[0] = 90; q[1] = 90; q[2] = 96; continue; }
            if (plain) { q[0] = q[1] = q[2] = 120; continue; }
            for (unsigned k = 0; k < 3; ++k) q[k] = std::uint8_t(in ? 40 + 200 * (.5 * noise(s.x / 17 + 50, s.y / 17 + 50, k) + .5 * noise(s.x / 6 + 50, s.y / 6 + 50, k + 9)) : 30 + 110 * (.6 * noise(x / 60., y / 60., k + 20) + .4 * noise(x / 14., y / 14., k + 30)));
        }
        return r;
    }
};
static HoldJob jobOf(const Scene &s, int count, bool back = false) {
    HoldJob j;
    j.w = 1920; j.h = 1080;                                // картинка вдвое меньше кадра проекта
    j.from = back ? count - 1 : 0;
    j.to = back ? 0 : count - 1;
    j.surface = s.lean;
    const core::Corners c = s.box(double(j.from));
    for (std::size_t i = 0; i < 4; ++i) { j.box.at[i] = {c[i].x * 2, c[i].y * 2}; j.box.cx += c[i].x / 2; j.box.cy += c[i].y / 2; }
    j.picture = [s](std::int64_t n) { return s.picture(double(n)); };
    return j;
}
static double wrong(const HoldJob &j, const Scene &s, const core::PathAt &a) {
    double r = 0;
    const core::Corners c = s.box(double(a.frame));
    for (std::size_t i = 0; i < 4; ++i) { const Spot q = a.plane(j.box.at[i].x, j.box.at[i].y); r = std::max(r, std::hypot(q.x - c[i].x * 2, q.y - c[i].y * 2)); }
    return r;
}


static void steps() {
    // Кадр стоит, краска на нём — это место: красный растёт слева направо, зелёный сверху вниз.
    // По ней подставная узнаёт, какой участок ей показали, и отвечает в его точках
    Scene s;
    const auto still = std::make_shared<core::Dots>();
    still->w = 960; still->h = 540;
    for (int y = 0; y < 540; ++y) for (int x = 0; x < 960; ++x) for (const int c : {x * 255 / 960, y * 255 / 540, int(255 * noise(x / 9., y / 9., 3))}) still->rgb.push_back(std::uint8_t(c));
    HoldJob j = jobOf(s, 40);
    for (Spot &c : j.box.at) c.x += 360;                   // к середине кадра: участку есть куда расти
    j.box.cx += 360;
    // Закрыто — и на картинке: одна картинка без предмета, сколько бы точек нейросеть ни «видела»
    const auto shut = std::make_shared<core::Dots>(*still);
    std::fill(shut->rgb.begin(), shut->rgb.end(), std::uint8_t(120));
    std::function<bool(std::int64_t)> covered = [](std::int64_t) { return false; };
    j.picture = [&](std::int64_t n) { return covered(n) ? shut : still; };
    struct Sight { double x, y, side; };
    const auto sight = [](const std::vector<float> &v) {
        const auto mean = [&](std::size_t color, std::size_t x0, std::size_t x1, std::size_t y0, std::size_t y1) { double a = 0; for (std::size_t y = y0; y < y1; ++y) for (std::size_t x = x0; x < x1; ++x) a += (v[color * 65536 + y * 256 + x] + 1) * 127.5 + .5; return a / double((x1 - x0) * (y1 - y0)); };
        const double l = mean(0, 64, 128, 96, 160) * 960 / 255, q = mean(0, 128, 192, 96, 160) * 960 / 255, y = mean(1, 64, 192, 96, 160) * 540 / 255;
        const double side = (q - l) * 4;
        return Sight{(l + q) / 2 - side / 2, y - side / 2, side};
    };
    std::vector<Spot> grid;                                // точки кадра
    int calls = 0, grids = 0;
    std::function<bool(int, std::size_t)> seen = [](int, std::size_t) { return true; };
    std::function<Spot(int, std::size_t, Spot)> shift = [](int, std::size_t, Spot p) { return p; };
    int forget = -1;
    const DotNet net = [&](const std::vector<float> &x, const std::vector<Spot> &start, std::stop_token) {
        CHECK(x.size() == 3 * 256 * 256);
        DotSeen r;
        const Sight v = sight(x);
        if (!start.empty()) { grid.clear(); for (const Spot &p : start) { CHECK(p.x > 0 && p.y > 0 && p.x < 256 && p.y < 256); grid.push_back({v.x + p.x * v.side / 256, v.y + p.y * v.side / 256}); } ++grids; }
        else if (++calls == forget) { r.forgot = true; return r; }
        for (std::size_t i = 0; i < grid.size(); ++i) {
            const Spot p = start.empty() ? shift(calls, i, grid[i]) : grid[i];
            r.at.push_back({(p.x - v.x) * 256 / v.side, (p.y - v.y) * 256 / v.side});
            r.seen.push_back(seen(calls, i));
        }
        return r;
    };
    int told = 0, hit = 0;
    const auto run = [&] { calls = grids = told = hit = 0; grid.clear(); return holdOn(j, net, {}, [&](int done, int of, bool ok) { CHECK(done == ++told && of == 40); hit += ok; }); };
    auto e = run();
    CHECK(e.found.size() == 40 && grids == 1 && e.grids == 1 && e.lost < 0 && !e.missed && hit == 40 && !e.blank);
    CHECK(std::abs(e.found[0].plane(960, 540).x - 960) < 1e-6 && std::abs(e.found[39].size - 1) < .02 && grid.size() == 64);
    // Каждая третья точка уезжает сама — на общее движение не влияет
    shift = [&](int n, std::size_t i, Spot p) { return i % 3 ? p : Spot{p.x + n * 6., p.y}; };
    e = run();
    CHECK(e.found.size() == 40 && std::abs(e.found[39].plane(960, 540).x - 960) < 3);
    // Три кадра закрыто — пропуск без ключа; видно меньше половины — сетка заново
    shift = [](int, std::size_t, Spot p) { return p; };
    covered = [](std::int64_t n) { return n >= 10 && n <= 12; };
    seen = [](int n, std::size_t i) { return n < 10 || n > 12 || i < 5; };
    e = run();
    CHECK(e.found.size() == 37 && e.missed == 3 && e.lost < 0);
    covered = [](std::int64_t) { return false; };
    seen = [](int n, std::size_t i) { return n < 10 || i % 3 == 0; };
    e = run();
    CHECK(e.found.size() == 40 && e.grids > 1);
    // Пропал совсем
    covered = [](std::int64_t n) { return n >= 20; };
    seen = [](int n, std::size_t) { return n < 20; };
    e = run();
    CHECK(e.found.size() == 20 && e.lost == 19 && !e.blank && told == 40);
    // Не видно только последних кадров: ближе 0,3 с к концу — не потеря
    covered = [](std::int64_t n) { return n >= 35; };
    seen = [](int n, std::size_t) { return n < 35; };
    e = run();
    CHECK(e.found.size() == 35 && e.lost < 0 && e.missed == 5);
    // Нашёлся после пропажи: сетка заново
    covered = [](std::int64_t n) { return n >= 10 && n <= 20; };
    seen = [](int n, std::size_t) { return n < 10 || n > 20; };
    e = run();
    CHECK(e.found.size() == 29 && e.missed == 11 && e.grids == 3);        // начало, поиск и снова нашёлся
    // Нейросеть молчит, а картинка та же: место подтверждает сама картинка
    covered = [](std::int64_t) { return false; };
    seen = [](int n, std::size_t) { return n < 10 || n > 14; };
    e = run();
    CHECK(e.found.size() == 40 && !e.missed && e.lost < 0);
    // Зацепиться не за что
    seen = [](int, std::size_t i) { return i < 3; };
    e = run();
    CHECK(e.blank && e.found.size() == 1 && calls == 1);
    // Помощник перезапустился: сетка с последнего годного кадра
    seen = [](int, std::size_t) { return true; };
    forget = 15;
    e = run();
    CHECK(e.found.size() == 40 && e.grids == 2 && e.lost < 0);
    forget = -1;
    // Остановили рукой; кадр не собрался
    std::stop_source stop;
    calls = 0;
    e = holdOn(j, [&](const auto &x, const auto &p, std::stop_token t) { if (calls == 6) stop.request_stop(); return net(x, p, t); }, stop.get_token());
    CHECK(e.stopped && e.found.size() >= 7 && e.found.size() <= 8);
    j.picture = [&](std::int64_t n) { return n > 5 ? nullptr : still; };
    e = holdOn(j, net, {});
    CHECK(e.broken && e.found.size() >= 2 && !e.stopped);          // найденное до сбоя остаётся
    j.picture = [&](std::int64_t) { return std::shared_ptr<const core::Dots>(); };
    bool threw = false;
    try { holdOn(j, net, {}); } catch (const Trouble &) { threw = true; }
    CHECK(threw);
}

static int real(int argc, char **argv) {
    Bench::setHelper(argv[1]);
    auto bench = std::make_shared<Bench>();
    const bool cpu = argc > 3 && !std::strcmp(argv[3], "--cpu");
    bench->setCpuOnly(cpu);
    const auto secs = [from = std::chrono::steady_clock::now()] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count(); };
    struct Case { const char *name; Scene s; int count; bool back; double most; };
    std::vector<Case> all{{"предмет вперёд", {}, 60, false, 6}, {"предмет назад", {}, 60, true, 6}, {"поверхность", {true}, 60, false, 10}, {"за столбом", {false, true}, 90, false, 12}, {"однородный", {false, false, true}, 10, false, 1e9}, {"пропал", {false, false, false, true}, 60, false, 8}};
    if (cpu) { all.resize(1); all[0].count = 6; }
    int number = -1;
    for (const Case &c : all) {
        ++number;
        if (const char *one = std::getenv("LAS_ONE"); one && !std::strchr(one, char(48 + number))) continue;
        DotMemory m(bench, argv[2]);
        const HoldJob j = jobOf(c.s, c.count, c.back);
        const double t0 = secs();
        double begun = 0;
        int steps = 0;
        const auto e = holdOn(j, [&](const auto &x, const auto &p, std::stop_token s) { auto r = m.step(x, p, s); ++steps; return r; }, {}, [&](int done, int, bool) { if (done == 1) begun = secs(); });
        double worst = 0, sum = 0;
        for (const auto &a : e.found) { const double d = wrong(j, c.s, a); worst = std::max(worst, d); sum += d; }
        std::printf("%s: найдено %zu из %d, пропущено %d, потерян %lld, сеток %d%s; угол ушёл в среднем на %.2f, худший %.2f точки кадра 1920; первый %.1f с, дальше %.0f мс на кадр, %s %s\n", c.name, e.found.size(), c.count, e.missed, (long long)e.lost, e.grids, e.blank ? ", не за что" : "", sum / double(e.found.size()), worst, begun - t0, (secs() - begun) * 1000 / std::max(1, steps - 1), m.how().gpu ? "видеокарта" : "процессор", m.how().why.c_str());
        if (c.s.plain) CHECK(e.found.size() < 2 || e.blank || worst < 6);
        else if (c.s.leaves) CHECK(e.lost >= 27 && e.lost <= 31);
        else { CHECK(worst < c.most && e.lost < 0); if (!c.s.post) CHECK(int(e.found.size()) == c.count); else CHECK(int(e.found.size()) > c.count * 2 / 3); }
    }
    return failed;
}

int main(int argc, char **argv) {
    if (argc > 2) return real(argc, argv);
    steps();
    std::printf("Слежение по точкам: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
