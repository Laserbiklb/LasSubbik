// Сборка кадра: цвет, размер, место, поворот, обрезка, чересстрочное. На всех видеокартах и на программной.
//   compose_tests [--keep папка [--sample]] [--speed]
#include "compose.h"
#include "engine.h"
#include "files.h"
#include "picture.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
extern "C" {
#include <libavutil/frame.h>
}
#include <string>

static int failed = 0, total = 0;
#define CHECKF(x, name) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s: %s\n", __FILE__, __LINE__, std::string(name).c_str(), #x); } } while (0)
#define CHECK(x) CHECKF(x, "")
namespace fs = std::filesystem;
using namespace engine;
using Microsoft::WRL::ComPtr;

static fs::path dir;
static bool ffmpeg(const std::string &args) {
    const std::string line = "\"" LAS_FFMPEG_EXE "\" -hide_banner -loglevel error -y " + args;
    std::wstring w(line.begin(), line.end());
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, w.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, dir.c_str(), &si, &pi)) return false;
    DWORD code = 1;
    if (WaitForSingleObject(pi.hProcess, 60000) == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code); else TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code == 0;
}

struct Card { ComPtr<ID3D11Device> device; ComPtr<ID3D11DeviceContext> context; std::string name; bool hard; };
struct Pic {                              // картинка в числах 0–1, по четыре на точку
    int w = 0, h = 0;
    std::vector<float> v;
    const float *at(int x, int y) const { return &v[(size_t(y) * w + x) * 4]; }
};
static Pic grab(Composer &c, const Composer::Image &i) { return {i.width, i.height, c.read(i)}; }

// Своя картинка: сразу в рабочем цвете, через кадр RGB 16 бит
struct Maker {
    Card &card;
    std::vector<ComPtr<ID3D11Texture2D>> hold;
    Source source(int w, int h, const std::function<std::array<double, 4>(int, int)> &f) {
        Source s;
        s.width = w;
        s.height = h;
        s.matrix = YuvMatrix::Rgb;
        s.full = s.alpha = true;
        s.bits = 16;
        for (int c = 0; c < 4; ++c) {
            std::vector<std::uint16_t> d(size_t(w) * h);
            for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) d[size_t(y) * w + x] = std::uint16_t(std::lround(f(x, y)[size_t(c)] * 65535));
            s.plane[size_t(c)] = plane(w, h, DXGI_FORMAT_R16_UNORM, d.data(), w * 2);
        }
        return s;
    }
    Source::View plane(int w, int h, DXGI_FORMAT format, const void *data, int pitch) {
        const D3D11_TEXTURE2D_DESC td{UINT(w), UINT(h), 1, 1, format, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE};
        const D3D11_SUBRESOURCE_DATA sd{data, UINT(pitch)};
        const CD3D11_SHADER_RESOURCE_VIEW_DESC vd(D3D11_SRV_DIMENSION_TEXTURE2DARRAY, format, 0, 1, 0, 1);
        ComPtr<ID3D11Texture2D> t;
        Source::View v;
        CHECK(SUCCEEDED(card.device->CreateTexture2D(&td, &sd, &t)) && SUCCEEDED(card.device->CreateShaderResourceView(t.Get(), &vd, &v)));
        return v;
    }
};

