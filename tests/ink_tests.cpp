// Рисунки на кадре: толщина, нажим, прозрачность, углы, заливка, черновое качество. ink_tests <папка> — сохранить снимок; --warp — без видеокарты
#include "drawing.h"
#include "engine.h"
#include "files.h"
#include "ink.h"
#include <wincodec.h>
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace core;
using Microsoft::WRL::ComPtr;
static int total = 0, failed = 0;
#define CHECKF(x, ...) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s  ", __FILE__, __LINE__, #x); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

struct Shot {
    int w = 0, h = 0;
    std::vector<float> dots;
    double at(int x, int y, int c = 3) const { return dots[(std::size_t(y) * std::size_t(w) + std::size_t(x)) * 4 + std::size_t(c)]; }
    double column(int x, int c = 3) const { double s = 0; for (int y = 0; y < h; ++y) s += at(x, y, c); return s; }       // толщина ровной линии
    double sum() const { double s = 0; for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) s += at(x, y); return s; }
};
struct Card { ComPtr<ID3D11Device> device; ComPtr<ID3D11DeviceContext> context; std::unique_ptr<engine::Composer> composer; std::unique_ptr<engine::Inks> inks; };
static std::shared_ptr<const Strokes> hold(Strokes s) { return std::make_shared<const Strokes>(std::move(s)); }
static Shot drawn(Card &c, const std::shared_ptr<const Strokes> &s, int w = 640, int h = 360) {
    const auto canvas = c.composer->canvas(w, h, true);
    CHECKF(c.inks->draw(canvas, s), "%08lx", c.inks->error());
    return {canvas.width, canvas.height, c.composer->read(canvas)};
}
static void save(const std::string &file, const Shot &s) {
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IWICStream> to;
    ComPtr<IWICBitmapEncoder> e;
    ComPtr<IWICBitmapFrameEncode> f;
    WICPixelFormatGUID p = GUID_WICPixelFormat24bppBGR;
    std::vector<BYTE> b(std::size_t(s.w) * std::size_t(s.h) * 3);
    for (int y = 0; y < s.h; ++y) for (int x = 0; x < s.w; ++x) for (int k = 0; k < 3; ++k) b[(std::size_t(y) * std::size_t(s.w) + std::size_t(x)) * 3 + std::size_t(k)] = BYTE(std::clamp(s.at(x, y, 2 - k) + .8 * (1 - s.at(x, y)), 0., 1.) * 255 + .5);
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) || FAILED(wic->CreateStream(&to)) || FAILED(to->InitializeFromFilename(fromUtf8(file).c_str(), GENERIC_WRITE)) || FAILED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &e))) return;
    e->Initialize(to.Get(), WICBitmapEncoderNoCache);
    e->CreateNewFrame(&f, nullptr);
    f->Initialize(nullptr);
    f->SetSize(UINT(s.w), UINT(s.h));
    f->SetPixelFormat(&p);
    f->WritePixels(UINT(s.h), UINT(s.w * 3), UINT(b.size()), b.data());
    f->Commit();
    e->Commit();
}
static Stroke stroke(const char *color, double width, std::vector<Dot> dots) { return {color, width, false, false, 0, std::move(dots)}; }

