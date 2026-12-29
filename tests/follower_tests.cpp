// Слежение «По форме»: ход по кадрам, потеря, одинаковые кадры, назад, остановка — на подставной нейросети.
// С настоящей: follower_tests <LasSubbik2Neuro.exe> <папка edgetam> [--cpu] — нарисованная сцена с известным ответом
#include "cutout.h"
#include "follower.h"
#include "formline.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace neuro;
using core::Spot;

// Пёстрый кот едет по пёстрому фону, мнётся и поворачивается; на пути — столб
static bool cat(double t, double x, double y) {
    const double cx = 230 + 170 * t, cy = 280 + 60 * std::sin(2.2 * t), a = .35 * std::sin(3 * t), k = 1 + .15 * std::sin(5 * t);
    const double dx = x - cx, dy = y - cy, u = (dx * std::cos(a) + dy * std::sin(a)) / k, v = (-dx * std::sin(a) + dy * std::cos(a)) * k;
    const auto oval = [&](double ox, double oy, double rx, double ry) { return std::pow((u - ox) / rx, 2) + std::pow((v - oy) / ry, 2) <= 1; };
    return oval(0, 40, 75, 85) || oval(0, -55, 60, 50) || oval(-78, 40, 18, 48) || oval(78, 40, 18, 48);
}
static bool post(double t, double x) { const double a = 1050 - 330 * t; return x >= a && x < a + 150; }
static double mess(double x, double y) {
    const auto r = [](int i, int j) { std::uint32_t h = std::uint32_t(i) * 374761393u + std::uint32_t(j) * 668265263u; h = (h ^ (h >> 13)) * 1274126177u; return double((h ^ (h >> 16)) & 255) / 255; };
    const int i = int(std::floor(x)), j = int(std::floor(y));
    const double a = x - i, b = y - j;
    return (r(i, j) * (1 - a) + r(i + 1, j) * a) * (1 - b) + (r(i, j + 1) * (1 - a) + r(i + 1, j + 1) * a) * b;
}
static std::shared_ptr<const core::Dots> scene(double t, bool there = true, int w = 960, int h = 540) {
    auto p = std::make_shared<core::Dots>(core::Dots{w, h, std::vector<std::uint8_t>(std::size_t(w) * std::size_t(h) * 3)});
    for (int j = 0; j < h; ++j) for (int i = 0; i < w; ++i) {
        const double x = (i + .5) * 960 / w, y = (j + .5) * 540 / h;
        double c[3];
        const double m = mess((x + 30 * t) / 60, y / 60), n = mess((x + 30 * t) / 9 + 100, y / 9);
        c[0] = 60 + 90 * m + 40 * n; c[1] = 90 + 70 * n + 30 * m; c[2] = 70 + 110 * m;
        if (there && cat(t, x, y)) { c[0] = 235; c[1] = 160 + 15 * n; c[2] = 65; }
        if (post(t, x)) { c[0] = 70; c[1] = 95; c[2] = 120; }
        for (int q = 0; q < 3; ++q) p->rgb[(std::size_t(j) * std::size_t(w) + std::size_t(i)) * 3 + std::size_t(q)] = std::uint8_t(c[q]);
    }
    return p;
}
static double alike(const std::vector<Spot> &line, double t) {                    // совпадение с правдой, 0…1
    double both = 0, any = 0;
    for (int j = 0; j < 270; ++j) for (int i = 0; i < 480; ++i) {
        const double x = i * 2 + 1, y = j * 2 + 1;
        bool in = false;
        for (std::size_t a = 0, b = line.size() - 1; a < line.size(); b = a++) {
            const Spot p{line[a].x * 960, line[a].y * 540}, q{line[b].x * 960, line[b].y * 540};
            if ((p.y > y) != (q.y > y) && x < (q.x - p.x) * (y - p.y) / (q.y - p.y) + p.x) in = !in;
        }
        const bool is = cat(t, x, y) && !post(t, x);
        both += in && is;
        any += in || is;
    }
    return any ? both / any : 1;
}

