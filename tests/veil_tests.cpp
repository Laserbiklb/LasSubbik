// Маски на кадре: размытие, цвет, мягкий край, порядок с рисунками, картинками и надписями. Сверяется с простым расчётом на процессоре.
// veil_tests [--warp] — только программная видеокарта
#include "drawing.h"
#include "mask.h"
#include "masks.h"
#include "picturecode.h"
#include "stage.h"
#include <d3d11_4.h>
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>

using namespace core;
namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;
static int total = 0, failed = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
static fs::path dir;
struct Card { ComPtr<ID3D11Device> device; ComPtr<ID3D11DeviceContext> context; std::string name; };
using Dots = std::vector<float>;
constexpr int W = 320, H = 180;

// ---------------------------------------------------------------- простой расчёт
static Dots blurred(const Dots &in, int w, int h, double r) {
    const int n = int(std::floor(r));
    const double part = r - n;
    Dots a = in, b(in.size());
    for (int k = 0; k < 6; ++k) {
        const bool down = k >= 3;
        for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) for (int c = 0; c < 4; ++c) {
            const auto at = [&](int i) { const int px = down ? x : std::clamp(i, 0, w - 1), py = down ? std::clamp(i, 0, h - 1) : y; return double(a[std::size_t((py * w + px) * 4 + c)]); };
            const int o = down ? y : x;
            double s = part * (at(o - n - 1) + at(o + n + 1));
            for (int i = o - n; i <= o + n; ++i) s += at(i);
            b[std::size_t((y * w + x) * 4 + c)] = float(s / (2 * r + 1));
        }
        a.swap(b);
    }
    return a;
}
static MaskLook look(MaskWay way, double x, double y, double w, double h) { MaskLook l; l.way = way; l.middle = {x, y}; l.size = {w, h}; l.strength = 40; return l; }
static MaskBox boxOf(const MaskLook &l, int w = W, int h = H) { return maskBox({}, l, 0, w, h); }
static void apply(Dots &canvas, Dots *video, const MaskLook &l, int w = W, int h = H) {
    const MaskBox b = boxOf(l, w, h);
    const MaskCover soft = coverOf(l, b, w, h, true), hard = coverOf(l, b, w, h, false);
    Dots &v = video ? *video : canvas;
    const Dots was = v, haze = l.way == MaskWay::Blur ? blurred(v, w, h, blurDots(l, w, h)) : v;
    double color[4]{};
    if (l.way == MaskWay::Color) { color[3] = l.color.size() == 9 ? std::strtol(l.color.substr(7, 2).c_str(), nullptr, 16) / 255. : 1; for (int i = 0; i < 3; ++i) color[i] = std::strtol(l.color.substr(std::size_t(1 + i * 2), 2).c_str(), nullptr, 16) / 255. * color[3]; }
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
        const double s = soft.a.empty() ? 0 : soft.at(x + .5, y + .5), q = hard.a.empty() ? 0 : hard.at(x + .5, y + .5);
        for (int c = 0; c < 4; ++c) {
            const std::size_t i = std::size_t((y * w + x) * 4 + c);
            if (l.way == MaskWay::Color) { canvas[i] = float(color[c] * s + canvas[i] * (1 - color[3] * s)); continue; }
            const double now = was[i] + (haze[i] - was[i]) * (l.way == MaskWay::Lead ? 0 : s);
            if (video) canvas[i] = float(canvas[i] * (1 - q) + now * q + (1 - q) * (now - was[i]));
            v[i] = float(now);
        }
    }
}
static double worst(const Dots &a, const Dots &b) {
    if (a.size() != b.size() || a.empty()) return 9;
    double r = 0;
    for (std::size_t i = 0; i < a.size(); ++i) r = std::max(r, double(std::abs(a[i] - b[i])));
    return r;
}

