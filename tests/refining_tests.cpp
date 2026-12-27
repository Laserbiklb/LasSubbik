// «Стереть», «Максимум», без нейросети: окна, доли, шум, шаги, края и сдвиг цвета
#include "refining.h"
#include <cmath>
#include <cstdio>

using namespace core;
static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)

int main() {
    using P = std::vector<PaintPart>;
    // Числа — из счёта авторов (get_frames_context_swap)
    CHECK(refineWindows(22, false) == P{{0, 22}} && refineWindows(22, true) == P{{0, 22}});
    CHECK(refineWindows(23, false) == P{{0, 22}, {1, 23}} && refineWindows(23, true) == P{{0, 22}, {1, 23}});
    CHECK(refineWindows(48, false) == P{{0, 22}, {17, 39}, {26, 48}} && refineWindows(48, true) == P{{0, 22}, {11, 33}, {26, 48}});
    CHECK(refineWindows(80, false) == P{{0, 22}, {17, 39}, {34, 56}, {51, 73}, {58, 80}} && refineWindows(80, true) == P{{0, 22}, {11, 33}, {28, 50}, {45, 67}, {58, 80}});
    for (int n = 22; n < 200; ++n) for (const bool shifted : {false, true}) {
        std::vector<int> seen(static_cast<std::size_t>(n));
        for (const PaintPart &p : refineWindows(n, shifted)) { CHECK(p.size() == 22 && p.from >= 0 && p.to <= n); for (int i = p.from; i < p.to; ++i) ++seen[std::size_t(i)]; }
        for (const int k : seen) CHECK(k > 0);
    }
    const auto s = refineShare(5);
    CHECK(s.size() == 22 && std::abs(s[0] - 1.f / 6) < 1e-6 && std::abs(s[3] - 4.f / 6) < 1e-6 && s[4] == 1 && s[21] == 1 && refineShare(0)[0] == 1);

    CHECK(refinePieces(80) == P{{0, 80}} && refinePieces(91) == P{{0, 80}, {69, 91}} && refinePieces(120) == P{{0, 80}, {70, 120}} && refinePieces(15) == P{{0, 15}});
    for (int n = 22; n < 400; ++n) {
        const auto p = refinePieces(n);
        for (int f = 0; f < n; ++f) { double all = 0; int in = 0; for (std::size_t k = 0; k < p.size(); ++k) { all += paintShare(p, k, f); in += f >= p[k].from && f < p[k].to; } if (std::abs(all - 1) > 1e-9 || in > 2) { CHECK(!"доли куска"); break; } }
        CHECK(p.back().size() >= 22);
    }

    Draws a(42), b(42), c(43);
    const auto x = a(100000), y = b(100000), z = c(100000);
    double mean = 0, wide = 0;
    for (const float v : x) { mean += v; wide += double(v) * v; }
    CHECK(x == y && x != z && std::abs(mean / 100000) < .01 && std::abs(wide / 100000 - 1) < .02);

    // Шум угадан верно — после второго шага остаётся сама картинка
    {
        std::vector<float> v{.3f, -.8f}, e{.5f, 1.2f};
        const double at[] = {std::sqrt(0.00466009508818388), 0};   // квадрат — доля картинки на шаге 999
        std::vector<float> n{float(at[0] * .3 + std::sqrt(1 - at[0] * at[0]) * .5), float(at[0] * -.8 + std::sqrt(1 - at[0] * at[0]) * 1.2)};
        refineStep(n, e, 0);
        refineStep(n, e, 1);
        CHECK(std::abs(n[0] - .3f) < .03f && std::abs(n[1] + .8f) < .05f);
    }

    Hole h(40 * 30);
    h[15 * 40 + 20] = 1;
    const Hole wider = swollen(h, 40, 30, 3);
    int count = 0;
    for (const auto v : wider) count += v;
    CHECK(count == 49 && wider[12 * 40 + 17] && wider[18 * 40 + 23] && !wider[11 * 40 + 20] && swollen(h, 40, 30, 0) == h);
    const auto cover = refineCover(h, 40, 30, 3);
    CHECK(cover[15 * 40 + 20] == 1 && cover[12 * 40 + 17] == 1 && cover[15 * 40 + 25] > 0 && cover[15 * 40 + 25] < 1 && cover[15 * 40 + 25] > cover[15 * 40 + 28] && cover[0] == 0);

    // Нейросеть подвинула цвет всего кадра: в дыре он встаёт на место
    {
        Pixels frame{64, 48, std::vector<std::uint32_t>(64 * 48)}, made = frame;
        Hole hole(64 * 48);
        for (int j = 0; j < 48; ++j) for (int i = 0; i < 64; ++i) {
            const std::size_t p = std::size_t(j * 64 + i);
            const std::uint32_t r = std::uint32_t(300 + i * 4), g = 500, l = std::uint32_t(200 + j * 5);
            frame.data[p] = r | g << 10 | l << 20 | 3u << 30;
            made.data[p] = (r + 12) | (g - 9) << 10 | (l + 5) << 20 | 3u << 30;
            hole[p] = i >= 20 && i < 44 && j >= 12 && j < 36;
        }
        untint(made, frame, hole);
        int worst = 0;
        for (std::size_t p = 0; p < hole.size(); ++p) for (int v = 0; v < 3; ++v) worst = std::max(worst, std::abs(int(made.data[p] >> v * 10 & 1023) - int(frame.data[p] >> v * 10 & 1023)));
        CHECK(worst <= 1);
        Pixels same = made;
        untint(same, frame, Hole(hole.size(), 1));         // известного нет — не трогает
        CHECK(same.data == made.data);
    }
    std::printf("«Максимум», расчёты: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
