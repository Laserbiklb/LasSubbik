// Файлы Photoshop: файлы собираются здесь же по описанию формата, потом портятся.
#include "inflate.h"
#include "inflate_sample.h"
#include "psd.h"
#include "psd_build.h"
#include <chrono>
#include <cstdio>
#include <random>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace core;
using Bytes = std::vector<std::uint8_t>;

using namespace psdfile;
static bool right(const Bytes &v, int w, int h, bool gray, const auto &alpha) {
    if (v.size() != std::size_t(w * h * 4)) return false;
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) for (int c = 0; c < 4; ++c)
        if (v[std::size_t((y * w + x) * 4 + c)] != (c == 3 ? alpha(x, y) : value(gray ? 0 : c, x, y))) return false;
    return true;
}
static unsigned plain(int x, int y) { return value(3, x, y); }

static void unpacking() {
    Bytes want, out;
    for (int i = 0; i < 3000; ++i) want.push_back(std::uint8_t(i % 5 ? (i * i / 7 + i % 13) & 255 : 65));
    for (int i = 0; i < 300; ++i) for (const char c : std::string("LasSubbik ")) want.push_back(std::uint8_t(c));
    CHECK(inflate(kPacked, sizeof kPacked, out, want.size()) && out == want);
    CHECK(inflate(kFixed, sizeof kFixed, out, 900, false) && out == Bytes(want.end() - 900, want.end()));
    CHECK(inflate(kPacked, sizeof kPacked, out, 100) && out == Bytes(want.begin(), want.begin() + 100));      // нужно меньше — столько и будет
    CHECK(!inflate(kPacked, sizeof kPacked, out, want.size() + 1) && !inflate(kPacked, 40, out, want.size()) && !inflate(kPacked, 0, out, 1) && !inflate(want.data(), want.size(), out, 10));
}

static void layers() {
    for (const bool big : {false, true}) for (const int depth : {8, 16}) for (const int mode : {3, 1}) for (const Way way : {Raw, Rle, Zip, Delta}) {
        const Doc d{big, depth, mode, 64, 40};
        Layer a, b;
        a.w = 64; a.h = 40; a.way = way; a.name = "Фон";
        b.left = -5; b.top = 7; b.w = 21; b.h = 13; b.way = way; b.opacity = 51; b.name = "Надпись 😀";
        Psd p;
        CHECK(p.read(build(d, {a, b})) == Psd::Fail::None && p.width() == 64 && p.height() == 40 && p.layers().size() == 2);
        if (p.layers().size() != 2) continue;
        const PsdLayer &l = p.layers()[1];
        CHECK(p.layers()[0].name == "Фон" && l.name == "Надпись 😀" && l.left == -5 && l.top == 7 && l.width == 21 && l.height == 13 && std::abs(l.opacity - .2) < 1e-9 && !l.hidden && l.blend == "norm");
        Bytes v;
        CHECK(p.pixels(0, v) && right(v, 64, 40, mode == 1, plain) && p.pixels(1, v) && right(v, 21, 13, mode == 1, plain));
        CHECK(p.merged(v) && right(v, 64, 40, mode == 1, [](int, int) { return 255u; }));
        CHECK(!p.pixels(2, v) && !p.pixels(-1, v));
    }
}

static void groups() {
    const auto one = [](const char *name, int section = 0) { Layer l; l.name = name; l.section = section; if (!section) { l.w = 10; l.h = 6; } return l; };
    // Снизу вверх: фон; папка со слоем, внутри неё скрытая папка; пустой слой
    Layer end1 = one("</1>", 3), in = one("внутри"), end2 = one("</2>", 3), deep = one("глубоко"), head2 = one("Папка 2", 2), head1 = one("Папка 1", 1), top = one("сверху"), empty = one("пустой");
    head2.hidden = true; head1.opacity = 128; in.opacity = 128; empty.w = empty.h = 0;
    Psd p;
    CHECK(p.read(build({}, {one("фон"), end1, in, end2, deep, head2, head1, empty, top})) == Psd::Fail::None && p.layers().size() == 4);
    if (p.layers().size() == 4) {
        const auto &l = p.layers();
        CHECK(l[0].name == "фон" && l[1].name == "внутри" && l[2].name == "глубоко" && l[3].name == "сверху");
        CHECK(std::abs(l[1].opacity - 128. * 128 / 255 / 255) < 1e-9 && !l[1].hidden && l[2].hidden && std::abs(l[2].opacity - 128. / 255) < 1e-9 && l[3].opacity == 1 && !l[3].hidden);
    }
    // Маска и обрезка по слою ниже
    Layer masked = one("маска"), base = one("основа"), inside = one("в основе");
    masked.mask = 255;
    base.left = 5;
    inside.clipped = true;
    CHECK(p.read(build({}, {masked, base, inside})) == Psd::Fail::None && p.layers().size() == 3);
    Bytes v;
    CHECK(p.pixels(0, v) && right(v, 10, 6, false, [](int x, int y) { return x < 5 ? 0u : plain(x, y); }));
    CHECK(p.layers()[2].clipped && p.pixels(2, v) && right(v, 10, 6, false, [](int x, int y) { return x < 5 ? 0u : x - 5 < 4 ? 0u : plain(x, y); }));
    // Слоёв нет — готовая картинка
    CHECK(p.read(build({}, {})) == Psd::Fail::None && p.layers().empty() && p.merged(v) && right(v, 64, 40, false, [](int, int) { return 255u; }));
}

static void broken() {
    Psd p;
    CHECK(p.open("нет такого.psd") == Psd::Fail::NotFound && p.read("") == Psd::Fail::NotPsd && p.read("8BIM") == Psd::Fail::NotPsd);
    CHECK(p.read(build({false, 8, 4, 8, 8}, {})) == Psd::Fail::Unsupported);       // CMYK
    std::mt19937 g(5);
    int fine = 0;
    std::vector<std::uint8_t> v;
    for (int round = 0; round < 6000; ++round) {
        Layer a, b;
        a.w = 20; a.h = 12; a.way = Way(round % 4); a.mask = 0;
        b.w = 9; b.h = 9; b.clipped = true; b.way = Way(round / 4 % 4);
        std::string s = build({round % 3 == 0, round % 5 ? 8 : 16, 3, 20, 12}, {a, b});
        if (round % 2) s.resize(g() % s.size());
        else for (int i = 0; i < 1 + int(g() % 4); ++i) s[g() % (i ? 700 : s.size())] = char(g());
        if (p.read(std::move(s)) != Psd::Fail::None) continue;
        ++fine;
        std::int64_t points = 0;
        for (const PsdLayer &l : p.layers()) points += std::int64_t(l.width) * l.height;
        if (points + std::int64_t(p.width()) * p.height() > 4'000'000) continue;  // огромные пустые холсты здесь только тратят время
        for (int i = 0; i < int(p.layers().size()); ++i) p.pixels(i, v);
        p.merged(v);
    }
    std::printf("  испорчено 6000 файлов: ни одного падения, %d открылись\n", fine);
    CHECK(fine > 0);
    Layer big;
    big.w = 4000; big.h = 3000; big.way = Rle;
    const std::string s = build({false, 8, 3, 4000, 3000}, {big}, false);
    const auto t = std::chrono::steady_clock::now();
    CHECK(p.read(s) == Psd::Fail::None && p.pixels(0, v));
    std::printf("  слой 4000×3000: %.0f мс\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count());
}

int main() {
#ifdef _WIN32
    std::system("chcp 65001 >nul");
#endif
    unpacking(); layers(); groups(); broken();
    std::printf("Файлы Photoshop: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