static std::vector<float> disc(double x) {
    std::vector<float> v(std::size_t(kFormMask) * kFormMask);
    for (int j = 0; j < kFormMask; ++j) for (int i = 0; i < kFormMask; ++i) v[std::size_t(j) * kFormMask + std::size_t(i)] = float(20 - std::hypot(i - x * kFormMask, j - 128.));
    return v;
}
static std::shared_ptr<const core::Dots> plain(int v) { return std::make_shared<core::Dots>(core::Dots{96, 54, std::vector<std::uint8_t>(96 * 54 * 3, std::uint8_t(v))}); }

static void steps() {
    core::FollowStart s{{.2, .3}, {.4, .5}, {{.3, .3, true}, {.5, .5, false}}};
    const auto pts = formPoints(s, false);
    CHECK(pts.size() == 4 && pts[0].kind == 2 && pts[1].kind == 3 && pts[1].at.x == .4 && pts[2].kind == 1 && pts[3].kind == 0 && formPoints(s, true).size() == 2);
    const auto px = formPixels(*plain(255));
    CHECK(px.size() == 3u * 1024 * 1024 && std::abs(px[0] - 2.2489f) < 1e-3 && std::abs(px.back() - 2.64f) < 1e-3);

    std::vector<std::int64_t> asked;
    std::vector<std::size_t> given;
    int seen = 0;
    FollowJob j{s, 10, 40, 16. / 9, [&](std::int64_t f) { asked.push_back(f); return plain(int(f) * 5); }};
    const FormNet good = [&](const std::vector<float> &, const std::vector<FormPoint> &p, std::stop_token) { given.push_back(p.size()); return disc(.3 + .01 * seen++); };
    int last = 0;
    auto e = followForm(j, good, {}, [&](int done, int of, const core::FormAt *f) { CHECK(of == 31 && done == last + 1 && f); last = done; });
    CHECK(e.found.size() == 31 && e.lost < 0 && !e.stopped && e.looked == 31 && given.front() == 4 && given[1] == 0 && asked.size() == 31);
    CHECK(e.found.front().frame == 10 && e.found.back().frame == 40 && std::abs(core::formArea(e.found[0].line) - 3.1416 * 400 / 65536) < 3e-4);

    // Назад — с того же кадра к началу; кадры читаются пачками по порядку
    asked.clear();
    std::swap(j.from, j.to);
    e = followForm(j, good, {});
    CHECK(e.found.size() == 31 && e.found.front().frame == 40 && e.found.back().frame == 10 && asked.size() == 31 && asked[0] == 17 && asked[23] == 40 && asked[24] == 10);
    std::swap(j.from, j.to);

    // Одинаковые кадры — одна работа; кадр после пустого, похожий на него, берёт последний контур
    j.picture = [&](std::int64_t f) { return plain(int(f / 3) * 5); };
    e = followForm(j, good, {});
    CHECK(e.found.size() == 31 && e.looked == 11 && e.found[2].line == e.found[3].line && e.found[1].line != e.found[2].line);
    seen = 0;
    e = followForm(j, [&](const std::vector<float> &, const std::vector<FormPoint> &, std::stop_token) { return ++seen == 3 ? std::vector<float>{} : disc(.3); }, {});
    CHECK(e.found.size() == 30 && e.missed == 1 && e.lost < 0);

    // Потерялся: двенадцать кадров подряд
    j.picture = [&](std::int64_t f) { return plain(int(f) * 5); };
    seen = 0;
    e = followForm(j, [&](const std::vector<float> &, const std::vector<FormPoint> &, std::stop_token) { return ++seen > 5 ? std::vector<float>{} : disc(.3); }, {});
    CHECK(e.found.size() == 5 && e.lost == 14 && e.missed == 0 && seen == 17);
    seen = 0;                                              // нашёлся на двенадцатом
    e = followForm(j, [&](const std::vector<float> &, const std::vector<FormPoint> &, std::stop_token) { ++seen; return seen > 5 && seen < 17 ? std::vector<float>{} : disc(.3); }, {});
    CHECK(e.found.size() == 20 && e.lost < 0 && e.missed == 11);
    seen = 0;                                              // нет на первом же — сразу стоп
    e = followForm(j, [&](const std::vector<float> &, const std::vector<FormPoint> &, std::stop_token) { ++seen; return std::vector<float>{}; }, {});
    CHECK(e.found.empty() && e.lost == 10 && seen == 1);

    // Остановили рукой — найденное остаётся; кадр не собрался — беда
    std::stop_source stop;
    seen = 0;
    e = followForm(j, [&](const std::vector<float> &, const std::vector<FormPoint> &, std::stop_token) { if (++seen == 4) stop.request_stop(); return disc(.3); }, stop.get_token());
    CHECK(e.stopped && e.found.size() == 4);
    j.picture = [&](std::int64_t f) { return f > 12 ? nullptr : plain(int(f) * 5); };
    e = followForm(j, good, {});
    CHECK(e.broken && e.found.size() >= 2 && !e.stopped);          // найденное до сбоя остаётся
    j.picture = [&](std::int64_t) { return std::shared_ptr<const core::Dots>(); };
    bool threw = false;
    try { followForm(j, good, {}); } catch (const Trouble &) { threw = true; }
    CHECK(threw);
    CHECK(findForm(*plain(9), pts, good, {}).size() > 8 && findForm(*plain(9), pts, [](const std::vector<float> &, const std::vector<FormPoint> &, std::stop_token) { return std::vector<float>{}; }, {}).empty());
}