// ---------- Цвет: отдельный расчёт на процессоре, по формулам стандартов
static double pqLight(double v) {
    const double p = std::pow(std::max(v, 0.), 32 / 2523.);
    return 10000 * std::pow(std::max(p - 3424 / 4096., 0.) / (2413 / 128. - 2392 / 128. * p), 16384 / 2610.);
}
static double pqCode(double nits) {
    const double p = std::pow(nits / 10000, 2610 / 16384.);
    return std::pow((3424 / 4096. + 2413 / 128. * p) / (1 + 2392 / 128. * p), 2523 / 32.);
}
static std::array<double, 3> expected(YuvMatrix m, bool full, Light light, bool wide, double nits, int bits, int Y, int U, int V) {
    const double k = std::pow(2, bits - 8), top = std::pow(2, bits) - 1;
    const double y = full ? Y / top : (Y / k - 16) / 219, u = full ? (U - 128 * k) / top : (U / k - 128) / 224, v = full ? (V - 128 * k) / top : (V / k - 128) / 224;
    const double kr = m == YuvMatrix::Bt601 ? .299 : m == YuvMatrix::Bt709 ? .2126 : .2627, kb = m == YuvMatrix::Bt601 ? .114 : m == YuvMatrix::Bt709 ? .0722 : .0593;
    double r = y + 2 * (1 - kr) * v, b = y + 2 * (1 - kb) * u, g = (y - kr * r - kb * b) / (1 - kr - kb);
    if (light == Light::Sdr && !wide) return {r, g, b};
    double c[3]{r, g, b};
    if (light == Light::Pq) for (double &x : c) x = pqLight(std::clamp(x, 0., 1.));
    if (light == Light::Hlg) {
        for (double &x : c) { x = std::clamp(x, 0., 1.); x = x <= .5 ? x * x / 3 : (std::exp((x - .55991073) / .17883277) + .28466892) / 12; }
        const double l = .2627 * c[0] + .678 * c[1] + .0593 * c[2];
        for (double &x : c) x *= 1000 * std::pow(std::max(l, 1e-6), .2);
        nits = 1000;
    }
    double gamma = 2.2;
    if (light != Light::Sdr) {
        const double l = .2627 * c[0] + .678 * c[1] + .0593 * c[2], peak = pqCode(nits), white = pqCode(203) / peak, knee = 1.5 * white - .5;
        double e = std::min(pqCode(l) / peak, 1.);
        if (white < 1 && e > knee) {
            const double t = (e - knee) / (1 - knee);
            e = (2 * t * t * t - 3 * t * t + 1) * knee + (t * t * t - 2 * t * t + t) * (1 - knee) + (3 * t * t - 2 * t * t * t) * white;
        }
        for (double &x : c) x = l > 1e-5 ? x * pqLight(e * peak) / l / 203 : 0;
    } else {
        gamma = 2.4;
        for (double &x : c) x = std::pow(std::clamp(x, 0., 1.), 2.4);
    }
    double o[3]{1.660491 * c[0] - .587641 * c[1] - .07285 * c[2], -.12455 * c[0] + 1.1329 * c[1] - .008349 * c[2], -.018151 * c[0] - .100579 * c[1] + 1.11873 * c[2]};
    const double l = std::clamp(.2126 * o[0] + .7152 * o[1] + .0722 * o[2], 0., 1.), hi = std::max({o[0], o[1], o[2]}), lo = std::min({o[0], o[1], o[2]});
    const auto soft = [](double d, double knee) { return d <= knee ? 1 : (knee + (1 - knee) * (1 - std::exp((knee - d) / (1 - knee)))) / d; };
    const double less = std::min(soft((hi - l) / std::max(1 - l, 1e-5), .8), soft((l - lo) / std::max(l, 1e-5), .99));
    for (double &x : o) x = l + (x - l) * less;
    for (double &x : o) x = std::pow(std::clamp(x, 0., 1.), 1 / gamma);
    return {o[0], o[1], o[2]};
}

static void colors(Card &card) {
    Composer c(card.device.Get(), card.context.Get());
    Maker make{card, {}};
    struct { const char *name; YuvMatrix m; bool full; Light light; bool wide; double nits; int bits; } const all[] = {
        {"BT.601", YuvMatrix::Bt601, false, Light::Sdr, false, 0, 8}, {"BT.709", YuvMatrix::Bt709, false, Light::Sdr, false, 0, 8},
        {"BT.709 полный", YuvMatrix::Bt709, true, Light::Sdr, false, 0, 8}, {"BT.709 10 бит", YuvMatrix::Bt709, false, Light::Sdr, false, 0, 10},
        {"BT.2020 обычный", YuvMatrix::Bt2020, false, Light::Sdr, true, 0, 10}, {"PQ 1000", YuvMatrix::Bt2020, false, Light::Pq, true, 1000, 10},
        {"PQ 4000", YuvMatrix::Bt2020, false, Light::Pq, true, 4000, 10}, {"HLG", YuvMatrix::Bt2020, false, Light::Hlg, true, 1000, 10}};
    for (const auto &t : all) {
        // Все сочетания: 17 яркостей на 16×16 цветов
        const int w = 256, h = 17, step = 1 << (t.bits - 8);
        std::array<std::vector<std::uint16_t>, 3> p;
        for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
            p[0].push_back(std::uint16_t(std::min(y * 16, 255) * step));
            p[1].push_back(std::uint16_t((x % 16) * 17 * step));
            p[2].push_back(std::uint16_t((x / 16) * 17 * step));
        }
        Source s;
        s.width = w;
        s.height = h;
        s.matrix = t.m; s.full = t.full; s.light = t.light; s.wide = t.wide; s.nits = t.nits; s.bits = t.bits;
        s.unit = 65535 / (std::pow(2, t.bits) - 1);
        for (int i = 0; i < 3; ++i) s.plane[size_t(i)] = make.plane(w, h, DXGI_FORMAT_R16_UNORM, p[size_t(i)].data(), w * 2);
        const Pic r = grab(c, c.convert(s));
        double worst = 0;
        for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
            const auto e = expected(t.m, t.full, t.light, t.wide, t.nits, t.bits, p[0][size_t(y) * w + x], p[1][size_t(y) * w + x], p[2][size_t(y) * w + x]);
            for (size_t i = 0; i < 3; ++i) worst = std::max(worst, std::abs(e[i] - r.at(x, y)[i]) * 255);
        }
        CHECKF(worst < .6, card.name + ", " + t.name);
        if (worst >= .6) std::printf("      отличие %.2f из 255\n", worst);
    }
    // Опорные точки HDR: белое 203 нита светлое, но не выбитое; ярче — светлее; чёрное — чёрное
    double before = -1;
    bool grows = true;
    for (const double nits : {0., 1., 10., 50., 100., 203., 400., 700., 1000.}) {
        const double v = expected(YuvMatrix::Bt2020, false, Light::Pq, true, 1000, 10, int(std::lround(64 + pqCode(nits) * 876)), 512, 512)[1];
        grows = grows && v > before;
        before = v;
        if (nits == 0) CHECK(v < .01);
        if (nits == 203) CHECK(v > .8 && v < .95);
        if (nits == 1000) CHECK(v > .99);
    }
    CHECK(grows);
    // Чистые цвета обычного видео внутри HDR не выцветают: наименьший канал остаётся тёмным
    const double from709[3][3]{{.627404, .329283, .043313}, {.069097, .919540, .011362}, {.016391, .088013, .895595}};
    for (int k = 0; k < 6; ++k) {
        const double rgb[3]{k == 0 || k == 3 || k == 4 ? 1. : 0., k == 1 || k == 3 || k == 5 ? 1. : 0., k == 2 || k == 4 || k == 5 ? 1. : 0.};
        double e[3];
        for (int i = 0; i < 3; ++i) e[i] = pqCode(100 * (from709[i][0] * rgb[0] + from709[i][1] * rgb[1] + from709[i][2] * rgb[2]));
        const double y = .2627 * e[0] + .678 * e[1] + .0593 * e[2], cb = (e[2] - y) / 1.8814, cr = (e[0] - y) / 1.4746;
        const auto o = expected(YuvMatrix::Bt2020, false, Light::Pq, true, 1000, 10, int(std::lround(64 + y * 876)), int(std::lround(512 + cb * 896)), int(std::lround(512 + cr * 896)));
        for (size_t i = 0; i < 3; ++i) CHECKF(rgb[i] > 0 ? o[i] > .6 : o[i] < .12, "чистый цвет " + std::to_string(k));
    }
}

