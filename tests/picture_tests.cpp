// Оформление картинки на кадре: обводка по контуру, тень, плашка, поворот, общая видимость, шторка, размытие.
//   picture_tests [папка] [--warp]
#include "caption.h"
#include "files.h"
#include "pictureform.h"
#include "picturelook.h"
#include "trace.h"
#include <DirectXPackedVector.h>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <wincodec.h>

using namespace core;
using Microsoft::WRL::ComPtr;
static int total = 0, failed = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)

using Image = engine::Composer::Image;
static ComPtr<ID3D11Device> device;
static ComPtr<ID3D11DeviceContext> context;
static std::string folder;
struct Shot {
    int w = 0, h = 0;
    std::vector<float> d;
    const float *at(int x, int y) const { return &d[(std::size_t(y) * std::size_t(w) + std::size_t(x)) * 4]; }
    bool is(int x, int y, float r, float g, float b, float a = 1, float by = .02f) const { const float *p = at(x, y); return std::abs(p[0] - r) < by && std::abs(p[1] - g) < by && std::abs(p[2] - b) < by && std::abs(p[3] - a) < by; }
    double sum() const { double s = 0; for (std::size_t i = 3; i < d.size(); i += 4) s += d[i]; return s; }
};

template <class F> static Image made(engine::Composer &c, int w, int h, F dot) {       // dot → r, g, b, a: цвет ещё не умножен
    Image i = c.canvas(w, h, true);
    std::vector<DirectX::PackedVector::HALF> d(std::size_t(w) * std::size_t(h) * 4);
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
        const std::array<float, 4> v = dot(x, y);
        for (std::size_t k = 0; k < 4; ++k) d[(std::size_t(y) * std::size_t(w) + std::size_t(x)) * 4 + k] = DirectX::PackedVector::XMConvertFloatToHalf(k < 3 ? v[k] * v[3] : v[3]);
    }
    context->UpdateSubresource(i.texture.Get(), 0, nullptr, d.data(), UINT(w) * 8, 0);
    i.showWidth = w;
    i.showHeight = h;
    return i;
}
static engine::Captions::Figure figureOf(engine::Composer &c, const Image &i, const char *key, bool clear, const double (&crop)[4] = {0, 0, 0, 0}) {
    std::vector<float> a;
    if (clear) { const auto d = c.read(i); a.resize(d.size() / 4); for (std::size_t k = 0; k < a.size(); ++k) a[k] = d[k * 4 + 3]; }
    const Traced t = clear ? traceShape(a, i.width, i.height, crop) : plainShape(crop);
    auto s = std::make_shared<letters::Contours>();
    for (const Loop &l : t.loops) for (std::size_t k = 0; k < l.size(); ++k) { s->kinds.push_back(k ? letters::Contours::Line : letters::Contours::Move); s->points.push_back({l[k].first, l[k].second}); }
    return {key, s, {crop[0], crop[1], 1 - crop[2], 1 - crop[3]}, t.glass};
}
static void keep(const Shot &s, const char *name) {
    if (folder.empty()) return;
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IWICStream> f;
    ComPtr<IWICBitmapEncoder> e;
    ComPtr<IWICBitmapFrameEncode> one;
    WICPixelFormatGUID p = GUID_WICPixelFormat24bppBGR;
    std::vector<BYTE> b;
    for (int y = 0; y < s.h; ++y) for (int x = 0; x < s.w; ++x) { const float *q = s.at(x, y), back = (x / 16 + y / 16) % 2 ? .35f : .45f; for (const int k : {2, 1, 0}) b.push_back(BYTE(std::clamp(q[k] + back * (1 - q[3]), 0.f, 1.f) * 255 + .5f)); }
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) || FAILED(wic->CreateStream(&f)) || FAILED(f->InitializeFromFilename(fromUtf8(folder + "/" + name + ".png").c_str(), GENERIC_WRITE))
        || FAILED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &e)) || FAILED(e->Initialize(f.Get(), WICBitmapEncoderNoCache)) || FAILED(e->CreateNewFrame(&one, nullptr)) || FAILED(one->Initialize(nullptr))) return;
    one->SetSize(UINT(s.w), UINT(s.h));
    one->SetPixelFormat(&p);
    one->WritePixels(UINT(s.h), UINT(s.w) * 3, UINT(b.size()), b.data());
    one->Commit();
    e->Commit();
}

