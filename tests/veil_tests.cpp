// Маски на кадре: размытие, цвет, мягкий край, порядок с рисунками, картинками и надписями. Сверяется с простым расчётом на процессоре.
// veil_tests [--warp] — только программная видеокарта
#include "captiondrag.h"
#include "drawing.h"
#include "lead.h"
#include "mask.h"
#include "masks.h"
#include "picturecode.h"
#include "picturelook.h"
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

// ---------------------------------------------------------------- порядок дорожек
// Надпись с плашкой посередине: сверху то, что на дорожке выше, — картинка, рисунок, второе видео
static void order(Card &card) {
    const auto dot = [](const Dots &d, double x, double y, int c) { return d[(std::size_t(y * 360) * 640 + std::size_t(x * 640)) * 4 + std::size_t(c)]; };
    Project p = base();
    const Id words = lane(p, 5, TrackType::Subs, 1);
    Cue cue; cue.id = {7, 1}; cue.track = words; cue.end = Grid(p).time(30); cue.text = "Ш";
    CueStyle s; s.box = true; s.boxOpacity = 100; s.boxColor = "#00ff00"; s.boxPad = 120; s.edge = CueStyle::Center; s.offset = 0; s.color = "#00ff00"; s.outline.on = s.shadow = false;
    cue.style = toJson(s);
    p.put(cue);
    const auto green = [&](const Dots &d, double x) { return dot(d, x, .5, 1) > .95f && dot(d, x, .5, 0) < .05f && dot(d, x, .5, 2) < .05f; };
    const Dots alone = shot(card, p);
    CHECK(green(alone, .5) && green(alone, .44) && !green(alone, .1));
    const auto put = [&](Project &q, double at) { Track t = *q.get<Track>(words); t.order = at; q.put(t); };
    // Картинка закрывает правую половину
    Project q = p;
    Clip pic = *q.get<Clip>({3, 1});
    pic.id = {3, 2};
    pic.track = lane(q, 6, TrackType::Image, 4);
    pic.left = .5;
    q.put(pic);
    const Dots over = shot(card, q);
    put(q, 7);
    const Dots under = shot(card, q);
    Project none = q;
    none.erase<Cue>(cue.id);
    const Dots bare = shot(card, none);
    CHECK(green(over, .44) && green(over, .54) && green(under, .44) && std::abs(dot(under, .54, .5, 0) - dot(bare, .54, .5, 0)) < .006 && std::abs(dot(under, .54, .5, 2) - dot(bare, .54, .5, 2)) < .006);
    CHECK(worst(shot(card, q, 5, false), bare) < .006);            // «Без субтитров» — нет и под картинкой
    // Две надписи: одна выше картинки, другая ниже — вторая не всплывает
    Project two = q;
    Cue more = cue; more.id = {7, 2}; more.track = lane(two, 7, TrackType::Subs, 1); CueStyle z = s; z.boxColor = z.color = "#ff0000"; z.side = -300; more.style = toJson(z); two.put(more);
    const Dots both = shot(card, two);
    CHECK(dot(both, .34, .5, 0) > .95f && dot(both, .34, .5, 1) < .05f && green(both, .48) && !green(both, .54));
    // Рисунок
    Project r = p;
    Drawing d; d.id = {6, 1}; d.track = lane(r, 3, TrackType::Drawing, 4); d.end = Grid(r).time(30); d.strokes = std::make_shared<const Strokes>(Strokes{Stroke{"#0000ff", 40, false, false, false, {{.1, .5, 1}, {.9, .5, 1}}}});
    r.put(d);
    CHECK(green(shot(card, r), .5));
    put(r, 7);
    CHECK(dot(shot(card, r), .5, .5, 2) > .95f && dot(shot(card, r), .5, .5, 1) < .05f);
    // Второе видео выше надписи и маска над ними: маска прячет картинку и надпись, видео размывает
    Project v = p;
    Clip top = *v.get<Clip>({3, 1});
    top.id = {3, 3};
    top.track = lane(v, 8, TrackType::Video, 4);
    top.left = .5;
    v.put(top);
    put(v, 7);
    const Dots film = shot(card, v);
    CHECK(green(film, .44) && !green(film, .54));
    mask(v, 1, lane(v, 2, TrackType::Mask, 2), look(MaskWay::Blur, .5, .5, 1, 1));
    CHECK(!green(shot(card, v), .44));
    // Надпись с анимацией под картинкой: кадры разные, картинка сверху цела
    Project m = q;
    CueStyle a = s; a.in = int(Enter::Fade); a.inMs = 600;
    Cue moves = cue; moves.track = words; moves.style = toJson(a); m.put(moves);
    player::Stage st(dir / "cache");
    st.setFilm({renderFrame(RenderSize::Project, 640, 360), Grid(m), false}, true);
    st.setProject(m);
    const Dots first = shot(card, st, 3), later = shot(card, st, 25);
    CHECK(!green(first, .44) && green(later, .44) && !green(later, .54));
    // Водяной знак на своём слое: под надписью, над ней, под картинкой
    {
        const auto marked = [&](Project w, double order) { WaterMark x = markOf(w); x.on = true; x.text = "Знак"; x.style = s; x.style.color = x.style.boxColor = "#ff0000"; setMark(w, x); Track t = *w.get<Track>(kMarkTrack); t.order = order; w.put(t); return w; };
        const auto red = [&](const Dots &d, double x) { return dot(d, x, .5, 0) > .95f && dot(d, x, .5, 1) < .05f; };
        const Dots upper = shot(card, marked(p, 0)), low = shot(card, marked(p, 1.5));
        CHECK(red(upper, .44) && green(low, .44) && green(low, .54));
        const Dots above = shot(card, marked(q, 3)), sunk = shot(card, marked(q, 4.5));
        CHECK(red(above, .44) && red(above, .54) && !red(sunk, .54) && !green(sunk, .54));
        const Stamp own = [](const std::string &x) { return x; };
        const auto code = [&](const Project &w) { return pictureCode(w, 5, Grid(w), own); };
        CHECK(code(marked(q, 3)) == code(q) && code(marked(q, 4.5)) != code(q));
    }
    // Отпечаток кадра: надпись под картинкой в нём есть, над картинкой — нет
    const Stamp stamp = [](const std::string &x) { return x; };
    const auto code = [&](Project w, double at, const char *text) { put(w, at); Cue c = *w.get<Cue>(cue.id); c.text = text; w.put(c); return pictureCode(w, 5, Grid(w), stamp); };
    CHECK(code(q, 7, "а") != code(q, 7, "б") && code(q, 1, "а") == code(q, 1, "б") && topCover(q, 0) == 4 && topCover(p, 0) == 10 && topCover(p, Grid(p).time(31)) == 1e300);
}