// ---------- Настоящие файлы: наш кадр против картинки ffmpeg.exe
static void files(Card &card, bool first) {
    struct { const char *name, *source, *args; const char *matrix; } const all[] = {
        {"c709.mp4", "smptehdbars=s=1280x720", "-vf setparams=colorspace=bt709:range=tv,format=yuv420p -c:v libopenh264 -b:v 20M", "bt709"},
        {"c601.mkv", "smptebars=s=640x480", "-pix_fmt yuv420p -c:v ffv1", "bt601"},
        {"c422.mov", "smptehdbars=s=1280x720", "-vf setparams=colorspace=bt709:range=tv,format=yuv422p10le -c:v prores_ks", "bt709"},
        {"cfull.mkv", "smptehdbars=s=1280x720", "-vf setparams=colorspace=bt709:range=tv,scale=in_range=tv:out_range=pc,format=yuv444p,setparams=range=pc:colorspace=bt709 -color_range pc -c:v ffv1", "bt709"},
        {"crgb.png", "smptehdbars=s=321x181", "-pix_fmt rgb24", ""}, {"crgba.png", "smptehdbars=s=321x181", "-pix_fmt rgba64be", ""},
        {"cpal.gif", "smptehdbars=s=320x180", "", ""}, {"cgray.png", "smptehdbars=s=320x180", "-pix_fmt gray16be", ""},
        {"cpacked.avi", "smptebars=s=640x480", "-pix_fmt yuyv422 -c:v rawvideo", "bt601"}, {"cjpg.jpg", "smptebars=s=640x480", "-pix_fmt yuvj420p -q:v 1", "bt601"}};
    for (const auto &t : all) {
        const std::string raw = std::string(t.name) + ".raw";
        if (first) {
            const std::string s = t.source;
            const std::string how = *t.matrix ? std::string("-vf scale=in_color_matrix=") + t.matrix + ":flags=accurate_rnd+full_chroma_int+bicubic,format=gbrp16le,format=rgb48le" : "-pix_fmt rgb48le";
            CHECKF(ffmpeg("-f lavfi -i " + s + " -frames:v 1 " + t.args + (std::strstr(t.name, ".png") || std::strstr(t.name, ".jpg") ? " -update 1 " : " ") + t.name) &&
                   ffmpeg(std::string("-i ") + t.name + " -frames:v 1 " + how + " -f rawvideo " + raw), t.name);
        }
        std::string want;
        auto x = std::make_shared<core::FrameIndex>();
        media::Reader r;
        CHECKF(core::readFile(dir / raw, want) == core::Error::None && media::indexFile(dir / t.name, *x) == media::Fail::None &&
               r.open(dir / t.name, card.hard ? card.device.Get() : nullptr) == media::Fail::None, t.name);
        r.setIndex(x);
        media::Pictures p(card.device.Get(), card.context.Get());
        Composer c(card.device.Get(), card.context.Get());
        media::Info info = r.info();
        const media::Frame shot = r.read(0);
        const Source s = p.make(shot, info);
        CHECKF(s.plane[0], t.name);
        if (!s.plane[0]) std::printf("      %s: %s, кадров %d, прочитан %d, формат %d\n", t.name, r.detail().c_str(), x->size(), bool(shot), shot ? shot.av()->format : -1);
        const Pic got = grab(c, c.convert(s));
        CHECKF(want.size() == size_t(got.w) * got.h * 6, t.name);
        if (want.size() != size_t(got.w) * got.h * 6) continue;
        const auto *e = reinterpret_cast<const std::uint16_t *>(want.data());
        double sum = 0;
        int far_ = 0;
        for (size_t i = 0, n = size_t(got.w) * got.h; i < n; ++i) for (size_t k = 0; k < 3; ++k) {
            const double d = std::abs(std::clamp(got.v[i * 4 + k], 0.f, 1.f) * 255 - e[i * 3 + k] / 257.);
            if (d > 3) ++far_; else sum += d;
        }
        const double n = double(got.w) * got.h * 3;
        CHECKF(sum / n < .5 && far_ / n < .04, card.name + ", " + t.name);
        if (sum / n >= .5 || far_ / n >= .04) std::printf("      %s: в среднем %.2f из 255, далёких %.1f %%\n", t.name, sum / n, far_ / n * 100);
    }
}