// ---------------------------------------------------------------- сам движок масок
static void paint(engine::Composer &c, const engine::Composer::Image &canvas, engine::Inks &inks, bool more) {      // пёстрая картинка
    auto s = std::make_shared<Strokes>();
    const char *color[]{"#ff0000", "#00ff00", "#2040ff", "#ffffff", "#ffb000"};
    for (int i = 0; i < 22; ++i) s->push_back({color[i % 5], 60, false, true, 0, {{i / 20., 0}, {i / 30., 1}}});
    inks.draw(canvas, s);
    if (more) inks.draw(canvas, std::make_shared<const Strokes>(Strokes{{"#101010", 90, false, false, 0, {{.1, .3}, {.9, .6}}}}));
    (void)c;
}
static void parts(Card &card) {
    engine::Composer c(card.device.Get(), card.context.Get());
    engine::Inks inks(card.device.Get(), card.context.Get());
    engine::Masks masks(card.device.Get(), card.context.Get());
    std::vector<MaskLook> all;
    for (const MaskWay way : {MaskWay::Blur, MaskWay::Color, MaskWay::Lead}) for (const double soft : {0., 60.}) for (const double turn : {0., 25.}) {
        MaskLook l = look(way, .48, .52, .4, .5);
        l.soft = soft;
        l.turn = turn;
        l.color = "#30c08080";
        all.push_back(l);
        l.form = MaskForm::Oval;
        l.middle = {.05, .9};                              // наполовину за кадром
        l.strokes = {{true, .05, .08, {{.3, .3}, {.9, .1}}}};
        all.push_back(l);
    }
    MaskLook q = look(MaskWay::Blur, .5, .5, .5, .5);
    q.corners = Corners{Spot{.2, .1}, {.9, .2}, {.7, .9}, {.1, .8}};
    q.strength = 300;
    all.push_back(q);
    double plain = 0, split = 0;
    for (const MaskLook &l : all) {
        const auto one = c.canvas(W, H), video = c.canvas(W, H), mixed = c.canvas(W, H);
        paint(c, one, inks, false);
        paint(c, video, inks, false);
        paint(c, mixed, inks, true);
        Dots a = c.read(one), v = c.read(video), m = c.read(mixed);
        CHECK(masks.draw(c, one, {}, l, boxOf(l)) && masks.draw(c, mixed, video, l, boxOf(l)));
        apply(a, nullptr, l);
        apply(m, &v, l);
        const double x = worst(c.read(one), a), y = std::max(worst(c.read(mixed), m), worst(c.read(video), v));
        plain = std::max(plain, x);
        split = std::max(split, y);
        if (x > .006 || y > .006) std::printf("      способ %d, форма %d, край %.0f, поворот %.0f: %.4f и %.4f\n", int(l.way), int(l.form), l.soft, l.turn, x, y);
    }
    std::printf("  %s: расхождение с расчётом %.4f и %.4f\n", card.name.c_str(), plain, split);
    CHECK(plain < .006 && split < .006);
    // Маска стоит или едет с мягким краем — форма заново не считается; за кадром — не рисуется
    MaskLook l = look(MaskWay::Blur, .5, .5, .3, .3);
    l.soft = 20;
    const auto one = c.canvas(W, H);
    const int was = masks.made();
    for (int i = 0; i < 5; ++i) { l.middle.x += .05; l.turn += 10; masks.draw(c, one, {}, l, boxOf(l)); }
    CHECK(masks.made() == was + 1);
    l.middle.x = 5;
    CHECK(masks.draw(c, one, {}, l, boxOf(l)));
    l.middle.x = .5;
    const Dots before = c.read(one);
    CHECK(masks.draw(c, one, {}, look(MaskWay::Blur, .5, .5, .4, .4), boxOf(look(MaskWay::Blur, .5, .5, .4, .4)), true) && worst(c.read(one), before) > .2);    // без видео — серое
    CHECK(SUCCEEDED(masks.error()) && SUCCEEDED(c.error()));
}