static void work() {
    engine::Composer c(device.Get(), context.Get());
    engine::Captions caps(device.Get(), context.Get(), letters::systemFonts());
    constexpr int W = 960, H = 540;                        // единица — полточки
    const auto shot = [&](const Image &i, const engine::Captions::Figure &f, const engine::Place &p, const CueStyle &s, const Motion &m, const char *name) {
        const Image canvas = c.canvas(W, H, true);
        CHECK(caps.dress(c, canvas, i, p, f, s, m));
        Shot r{W, H, c.read(canvas)};
        keep(r, name);
        return r;
    };
    const Image photo = made(c, 320, 180, [](int, int) { return std::array<float, 4>{0, .5f, 1, 1}; });
    const auto frame = figureOf(c, photo, "фото", false);
    engine::Place p;
    p.size = .5;                                           // 480×270: от 240 до 720 и от 135 до 405
    // Ничего не включено — как обычная картинка
    CueStyle s = pictureStyle();
    Shot r = shot(photo, frame, p, s, {}, "простая");
    CHECK(r.is(480, 270, 0, .5f, 1) && r.is(232, 270, 0, 0, 0, 0) && r.is(728, 270, 0, 0, 0, 0));
    // Обводка: 20 единиц — 10 точек, рамкой, без щели у края
    s.outline.on = true; s.outline.width = 20; s.outline.color = "#ff0000";
    r = shot(photo, frame, p, s, {}, "обводка");
    CHECK(r.is(480, 270, 0, .5f, 1) && r.is(235, 270, 1, 0, 0) && r.is(480, 410, 1, 0, 0) && r.is(228, 270, 0, 0, 0, 0) && r.is(480, 417, 0, 0, 0, 0));
    for (int x = 232; x < 250; ++x) CHECK(r.at(x, 270)[3] > .99f);
    // Меньше картинка — та же обводка
    engine::Place little = p;
    little.size = .25;
    r = shot(photo, frame, little, s, {}, "обводка_мельче");
    CHECK(r.is(355, 270, 1, 0, 0) && r.is(348, 270, 0, 0, 0, 0));
    // Вторая обводка — снаружи первой; тень — под всем
    s.second = {true, 20, "#00ff00", {}};
    s.shadow = true; s.shadowShift = 60; s.shadowColor = "#0000ff";
    r = shot(photo, frame, p, s, {}, "две_и_тень");
    CHECK(r.is(235, 270, 1, 0, 0) && r.is(225, 270, 0, 1, 0) && r.is(758, 300, 0, 0, 1) && r.is(480, 270, 0, .5f, 1));
    // Повёрнута — обводка с ней
    s = pictureStyle();
    s.outline = {true, 20, "#ff0000", {}};
    engine::Place turned = p;
    turned.turn = 90;                                      // теперь 270×480
    r = shot(photo, frame, turned, s, {}, "повёрнута");
    CHECK(r.is(480 - 135 - 5, 270, 1, 0, 0) && r.is(480, 270 - 240 - 5, 1, 0, 0) && r.is(480 - 135 - 14, 270, 0, 0, 0, 0));
    // Вместе полупрозрачные: обводка не просвечивает сквозь картинку
    engine::Place half = p;
    half.opacity = .5;
    r = shot(photo, frame, half, s, {}, "видимость");
    CHECK(r.is(480, 270, 0, .25f, .5f, .5f) && r.is(235, 270, .5f, 0, 0, .5f));
    // Обрезана — обводка по обрезу
    const double crop[4]{.5, 0, 0, 0};
    engine::Place cut = p;
    cut.left = .5;
    r = shot(photo, figureOf(c, photo, "фото обрез", false, crop), cut, s, {}, "обрезана");
    CHECK(r.is(475, 270, 1, 0, 0) && r.is(466, 270, 0, 0, 0, 0) && r.is(600, 270, 0, .5f, 1));
    // Плашка — с полями
    s = pictureStyle();
    s.box = true; s.boxPad = 40; s.boxRadius = 0; s.boxOpacity = 100; s.boxColor = "#ffff00";
    r = shot(photo, frame, p, s, {}, "плашка");
    CHECK(r.is(225, 270, 1, 1, 0) && r.is(480, 270, 0, .5f, 1) && r.is(215, 270, 0, 0, 0, 0));

    // Кольцо: обводится и просвет
    const Image ring = made(c, 200, 200, [](int x, int y) { const double d = std::hypot(x + .5 - 100, y + .5 - 100); return std::array<float, 4>{1, 1, 1, float(std::clamp(80.5 - d, 0., 1.) * std::clamp(d - 39.5, 0., 1.))}; });
    const auto hoop = figureOf(c, ring, "кольцо", true);
    CHECK(hoop.shape->points.size() > 20 && !hoop.glass);
    engine::Place full;                                    // 540×540: кольцо от 108 до 216 точек
    s = pictureStyle();
    s.outline = {true, 20, "#ff0000", {}};
    r = shot(ring, hoop, full, s, {}, "кольцо");
    CHECK(r.is(480, 270, 0, 0, 0, 0) && r.is(480 + 102, 270, 1, 0, 0) && r.is(480 + 160, 270, 1, 1, 1) && r.is(480 + 222, 270, 1, 0, 0) && r.is(480 + 232, 270, 0, 0, 0, 0));
    // Сияние вокруг
    s = pictureStyle();
    s.glow = true; s.glowColor = "#00ffff"; s.glowWidth = 40; s.glowPower = 100;
    r = shot(ring, hoop, full, s, {}, "сияние");
    CHECK(r.at(480 + 222, 270)[3] > .3f && r.at(480 + 222, 270)[0] < .05f && r.is(480 + 160, 270, 1, 1, 1));

    // Свечение внутри: у края светлее, в середине прежнее; за край не выходит, прозрачность та же
    s = pictureStyle();
    s.innerGlow = true; s.innerGlowPower = 100; s.innerGlowWidth = 20; s.innerGlowColor = "#ff0000";
    r = shot(photo, frame, p, s, {}, "свечение_внутри");
    CHECK(r.is(480, 270, 0, .5f, 1) && r.at(242, 270)[0] > .3f && r.is(242, 270, r.at(242, 270)[0], .5f, 1) && r.is(232, 270, 0, 0, 0, 0));
    // Внутренняя тень: свет сверху слева — тень у верхнего и левого края; умножает
    s = pictureStyle();
    s.innerShadow = true; s.innerShadowShift = 20; s.innerShadowBlur = 0; s.innerShadowColor = "#000000";
    r = shot(photo, frame, p, s, {}, "тень_внутрь");
    CHECK(r.is(243, 270, 0, 0, 0) && r.is(480, 138, 0, 0, 0) && r.is(715, 270, 0, .5f, 1) && r.is(480, 270, 0, .5f, 1));
    // Выпуклость: сторона к свету светлее, другая темнее. С обводкой вместе: обводка не меняется
    s = pictureStyle();
    s.bevel = true; s.bevelSize = 20;
    s.outline = {true, 20, "#ff0000", {}};
    r = shot(photo, frame, p, s, {}, "выпуклость");
    CHECK(r.at(243, 270)[1] > .52f && r.at(716, 270)[1] < .48f && r.is(480, 270, 0, .5f, 1) && r.is(235, 270, 1, 0, 0));
    // Готовое берётся снова, а другая картинка на том же месте — рисуется заново
    {
        const Image canvas = c.canvas(W, H, true), other = made(c, 320, 180, [](int, int) { return std::array<float, 4>{1, 1, 0, 1}; });
        CHECK(caps.dress(c, canvas, photo, p, frame, s, {}, "первая"));
        const int n = caps.made();
        CHECK(caps.dress(c, canvas, photo, p, frame, s, {}, "первая") && caps.made() == n);
        CHECK(caps.dress(c, canvas, other, p, frame, s, {}, "вторая") && caps.made() == n + 1);
        const Shot q{W, H, c.read(canvas)};
        CHECK(q.is(480, 270, 1, 1, 0));
    }
    // Наложение: умножение на цвет под картинкой; видимость — после него
    {
        const Image canvas = c.canvas(W, H, true), grey = made(c, W, H, [](int, int) { return std::array<float, 4>{.5f, .5f, .5f, 1}; });
        s = pictureStyle();
        s.blend = 1;
        c.add(canvas, grey);
        CHECK(caps.dress(c, canvas, photo, p, frame, s, {}));
        const Shot q{W, H, c.read(canvas)};
        keep(q, "умножение");
        CHECK(q.is(480, 270, 0, .25f, .5f) && q.is(100, 270, .5f, .5f, .5f));
    }
    // Потёртость: часть точек стёрта, и у обводки тоже; у другого узора — другие
    s = pictureStyle();
    s.outline = {true, 20, "#ff0000", {}};
    const double solid_ = shot(photo, frame, p, s, {}, "не_стёрта").sum();
    s.wear = 100;
    r = shot(photo, frame, p, s, {}, "потёртость");
    CHECK(r.sum() < solid_ * .9 && r.sum() > solid_ * .02);
    s.wearSeed = 77;
    CHECK(shot(photo, frame, p, s, {}, "другой_узор").d != r.d);
    // Градиент обводки
    s = pictureStyle();
    s.outline = {true, 20, "#ff0000", {}};
    turnOn(s.outline.gradient, "#ff0000", "#0000ff");
    s.outline.gradient.angle = 0;
    r = shot(photo, frame, p, s, {}, "градиент_обводки");
    CHECK(r.at(235, 270)[0] > .9f && r.at(725, 270)[2] > .9f && r.is(480, 270, 0, .5f, 1));

    // Форма: где лист по расчётам мыши, там картинка и нарисована — внутри она, за краем пусто
    {
        ProjectSettings z;
        z.width = W; z.height = H;
        const std::array<Spot, 4> pulled{Spot{200, 60}, Spot{-80, -90}, Spot{150, 120}, Spot{-60, 0}};
        Mesh wavy(Json{});
        for (std::size_t i = 0; i < wavy.off.size(); ++i) wavy.off[i] = {(i % 3 ? .06 : -.04), (i % 4 ? -.07 : .08)};
        for (int k = 0; k < 6; ++k) {
            CueStyle look = pictureStyle();
            engine::Place q = p;
            q.turn = k == 1 || k == 4 ? 25 : 0;
            q.x = 40;
            const double cropped[4]{k == 4 ? .3 : 0, 0, 0, k == 4 ? .1 : 0};
            q.left = cropped[0]; q.bottom = cropped[3];
            if (k < 2 || k == 4) look.corners = cornersJson(pulled);
            if (k == 2) look.mesh = wavy.json();
            if (k == 3 || k == 5) { look.bend = k == 3 ? int(Bend::Arc) : int(Bend::Flag); look.bendPower = 60; }
            if (k == 5) look.corners = cornersJson(pulled);
            const Placement at{q.size, q.turn, q.x, q.y, 1, q.left, q.right, q.top, q.bottom};
            const letters::Form form = letters::pictureForm(z, at, look, 320. / 180);
            const auto figure = figureOf(c, photo, ("форма " + std::to_string(k)).c_str(), false, cropped);
            const char *const names[]{"углы", "углы_поворот", "сетка", "изгиб", "углы_обрез", "изгиб_и_углы"};
            int wrong = 0, outside = 0;
            const Shot plain_ = shot(photo, figure, q, look, {}, names[k]);
            for (int j = 0; j < 9; ++j) for (int i = 0; i < 9; ++i) {
                const Spot in = form.mesh().at(.02 + .12 * i, .02 + .12 * j);
                const letters::Point o = form.on(in);
                if (o.x > 1 && o.y > 1 && o.x < W - 1 && o.y < H - 1) wrong += !plain_.is(int(o.x), int(o.y), 0, .5f, 1);
            }
            for (int i = 0; i < 40; ++i) {                 // за краем: на 5 точек дальше по направлению от середины
                const double e = (i % 10 + .5) / 10;
                const Spot edge = i < 10 ? Spot{e, 0} : i < 20 ? Spot{e, 1} : i < 30 ? Spot{0, e} : Spot{1, e}, in = i < 10 ? Spot{e, .03} : i < 20 ? Spot{e, .97} : i < 30 ? Spot{.03, e} : Spot{.97, e};
                const letters::Point a = form.on(form.mesh().at(edge.x, edge.y)), b = form.on(form.mesh().at(in.x, in.y));
                const double n = std::hypot(a.x - b.x, a.y - b.y), x = a.x + (a.x - b.x) / n * 5, y = a.y + (a.y - b.y) / n * 5;
                double u, v;
                if (x > 1 && y > 1 && x < W - 1 && y < H - 1 && !form.at(x, y, u, v)) { ++total; outside += plain_.at(int(x), int(y))[3] > .02f; }
            }
            if (wrong || outside) std::printf("    %s: внутри не сошлось %d, снаружи %d\n", names[k], wrong, outside);
            CHECK(!wrong && !outside);
            // Обводка — по согнутому краю; наложение и видимость — после формы
            look.outline = {true, 20, "#ff0000", {}};
            const Shot lined = shot(photo, figure, q, look, {}, (std::string(names[k]) + "_обводка").c_str());
            const letters::Point a = form.on(form.mesh().at(.5, 0)), b = form.on(form.mesh().at(.5, .03));
            const double n = std::hypot(a.x - b.x, a.y - b.y);
            CHECK(lined.at(int(a.x + (a.x - b.x) / n * 4), int(a.y + (a.y - b.y) / n * 4))[0] > .8f);
            CHECK(lined.sum() > plain_.sum() * 1.02);
        }
        // Углы растут вместе с картинкой; правка мышью ставит угол туда, где мышь
        Project g;
        ProjectSettings own = *g.settings(); own.width = W; own.height = H; g.put(own);
        Track t; t.id = {2, 1}; t.type = int(TrackType::Image); g.put(t);
        Clip clip; clip.id = {3, 1}; clip.track = t.id; clip.length = 5 * kFlicks; clip.size = .5; g.put(clip);
        const auto corner = [&](int i) { return letters::pictureForm(g, *g.get<Clip>(clip.id), 320. / 180, kFlicks).corners()[std::size_t(i)]; };
        letters::PictureDrag drag(g, clip.id, {letters::CaptionHit::Lean, 1}, 320. / 180, corner(1).x, corner(1).y, {kFlicks});
        g = drag.to(corner(1).x - 60, corner(1).y + 30);
        CHECK(std::abs(corner(1).x - 660) < .1 && std::abs(corner(1).y - 165) < .1 && std::abs(corner(0).x - 240) < 1e-6 && letters::pictureLeans(g, clip.id));
        { Clip big = *g.get<Clip>(clip.id); big.size = 1; g.put(big); }
        CHECK(std::abs(corner(1).x - 840) < .1 && std::abs(corner(1).y - 60) < .1);
        // Изгиб, линии сетки, снова ровная
        bool replaced = true;
        CHECK(letters::choosePictureBend(g, {clip.id}, {kFlicks}, 1, &replaced) && !replaced && letters::pictureBent(g, clip.id) && lookOf(*g.get<Clip>(clip.id)).bendPower == 50);
        const letters::Point before = letters::pictureForm(g, *g.get<Clip>(clip.id), 320. / 180, kFlicks).on(letters::pictureForm(g, *g.get<Clip>(clip.id), 320. / 180, kFlicks).mesh().at(.5, 0));
        CHECK(letters::unbendPicture(g, clip.id, 320. / 180) && !lookOf(*g.get<Clip>(clip.id)).bend && !lookOf(*g.get<Clip>(clip.id)).mesh.isNull());
        const letters::Form now = letters::pictureForm(g, *g.get<Clip>(clip.id), 320. / 180, kFlicks);
        CHECK(std::hypot(now.on(now.mesh().at(.5, 0)).x - before.x, now.on(now.mesh().at(.5, 0)).y - before.y) < .1);
        CHECK(letters::splitPicture(g, clip.id, kFlicks, .5, .5) && Mesh(lookOf(*g.get<Clip>(clip.id)).mesh).us.size() == 3);
        CHECK(letters::choosePictureBend(g, {clip.id}, {kFlicks}, 2, &replaced) && replaced && lookOf(*g.get<Clip>(clip.id)).mesh.isNull());
        CHECK(letters::straightenPicture(g, clip.id, true) && letters::straightenPicture(g, clip.id, false) && !letters::pictureBent(g, clip.id) && !letters::pictureLeans(g, clip.id) && !letters::straightenPicture(g, clip.id, true));
    }

    // Полупрозрачная: обводка только снаружи, сквозь картинку не видна
    const Image glass = made(c, 200, 200, [](int x, int y) { return std::array<float, 4>{1, 1, 1, x > 40 && x < 160 && y > 40 && y < 160 ? .6f : 0.f}; });
    const auto pane = figureOf(c, glass, "стекло", true);
    CHECK(pane.glass);
    s = pictureStyle();
    s.outline = {true, 20, "#ff0000", {}};
    r = shot(glass, pane, full, s, {}, "стекло");
    CHECK(r.is(480, 270, .6f, .6f, .6f, .6f) && r.is(480 - 164, 270, 1, 0, 0, 1, .06f));

    // Движение: шторка открывает и обводку, размытие, видимость
    Motion m;
    m.open = .5; m.from = Enter::Wipe;
    r = shot(photo, frame, p, s, m, "шторка");
    CHECK(r.is(400, 270, 0, .5f, 1) && r.is(235, 270, 1, 0, 0) && r.is(560, 270, 0, 0, 0, 0) && r.is(725, 270, 0, 0, 0, 0));
    m = {};
    m.blur = 20;
    const double before = shot(photo, frame, p, s, {}, "чёткая").sum();
    r = shot(photo, frame, p, s, m, "размытая");
    CHECK(std::abs(r.sum() - before) < before * .01 && r.at(230, 270)[3] > .1f && r.at(230, 270)[3] < .9f);
    m = {};
    m.alpha = .25;
    r = shot(photo, frame, p, pictureStyle(), m, "видимость_движения");
    CHECK(r.is(480, 270, 0, .125f, .25f, .25f));
    // Второй раз то же — берётся готовое
    const int was = caps.made();
    shot(photo, frame, p, s, {}, "снова");
    CHECK(caps.made() == was && SUCCEEDED(caps.error()) && SUCCEEDED(c.error()));
}

int main(int argc, char **argv) {
    SetConsoleOutputCP(CP_UTF8);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool soft = false;
    for (int i = 1; i < argc; ++i) if (!std::strcmp(argv[i], "--warp")) soft = true; else folder = argv[i];
    if (!folder.empty()) CreateDirectoryW(fromUtf8(folder).c_str(), nullptr);
    for (const D3D_DRIVER_TYPE k : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) if (!device && !(soft && k == D3D_DRIVER_TYPE_HARDWARE)) D3D11CreateDevice(nullptr, k, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context);
    CHECK(device);
    if (device) work();
    std::printf("Картинка с оформлением: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