// ---------- Размер и место
static double worstOf(const Pic &a, const Pic &b, int margin = 0) {
    if (a.w != b.w || a.h != b.h) return 1e9;
    double w = 0;
    for (int y = margin; y < a.h - margin; ++y) for (int x = margin; x < a.w - margin; ++x) for (int k = 0; k < 4; ++k) w = std::max(w, std::abs(double(a.at(x, y)[k]) - b.at(x, y)[k]));
    return w * 255;
}
static void places(Card &card) {
    Composer c(card.device.Get(), card.context.Get());
    Maker make{card, {}};
    const auto draw = [&](const Composer::Image &p, int w, int h, const Place &at, bool clear = false) { const auto i = c.canvas(w, h, clear); c.add(i, p, at); return grab(c, i); };
    const std::string n = card.name;
    // Пёстрая картинка
    const auto noise = [](int x, int y) { const auto r = [&](int k) { return double((x * 7919 + y * 104729 + k * 1299709 + x * y * 31) % 256) / 255; }; return std::array<double, 4>{r(1), r(2), r(3), 1.}; };
    const auto pic = c.convert(make.source(192, 108, noise));
    const Pic orig = grab(c, pic);
    CHECKF(worstOf(draw(pic, 192, 108, {}), orig) < .05, n + " один в один");
    const Pic up = draw(pic, 192, 108, {1, 180});
    double w = 0;
    for (int y = 0; y < 108; ++y) for (int x = 0; x < 192; ++x) for (int k = 0; k < 3; ++k) w = std::max(w, std::abs(double(up.at(x, y)[k]) - orig.at(191 - x, 107 - y)[k]) * 255);
    CHECKF(w < .3, n + " вверх ногами");
    // Поворот на четверть по часовой: левый верхний угол уходит вправо вверх
    const Pic q = draw(pic, 192, 108, {1, 90});
    w = 0;
    for (int y = 0; y < 108; ++y) for (int x = 42; x < 150; ++x) for (int k = 0; k < 3; ++k) w = std::max(w, std::abs(double(q.at(x, y)[k]) - orig.at(y + 42, 107 - (x - 42))[k]) * 255);
    CHECKF(w < .3, n + " четверть оборота");
    // Почти нулевой поворот не отличается от нулевого
    for (const double size : {1., 1.7}) {
        const double d = worstOf(draw(pic, 192, 108, {size, .0005}), draw(pic, 192, 108, {size}), 2);
        CHECKF(d < 1.5, n + " без скачка резкости");
        if (d >= 1.5) std::printf("      %.2f из 255\n", d);
    }
    // Сдвиг в единицах кадра: 1080 по меньшей стороне
    const Pic moved = draw(pic, 192, 108, {1, 0, 100, -50});
    w = 0;
    for (int y = 0; y < 100; ++y) for (int x = 12; x < 192; ++x) for (int k = 0; k < 3; ++k) w = std::max(w, std::abs(double(moved.at(x, y)[k]) - orig.at(x - 10, y + 5)[k]) * 255);
    CHECKF(w < .1 && moved.at(5, 50)[0] == 0 && moved.at(100, 106)[1] == 0, n + " сдвиг");
    // Обрезка: место прежнее, под обрезанным видно нижнее, чужие точки на край не попали
    const auto halves = c.convert(make.source(200, 100, [](int x, int) { return std::array<double, 4>{x < 50 ? 1. : 0., x < 50 ? 0. : 1., 0., 1.}; }));
    for (const double turn : {0., 180.}) for (const double size : {1., .37, 2.6}) {
        const Pic cut = draw(halves, 200, 100, {size, turn, 0, 0, 1, .25, 0, .1, .2}, true);
        double red = 0, green = 0, area = 0;
        for (size_t i = 0; i < cut.v.size(); i += 4) { red = std::max(red, double(cut.v[i])); green = std::max(green, double(cut.v[i + 1])); area += cut.v[i + 3]; }
        CHECKF(red < .002 && std::abs(green - 1) < .002, n + " обрезка без чужого цвета");
        if (size <= 1) CHECKF(std::abs(area - 200 * size * .75 * 100 * size * .7) < 1, n + " обрезка: площадь");
    }
    // Видимость и прозрачность: красное наполовину поверх синего, без тёмных каёмок
    const auto blue = c.convert(make.source(64, 64, [](int, int) { return std::array<double, 4>{0., 0., 1., 1.}; }));
    const auto spot = c.convert(make.source(64, 64, [](int x, int) { return std::array<double, 4>{1., 0., 0., x < 32 ? 1. : 0.}; }));
    const auto two = c.canvas(256, 256);
    c.add(two, blue);
    c.add(two, spot, {1, 0, 0, 0, .5});
    const Pic mix = grab(c, two);
    CHECKF(std::abs(mix.at(20, 100)[0] - .5) < .002 && std::abs(mix.at(20, 100)[2] - .5) < .002 && mix.at(230, 100)[2] > .998, n + " видимость");
    bool edge = true;
    for (int x = 0; x < 256; ++x) edge = edge && std::abs(mix.at(x, 128)[0] + mix.at(x, 128)[2] - 1) < .004;
    CHECKF(edge, n + " край прозрачного");
    // «Целиком» и «Заполнить», щель в долю точки
    const auto grey = [&](int a, int b) { return c.convert(make.source(a, b, [](int, int) { return std::array<double, 4>{.5, .5, .5, 1.}; })); };
    const Pic fit = draw(grey(100, 200), 160, 90, {}), all = draw(grey(100, 200), 160, 90, {fillSize(100, 200, 160, 90)});
    CHECKF(fit.at(56, 45)[0] == 0 && std::abs(fit.at(60, 45)[0] - .5) < .002 && fit.at(103, 45)[0] == 0 && std::abs(fit.at(57, 45)[0] - .25) < .002, n + " целиком");
    CHECKF(std::abs(all.at(0, 0)[0] - .5) < .002 && std::abs(all.at(159, 89)[0] - .5) < .002, n + " заполнить");
    const Pic slit = draw(grey(854, 480), 1920, 1080, {});
    CHECKF(std::abs(slit.at(900, 0)[0] - .5) < .002 && std::abs(slit.at(900, 1079)[0] - .5) < .002, n + " без щели");
    // Ровное остаётся ровным при любом размере и повороте
    for (const double size : {.013, .21, .5, .77, 3.3, 9.9}) for (const double turn : {0., 33.}) {
        const Pic f = draw(grey(333, 222), 160, 90, {size, turn});
        CHECKF(std::abs(f.at(80, 45)[0] - (size < .02 ? f.at(80, 45)[0] : .5)) < .002, n + " ровное");
    }
}