// ---------------------------------------------------------------- вся сцена
static void picture() {                                    // BMP 640 × 360
    const int w = 640, h = 360;
    std::vector<std::uint8_t> d(54 + std::size_t(w * h * 3));
    const auto put = [&](int at, std::uint32_t v) { std::memcpy(&d[std::size_t(at)], &v, 4); };
    d[0] = 'B'; d[1] = 'M'; put(2, std::uint32_t(d.size())); put(10, 54); put(14, 40); put(18, w); put(22, h); d[26] = 1; d[28] = 24;
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) { std::uint8_t *p = &d[54 + std::size_t((y * w + x) * 3)]; p[0] = std::uint8_t(x * 255 / w); p[1] = std::uint8_t((x / 20 + y / 20) % 2 * 200); p[2] = std::uint8_t(y * 255 / h); }
    std::ofstream(dir / "photo.bmp", std::ios::binary).write(reinterpret_cast<const char *>(d.data()), std::streamsize(d.size()));
}
static Project base() {
    Project p;
    ProjectSettings s = *p.settings();
    s.width = 640; s.height = 360; s.fpsNum = 30; s.fpsDen = 1;
    p.put(s);
    Track t; t.id = {1, 1}; t.order = 10; p.put(t);
    Media m; m.id = {2, 1}; m.type = int(MediaType::Image); m.path = toUtf8(dir / "photo.bmp"); p.put(m);
    Clip c; c.id = {3, 1}; c.track = t.id; c.media = m.id; c.length = Grid(p).time(30); p.put(c);
    return p;
}
static Id lane(Project &p, int n, TrackType type, double order) { Track t; t.id = {1, std::uint64_t(n)}; t.type = int(type); t.order = order; p.put(t); return t.id; }
static Id mask(Project &p, int n, const Id &track, const MaskLook &l) { Mask m; m.id = {5, std::uint64_t(n)}; m.track = track; m.end = Grid(p).time(30); setLook(m, l); p.put(m); return m.id; }
static Dots shot(Card &card, player::Stage &s, std::int64_t frame) {
    engine::Composer::Image image;
    bool good = false;
    for (const double end = engine::nowMs() + 20000; engine::nowMs() < end && !(good = s.film(card.device.Get(), card.context.Get(), frame, image));) Sleep(3);
    CHECK(good);
    return good ? s.composer()->read(image) : Dots();
}
static Dots shot(Card &card, const Project &p, std::int64_t frame = 5, bool subs = true) {
    player::Stage s(dir / "cache");
    s.setFilm({renderFrame(RenderSize::Project, 640, 360), Grid(p), false}, subs);
    s.setProject(p);
    return shot(card, s, frame);
}
static void scene(Card &card) {
    const Project bare = base();
    const Dots clean = shot(card, bare);
    const auto ink = [](Project &p, int n, const Id &track, const char *color) { Drawing d; d.id = {6, std::uint64_t(n)}; d.track = track; d.end = Grid(p).time(30); d.strokes = std::make_shared<const Strokes>(Strokes{{color, 120, false, false, 0, {{.1, .5}, {.9, .5}}}}); p.put(d); };
    const MaskLook haze = look(MaskWay::Blur, .3, .5, .3, .6), tint = [] { MaskLook l = look(MaskWay::Color, .5, .5, .5, .3); l.color = "#ff00ff80"; l.soft = 30; return l; }();
    // Одно размытие
    Project p = base();
    mask(p, 1, lane(p, 2, TrackType::Mask, 5), haze);
    Dots want = clean;
    apply(want, nullptr, haze, 640, 360);
    CHECK(worst(shot(card, p), want) < .006);
    // Рисунок под маской стирается, видео под ним размыто; рисунок над маской — цел
    Project q = p;
    ink(q, 1, lane(q, 3, TrackType::Drawing, 7), "#00ff00");
    const Dots under = shot(card, q);
    Project above = p;
    ink(above, 1, lane(above, 3, TrackType::Drawing, 3), "#00ff00");
    const Dots over = shot(card, above);
    const auto dot = [](const Dots &d, double x, double y, int c = 1) { return d[(std::size_t(y * 360) * 640 + std::size_t(x * 640)) * 4 + std::size_t(c)]; };
    CHECK(std::abs(dot(under, .3, .5) - dot(want, .3, .5)) < .006 && dot(under, .7, .5) > .99 && dot(under, .7, .5, 0) < .01 && dot(over, .3, .5) > .99 && dot(over, .3, .5, 0) < .01);
    // Цвет — слой на своём месте: размытие выше него стирает и его
    Project c = p;
    mask(c, 2, lane(c, 4, TrackType::Mask, 4), tint);
    Dots colored = want;
    apply(colored, nullptr, tint, 640, 360);
    CHECK(worst(shot(card, c), colored) < .006);
    Track low = *c.get<Track>({1, 4});
    low.order = 6;
    c.put(low);
    Dots video = clean, canvas = clean;
    apply(canvas, nullptr, tint, 640, 360);
    apply(canvas, &video, haze, 640, 360);
    CHECK(worst(shot(card, c), canvas) < .006 && dot(canvas, .7, .5) < dot(colored, .3, .5) + 1);
    // «Только вести»: прячет нижнее, видео не трогает; без «прячет» не делает ничего
    Project lead = q;
    MaskLook l = haze;
    l.way = MaskWay::Lead;
    mask(lead, 1, {1, 2}, l);
    const Dots led = shot(card, lead);
    CHECK(std::abs(dot(led, .3, .5) - dot(clean, .3, .5)) < .003 && dot(led, .7, .5) > .99);
    l.hides = false;
    mask(lead, 1, {1, 2}, l);
    CHECK(dot(shot(card, lead), .3, .5) > .99);
    // Надпись: над маской видна, под маской — нет; «Без субтитров» — нет нигде
    Project t = p;
    const Id words = lane(t, 5, TrackType::Subs, 1);
    Cue cue; cue.id = {7, 1}; cue.track = words; cue.end = Grid(t).time(30); cue.text = "Надпись на весь кадр ролика"; t.put(cue);
    MaskLook wide = look(MaskWay::Blur, .5, .5, 1, 1);
    mask(t, 1, {1, 2}, wide);
    Project no = p;
    mask(no, 1, {1, 2}, wide);
    const Dots empty = shot(card, no);
    const auto letters = [&](const Dots &d) { int n = 0; for (std::size_t i = 0; i < std::min(d.size(), empty.size()); i += 4) n += std::abs(d[i] - empty[i]) > .2f; return n; };
    CHECK(letters(shot(card, t)) > 500);
    Track up = *t.get<Track>(words);
    up.order = 8;
    t.put(up);
    CHECK(letters(shot(card, t)) == 0);
    mask(t, 1, {1, 2}, look(MaskWay::Blur, .25, .5, .5, 1));      // закрыта половина
    mask(no, 1, {1, 2}, look(MaskWay::Blur, .25, .5, .5, 1));
    {
        const Dots a = shot(card, t), b = shot(card, no), d = shot(card, t, 5, false);
        int left = 0, right = 0, off = 0;
        for (int y = 0; y < 360; ++y) for (int x = 0; x < 640; ++x) { const std::size_t i = std::size_t(y * 640 + x) * 4; const bool seen = std::abs(a[i] - b[i]) > .1f; (x < 320 ? left : right) += seen; off += std::abs(d[i] - b[i]) > .1f; }
        CHECK(left == 0 && right > 200 && off == 0);
    }
    // Маска с ключами едет; кадр собирается заново
    Project k = p;
    Mask m = *k.get<Mask>({5, 1});
    MaskLook a = haze;
    Row row;
    row.keys.resize(2);
    row.keys[0].value = {{.2, .5}, {}};
    row.keys[1].at = Grid(k).time(20);
    row.keys[1].value = {{.8, .5}, {}};
    m.keys.set("place", row);
    setLook(m, a);
    k.put(m);
    player::Stage s(dir / "cache");
    s.setFilm({renderFrame(RenderSize::Project, 640, 360), Grid(k), false}, true);
    s.setProject(k);
    for (const int f : {0, 10, 20}) {
        a.middle.x = .2 + .03 * f;
        Dots w = clean;
        apply(w, nullptr, a, 640, 360);
        CHECK(worst(shot(card, s, f), w) < .006);
    }
}

