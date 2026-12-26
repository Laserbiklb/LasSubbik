// Чтение текста с кадра: расчёты, а с моделью — настоящее чтение: eyes_tests помощник --real папка_модели [--cpu] картинка.ppm …
#include "eyes.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>

using namespace core;
static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)

static Dots ppm(const char *name) {
    std::ifstream in(name, std::ios::binary);
    std::string kind;
    int most = 0;
    Dots s;
    in >> kind >> s.w >> s.h >> most;
    in.get();
    s.rgb.resize(std::size_t(s.w) * std::size_t(s.h) * 3);
    in.read(reinterpret_cast<char *>(s.rgb.data()), std::streamsize(s.rgb.size()));
    return s;
}

static int real(int argc, char **argv) {
    neuro::Bench bench;
    const neuro::Eyes eyes(argv[3]);
    for (int i = 4; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--cpu") { bench.setCpuOnly(true); continue; }
        const Dots s = ppm(argv[i]);
        bench.work({}, [&](neuro::Room &r) {
            for (int again = 0; again < 2; ++again) {
                const auto t0 = std::chrono::steady_clock::now();
                const auto where = eyes.find(r, s);
                const auto t1 = std::chrono::steady_clock::now();
                const auto lines = eyes.read(r, s, .35);
                const auto t2 = std::chrono::steady_clock::now();
                const auto ms = [](auto d) { return std::chrono::duration<double, std::milli>(d).count(); };
                if (!again) continue;
                std::printf("== %s %d×%d: строк %zu, искать %.0f мс, всё вместе %.0f мс, %s\n", argv[i], s.w, s.h, where.size(), ms(t1 - t0), ms(t2 - t1), r.card() >= 0 ? "видеокарта" : "процессор");
                for (const ReadLine &l : lines) std::printf("   [%d %d %d %d] %.2f %s\n", l.at.x0, l.at.y0, l.at.x1, l.at.y1, l.sure, l.text.c_str());
            }
        });
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc > 1) neuro::Bench::setHelper(argv[1]);
    if (argc > 4 && std::string_view(argv[2]) == "--real") return real(argc, argv);

    // Вырезка и размер
    Dots s{4, 2, {}};
    for (int i = 0; i < 24; ++i) s.rgb.push_back(std::uint8_t(i * 10));
    CHECK(cut(s, {1, 1, 9, 9}).w == 3 && cut(s, {1, 1, 9, 9}).h == 1 && cut(s, {1, 1, 9, 9}).rgb[0] == 150 && cut(s, {5, 0, 9, 2}).rgb.empty());
    CHECK(resized(s, 4, 2).rgb == s.rgb && resized(s, 0, 5).rgb.empty() && resized(s, 8, 6).rgb.size() == 144);
    const Dots flat{50, 40, std::vector<std::uint8_t>(6000, 77)};
    for (const auto &[w, h] : {std::pair{7, 5}, {200, 90}, {50, 11}}) { const Dots r = resized(flat, w, h); CHECK(r.rgb == std::vector<std::uint8_t>(std::size_t(w * h * 3), 77)); }
    Dots stripes{100, 1, {}};
    for (int i = 0; i < 100; ++i) for (int c = 0; c < 3; ++c) stripes.rgb.push_back(i % 2 ? 255 : 0);
    CHECK(std::abs(resized(stripes, 10, 1).rgb[15] - 127) < 8);        // уменьшая, усредняет, а не выкидывает точки
    // Что подаётся
    int w = 0, h = 0;
    const auto x = forFinding(s, w, h);
    CHECK(w == 32 && h == 32 && x.size() == 3072 && std::abs(x[0] - (20 / 255.f - .485f) / .229f) < 1e-5 && std::abs(x[2048 + 33] - (150 / 255.f - .406f) / .225f) < 1e-5 && x[4] == 0);
    {   // Клочок рядом с уверенной строкой пропадает, а сам по себе остаётся
        std::vector<ReadLine> l{{{0, 0, 9, 9}, "2", .4}, {{20, 0, 90, 9}, "Go back", .99}, {{0, 20, 9, 29}, "I", .9}, {{0, 40, 9, 49}, "maybe", .4}}, one{{{0, 0, 9, 9}, "2", .4}};
        dropSpecks(l);
        dropSpecks(one);
        CHECK(l.size() == 3 && l[0].text == "Go back" && l[2].text == "maybe" && one.size() == 1);
    }
    const auto y = forReading(flat, w);
    CHECK(w == 60 && y.size() == 60 * 48 * 3 && std::abs(y[100] - (77 / 127.5f - 1)) < 1e-5);
    CHECK((forReading({4000, 10, std::vector<std::uint8_t>(120000)}, w), w == 1600) && (forReading({3, 60, std::vector<std::uint8_t>(540)}, w), w == 16));

    // Строки: два слова рядом — одна, вторая ниже — другая, далёкое слово — своя, слабое и точка — нет
    const int W = 320, H = 100;
    std::vector<float> p(std::size_t(W * H));
    const auto fill = [&](Cell c, float v) { for (int j = c.y0; j < c.y1; ++j) for (int i = c.x0; i < c.x1; ++i) p[std::size_t(j * W + i)] = v; };
    fill({20, 20, 60, 30}, .9f);
    fill({74, 20, 120, 31}, .8f);
    fill({40, 60, 130, 70}, .9f);
    fill({220, 20, 300, 30}, .9f);
    fill({200, 60, 260, 70}, .3f);
    fill({300, 80, 302, 82}, .9f);
    const auto lines = linesIn(p.data(), W, W - 10, H);
    CHECK(lines.size() == 3 && lines[0].x0 < 20 && lines[0].x1 > 120 && lines[0].x1 < 140 && lines[0].y0 < 18 && lines[0].y1 > 32 && lines[1].x0 > 200 && lines[1].x1 <= 310 && lines[2].y0 > 45);

    // Буквы
    const Letters a = Letters::parse("PostProcess:\n  character_dict:\n  - '!'\n  - ''''\n  - A\n  - b\r\n  - \\\nOther:\n  - z\n");
    CHECK(a.count() == 7 && !Letters::parse("нет").count());
    const auto say = [&](std::vector<int> ids) {
        std::vector<float> t(ids.size() * 7, .001f);
        for (std::size_t i = 0; i < ids.size(); ++i) t[i * 7 + std::size_t(ids[i])] = .8f;
        return a.said(t.data(), int(ids.size()));
    };
    CHECK(say({6, 3, 3, 0, 3, 4, 6, 2, 1, 5, 6}).text == "AAb '!\\" && std::abs(say({3, 0}).sure - .8) < 1e-6 && say({0, 0}).text.empty() && say({0}).sure == 0);

    std::vector<float> shy(4 * 7, .001f);          // между буквами еле заметный намёк на пробел
    shy[3] = shy[14] = shy[21] = .9f;
    shy[7 + 0] = .9f;
    shy[21] = .001f;
    shy[21 + 4] = .9f;
    shy[14 + 6] = .05f;
    CHECK(a.said(shy.data(), 4).text == "A b");
    shy[14 + 6] = .01f;
    CHECK(a.said(shy.data(), 4).text == "Ab");

    // Блоки
    const auto b = blocksOf({{{10, 44, 90, 60}, "second"}, {{200, 21, 280, 41}, "right"}, {{10, 20, 100, 40}, "first"}, {{10, 90, 60, 99}, "far"}}, 400);
    CHECK(b.size() == 4 && b[0].text == "first" && b[1].text == "right" && b[2].text == "second" && b[3].text == "far");
    const auto two = blocksOf({{{10, 44, 90, 60}, "second"}, {{5, 20, 100, 40}, "first"}, {{10, 90, 60, 99}, "far"}}, 400);
    CHECK(two.size() == 2 && two[0].text == "first second" && two[0].at == Cell{5, 20, 100, 60} && two[1].text == "far");
    CHECK(readingScale(100, 20) == 4 && std::abs(readingScale(550, 100) - 2) < 1e-9 && readingScale(9000, 100) == .5);
    std::printf("Чтение текста с кадра: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