// Тонкие линии: без муара и мерцания
static void lines(Card &card) {
    Composer c(card.device.Get(), card.context.Get());
    Maker make{card, {}};
    const std::string n = card.name;
    const auto thin = c.convert(make.source(768, 432, [](int x, int y) { const double v = (x ^ y) & 1 ? 1. : 0.; return std::array<double, 4>{v, v, v, 1.}; }));
    const auto bars = c.convert(make.source(768, 432, [](int x, int) { const double v = x % 3 == 0 ? 1. : 0.; return std::array<double, 4>{v, v, v, 1.}; }));
    // Клетка в одну точку при уменьшении — ровное серое, а не волны
    for (const double size : {.5, .4321, .31, .1}) for (const double turn : {0., 7.}) {
        const auto i = c.canvas(768, 432);
        c.add(i, thin, {size, turn});
        const Pic p = grab(c, i);
        double lo = 9, hi = -9;
        for (int y = 201; y < 231; ++y) for (int x = 364; x < 404; ++x) { lo = std::min(lo, double(p.at(x, y)[0])); hi = std::max(hi, double(p.at(x, y)[0])); }
        CHECKF(hi - lo < .02 && std::abs((hi + lo) / 2 - .5) < .02, n + " муар");
        if (hi - lo >= .02) std::printf("      размер %.4f, поворот %.0f: от %.3f до %.3f\n", size, turn, lo, hi);
    }
    // Плавное приближение: средняя яркость полос не дрожит, увеличенное не выходит за края яркости
    double lo = 9, hi = -9, over = 0;
    for (int k = 0; k <= 40; ++k) {
        const auto i = c.canvas(768, 432);
        c.add(i, bars, {.6 + k * .0025, 0});
        const Pic p = grab(c, i);
        double sum = 0;
        for (int y = 200; y < 210; ++y) for (int x = 284; x < 484; ++x) sum += p.at(x, y)[0];
        lo = std::min(lo, sum / 2000);
        hi = std::max(hi, sum / 2000);
    }
    CHECKF(hi - lo < .01 && std::abs(lo - 1 / 3.) < .02, n + " мерцание");
    const auto i = c.canvas(768, 432);
    c.add(i, bars, {3.7, 11});
    for (const float v : grab(c, i).v) over = std::max(over, double(std::max(v - 1, -v)));
    CHECKF(over < .002, n + " ореолы");
    // Положение: ступенька при дробном сдвиге стоит ровно там, где должна
    const auto edge = c.convert(make.source(200, 100, [](int x, int) { const double v = x < 100 ? 1. : 0.; return std::array<double, 4>{v, v, v, 1.}; }));
    for (const double size : {.5, 1., 2.7}) for (const double shift : {0., 1.25, 3.7}) {
        const auto j = c.canvas(200, 100);
        c.add(j, edge, {size, 0, shift * 10.8});
        const Pic p = grab(c, j);
        double sum = 0;
        for (int x = 0; x < 200; ++x) sum += p.at(x, 50)[0];
        // Картинка меньше холста едет целиком, больше — видна только ступенька
        const double must = size > 1 ? 100 + shift : 100 * size;
        CHECKF(std::abs(sum - must) < .06, n + " точное место");
        if (std::abs(sum - must) >= .06) std::printf("      размер %.2f, сдвиг %.2f: %.3f\n", size, shift, sum);
    }
    // На экран: чистые цвета точные, переход без полос
    const D3D11_TEXTURE2D_DESC td{256, 64, 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET};
    ComPtr<ID3D11Texture2D> t, s;
    ComPtr<ID3D11RenderTargetView> v;
    CHECK(SUCCEEDED(card.device->CreateTexture2D(&td, nullptr, &t)) && SUCCEEDED(card.device->CreateRenderTargetView(t.Get(), nullptr, &v)));
    auto sd = td;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    CHECK(SUCCEEDED(card.device->CreateTexture2D(&sd, nullptr, &s)));
    for (const bool ramp : {false, true}) {
        const auto x = c.canvas(256, 64);
        c.add(x, c.convert(make.source(256, 64, [&](int a, int) { const double g = ramp ? (100 + a / 256. * 4) / 255 : a / 255.; return std::array<double, 4>{g, g, g, 1.}; })));
        c.show(x, v.Get(), {0, 0, 256, 64});
        card.context->CopyResource(s.Get(), t.Get());
        D3D11_MAPPED_SUBRESOURCE m;
        CHECK(SUCCEEDED(card.context->Map(s.Get(), 0, D3D11_MAP_READ, 0, &m)));
        int wrong = 0, mean = 0, changes = 0;
        for (int y = 0; y < 64; ++y) for (int a = 0; a < 256; ++a) {
            const auto *row = static_cast<const std::uint8_t *>(m.pData) + y * m.RowPitch;
            wrong += row[a * 4] != a;
            if (a > 0) changes += row[a * 4] != row[a * 4 - 4];
            mean += row[a * 4];
        }
        card.context->Unmap(s.Get(), 0);
        if (ramp) CHECKF(changes > 2000 && std::abs(mean / 16384. - 102) < .1, n + " без полос"); else { CHECKF(!wrong, n + " чистые цвета"); if (wrong) std::printf("      неточных %d\n", wrong); }
    }
    CHECKF(SUCCEEDED(c.error()), n);
}