static int real(int argc, char **argv) {
    Bench::setHelper(argv[1]);
    auto bench = std::make_shared<Bench>();
    bench->setCpuOnly(argc > 3 && !std::strcmp(argv[3], "--cpu"));
    const int count = argc > 3 ? 16 : 60;
    const auto from = std::chrono::steady_clock::now();
    const auto secs = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count(); };
    for (const bool click : {true, false}) {
        FormMemory m(bench, argv[2]);
        const auto net = [&](const std::vector<float> &x, const std::vector<FormPoint> &p, std::stop_token s) { return m.step(x, p, s); };
        core::FollowStart s;
        if (click) s.dots = {{230. / 960, 300. / 540, true}};
        else { s.from = {134. / 960, 175. / 540}; s.to = {326. / 960, 405. / 540}; }
        const double t0 = secs();
        const auto one = findForm(*scene(0), formPoints(s, click), net, {});
        std::printf("%s: %.3f от правды, точек %zu, %.2f с, %s %s\n", click ? "щелчок" : "рамка", one.empty() ? 0 : alike(one, 0), one.size(), secs() - t0, m.how().gpu ? "видеокарта" : "процессор", m.how().why.c_str());
        CHECK(!one.empty() && alike(one, 0) > .95);
    }
    for (const bool back : {false, true}) {
        FormMemory m(bench, argv[2]);
        FollowJob j{{{134. / 960, 175. / 540}, {326. / 960, 405. / 540}, {}}, 0, count - 1, 16. / 9, {}};
        j.picture = [&](std::int64_t f) { return scene(double(back ? count - 1 - f : f) / 15); };
        if (back) std::swap(j.from, j.to);
        const double t0 = secs();
        double begun = 0;
        const auto e = followForm(j, [&](const std::vector<float> &x, const std::vector<FormPoint> &p, std::stop_token s) { return m.step(x, p, s); }, {}, [&](int done, int, const core::FormAt *) { if (done == 1) begun = secs(); });
        double worst = 1, sum = 0;
        for (const auto &f : e.found) { const double a = alike(f.line, double(back ? count - 1 - f.frame : f.frame) / 15); worst = std::min(worst, a); sum += a; }
        std::printf("%s: кадров %zu из %d, в среднем %.3f, худший %.3f; первый %.2f с, дальше %.0f мс на кадр, %s\n", back ? "назад" : "вперёд", e.found.size(), count, sum / double(std::max<std::size_t>(1, e.found.size())), worst, begun - t0, (secs() - begun) * 1000 / (count - 1), m.how().gpu ? "видеокарта" : "процессор");
        CHECK(int(e.found.size()) == count && worst > .8 && sum / count > .97);          // худший — где кот почти весь за столбом
    }
    return failed;
}