// ---------------------------------------------------------------- код кадра и скорость
static void codes() {
    const Stamp stamp = [](const std::string &) { return std::string("1"); };
    Project p = base();
    const auto code = [&](const Project &x, int f = 5) { return pictureCode(x, f, Grid(x), stamp); };
    const std::string none = code(p);
    const Id track = lane(p, 2, TrackType::Mask, 5);
    MaskLook l = look(MaskWay::Blur, .5, .5, .3, .3);
    const Id id = mask(p, 1, track, l);
    const std::string first = code(p);
    CHECK(!none.empty() && none != first);
    const auto with = [&](const std::function<void(MaskLook &)> &f) { Project x = p; MaskLook n = l; f(n); mask(x, 1, track, n); return code(x); };
    CHECK(with([](MaskLook &x) { x.strength = 31; }) != first && with([](MaskLook &x) { x.turn = 5; }) != first && with([](MaskLook &x) { x.soft = 5; }) != first && with([](MaskLook &x) { x.strokes = {{true, .1, .1, {{.5, .5}}}}; }) != first);
    CHECK(with([](MaskLook &x) { x.color = "#ffffff"; }) == first && with([](MaskLook &x) { x.text = "имя"; }) == first && with([](MaskLook &x) { x.on = false; }) == none);
    // Надпись под маской — часть кадра, над маской — нет
    const Id words = lane(p, 5, TrackType::Subs, 1);
    Cue cue; cue.id = {7, 1}; cue.track = words; cue.end = Grid(p).time(30); cue.text = "Надпись"; p.put(cue);
    CHECK(code(p) == first);
    Track t = *p.get<Track>(words);
    t.order = 8;
    p.put(t);
    CHECK(code(p) != first);
    Project only;
    ProjectSettings s = *only.settings(); s.fpsNum = 30; only.put(s);
    mask(only, 1, lane(only, 2, TrackType::Mask, 5), look(MaskWay::Color, .5, .5, .3, .3));
    CHECK(!code(only).empty());
    (void)id;
}
static void speed(Card &card) {
    engine::Composer c(card.device.Get(), card.context.Get());
    engine::Masks masks(card.device.Get(), card.context.Get());
    const auto canvas = c.canvas(1920, 1080);
    const auto run = [&](const char *name, MaskLook l, bool moves) {
        const int count = 20;
        masks.draw(c, canvas, {}, l, boxOf(l, 1920, 1080));
        c.finish();
        const double t0 = engine::nowMs();
        double cpu = 0;
        for (int i = 0; i < count; ++i) { if (moves) l.size.x += .003; const double a = engine::nowMs(); masks.draw(c, canvas, {}, l, boxOf(l, 1920, 1080)); cpu += engine::nowMs() - a; }
        c.finish();
        std::printf("    %s: %.2f мс на кадр, из них процессор %.2f\n", name, (engine::nowMs() - t0) / count, cpu / count);
    };
    std::printf("  %s, 1080p:\n", card.name.c_str());
    MaskLook strip = look(MaskWay::Blur, .5, .85, .7, .12), big = look(MaskWay::Blur, .5, .5, .6, .8);
    run("полоса под субтитры", strip, false);
    strip.soft = 20;
    run("она же, мягкая, размер меняется", strip, true);
    big.form = MaskForm::Oval;
    run("большой овал", big, false);
    run("большой овал, размер меняется", big, true);
    big.soft = 40;
    run("большой мягкий овал, размер меняется", big, true);
    big.way = MaskWay::Color;
    run("большой цветной овал", big, false);
}

int main(int argc, char **argv) {
    SetConsoleOutputCP(CP_UTF8);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    dir = fs::temp_directory_path() / ("lassubbik-veil-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    picture();
    codes();
    for (const D3D_DRIVER_TYPE type : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) {
        if (argc > 1 && !std::strcmp(argv[1], "--warp") && type == D3D_DRIVER_TYPE_HARDWARE) continue;
        Card c;
        if (FAILED(D3D11CreateDevice(nullptr, type, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &c.device, nullptr, &c.context))) continue;
        ComPtr<ID3D11Multithread> m;
        if (SUCCEEDED(c.context.As(&m))) m->SetMultithreadProtected(TRUE);
        c.name = type == D3D_DRIVER_TYPE_WARP ? "программная" : "видеокарта";
        parts(c);
        scene(c);
        speed(c);
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("Маски на кадре: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