// ---------- Метки: поворот, точки, чересстрочное
static void special(Card &card, bool first) {
    media::Pictures p(card.device.Get(), card.context.Get());
    Composer c(card.device.Get(), card.context.Get());
    if (first) CHECK(ffmpeg("-f lavfi -i testsrc2=s=320x192:r=30 -frames:v 3 -vf format=gray,format=yuv420p -c:v libopenh264 -b:v 8M base.mp4"));
    int k = 0;
    for (const char *how : {"-display_rotation 90", "-display_rotation -90", "-display_rotation 180", "-display_hflip", "-display_rotation 90 -display_hflip"}) {
        const std::string n = "t" + std::to_string(k++);
        if (first) CHECKF(ffmpeg(std::string(how) + " -i base.mp4 -c copy " + n + ".mp4") && ffmpeg("-i " + n + ".mp4 -frames:v 1 -update 1 -sws_flags accurate_rnd+full_chroma_int+bicubic -pix_fmt rgb24 " + n + ".png"), how);
        Pic got[2];
        for (int i = 0; i < 2; ++i) {
            const fs::path f = dir / (n + (i ? ".png" : ".mp4"));
            media::Reader r;
            auto x = std::make_shared<core::FrameIndex>();
            CHECKF(media::indexFile(f, *x) == media::Fail::None && r.open(f, card.hard ? card.device.Get() : nullptr) == media::Fail::None, how);
            r.setIndex(x);
            got[i] = grab(c, c.convert(p.make(r.read(0), r.info())));
        }
        double sum = 1e9;
        if (got[0].w == got[1].w && got[0].h == got[1].h) { sum = 0; for (size_t i = 0; i < got[0].v.size(); ++i) sum += std::abs(got[0].v[i] - got[1].v[i]) * 255; sum /= double(got[0].v.size()); }
        CHECKF(sum < 1, card.name + " " + how);
        if (sum >= 1) std::printf("      в среднем %.2f из 255\n", sum);
    }
    // Чересстрочное: движется — без гребёнки, стоит — как было. Сравнение с тем же роликом без чересстрочности
    if (first) CHECK(ffmpeg("-f lavfi -i testsrc2=s=720x576:r=50 -frames:v 20 -vf setsar=1 -c:v ffv1 smooth.mkv") &&
                     ffmpeg("-i smooth.mkv -vf format=yuv420p,separatefields,select='eq(mod(n\\,4)\\,0)+eq(mod(n\\,4)\\,3)',weave,setfield=tff -r 25 -c:v mpeg2video -qscale:v 1 -flags +ilme+ildct field.ts") &&
                     ffmpeg("-i smooth.mkv -vf select='not(mod(n\\,2))',format=yuv420p -r 25 -c:v mpeg2video -qscale:v 1 even.ts") &&
                     ffmpeg("-i field.ts -vf yadif=mode=send_frame -c:v ffv1 yadif.mkv"));
    media::Reader r, even, other;
    auto x = std::make_shared<core::FrameIndex>(), xe = std::make_shared<core::FrameIndex>(), xo = std::make_shared<core::FrameIndex>();
    ID3D11Device *d3d = card.hard ? card.device.Get() : nullptr;
    CHECK(media::indexFile(dir / "field.ts", *x) == media::Fail::None && r.open(dir / "field.ts", d3d) == media::Fail::None);
    CHECK(media::indexFile(dir / "even.ts", *xe) == media::Fail::None && even.open(dir / "even.ts", d3d) == media::Fail::None);
    CHECK(media::indexFile(dir / "yadif.mkv", *xo) == media::Fail::None && other.open(dir / "yadif.mkv") == media::Fail::None);
    r.setIndex(x);
    even.setIndex(xe);
    other.setIndex(xo);
    CHECK(x->size() >= 8 && xe->size() >= 8);
    if (x->size() < 8 || xe->size() < 8) return;
    const media::Frame a = r.read(3), b = r.read(4), d = r.read(5);
    Source s = p.make(b, r.info(), a, d);
    CHECK(s.interlaced && s.before && s.after);
    const Pic want = grab(c, c.convert(p.make(even.read(4), even.info())));
    const auto error = [&](const Pic &g) {
        double sum = 0;
        for (size_t i = 0; i < g.v.size(); ++i) sum += std::pow((g.v[i] - want.v[i]) * 255, 2);
        return std::sqrt(sum / double(g.v.size()));
    };
    media::Info flat = other.info();
    flat.interlaced = false;
    const double fixed = error(grab(c, c.convert(s))), theirs = error(grab(c, c.convert(p.make(other.read(4), flat))));
    s.interlaced = false;
    const double combed = error(grab(c, c.convert(s)));
    CHECKF(fixed < combed * .8 && fixed < theirs * 1.05, card.name + " чересстрочное");
    std::printf("  чересстрочное, отличие от ровного ролика: было %.1f, стало %.1f, у yadif из FFmpeg %.1f\n", combed, fixed, theirs);
}