// Дважды: целиком и крупно; увидела вблизи другое — верим первому
static void things() {
    core::Dots p{400, 300, std::vector<std::uint8_t>(400 * 300 * 3, 100)};
    int looks = 0;
    std::vector<std::vector<FormPoint>> asked;
    bool wild = false;
    const auto make = [&]() -> FormNet { return [&](const std::vector<float> &x, const std::vector<FormPoint> &q, std::stop_token) {
        CHECK(x.size() == 3u * 1024 * 1024);
        asked.push_back(q);
        const bool close = looks++ % 2;
        std::vector<float> v(std::size_t(kFormMask) * kFormMask, -5.f);
        const int a = close ? (wild ? 200 : 30) : 100, b = close ? 226 : 150;
        for (int j = a; j < b; ++j) for (int i = a; i < b; ++i) v[std::size_t(j) * kFormMask + std::size_t(i)] = 5;
        return v;
    }; };
    auto t = findThing(p, {{{.5, .5}, 1}}, make, {});
    CHECK(t && looks == 2 && t->where.w() < 120 && t->where.x0 > 130 && asked[1].size() == 3 && asked[1][0].kind == 2 && std::abs(asked[1][2].at.x - (200. - t->where.x0) / t->where.w()) < 1e-9);
    wild = true;
    t = findThing(p, {{{.5, .5}, 1}}, make, {});
    CHECK(t && t->where == (core::Cell{0, 0, 400, 300}));
    // Рамкой: взят фон вдоль рамки — спрошено ещё раз, с серединой; предмет её не касается — второй раз не спрашивают
    for (const bool loose : {true, false}) {
        std::vector<std::size_t> counts;
        const auto t2 = findThing(p, {{{.2, .2}, 2}, {{.8, .8}, 3}}, [&]() -> FormNet { return [&](const std::vector<float> &, const std::vector<FormPoint> &q, std::stop_token) {
            const bool back = loose && counts.empty();
            counts.push_back(q.size());
            std::vector<float> v(std::size_t(kFormMask) * kFormMask, -5.f);
            for (int j = 0; j < kFormMask; ++j) for (int i = 0; i < kFormMask; ++i) if ((std::abs(i - 128) < 40 && std::abs(j - 128) < 40) != back) v[std::size_t(j) * kFormMask + std::size_t(i)] = 5;
            return v;
        }; }, {});
        CHECK(t2 && counts[0] == 2 && (loose ? counts[1] == 3 : counts[1] == 2) && counts.size() == (loose ? 3u : 2u));
    }
    CHECK(!findThing(p, {{{.5, .5}, 1}}, []() -> FormNet { return [](const std::vector<float> &, const std::vector<FormPoint> &, std::stop_token) { return std::vector<float>{}; }; }, {}));
    // Ответы разной подробности: SAM 3 — 288, EdgeTAM за ней — 256; второй взгляд сверяется с первым по месту, а не по клеткам
    for (const bool same : {true, false}) {
        int k = 0;
        const FormLook two = [&](const core::Dots &d, const std::vector<FormPoint> &, std::stop_token) {
            const int n = k++ ? 256 : SharpEye::kMask;
            CHECK(k == 1 ? d.w == 400 : d.w < 200);
            std::vector<float> v(std::size_t(n) * std::size_t(n), -5.f);
            const double a = k == 1 ? .4 : same ? .13 : .7, b = k == 1 ? .6 : .87;
            for (int j = int(a * n); j < int(b * n); ++j) for (int i = int(a * n); i < int(b * n); ++i) v[std::size_t(j) * std::size_t(n) + std::size_t(i)] = 5;
            return v;
        };
        const auto t3 = findThing(p, {{{.5, .5}, 1}}, two, {});
        CHECK(t3 && k == 2 && t3->side == (same ? 256 : SharpEye::kMask) && t3->mask.size() == std::size_t(t3->side) * std::size_t(t3->side) && (t3->where.w() == 400) != same);
    }
}