// ---------------------------------------------------------------- за маской
// Привязанное должно выглядеть так же, как поставленное туда, куда маска его привела
static void riders(Card &card) {
    const auto lead = [](Project &p, const std::function<void(MaskLook &)> &to) {      // к кадру 20 маска стала такой
        MaskLook l = look(MaskWay::Lead, .5, .5, .25, .25);
        l.hides = false;
        const Id id = mask(p, 9, lane(p, 9, TrackType::Mask, -5), l);
        return [id, to](Project &q, const std::vector<Id> &ids, const std::function<void(Bind &)> &how = {}) {
            CHECK(bindTo(q, ids, id, 0));
            if (how) changeBind(q, ids, how);
            changeMask(q, id, to);
        };
    };
    const auto aside = [](MaskLook &l) { l.middle = {.6, .45}; l.size = {.375, .375}; l.turn = 25; };
    const auto leaned = [](MaskLook &l) { l.corners = Corners{{{.45, .35}, {.75, .45}, {.7, .75}, {.4, .6}}}; };
    const auto dot = [](const Dots &d, double x, double y, int c) { return d[(std::size_t(y) * 640 + std::size_t(x)) * 4 + std::size_t(c)]; };
    const auto photo = [](Project &p, const Placement &at) {
        const Id t = lane(p, 3, TrackType::Image, 6);
        Clip c; c.id = {3, 2}; c.track = t; c.media = {2, 1}; c.length = Grid(p).time(30); c.size = at.size; c.turn = at.turn; c.x = at.x; c.y = at.y; p.put(c);
        return c.id;
    };
    const Canvas canvas(640, 360);
    const Dots clean = shot(card, base());
    // Картинка, рисунок и маска: сдвиг, поворот и размер
    {
        Project p = base();
        const auto to = lead(p, aside);
        const Id pic = photo(p, {.3, 10, -200, 100});
        Drawing d; d.id = {6, 1}; d.track = lane(p, 4, TrackType::Drawing, 5); d.end = Grid(p).time(30);
        d.strokes = std::make_shared<const Strokes>(Strokes{{"#00ff00", 40, false, false, 0, {{.4, .6, 1}, {.55, .7, 1}}}});
        p.put(d);
        const MaskLook tint = [] { MaskLook l = look(MaskWay::Color, .3, .3, .2, .2); l.color = "#ff00ff"; l.soft = 20; return l; }();
        const Id veil = mask(p, 1, lane(p, 2, TrackType::Mask, 2), tint);
        const Dots before = shot(card, p);
        Project tied = p;
        to(tied, {pic, d.id, veil});
        const Ride r = *rideOf(tied, bindOf(tied, pic), 0, 640, 360);
        CHECK(r.level && !r.still());
        Project set = base();
        photo(set, carried(Placement{.3, 10, -200, 100}, r, canvas));
        Drawing e = d; e.strokes = std::make_shared<const Strokes>(carried(*d.strokes, r, canvas)); lane(set, 4, TrackType::Drawing, 5); set.put(e);
        const MaskBox b = carried(maskBox(*p.get<Mask>(veil), tint, 0, 640, 360), r);
        MaskLook moved = tint; moved.middle = {b.cx / 640, b.cy / 360}; moved.size = {b.w / 640, b.h / 360}; moved.turn = b.turn;
        mask(set, 1, lane(set, 2, TrackType::Mask, 2), moved);
        const Dots a = shot(card, tied), z = shot(card, set);
        CHECK(worst(a, z) < .01 && worst(a, before) > .5);
        // Отцепили — на прежнем месте; ведущая удалена — тоже
        Project off = tied; unbind(off, {pic, d.id, veil});
        Project gone = tied; gone.erase<Mask>({5, 9});
        CHECK(worst(shot(card, off), before) < .003 && worst(shot(card, gone), before) < .003);
    }
    // Картинка в перспективе: середина и углы — там, куда их увела маска; что было за краем кадра, видно целиком
    for (const bool dressed : {false, true}) {
        Project p = base();
        const auto to = lead(p, leaned);
        const Id pic = photo(p, {.4, 0, -700, 0});         // левый край — за кадром
        if (dressed) { Clip c = *p.get<Clip>(pic); CueStyle s = lookOf(c); s.outline.on = true; s.outline.width = 30; s.outline.color = "#ffffff"; c.look = toJson(s); p.put(c); }
        to(p, {pic});
        const Ride r = *rideOf(p, bindOf(p, pic), 0, 640, 360);
        CHECK(!r.level);
        const Dots a = shot(card, p);
        const double cx = 320 - 700 / 3., w = 256, h = 144;
        int wrong = 0, seen = 0;
        for (int y = 2; y < 358; y += 3) for (int x = 2; x < 638; x += 3) {
            const Spot q = r.back({x + .5, y + .5});
            const double u = (q.x - cx) / w + .5, v = (q.y - 180) / h + .5, far_ = dressed ? .12 : .02;
            if (u > .02 && u < .98 && v > .02 && v < .98) {
                ++seen;
                // Крашеная картинка: синий растёт вправо, красный — вниз (у BMP строки снизу)
                wrong += std::abs(dot(a, x, y, 2) - u) > .03 || std::abs(dot(a, x, y, 0) - (1 - v)) > .03;
            } else if (u < -far_ || u > 1 + far_ || v < -far_ || v > 1 + far_) wrong += std::abs(dot(a, x, y, 0) - dot(clean, x, y, 0)) > .02;
        }
        std::printf("    картинка в перспективе%s: точек %d, не сошлось %d\n", dressed ? " с обводкой" : "", seen, wrong);
        CHECK(seen > 1500 && wrong < seen / 100);
    }
    // Надпись: сдвиг и поворот — как у поставленной туда же, перспектива — как у растянутой за углы
    {
        Project p = base();
        const auto to = lead(p, [](MaskLook &l) { l.middle = {.55, .4}; });
        Cue q; q.id = {7, 1}; q.track = lane(p, 5, TrackType::Subs, 1); q.end = Grid(p).time(30); q.text = "Привет";
        CueStyle s = styleOf(p, q); s.offset = 400; s.size = 120; q.style = toJson(s); p.put(q);
        Project tied = p;
        to(tied, {q.id});
        Project set = p;
        s.side += .05 * 640 * 3; s.offset += .1 * 360 * 3; q.style = toJson(s); set.put(q);
        const Dots a = shot(card, tied), z = shot(card, set), was = shot(card, p);
        CHECK(worst(a, z) < .02 && worst(a, was) > .5);
        // Без «Места» — стоит
        Project stay = p;
        to(stay, {q.id}, [](Bind &b) { b.place = false; });
        CHECK(worst(shot(card, stay), was) < .003);
    }
    {
        letters::Fonts &fonts = *letters::systemFonts();
        Project p = base();
        Cue q; q.id = {7, 1}; q.track = lane(p, 5, TrackType::Subs, 1); q.end = Grid(p).time(30); q.text = "Привет";
        CueStyle s = styleOf(p, q); s.offset = 400; s.size = 120; q.style = toJson(s); p.put(q);
        const FrameBox f = letters::captionBox(letters::shownAt(p, {p.get<Cue>(q.id)}, 0, fonts)[0], 640, 360, fonts);
        // Ведущая маска — ровно рамка надписи; её углы ушли
        const double by[]{-20, 10, 30, -10, 10, 25, -5, 5};
        MaskLook l = look(MaskWay::Lead, f.cx / 640, f.cy / 360, f.w / 640, f.h / 360);
        l.hides = false;
        const Id id = mask(p, 9, lane(p, 9, TrackType::Mask, -5), l);
        Project tied = p, set = p;
        CHECK(bindTo(tied, {q.id}, id, 0));
        Corners now;
        std::array<Spot, 4> off;
        for (std::size_t i = 0; i < 4; ++i) { now[i] = {(f.x[i] + by[i * 2]) / 640, (f.y[i] + by[i * 2 + 1]) / 360}; off[i] = {by[i * 2] * 3, by[i * 2 + 1] * 3}; }
        changeMask(tied, id, [&](MaskLook &x) { x.corners = now; });
        s.corners = cornersJson(off); q.style = toJson(s); set.put(q);
        const Dots a = shot(card, tied), z = shot(card, set);
        double sum = 0;
        for (std::size_t i = 0; i < std::min(a.size(), z.size()); ++i) sum += std::abs(a[i] - z[i]);
        std::printf("    надпись в перспективе: разница наибольшая %.3f, средняя %.5f\n", worst(a, z), sum / double(a.size()));
        CHECK(sum / double(a.size()) < .0008 && worst(a, shot(card, p)) > .5);
    }
    // Водяной знак; «Из угла в угол» за маской не едет
    {
        Project p = base();
        const auto to = lead(p, aside);
        WaterMark m = markOf(p); m.on = true; m.text = "Знак"; m.style.side = 0; m.style.offset = 500; setMark(p, m);
        const auto seen = [&](const Project &x) {
            player::Stage s(dir / "cache");
            s.setFilm({renderFrame(RenderSize::Project, 640, 360), Grid(x), false}, true);
            s.setProject(x);
            return shot(card, s, 5);
        };
        const Dots was = seen(p);
        Project tied = p;
        to(tied, {kMark});
        CHECK(worst(seen(tied), was) > .3);
        WaterMark c = markOf(tied); c.corners = true; setMark(tied, c);
        Project plain = p; WaterMark e = markOf(plain); e.corners = true; setMark(plain, e);
        CHECK(worst(seen(tied), seen(plain)) < .003);
    }
    // Едет по ключам: кадр за кадром та же сцена, что и с самого начала
    {
        Project p = base();
        const auto to = lead(p, [](MaskLook &) {});
        const Id pic = photo(p, {.3, 0, -200, 0});
        to(p, {pic});
        placeMask(p, {5, 9}, "place", {{.5, .5}, {}}, 0, true);
        placeMask(p, {5, 9}, "place", {{.7, .5}, {}}, Grid(p).time(20), true);
        player::Stage s(dir / "cache");
        s.setFilm({renderFrame(RenderSize::Project, 640, 360), Grid(p), false}, true);
        s.setProject(p);
        for (const int f : {0, 7, 20}) CHECK(worst(shot(card, s, f), shot(card, p, f)) < .003);
        CHECK(worst(shot(card, s, 0), shot(card, s, 20)) > .3);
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
        order(c);
        riders(c);
        speed(c);
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("Маски на кадре: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