// Посмотреть глазами: --keep папка --sample → sample.png. Первые файлы папки: see-sdr.mkv, see-pq.mkv, see-hlg.mkv
static void sample(Card &card) {
    media::Pictures p(card.device.Get(), card.context.Get());
    Composer c(card.device.Get(), card.context.Get());
    const auto all = c.canvas(1920, 1080);
    int k = 0;
    for (const char *n : {"see-sdr.mkv", "see-pq.mkv", "see-hlg.mkv", "see-sdr.mkv"}) {
        media::Reader r;
        auto x = std::make_shared<core::FrameIndex>();
        CHECKF(media::indexFile(dir / n, *x) == media::Fail::None && r.open(dir / n, card.device.Get()) == media::Fail::None, n);
        r.setIndex(x);
        const auto pic = c.convert(p.make(r.read(0), r.info()));
        Place at{.49, 0, k % 2 ? 480. : -480., k / 2 ? 270. : -270.};
        if (k == 3) { at.turn = 12; at.size = .4; at.left = .15; at.top = .2; c.add(all, pic, {.3, -8, 620, 330, .5}); }
        c.add(all, pic, at);
        ++k;
    }
    const Pic g = grab(c, all);
    std::string raw;
    for (size_t i = 0; i < g.v.size(); i += 4) for (size_t j = 0; j < 3; ++j) raw += char(std::lround(std::clamp(g.v[i + j], 0.f, 1.f) * 255));
    CHECK(core::writeFile(dir / "sample.raw", raw) == core::Error::None && ffmpeg("-f rawvideo -pix_fmt rgb24 -s 1920x1080 -i sample.raw -frames:v 1 -update 1 sample.png"));
}