// SAM 3 не завелась — смотрит другая, и видно это только по отчёту
static void spare() {
    Bench::setHelper("нет такого помощника.exe");
    auto eye = std::make_shared<SharpEye>(std::make_shared<Bench>(), "нет");
    int other = 0;
    const FormLook look = sharpLook(eye, [&](const core::Dots &, const std::vector<FormPoint> &q, std::stop_token) { other += int(q.size()); return disc(.3); });
    CHECK(findForm(*plain(9), {{{.3, .5}, 1}}, look, {}).size() > 8 && other == 1 && eye->looked() == 0);
    CHECK(look(*plain(9), {{{.3, .5}, 1}, {{.1, .1}, 0}}, {}).size() == std::size_t(kFormMask) * kFormMask && other == 3);
}

// follower_tests <помощник> <папка sam3> --pair <папка edgetam>: слежение, SAM 3 и снова слежение — вместе в видеопамяти не лежат
static int pairUp(char **argv) {
    Bench::setHelper(argv[1]);
    auto bench = std::make_shared<Bench>();
    auto eye = std::make_shared<SharpEye>(bench, argv[2]);
    const auto used = [](const char *what) { std::printf("%s: ", what); std::fflush(stdout); std::system("nvidia-smi --query-gpu=memory.used --format=csv,noheader"); };
    const std::vector<FormPoint> q{{{230. / 960, 300. / 540}, 1}};
    for (int k = 0; k < 2; ++k) {
        FormMemory m(bench, argv[4]);
        for (int i = 0; i < 6; ++i) CHECK(!m.step(formPixels(*scene(i / 15.)), i ? std::vector<FormPoint>{} : q, {}).empty());
        CHECK(m.how().gpu && !m.how().fellBack);
        used("слежение");
        const auto y = eye->look(*scene(k / 15.), q, {});
        CHECK(y && !y->empty() && eye->looked() == k + 1);
        used("SAM 3");
    }
    std::printf("Проверок %d, не прошло %d\n", total, failed);
    return failed;
}

// follower_tests <помощник> <папка sam3> --sharp: видеокарта против процессора по числам, потом кот щелчком и рамкой
static int sharp(char **argv) {
    Bench::setHelper(argv[1]);
    auto bench = std::make_shared<Bench>();
    const auto from = std::chrono::steady_clock::now();
    const auto secs = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count(); };
    const auto p = scene(0);
    const core::Dots s = core::resized(*p, SharpEye::kSide, SharpEye::kSide);
    std::vector<float> x(s.rgb.size());
    for (std::size_t c = 0; c < 3; ++c) for (std::size_t i = 0; i < x.size() / 3; ++i) x[c * (x.size() / 3) + i] = float(s.rgb[i * 3 + c]) / 127.5f - 1.f;
    const Tensor in({1, 3, SharpEye::kSide, SharpEye::kSide}, x);
    std::vector<Got> y[2];
    for (const bool cpu : {false, true}) bench->work({}, [&](Room &r) { y[cpu] = r.load(std::filesystem::path(argv[2]) / "vision_encoder_fp16.onnx", cpu)->run({{"pixel_values", in}}, {{"image_embeddings.0"}, {"image_embeddings.1"}, {"image_embeddings.2"}}); }, Bench::Use::Heavy);
    for (std::size_t k = 0; k < 3; ++k) {
        const float *a = y[0][k].value.as<float>(), *b = y[1][k].value.as<float>();
        double d = 0, all = 0, most = 0;
        for (std::size_t i = 0; i < y[0][k].value.count(); ++i) { d += std::pow(double(a[i]) - b[i], 2); all += std::pow(double(b[i]), 2); most = std::max(most, std::abs(double(a[i]) - b[i])); }
        std::printf("таблица %zu: расходится на %.4f, самое большее %.4f\n", k, std::sqrt(d / all), most);
        CHECK(std::sqrt(d / all) < .03);
    }
    y[0].clear(); y[1].clear();
    bench->release();
    auto eye = std::make_shared<SharpEye>(bench, argv[2]);
    int other = 0;
    const FormLook look = sharpLook(eye, [&](const core::Dots &, const std::vector<FormPoint> &, std::stop_token) { ++other; return std::vector<float>{}; });
    const std::vector<FormPoint> ways[]{{{{230. / 960, 300. / 540}, 1}}, {{{134. / 960, 175. / 540}, 2}, {{326. / 960, 405. / 540}, 3}}, {{{230. / 960, 300. / 540}, 1}, {{700. / 960, 100. / 540}, 0}}};
    for (const auto &q : ways) {
        const double t0 = secs();
        const auto one = findForm(*p, q, look, {});
        std::printf("%s: %.3f от правды, точек %zu, %.2f с\n", q[0].kind == 2 ? "рамка" : q.size() == 1 ? "щелчок" : "щелчок и «не это»", one.empty() ? 0 : alike(one, 0), one.size(), secs() - t0);
        CHECK(!one.empty() && alike(one, 0) > .95);
    }
    CHECK(other == 0 && eye->looked() == 1);               // кадр тот же — видеокарту просили один раз
    std::printf("Проверок %d, не прошло %d\n", total, failed);
    return failed;
}