static void run(Card &c, const char *folder) {
    const Canvas k(640, 360);
    {
        const Shot s = drawn(c, hold({stroke("#ff8000", 30, {{.25, .5}, {.75, .5}})}));       // 30 единиц — 10 точек
        CHECKF(std::abs(s.column(320) - 10) < .1, "%.3f", s.column(320));
        CHECKF(std::abs(s.at(320, 180, 0) - 1) < .01 && std::abs(s.at(320, 180, 1) - 128 / 255.) < .01 && s.at(320, 180, 2) < .01 && s.at(320, 170) < .01, "цвет");
        CHECKF(s.at(156, 180) > .4 && s.at(153, 180) < .1 && s.at(155, 176) < .1, "концы круглые");
        const double want = 320 * 10 + 3.14159265 * 25;
        CHECKF(std::abs(s.sum() - want) < want * .01, "площадь %.1f, нужно %.1f", s.sum(), want);
    }
    {
        const Shot s = drawn(c, hold({stroke("#000000", 30, {{.25, .5, 0}, {.75, .5, 1}})}));         // нажим: толщина растёт плавно
        CHECKF(std::abs(s.column(320) - 6.25) < .15 && std::abs(s.column(240) - 4.375) < .15 && s.column(170) < 3.1, "%.2f %.2f %.2f", s.column(320), s.column(240), s.column(170));
        const Shot one = drawn(c, hold({stroke("#000000", 30, {{.5, .5}})}));
        CHECKF(std::abs(one.sum() - 78.5) < 1.5, "точка %.1f", one.sum());
        const Shot thin = drawn(c, hold({stroke("#000000", 1, {{.25, .5}, {.75, .5}})}));    // тоньше 0,6 точки не бывает
        CHECKF(std::abs(thin.column(320) - .6) < .12, "%.3f", thin.column(320));
    }
    {   // Прозрачный штрих сам себя не темнит, другой — темнит
        const Strokes cross{stroke("#ff000080", 60, {{.3, .3}, {.7, .7}, {.7, .3}, {.3, .7}})};
        const Shot s = drawn(c, hold(cross));
        CHECKF(std::abs(s.at(320, 180) - 128 / 255.) < .01 && std::abs(s.at(447, 180) - 128 / 255.) < .01, "%.3f %.3f", s.at(320, 180), s.at(447, 180));
        Strokes two{stroke("#ff000080", 60, {{.3, .5}, {.7, .5}}), stroke("#ff000080", 60, {{.5, .3}, {.5, .7}})};
        CHECKF(std::abs(drawn(c, hold(two)).at(320, 180) - .752) < .01, "два штриха");
        two[0].mark = two[1].mark = 1;
        CHECKF(std::abs(drawn(c, hold(two)).at(320, 180) - 128 / 255.) < .01, "куски одного");
        Strokes torn = cross;                      // после ластика — тоже
        erase(torn, .3, .3, 20, k);
        erase(torn, .6, .6, 5, k);
        CHECKF(torn.size() > 1 && std::abs(drawn(c, hold(torn)).at(320, 180) - 128 / 255.) < .01, "после ластика");
    }
    {   // Прямоугольник: острые углы; заливка сплошная и одним слоем с обводкой
        const PenStyle pen{"#0000ff80", 30, true};
        const Shot s = drawn(c, hold(figure(Pen::Rect, {.25, .25}, {.75, .75}, false, pen, k)));
        const double want = (320 + 10) * (180 + 10) * 128 / 255.;
        CHECKF(std::abs(s.sum() - want) < want * .004, "площадь %.0f, нужно %.0f", s.sum(), want);
        CHECKF(s.at(156, 86) > .45 && s.at(154, 90) < .01 && s.at(484, 274) > .3, "углы %.2f %.2f %.2f", s.at(156, 86), s.at(154, 90), s.at(484, 274));
        double low = 1, high = 0;
        for (int y = 90; y < 270; ++y) for (int x = 160; x < 480; ++x) { low = std::min(low, s.at(x, y)); high = std::max(high, s.at(x, y)); }
        CHECKF(high - low < .01, "без швов: %.3f…%.3f", low, high);
        PenStyle thin = pen;
        thin.width = 1;
        const Shot o = drawn(c, hold(figure(Pen::Oval, {.25, .25}, {.75, .75}, false, thin, k)));
        const double oval = 3.14159265 * 160.3 * 90.3 * 128 / 255.;
        CHECKF(std::abs(o.sum() - oval) < oval * .005, "овал %.0f, нужно %.0f", o.sum(), oval);
        thin.fill = false;
        CHECKF(drawn(c, hold(figure(Pen::Oval, {.25, .25}, {.75, .75}, false, thin, k))).at(320, 180) == 0, "пустой овал");
    }
    {   // За кадром, ничего, запас, другой размер
        CHECKF(drawn(c, hold({stroke("#000000", 30, {{1.2, .5}, {1.6, .5}})})).sum() == 0, "за кадром");
        CHECKF(drawn(c, hold({})).sum() == 0, "пусто");
        const Shot part = drawn(c, hold({stroke("#000000", 30, {{-.5, .5}, {.5, .5}})}));
        CHECKF(std::abs(part.column(0) - 10) < .1 && std::abs(part.column(100) - 10) < .1, "уходит за край");
        const auto s = hold({stroke("#00ff00", 30, {{.25, .5}, {.75, .5}})});
        drawn(c, s);
        const int made = c.inks->made();
        const Shot a = drawn(c, s);
        CHECKF(c.inks->made() == made && std::abs(a.column(320) - 10) < .1, "взят готовым");
        CHECKF(std::abs(drawn(c, s, 320, 180).column(160) - 5) < .1 && c.inks->made() == made + 1, "черновой холст");
    }
    if (!folder) return;
    Strokes all{stroke("#e5484d", 10, {})};
    for (int i = 0; i <= 200; ++i) { const double t = i / 200.; all[0].dots.push_back({.05 + t * .4, .25 + std::sin(t * 12) * .12, .5 + .5 * std::sin(t * 30)}); }
    const Canvas big(1280, 720);
    for (const Stroke &x : figure(Pen::Arrow, {.55, .4}, {.9, .1}, false, {"#ffd54a", 14, false}, big)) all.push_back(x);
    for (const Stroke &x : figure(Pen::Rect, {.08, .55}, {.3, .9}, false, {"#2f6fed99", 16, true}, big)) all.push_back(x);
    for (const Stroke &x : figure(Pen::Oval, {.2, .5}, {.5, .85}, false, {"#30a46cb0", 12, true}, big)) all.push_back(x);
    for (const Stroke &x : figure(Pen::Oval, {.58, .55}, {.75, .9}, false, {"#e5484d", 10, false}, big)) all.push_back(x);
    for (const Stroke &x : figure(Pen::Line, {.8, .55}, {.95, .9}, false, {"#10101080", 40, false}, big)) all.push_back(x);
    erase(all, .3, .25, 30, big);
    erase(all, .665, .55, 30, big);
    save(std::string(folder) + "/risunok.png", drawn(c, hold(all), 1280, 720));
}

int main(int argc, char **argv) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const char *folder = nullptr;
    bool warp = false;
    for (int i = 1; i < argc; ++i) if (!std::strcmp(argv[i], "--warp")) warp = true; else folder = argv[i];
    for (const D3D_DRIVER_TYPE type : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) {
        if (warp && type == D3D_DRIVER_TYPE_HARDWARE) continue;
        Card c;
        if (FAILED(D3D11CreateDevice(nullptr, type, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &c.device, nullptr, &c.context))) continue;
        c.composer = std::make_unique<engine::Composer>(c.device.Get(), c.context.Get());
        c.inks = std::make_unique<engine::Inks>(c.device.Get(), c.context.Get());
        run(c, folder);
    }
    std::printf("Проверок: %d, не прошло: %d\n", total, failed);
    return failed || !total ? 1 : 0;
}