static void speed(Card &card) {
    Composer c(card.device.Get(), card.context.Get());
    Maker make{card, {}};
    std::printf("%s\n", card.name.c_str());
    for (const bool hdr : {false, true}) for (const int w : {1920, 3840}) {
        const int h = w * 9 / 16;
        std::vector<std::uint16_t> d(size_t(w) * h, 30000);
        Source s;
        s.width = w; s.height = h; s.semi = true; s.subX = s.subY = 2; s.bits = 10; s.unit = 65535 / 65472.;
        s.matrix = hdr ? YuvMatrix::Bt2020 : YuvMatrix::Bt709;
        s.light = hdr ? Light::Hlg : Light::Sdr;
        s.wide = hdr;
        s.plane[0] = make.plane(w, h, DXGI_FORMAT_R16_UNORM, d.data(), w * 2);
        s.plane[1] = make.plane(w / 2, h / 2, DXGI_FORMAT_R16G16_UNORM, d.data(), w * 2);
        const auto time = [&](const std::function<void()> &f) {
            f(); c.finish();
            const double t = nowMs();
            for (int i = 0; i < 30; ++i) f();
            c.finish();
            return (nowMs() - t) / 30;
        };
        const auto pic = c.convert(s);
        const auto on = [&](const Place &p) { return time([&] { c.add(c.canvas(1920, 1080), pic, p); }); };
        std::printf("  %s %d×%d: цвет %.2f мс; в 1080p %.2f, с поворотом %.2f, увеличено втрое %.2f мс\n", hdr ? "HLG" : "SDR", w, h, time([&] { c.convert(s); }), on({}), on({1, 20}), on({3}));
    }
}

int main(int argc, char **argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const bool keep = argc > 2 && !std::strcmp(argv[1], "--keep"), fast = argc > 1 && !std::strcmp(argv[argc - 1], "--speed");
    dir = keep ? fs::path(argv[2]) : fs::temp_directory_path() / ("LasCompose" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    std::vector<Card> cards;
    ComPtr<IDXGIFactory6> factory;
    CHECK(SUCCEEDED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory))));
    ComPtr<IDXGIAdapter1> adapter;
    for (UINT i = 0; factory->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter)) == S_OK; ++i) {
        DXGI_ADAPTER_DESC1 ad{};
        adapter->GetDesc1(&ad);
        Card c;
        if (ad.Flags & DXGI_ADAPTER_FLAG_SOFTWARE || FAILED(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_VIDEO_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &c.device, nullptr, &c.context))) continue;
        c.name = ad.VendorId == 0x10DE ? "NVIDIA" : ad.VendorId == 0x8086 ? "Intel" : "AMD";
        c.hard = true;
        cards.push_back(c);
    }
    Card soft{{}, {}, "программная", false};
    CHECK(SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &soft.device, nullptr, &soft.context)));
    if (!fast || cards.empty()) cards.push_back(soft);
    bool first = true;
    for (Card &c : cards) {
        if (fast) { speed(c); continue; }
        if (argc > 3 && !std::strcmp(argv[3], "--sample")) { sample(c); break; }
        const double t = nowMs();
        colors(c);
        files(c, first);
        places(c);
        lines(c);
        special(c, first);
        first = false;
        std::printf("%s: %.0f мс\n", c.name.c_str(), nowMs() - t);
    }
    if (!keep) { std::error_code e; fs::remove_all(dir, e); }
    std::printf("Сборка кадра: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