// follower_tests <помощник> <папка edgetam> --cut <вход> <выход> x y [x2 y2]: вход — ширина, высота (int32) и RGBA; место — в долях
static int cutReal(char **argv, int argc) {
    std::ifstream f(argv[4], std::ios::binary);
    std::int32_t z[2]{};
    f.read(reinterpret_cast<char *>(z), 8);
    std::vector<std::uint8_t> d(std::size_t(z[0]) * std::size_t(z[1]) * 4);
    f.read(reinterpret_cast<char *>(d.data()), std::streamsize(d.size()));
    core::Dots p{z[0], z[1], {}};
    for (std::size_t i = 0; i < d.size(); i += 4) p.rgb.insert(p.rgb.end(), {d[i], d[i + 1], d[i + 2]});
    std::vector<FormPoint> q;
    if (argc > 9 && argv[8][0] != '-') q = {{{std::atof(argv[6]), std::atof(argv[7])}, 2}, {{std::atof(argv[8]), std::atof(argv[9])}, 3}};
    else q = {{{std::atof(argv[6]), std::atof(argv[7])}, 1}};
    auto bench = std::make_shared<Bench>();
    Bench::setHelper(argv[1]);
    const auto t0 = std::chrono::steady_clock::now();
    const auto ms = [&] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); };
    // Одиннадцатым — папка sam3: сначала смотрит она (для щелчка вместо второй точки — «- -»)
    const char *best = argc > 10 ? argv[10] : nullptr;
    FormLook look = lookWith([&]() -> FormNet { return [m = std::make_shared<FormMemory>(bench, argv[2])](const std::vector<float> &x, const std::vector<FormPoint> &w, std::stop_token s) { return m->step(x, w, s); }; });
    if (best) look = sharpLook(std::make_shared<SharpEye>(bench, best), look);
    const auto t = findThing(p, q, look, {});
    const double net = ms();
    const bool good = t && core::cutThing(d, z[0], z[1], t->mask, t->side, t->where);
    std::printf("%s: нейросеть %.0f мс, край %.0f мс, участок %d,%d – %d,%d\n", good ? "вырезано" : "не нашлось", net, ms() - net, t ? t->where.x0 : 0, t ? t->where.y0 : 0, t ? t->where.x1 : 0, t ? t->where.y1 : 0);
    std::ofstream(argv[5], std::ios::binary).write(reinterpret_cast<const char *>(d.data()), std::streamsize(d.size()));
    return good ? 0 : 1;
}

int main(int argc, char **argv) {
    if (argc > 7 && !std::strcmp(argv[3], "--cut")) return cutReal(argv, argc);
    if (argc > 4 && !std::strcmp(argv[3], "--pair")) return pairUp(argv);
    if (argc > 3 && !std::strcmp(argv[3], "--sharp")) try { return sharp(argv); } catch (const std::exception &e) { std::printf("не вышло: %s\n", e.what()); return 1; }
    if (argc > 2) return real(argc, argv);
    steps(); things(); spare();
    std::printf("Слежение, ход по кадрам: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
