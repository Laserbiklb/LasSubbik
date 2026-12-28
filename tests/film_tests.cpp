// Рендер кадров: нужный кадр на своём месте, цвет, метки, опорные кадры, поля, отрезок, остановка. Номер кадра закодирован столбцами в ролике.
//   film_tests [--soft | --card N] [--speed] [--cpu] [--pieces]   — --pieces: только участки и их склейка; --soft: без видеокарты; --cpu: только ProRes, прозрачность, x264 и x265
#include "film.h"
#include "cuestyle.h"
#include "decor.h"
#include "effect.h"
#include "engine.h"
#include "sound.h"
#include "soundtrack.h"
#include "ff.h"
#include "stage.h"
extern "C" {
#include <libavutil/pixdesc.h>
}
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <dxgi1_6.h>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;
using namespace core;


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

struct Card { ComPtr<ID3D11Device> device; ComPtr<ID3D11DeviceContext> context; std::string name; };
static std::vector<Card> cards(bool soft) {
    std::vector<Card> r;
    ComPtr<IDXGIFactory6> f;
    CreateDXGIFactory2(0, IID_PPV_ARGS(&f));
    const auto add = [&](IDXGIAdapter1 *a, const std::string &name) {
        Card c;
        c.name = name;
        if (FAILED(D3D11CreateDevice(a, a ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT | (a ? D3D11_CREATE_DEVICE_VIDEO_SUPPORT : 0), nullptr, 0, D3D11_SDK_VERSION, &c.device, nullptr, &c.context))) return;
        ComPtr<ID3D11Multithread> m;
        if (SUCCEEDED(c.context.As(&m))) m->SetMultithreadProtected(TRUE);
        r.push_back(std::move(c));
    };
    ComPtr<IDXGIAdapter1> a;
    for (UINT i = 0; !soft && f->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(a.ReleaseAndGetAddressOf())) == S_OK; ++i) {
        DXGI_ADAPTER_DESC1 d;
        a->GetDesc1(&d);
        if (!(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) add(a.Get(), d.VendorId == 0x10DE ? "NVIDIA" : d.VendorId == 0x8086 ? "Intel" : "видеокарта");
    }
    add(nullptr, "программная");
    return r;
}

static Project base(int w = 640, int h = 360) {
    Project p;
    ProjectSettings s = *p.settings();
    s.width = w; s.height = h; s.fpsNum = 30; s.fpsDen = 1;
    p.put(s);
    Track t; t.id = {1, 1}; p.put(t);
    Track lane; lane.id = {1, 2}; lane.type = int(TrackType::Subs); lane.order = -1; p.put(lane);
    return p;
}
static Clip clip(Project &p, int n, const char *file, std::int64_t from, std::int64_t frames, std::int64_t in, int type = int(MediaType::Video)) {
    const Grid g(p);
    Media m; m.id = {2, std::uint64_t(n)}; m.type = type; m.path = toUtf8(dir / file); p.put(m);
    Clip c; c.id = {3, std::uint64_t(n)}; c.track = {1, 1}; c.media = m.id; c.start = g.time(from); c.length = g.time(from + frames) - c.start; c.in = in;
    p.put(c);
    return c;
}
// a: 60 кадров 30 к/с; b: из середины, 25 к/с, 40 кадров проекта
static Project two() { Project p = base(); clip(p, 1, "a.mp4", 0, 60, 0); clip(p, 2, "b.mp4", 60, 40, 2 * kFlicks); return p; }
static int expected(double seconds) { return seconds < 2 - 1e-9 ? int(std::floor(seconds * 30 + 1e-6)) : int(std::floor((2 + seconds - 2) * 25 + 1e-6)); }

struct Shown { std::vector<media::Frame> frames; media::Info info; FrameIndex index; };
static Shown read(const fs::path &file) {
    Shown r;
    auto x = std::make_shared<FrameIndex>();
    media::Reader reader;
    if (media::indexFile(file, *x) != media::Fail::None || reader.open(file) != media::Fail::None) return r;
    reader.setIndex(x);
    r.info = reader.info();
    r.index = *x;
    for (int i = 0; i < x->size(); ++i) r.frames.push_back(reader.read(i).toCpu());
    return r;
}
// Яркость и цвет точки, в 8-битных кодах
static std::array<double, 3> dot(const media::Frame &f, int x, int y) {
    const AVFrame *v = f.av();
    const auto at = [&](int p, int px, int py) -> double {
        const std::uint8_t *row = v->data[p] + std::ptrdiff_t(py) * v->linesize[p];
        if (v->format != AV_PIX_FMT_P010 && av_pix_fmt_desc_get(AVPixelFormat(v->format))->comp[0].depth > 8) return double(reinterpret_cast<const std::uint16_t *>(row)[px]) / (1 << (av_pix_fmt_desc_get(AVPixelFormat(v->format))->comp[0].depth - 8));
        if (v->format == AV_PIX_FMT_P010) return (reinterpret_cast<const std::uint16_t *>(row)[px] >> 6) / 4.;
        return row[px];
    };
    if (v->format == AV_PIX_FMT_NV12 || v->format == AV_PIX_FMT_P010) return {at(0, x, y), at(1, x / 2 * 2, y / 2), at(1, x / 2 * 2 + 1, y / 2)};
    const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(AVPixelFormat(v->format));
    const int cx = x >> d->log2_chroma_w, cy = y >> d->log2_chroma_h;
    return {at(0, x, y), at(1, cx, cy), at(2, cx, cy)};
}
static int number(const media::Frame &f, const RenderFrame &r) {
    int n = 0;
    for (int i = 0; i < 16; ++i) {
        const double y = dot(f, r.x + i * r.picW / 16 + r.picW / 32, r.y + r.picH / 2 + 1)[0];
        if (y > 100 && y < 150) return -1;
        if (y >= 150) n |= 1 << i;
    }
    return n;
}

// Прозрачность точки, 0–255
static double veil(const media::Frame &f, int x, int y) {
    const AVFrame *v = f.av();
    if (!(av_pix_fmt_desc_get(AVPixelFormat(v->format))->flags & AV_PIX_FMT_FLAG_ALPHA)) return -1;
    const std::uint8_t *row = v->data[3] + std::ptrdiff_t(y) * v->linesize[3];
    const int depth = av_pix_fmt_desc_get(AVPixelFormat(v->format))->comp[3].depth;
    return depth > 8 ? reinterpret_cast<const std::uint16_t *>(row)[x] * 255. / ((1 << depth) - 1) : row[x];
}

static fs::path coder;
static player::Indexes *indexes = nullptr;
static render::FilmJob job(Card &c, const Project &p, RenderSetup s, const char *name, std::optional<RenderSpan> span = {}) {
    render::FilmJob j;
    const auto set = p.settings();
    j.project = p;
    j.setup = s;
    j.frame = renderFrame(s.size, set->width, set->height);
    j.clock = renderClock(p, s, span ? *span : renderWhole(p));
    j.to = dir / name;
    j.indexes = indexes;
    j.device = c.device.Get();
    j.context = c.context.Get();
    j.coder = coder;
    return j;
}

static void numbers(Card &c, RenderSetup s, const char *name, const char *codec) {
    const Project p = two();
    const double t0 = engine::nowMs();
    std::int64_t last = 0; bool grows = true;
    auto j = job(c, p, s, name);
    j.progress = [&](std::int64_t n) { grows = grows && n == last + 1; last = n; };
    const auto r = render::makeFilm(j);
    std::printf("  %s: %s, %d кадров за %.0f мс%s, настройка %d %s\n", c.name.c_str(), r.encoder.c_str(), int(r.frames), engine::nowMs() - t0, r.direct ? ", не покидая видеокарту" : "", r.ease, r.detail.c_str());
    CHECK(r.fail == render::FilmFail::None && r.frames == 100 && last == 100 && grows && r.ease == 0);
    const Shown v = read(j.to);
    CHECK(v.frames.size() == 100 && v.info.codec == codec && v.info.width == 640 && v.info.height == 360 && v.info.fpsNum == 30 * v.info.fpsDen);
    const bool master = s.codec == RenderCodec::ProRes422 || s.codec == RenderCodec::ProRes4444;
    CHECK(v.info.bits == (s.codec == RenderCodec::ProRes4444 ? 12 : s.ten || master ? 10 : 8) && v.info.color == media::Color{});
    int wrong = 0;
    for (int i = 0; i < int(v.frames.size()); ++i) wrong += !v.frames[std::size_t(i)] || number(v.frames[std::size_t(i)], j.frame) != expected(i / 30.);
    CHECK(!wrong);
    // Первый кадр показывается с самого начала, дальше — ровно по сетке
    AVFormatContext *box = nullptr;
    CHECK(avformat_open_input(&box, toUtf8(j.to).c_str(), nullptr, nullptr) >= 0);
    if (box) {
        std::vector<double> at;
        for (media::PacketPtr k(av_packet_alloc()); av_read_frame(box, k.get()) >= 0; av_packet_unref(k.get())) at.push_back(double(k->pts) * av_q2d(box->streams[k->stream_index]->time_base));
        std::sort(at.begin(), at.end());
        double off = at.size() == 100 ? 0 : 1;
        for (std::size_t i = 0; i < at.size(); ++i) off = std::max(off, std::abs(at[i] - double(i) / 30));
        CHECK(off < .0011);
        avformat_close_input(&box);
    }
    // Опорный — каждые две секунды; у ProRes — каждый; x264 и x265 добавляют свои на смене сцены
    if (master) CHECK(v.index.size() == 100 && v.index.keys() == 100);
    else if (r.encoder.starts_with("libx26")) CHECK(v.index.size() == 100 && v.index.keyOf(0) == 0 && v.index.keyOf(60) == v.index.keyOf(59) + 1);
    else CHECK(v.index.size() == 100 && v.index.keys() == 2 && v.index.keyOf(59) == 0 && v.index.keyOf(60) == 1);
    CHECK(!v.frames.empty() && v.frames[0].av()->color_range == AVCOL_RANGE_MPEG && v.frames[0].av()->colorspace == AVCOL_SPC_BT709);
}

static void colors(Card &c, RenderSetup s, const char *name) {
    // Чистые цвета: картинка на весь кадр, по полю каждого
    Project p = base();
    clip(p, 1, "flag.png", 0, 6, 0, int(MediaType::Image));
    s.quality = RenderQuality::High;
    const auto j = job(c, p, s, name);
    CHECK(render::makeFilm(j).fail == render::FilmFail::None);
    const Shown v = read(j.to);
    static constexpr double all[][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 255}, {128, 128, 128}, {0, 0, 0}, {240, 120, 40}, {20, 200, 220}};
    double worst = 0;
    CHECK(v.frames.size() == 6);
    if (v.frames.size() == 6) for (int i = 0; i < 8; ++i) {
        const double R = all[i][0] / 255, G = all[i][1] / 255, B = all[i][2] / 255, Y = .2126 * R + .7152 * G + .0722 * B;
        const double want[3]{16 + 219 * Y, 128 + 224 * (B - Y) / 1.8556, 128 + 224 * (R - Y) / 1.5748};
        const auto have = dot(v.frames[3], i * 80 + 40, 180);
        for (int k = 0; k < 3; ++k) worst = std::max(worst, std::abs(have[std::size_t(k)] - want[k]));
    }
    std::printf("  %s: чистые цвета расходятся не больше чем на %.2f\n", c.name.c_str(), worst);
    CHECK(worst <= 2);
}

static void bars(Card &c, RenderSetup s) {
    s.size = RenderSize::Tall;
    Project p = base();
    clip(p, 1, "a.mp4", 0, 8, 0);
    Cue q; q.id = {5, 1}; q.track = {1, 2}; q.end = Grid(p).time(8); q.text = "Надпись"; p.put(q);
    const auto j = job(c, p, s, "bars.mp4");
    CHECK(render::makeFilm(j).fail == render::FilmFail::None);
    const Shown v = read(j.to);
    CHECK(v.frames.size() == 8 && v.info.width == 1080 && v.info.height == 1920);
    if (v.frames.size() != 8) return;
    for (int i = 0; i < 8; ++i) CHECK(number(v.frames[std::size_t(i)], j.frame) == i);
    for (const int y : {4, 400, 640, 1276, 1500, 1910}) for (const int x : {5, 540, 1070}) { const auto d = dot(v.frames[5], x, y); CHECK(std::abs(d[0] - 16) <= 2 && std::abs(d[1] - 128) <= 2 && std::abs(d[2] - 128) <= 2); }
    // Надпись — внутри картинки; без галочки её нет
    s.subs = false;
    auto n = job(c, p, s, "nosubs.mp4");
    CHECK(render::makeFilm(n).fail == render::FilmFail::None);
    const Shown w = read(n.to);
    int more = 0;
    if (w.frames.size() == 8) for (int y = j.frame.y; y < j.frame.y + j.frame.picH; y += 2) for (int x = 0; x < 1080; x += 2) more += std::abs(dot(v.frames[5], x, y)[0] - dot(w.frames[5], x, y)[0]) > 40;
    CHECK(more > 300);
}

static void parts(Card &c, RenderSetup s) {
    const Project p = two();
    const Grid g(p);
    // Отрезок: через стык, начало и конец — кадры проекта
    auto j = job(c, p, s, "part.mp4", RenderSpan{g.time(50), g.time(75), true});
    CHECK(render::makeFilm(j).fail == render::FilmFail::None);
    Shown v = read(j.to);
    CHECK(v.frames.size() == 25);
    int wrong = 0;
    for (int i = 0; i < int(v.frames.size()); ++i) wrong += number(v.frames[std::size_t(i)], j.frame) != expected((50 + i) / 30.);
    CHECK(!wrong);
    // Другая частота, а начало отрезка не на её кадре
    s.fpsNum = 24;
    j = job(c, p, s, "part24.mp4", RenderSpan{g.time(47), g.time(77), true});
    CHECK(j.clock.frames == 24 && render::makeFilm(j).fail == render::FilmFail::None);
    v = read(j.to);
    CHECK(v.frames.size() == 24 && v.info.fpsNum == 24 * v.info.fpsDen);
    wrong = 0;
    for (int i = 0; i < int(v.frames.size()); ++i) wrong += number(v.frames[std::size_t(i)], j.frame) != expected(47 / 30. + i / 24.);
    CHECK(!wrong);
}

static void backwards(Card &c, const RenderSetup &s) {
    Project p = base();
    Clip x = clip(p, 1, "a.mp4", 0, 50, 0);
    x.reversed = true;
    p.put(x);
    const auto j = job(c, p, s, "back.mp4");
    CHECK(render::makeFilm(j).fail == render::FilmFail::None);
    const Shown v = read(j.to);
    CHECK(v.frames.size() == 50);
    int wrong = 0;
    for (int i = 0; i < int(v.frames.size()); ++i) wrong += number(v.frames[std::size_t(i)], j.frame) != 49 - i;
    CHECK(!wrong);
}

static void trouble(Card &c, const RenderSetup &s) {
    // Остановка: сразу и без следов
    std::stop_source stop;
    auto j = job(c, two(), s, "stopped.mp4");
    double asked = 0;
    j.progress = [&](std::int64_t n) { if (n == 10) { asked = engine::nowMs(); stop.request_stop(); } };
    CHECK(render::makeFilm(j, stop.get_token()).fail == render::FilmFail::Stopped && engine::nowMs() - asked < 1000 && !fs::exists(j.to));
    // Папки нет
    j = job(c, two(), s, "nowhere/x.mp4");
    CHECK(render::makeFilm(j).fail == render::FilmFail::Disk && !fs::exists(j.to));
    // Файл клипа пропал: на его месте чёрное, рендер идёт
    Project p = base();
    clip(p, 1, "a.mp4", 0, 5, 0);
    clip(p, 2, "lost.mp4", 5, 5, 0);
    j = job(c, p, s, "lost-out.mp4");
    CHECK(render::makeFilm(j).fail == render::FilmFail::None);
    const Shown v = read(j.to);
    CHECK(v.frames.size() == 10 && number(v.frames[3], j.frame) == 3 && std::abs(dot(v.frames[8], 300, 100)[0] - 16) <= 2);
}

// Вспышка и щелчок на одном кадре: в готовом файле расходятся не больше чем на 5 мс
static void together(Card &c, RenderSetup s, const char *name, double from) {
    Project p = base();
    clip(p, 1, "flash.mp4", 0, 60, 0);
    Track t; t.id = {1, 3}; t.type = int(TrackType::Audio); t.order = 5; p.put(t);
    Clip k = clip(p, 2, "click.wav", 0, 60, 0, int(MediaType::Audio));
    k.track = t.id;
    p.put(k);
    const Grid g(p);
    auto j = job(c, p, s, name, RenderSpan{g.nearest(std::int64_t(from * double(kFlicks))) * g.time(1), g.time(60), from > 0});
    render::SoundJob q;
    q.project = p; q.from = j.clock.from; q.samples = render::samplesOf(j.clock); q.to = dir / "voice.f32"; q.norm = s.norm;
    CHECK(render::makeSound(q).fail == render::SoundFail::None);
    j.sound = q.to; j.samples = q.samples;
    const auto r = render::makeFilm(j);
    CHECK(r.fail == render::FilmFail::None);
    const Shown v = read(j.to);
    int lit = -1;
    for (int i = 0; i < int(v.frames.size()) && lit < 0; ++i) if (dot(v.frames[std::size_t(i)], 320, 180)[0] > 150) lit = i;
    media::Sound voice;
    CHECK(voice.open(j.to) == media::Fail::None && v.info.audio.size() == 1);
    std::vector<float> out(std::size_t(q.samples) * 2);
    CHECK(voice.read(0, out.data(), int(q.samples)));
    std::int64_t hit = 0;
    float top = 0;
    for (std::int64_t i = 0; i < q.samples; ++i) if (std::abs(out[std::size_t(i) * 2]) > top) { top = std::abs(out[std::size_t(i) * 2]); hit = i; }
    const double apart = hit / 48. - lit * 1000 / 30.;
    std::printf("  %s, %s: вспышка на кадре %d, щелчок %+.2f мс от неё, громкость %.2f\n", name, v.info.audio.empty() ? "" : v.info.audio[0].codec.c_str(), lit, apart, top);
    CHECK(lit == 40 - int(std::lround(from * 30)) && std::abs(apart) <= 5 && top > .3f);
    // Звук не длиннее и не короче картинки больше чем на кадр звука
    if (!v.info.audio.empty()) CHECK(std::abs(double(v.info.audio[0].duration) / double(kFlicks) - double(q.samples) / 48000) < .03);
}

// Готовый кадр до сжатия — тот же, что в просмотре
static void same(Card &c) {
    Project p = base(1280, 720);
    clip(p, 1, "photo.png", 0, 30, 0, int(MediaType::Image));
    Cue q; q.id = {5, 1}; q.track = {1, 2}; q.end = Grid(p).time(30); q.text = "Как в просмотре"; p.put(q);
    const Grid g(p);
    player::Stage seen(*indexes), made(*indexes);
    seen.setProject(p);
    seen.setOver({true, true});
    seen.show(g.time(20));
    made.setFilm({renderFrame(RenderSize::Project, 1280, 720), g, false}, true);
    made.setProject(p);
    const CD3D11_TEXTURE2D_DESC d(DXGI_FORMAT_B8G8R8A8_UNORM, 1280, 720, 1, 1, D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11Texture2D> t, copy;
    ComPtr<ID3D11RenderTargetView> target;
    CD3D11_TEXTURE2D_DESC back = d; back.BindFlags = 0; back.Usage = D3D11_USAGE_STAGING; back.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(c.device->CreateTexture2D(&d, nullptr, &t)) || FAILED(c.device->CreateRenderTargetView(t.Get(), nullptr, &target)) || FAILED(c.device->CreateTexture2D(&back, nullptr, &copy))) { CHECK(false); return; }
    engine::Composer::Image image;
    bool a = false, b = false;
    for (const double end = engine::nowMs() + 20000; engine::nowMs() < end && !(a && b); Sleep(5)) {
        if (!a) { seen.paint(c.device.Get(), c.context.Get(), target.Get(), {0, 0, 1280, 720}, engine::nowMs()); a = seen.stats().exact; }
        if (!b) b = made.film(c.device.Get(), c.context.Get(), 20, image);
    }
    CHECK(a && b);
    if (!a || !b) return;
    const std::vector<float> film = made.composer()->read(image);
    c.context->CopyResource(copy.Get(), t.Get());
    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(c.context->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &m))) { CHECK(false); return; }
    double worst = 0;
    int text = 0;
    for (int y = 0; y < 720; ++y) for (int x = 0; x < 1280; ++x) for (int k = 0; k < 3; ++k) {
        const double x8 = static_cast<const std::uint8_t *>(m.pData)[std::size_t(y) * m.RowPitch + std::size_t(x) * 4 + std::size_t(2 - k)];
        const double x16 = std::clamp(film[(std::size_t(y) * 1280 + std::size_t(x)) * 4 + std::size_t(k)] * 255., 0., 255.);
        worst = std::max(worst, std::abs(x8 - x16));
    }
    c.context->Unmap(copy.Get(), 0);
    std::printf("  %s: кадр рендера и просмотра расходятся не больше чем на %.2f\n", c.name.c_str(), worst);
    CHECK(worst <= 1.6);
    player::Stage bare(*indexes);
    bare.setFilm({renderFrame(RenderSize::Project, 1280, 720), g, false}, false);
    bare.setProject(p);
    for (const double end = engine::nowMs() + 20000; engine::nowMs() < end && !bare.film(c.device.Get(), c.context.Get(), 20, image);) Sleep(5);
    const std::vector<float> none = bare.composer()->read(image);
    for (std::size_t i = 0; i < std::min(film.size(), none.size()); i += 4) text += std::abs(film[i] - none[i]) > .2f;
    CHECK(text > 1000);
}

// Один клип во весь кадр идёт коротким путём: без второго прохода и без копии холста. Картинка обязана быть той же
static void shortcut(Card &c) {
    for (const int fps : {30, 60}) {                       // 60 — каждый кадр файла стоит два кадра проекта
        Project p = base(640, 360);
        ProjectSettings s = *p.settings(); s.fpsNum = fps; p.put(s);
        clip(p, 1, "move.mp4", 0, fps, 0);
        Cue q; q.id = {5, 1}; q.track = {1, 2}; q.start = Grid(p).time(8); q.end = Grid(p).time(22); q.text = "Надпись"; p.put(q);
        Project two = p;                                   // сверху невидимый клип: путь обычный, картинка та же
        Track top; top.id = {1, 3}; top.order = 2; two.put(top);
        Clip unseen = clip(two, 2, "move.mp4", 0, fps, 0);
        unseen.track = top.id; unseen.opacity = 0; two.put(unseen);
        player::Stage quick(*indexes), full(*indexes);
        const auto ready = [&](player::Stage &x, const Project &from) { x.setFilm({renderFrame(RenderSize::Project, 640, 360), Grid(from), false}, true); x.setProject(from); };
        const auto shot = [&](player::Stage &x, int frame) {
            engine::Composer::Image image;
            for (const double end = engine::nowMs() + 20000; engine::nowMs() < end;) { if (x.film(c.device.Get(), c.context.Get(), frame, image)) return x.composer()->read(image); Sleep(1); }
            return std::vector<float>();
        };
        ready(quick, p);
        ready(full, two);
        double worst = 0, moved = 0;
        const auto apart = [&](float x, float y) { worst = std::max(worst, std::abs(double(x) - y) * 255); };
        std::vector<float> last;
        for (int i = 0; i < 30; ++i) {
            const auto a = shot(quick, i), b = shot(full, i);
            CHECK(!a.empty() && a.size() == b.size());
            if (a.empty() || a.size() != b.size()) return;
            for (std::size_t k = 0; k < a.size(); ++k) apart(a[k], b[k]);
            if (i == 7) last = a;
            if (i == 6 || i == 9) { double d = 0; const auto &w = i == 6 ? a : last; for (std::size_t k = 0; k < a.size(); ++k) d = std::max(d, std::abs(double(a[k]) - w[k])); moved = std::max(moved, d); }
            if (i % 9 == 4) {                              // сразу на этот кадр, с чистого листа
                player::Stage alone(*indexes);
                ready(alone, p);
                const auto e = shot(alone, i);
                CHECK(e.size() == a.size());
                for (std::size_t k = 0; k < std::min(a.size(), e.size()); ++k) apart(a[k], e[k]);
            }
        }
        std::printf("  %s, %d к/с: короткий и обычный путь расходятся не больше чем на %.3f ступени\n", c.name.c_str(), fps, worst);
        CHECK(worst == 0);
        CHECK(moved > .2);                                 // кадры и правда разные, надпись видна
    }
}

// Для сравнения качества: один и тот же ролик всеми кодировщиками; оценку считает отдельная программа
static void samples(Card &c, const RenderCan &can, const fs::path &from) {
    Project p = base(1920, 1080);
    fs::copy_file(from, dir / "sample.mp4", fs::copy_options::overwrite_existing);
    clip(p, 1, "sample.mp4", 0, 150, 0);
    const std::string who = can.maker == RenderMaker::Nvenc ? "nvidia" : can.maker == RenderMaker::Qsv ? "intel" : "other";
    if (can.maker == RenderMaker::Cpu || !can.h264.on) {   // процессор: чем сжимает сама программа
        for (const auto codec : {RenderCodec::Vp9, RenderCodec::Av1}) for (int q = 0; q < 3; ++q) {
            RenderSetup s;
            s.cpu = true;
            s.codec = codec;
            s.box = codec == RenderCodec::Vp9 ? RenderBox::WebM : RenderBox::Mp4;
            s.quality = RenderQuality(q);
            auto j = job(c, p, s, "x.mp4");
            j.to = from.parent_path() / ((codec == RenderCodec::Vp9 ? "cpu-vp9-" : "cpu-av1-") + std::to_string(q) + (codec == RenderCodec::Vp9 ? ".webm" : ".mp4"));
            j.count = 60;
            CHECK(render::makeFilm(j).fail == render::FilmFail::None);
        }
        return;
    }
    // Тот же ролик тремя участками: качество у стыков считается снаружи
    for (const auto codec : {RenderCodec::H264, RenderCodec::H265}) {
        RenderSetup s;
        s.codec = codec;
        std::vector<fs::path> files;
        for (const int at : {0, 60, 120}) {
            auto j = job(c, p, s, ("part" + std::to_string(at) + ".mp4").c_str());
            j.from = at; j.count = std::min(60, 150 - at);
            CHECK(render::makeFilm(j).fail == render::FilmFail::None);
            files.push_back(j.to);
        }
        auto j = job(c, p, s, "x.mp4");
        j.to = from.parent_path() / (who + (codec == RenderCodec::H264 ? "-h264-glued.mp4" : "-h265-glued.mp4"));
        CHECK(render::glueFilm(j, files).fail == render::FilmFail::None);
    }
    for (const auto codec : {RenderCodec::H264, RenderCodec::H265}) for (int q = 0; q < 3; ++q) {
        RenderSetup s;
        s.codec = codec;
        s.quality = RenderQuality(q);
        const std::string name = who + (codec == RenderCodec::H264 ? "-h264-" : "-h265-") + std::to_string(q) + ".mp4";
        auto j = job(c, p, s, "x.mp4");
        j.to = from.parent_path() / name;
        const auto r = render::makeFilm(j);
        CHECK(r.fail == render::FilmFail::None && r.frames == 150);
    }
}

static void speed(Card &c, bool card) {
    // 1080p, 30 к/с, с субтитрами: минута и ролик 2:32; каждая реплика — 2 с
    if (!fs::exists(dir / "hd.mp4")) CHECK(ffmpeg("-f lavfi -i testsrc2=s=1920x1080:r=30 -t 20 -c:v libopenh264 -g 60 -b:v 12M hd20.mp4") && ffmpeg("-stream_loop 7 -i hd20.mp4 -t 152 -c copy hd.mp4"));
    {
        // Чтение само по себе: столько же кадров подряд
        media::Reader reader;
        auto x = std::make_shared<FrameIndex>();
        CHECK(media::indexFile(dir / "hd.mp4", *x) == media::Fail::None && reader.open(dir / "hd.mp4", c.device.Get()) == media::Fail::None && x->size() == 4560);
        reader.setIndex(x);
        const double t0 = engine::nowMs();
        for (int i = 0; i < 900; ++i) if (!reader.read(i)) { CHECK(false); break; }
        std::printf("  %s: только чтение — %.0f к/с\n", c.name.c_str(), 900000 / (engine::nowMs() - t0));
    }
    for (const auto &[k, seconds] : {std::pair{RenderCodec::H264, 60}, {RenderCodec::H265, 60}, {RenderCodec::H264, 152}}) {
        if (!card && seconds > 60) continue;
        const int all = seconds * (card ? 30 : 10);          // встроенной хватит и трети: скорость та же
        Project p = base(1920, 1080);
        clip(p, 1, "hd.mp4", 0, all, 0);
        for (int i = 0; i < all / 60; ++i) { Cue q; q.id = {5, std::uint64_t(i + 1)}; q.track = {1, 2}; q.start = Grid(p).time(i * 60); q.end = Grid(p).time(i * 60 + 58); q.text = "Реплика номер " + std::to_string(i) + ", в две строки\nкак в настоящем ролике"; p.put(q); }
        RenderSetup s; s.codec = k;
        const auto j = job(c, p, s, "speed.mp4");
        const double t0 = engine::nowMs();
        const auto r = render::makeFilm(j);
        const double took = (engine::nowMs() - t0) / 1000, one = 1. / all;
        std::error_code ec;
        std::printf("  %s, %s: %d:%02d за %.1f с (%.0f к/с), %.0f МБ; на кадр, мс: чтение и сборка %.2f, передача %.2f, сжатие %.2f %s\n", c.name.c_str(), r.encoder.c_str(), all / 1800, all / 30 % 60, took, all / took,
                    double(fs::file_size(j.to, ec)) / 1048576, r.spent.frame * one, r.spent.hand * one, r.spent.code * one, r.detail.c_str());
        CHECK(r.fail == render::FilmFail::None && (!card || seconds > 60 || took <= 10));
    }
}

// Прозрачный фон: пусто — прозрачно, полупрозрачное — своего цвета, а не темнее
static void clear(Card &c, RenderSetup s, const char *name) {
    Project p = base();
    clip(p, 1, "glass.png", 0, 6, 0, int(MediaType::Image));
    s.clear = true;
    s.quality = RenderQuality::High;
    const auto j = job(c, p, s, name);
    const auto r = render::makeFilm(j);
    CHECK(r.fail == render::FilmFail::None);
    const Shown v = read(j.to);
    CHECK(v.frames.size() == 6 && v.info.alpha);
    if (v.frames.size() != 6 || !v.frames[3]) return;
    // Слева пусто, посередине красное наполовину, справа красное целиком
    const media::Frame &f = v.frames[3];
    const auto half = dot(f, 320, 180), full = dot(f, 560, 180), edge = dot(f, 216, 180);
    std::printf("  %s: прозрачность %.1f / %.1f / %.1f, красный %.1f %.1f %.1f против %.1f %.1f %.1f, у края %.1f\n", r.encoder.c_str(), veil(f, 80, 180), veil(f, 320, 180), veil(f, 560, 180),
                half[0], half[1], half[2], full[0], full[1], full[2], edge[2]);
    CHECK(veil(f, 80, 180) <= 1 && std::abs(veil(f, 320, 180) - 128) <= 2 && veil(f, 560, 180) >= 254);
    CHECK(std::abs(full[0] - 62.6) <= 2 && std::abs(full[2] - 240) <= 2);
    for (std::size_t k = 0; k < 3; ++k) CHECK(std::abs(half[k] - full[k]) <= 3);
    // То же без галочки — фон чёрный, прозрачности в файле нет
    s.clear = false;
    const auto k = job(c, p, s, (std::string("solid-") + name).c_str());
    CHECK(render::makeFilm(k).fail == render::FilmFail::None);
    const Shown w = read(k.to);
    CHECK(w.frames.size() == 6 && !w.info.alpha && std::abs(dot(w.frames[3], 80, 180)[0] - 16) <= 1);
}

// Ролик по участкам: каждый сжат отдельно, склеено без пересжатия. То же, что ролик целиком
static double noise(const std::vector<std::uint8_t> &was, const media::Frame &f, int w, int h) {
    double sum = 0;
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
        const double d = f.av()->data[0][std::ptrdiff_t(y) * f.av()->linesize[0] + x] - double(was[std::size_t(y * w + x)]);
        sum += d * d;
    }
    return 10 * std::log10(255. * 255 / std::max(1e-6, sum / (w * h)));
}
static void pieces(Card &c, RenderSetup s, const std::string &tail) {
    Project p = base(320, 180);
    Clip k = clip(p, 1, "long.mp4", 0, 330, 0);
    Effect grain = usualEffect(EffectType::Grain); grain.id = 1; k.effects = {grain}; p.put(k);
    CueStyle st; st.in = 1; st.inMs = 900;
    Cue q; q.id = {4, 1}; q.track = {1, 2}; q.start = kFlicks * 47 / 10; q.end = 7 * kFlicks; q.text = "Через стык"; q.style = toJson(st); p.put(q);      // появляется прямо на стыке
    WaterMark mark = markOf(p); mark.on = mark.corners = true; mark.seconds = 3; mark.text = "знак"; setMark(p, mark);
    const auto list = renderPieces(renderClock(p, s, renderWhole(p)), false);
    CHECK(list.size() == 3 && list[1] == (RenderPiece{150, 150, true}) && list[2].count == 30);
    struct Seen { std::vector<std::vector<std::uint8_t>> light; std::vector<std::size_t> codes; };
    const auto watch = [](Seen &to) { return [&to](const AVFrame &f) {
        std::vector<std::uint8_t> v;
        for (int y = 0; y < f.height; ++y) v.insert(v.end(), f.data[0] + std::ptrdiff_t(y) * f.linesize[0], f.data[0] + std::ptrdiff_t(y) * f.linesize[0] + f.width);
        std::string all(v.begin(), v.end());
        for (int n = 1; n < 3 && f.data[n]; ++n) for (int y = 0; y < f.height / 2; ++y) all.append(reinterpret_cast<const char *>(f.data[n]) + std::ptrdiff_t(y) * f.linesize[n], std::size_t(f.format == AV_PIX_FMT_NV12 ? f.width : f.width / 2));
        to.codes.push_back(std::hash<std::string>()(all));
        to.light.push_back(std::move(v));
    }; };
    // Звук: тон, чтобы было что сличить
    const fs::path tone = dir / "tone.f32";
    { std::vector<float> v(11 * 48000 * 2); for (std::size_t i = 0; i < v.size(); ++i) v[i] = float(.3 * std::sin(double(i / 2) * 440 * 6.283185307 / 48000)); std::ofstream(tone, std::ios::binary).write(reinterpret_cast<const char *>(v.data()), std::streamsize(v.size() * 4)); }
    const auto full = [&](const std::string &name) { auto j = job(c, p, s, name.c_str()); j.sound = tone; j.samples = 11 * 48000; return j; };
    Seen one, many;
    auto whole = full("whole" + tail);
    whole.peek = watch(one);
    const auto a = render::makeFilm(whole);
    CHECK(a.fail == render::FilmFail::None && a.frames == 330);
    std::vector<fs::path> files;
    // В обратном порядке: участок ничего не знает о соседях
    for (auto x = list.rbegin(); x != list.rend(); ++x) {
        auto j = job(c, p, s, ("piece" + std::to_string(x->from) + tail).c_str());
        j.from = x->from; j.count = x->count;
        Seen own;
        j.peek = watch(own);
        const auto r = render::makeFilm(j);
        CHECK(r.fail == render::FilmFail::None && r.frames == x->count && r.ease == a.ease);
        many.codes.insert(many.codes.begin(), own.codes.begin(), own.codes.end());
        files.insert(files.begin(), j.to);
    }
    CHECK(many.codes == one.codes);                        // до сжатия — точка в точку
    auto g = full("glued" + tail);
    std::int64_t last = 0;
    g.progress = [&](std::int64_t n) { last = n; };
    const double t0 = engine::nowMs();
    const auto r = render::glueFilm(g, files);
    const double took = engine::nowMs() - t0;
    CHECK(r.fail == render::FilmFail::None && r.frames == 330 && last == 330);
    if (r.fail != render::FilmFail::None) { std::printf("  %s: %s\n", tail.c_str(), r.detail.c_str()); return; }
    const Shown v = read(whole.to), w = read(g.to);
    CHECK(w.frames.size() == 330 && w.info.codec == v.info.codec && w.info.width == 320 && w.info.fpsNum * v.info.fpsDen == v.info.fpsNum * w.info.fpsDen);
    if (w.frames.size() != 330 || v.frames.size() != 330) return;
    bool times = true, whole_ = true;
    for (int i = 0; i < 330; ++i) { times = times && v.index.pts(i) == w.index.pts(i); whole_ = whole_ && w.frames[std::size_t(i)] && !w.frames[std::size_t(i)].damaged; }
    CHECK(times && whole_);
    CHECK(w.index.keyOf(150) == w.index.keyOf(149) + 1 && w.index.keyOf(300) == w.index.keyOf(299) + 1);
    // Скачка качества нет: кадры у стыков не хуже самого слабого кадра целого ролика. Кадр с кадром не сравнить:
    // кодировщик время от времени делает кадр получше, и после стыка этот ритм сдвигается
    if (!one.light.empty() && !s.ten) {
        double low = 1e9, seam = 1e9, mean = 0;
        for (int i = 0; i < 330; ++i) {
            const double was = noise(one.light[std::size_t(i)], v.frames[std::size_t(i)], 320, 180), now = noise(one.light[std::size_t(i)], w.frames[std::size_t(i)], 320, 180);
            low = std::min(low, was);
            if (std::abs(i - 150) <= 3 || std::abs(i - 300) <= 3) seam = std::min(seam, now);
            mean += (was - now) / 330;
        }
        std::printf("  %s: склейка %.0f мс, самый слабый кадр %.2f дБ, у стыков %.2f, в среднем хуже на %.2f, файл %+.1f %%\n", tail.c_str(), took, low, seam, mean, 100. * (double(r.bytes) / double(a.bytes) - 1));
        CHECK(seam > low - .5 && std::abs(mean) < .3);
    } else std::printf("  %s: склейка %.0f мс, файл %+.1f %%\n", tail.c_str(), took, 100. * (double(r.bytes) / double(a.bytes) - 1));
    // Звук — как в целом ролике
    media::Sound x, y;
    std::vector<float> n1(48000 * 2), n2(48000 * 2);
    CHECK(x.open(whole.to) == media::Fail::None && y.open(g.to) == media::Fail::None);
    x.read(5 * 48000 - 24000, n1.data(), 48000); y.read(5 * 48000 - 24000, n2.data(), 48000);
    CHECK(n1 == n2 && std::any_of(n1.begin(), n1.end(), [](float f) { return f > .2f; }));

    // Обложка — отдельным участком
    auto cover = job(c, p, s, ("cover" + tail).c_str());
    cover.cover = dir / "photo.png"; cover.count = 0;
    CHECK(render::makeFilm(cover).frames == 1);
    auto with = files; with.insert(with.begin(), cover.to);
    g = full("covered" + tail); g.cover = cover.cover;
    CHECK(render::glueFilm(g, with).fail == render::FilmFail::None && read(g.to).frames.size() == 331);
    // Не то — не склеивается, и файла не остаётся
    const auto wrong = [&](const std::vector<fs::path> &l) { g = full("wrong" + tail); return render::glueFilm(g, l).fail == render::FilmFail::Encoder && !fs::exists(g.to); };
    CHECK(wrong({files[0], files[1]}) && wrong({}) && wrong({files[0], files[1], dir / "photo.png"}) && wrong({files[0], files[1], files[2], files[2]}));
    RenderSetup t = s; t.size = RenderSize::P720;
    auto big = job(c, p, t, ("big" + tail).c_str()); big.from = 300; big.count = 30;
    CHECK(render::makeFilm(big).fail == render::FilmFail::None && wrong({files[0], files[1], big.to}));
    std::stop_source stop;
    stop.request_stop();
    g = full("stopped" + tail);
    CHECK(render::glueFilm(g, files, stop.get_token()).fail == render::FilmFail::Stopped && !fs::exists(g.to));
}
static void allPieces(Card &c, const RenderCan &can) {
    RenderSetup s;
    if (can.maker != RenderMaker::Cpu && can.h264.on) {
        pieces(c, s, "-card264.mp4");
        s.codec = RenderCodec::H265;
        if (can.h265.on) pieces(c, s, "-card265.mkv");
        return;
    }
    s.cpu = s.quick = true;
    s.box = RenderBox::WebM; s.codec = RenderCodec::Vp9; s.sound = RenderSound::Opus;
    pieces(c, s, "-vp9.webm");
    if (coder.empty()) return;
    s.box = RenderBox::Mp4; s.codec = RenderCodec::H264; s.sound = RenderSound::Aac;
    pieces(c, s, "-x264.mp4");
    s.box = RenderBox::Mkv; s.codec = RenderCodec::H265; s.ten = true;
    pieces(c, s, "-x265.mkv");
}

// «Стереть» в файле: каждый кадр дорисован; нейросеть сорвалась — ролика нет, причина названа
static void filled(Card &c) {
    Project p = base();
    clip(p, 1, "a.mp4", 0, 40, 0);
    Id mask = addMask(p, {MaskForm::Rect, {.25, .25}, {.75, .75}, {}}, 0);
    changeMask(p, mask, [](MaskLook &l) { l.way = MaskWay::Erase; });
    Mask m = *p.get<Mask>(mask);
    m.end = Grid(p).time(40);
    p.put(m);
    player::Indexes own;
    indexes = &own;
    own.fills = std::make_shared<player::Fills>();
    own.fills->setNet([](const std::vector<FillSheet> &in, std::stop_token) {
        std::vector<std::vector<float>> r;
        for (const FillSheet &s : in) { r.push_back(s.rgb); const std::size_t n = s.hole.size(); for (std::size_t i = 0; i < n; ++i) if (s.hole[i] > 0) { r.back()[i] = r.back()[n + i] = 0; r.back()[n * 2 + i] = 1; } }
        return r;
    });
    RenderSetup s;
    s.cpu = true;
    s.box = RenderBox::Mov;
    s.codec = RenderCodec::ProRes422;
    auto j = job(c, p, s, "filled.mov");
    const auto r = render::makeFilm(j);
    const Shown v = read(j.to);
    CHECK(r.fail == render::FilmFail::None && v.frames.size() == 40);
    int blue = 0;
    for (const media::Frame &f : v.frames) blue += f && dot(f, 320, 180)[1] > 225 && dot(f, 180, 100)[1] > 225 && dot(f, 100, 180)[1] < 140;
    CHECK(blue == 40);
    own.fills = std::make_shared<player::Fills>();
    own.fills->setNet([](const std::vector<FillSheet> &, std::stop_token) -> std::vector<std::vector<float>> { throw std::runtime_error("сломалась"); });
    const auto z = render::makeFilm(job(c, p, s, "filled-bad.mov"));
    CHECK(z.fail == render::FilmFail::Erase && z.detail == "сломалась");
}

static void processor(Card &c) {
    { auto *was = indexes; filled(c); indexes = was; }
    RenderSetup s;
    s.cpu = true;
    s.box = RenderBox::Mov;
    s.codec = RenderCodec::ProRes422;
    numbers(c, s, "prores.mov", "prores");
    colors(c, s, "flag422.mov");
    s.quick = true;
    numbers(c, s, "prores-quick.mov", "prores");
    s.quick = false;
    s.codec = RenderCodec::ProRes4444;
    numbers(c, s, "prores4444.mov", "prores");
    colors(c, s, "flag4444.mov");
    clear(c, s, "clear.mov");
    s.box = RenderBox::WebM;
    s.codec = RenderCodec::Vp9;
    clear(c, s, "clear.webm");

    if (coder.empty()) { std::printf("  ffmpeg.exe с x264 и x265 нет: эти проверки пропущены\n"); return; }
    s = {};
    s.cpu = true;
    numbers(c, s, "x264.mp4", "h264");
    colors(c, s, "flag264.mp4");
    together(c, s, "x264-aac.mp4", 0);
    together(c, s, "x264-part.mp4", .5);
    bars(c, s);
    parts(c, s);
    backwards(c, s);
    trouble(c, s);
    s.quick = true;
    numbers(c, s, "x264-quick.mkv", "h264");
    s.codec = RenderCodec::H265;
    numbers(c, s, "x265.mov", "hevc");
    s.ten = true;
    numbers(c, s, "x265-10.mp4", "hevc");
    colors(c, s, "flag265.mp4");
    s.ten = s.quick = false;
    s.box = RenderBox::Mkv;
    s.sound = RenderSound::Opus;
    numbers(c, s, "x265.mkv", "hevc");
    together(c, s, "x265-opus.mkv", 0);
    // Программа не та или испорчена — причина, а не вечное ожидание
    for (const fs::path &bad : {dir / "photo.png", fs::path(L"C:/Windows/System32/whoami.exe")}) {
        auto j = job(c, two(), s, "bad.mkv");
        j.coder = bad;
        const double t0 = engine::nowMs();
        const auto r = render::makeFilm(j);
        CHECK(r.fail == render::FilmFail::NoMaker && !r.detail.empty() && !fs::exists(j.to) && engine::nowMs() - t0 < 10000);
    }
}

int main(int argc, char **argv) {
    SetConsoleOutputCP(CP_UTF8);
    _putenv_s("SVT_LOG", "1");                            // только ошибки
    bool soft = false, fast = false, cpu = false, split = false;
    int only = -1;
    fs::path sample;
    for (int i = 1; i < argc; ++i) {
        soft = soft || !std::strcmp(argv[i], "--soft");
        cpu = cpu || !std::strcmp(argv[i], "--cpu");
        fast = fast || !std::strcmp(argv[i], "--speed");
        split = split || !std::strcmp(argv[i], "--pieces");
        if (!std::strcmp(argv[i], "--sample") && i + 1 < argc) sample = argv[i + 1];
        if (!std::strcmp(argv[i], "--card") && i + 1 < argc) only = std::atoi(argv[i + 1]);
    }
    dir = fs::temp_directory_path() / ("lassubbik-film-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    if (fs::exists(LAS_CODER_EXE)) coder = LAS_CODER_EXE;
    const std::string draw = "-vf \"geq=lum='if(mod(floor(N/pow(2,floor(X*16/W))),2),225,20)':cb=128:cr=128\" ";
    CHECK(ffmpeg("-f lavfi -i color=s=640x360:r=30 " + draw + "-frames:v 100 -c:v libopenh264 -g 25 -b:v 2M a.mp4"));
    CHECK(ffmpeg("-f lavfi -i color=s=640x360:r=25 " + draw + "-frames:v 150 -c:v libopenh264 -g 50 -b:v 2M b.mp4"));
    CHECK(ffmpeg("-f lavfi -i color=black:s=640x360:r=30 -vf \"geq=lum='if(eq(N,40),225,20)':cb=128:cr=128\" -frames:v 60 -c:v libopenh264 -g 25 -b:v 2M flash.mp4"));
    CHECK(ffmpeg("-f lavfi -i aevalsrc=\"between(n\\,64000\\,64003)*0.9|between(n\\,64000\\,64003)*0.9:s=48000:d=2\" -c:a pcm_f32le click.wav"));
    std::string flag;
    for (const char *x : {"0xFF0000", "0x00FF00", "0x0000FF", "0xFFFFFF", "0x808080", "0x000000", "0xF07828", "0x14C8DC"}) flag += std::string("-f lavfi -i color=") + x + ":s=80x360,format=rgb24 ";
    CHECK(ffmpeg(flag + "-filter_complex hstack=8 -frames:v 1 flag.png"));
    CHECK(ffmpeg("-f lavfi -i color=red:s=640x360,format=rgba,geq=r=255:g=0:b=0:a='if(lt(X\\,214)\\,0\\,if(lt(X\\,428)\\,128\\,255))' -frames:v 1 glass.png"));
    CHECK(ffmpeg("-f lavfi -i testsrc2=s=1280x720,format=rgb24 -frames:v 1 photo.png"));
    CHECK(ffmpeg("-f lavfi -i testsrc2=s=640x360:r=30 -frames:v 40 -c:v libopenh264 -g 30 -b:v 3M move.mp4"));
    CHECK(ffmpeg("-f lavfi -i testsrc2=s=320x180:r=30 -frames:v 330 -c:v libopenh264 -g 30 -b:v 3M long.mp4"));
    {
        player::Indexes shared;
        indexes = &shared;
        auto list = cards(soft);
        for (int i = 0; i < int(list.size()); ++i) {
            if (only >= 0 && only != i) continue;
            Card &c = list[std::size_t(i)];
            if (cpu) { processor(c); continue; }
            RenderCan can = render::canOf(c.device.Get());
            std::printf("%s: H.264 %d до %d, H.265 %d (10 бит %d) до %d, AV1 %d (10 бит %d) до %d\n", c.name.c_str(), can.h264.on, can.h264.most, can.h265.on, can.h265.ten, can.h265.most, can.av1.on, can.av1.ten, can.av1.most);
            const bool card = can.maker != RenderMaker::Cpu && can.h264.on;
            if (!sample.empty()) { samples(c, can, sample); continue; }
            if (split) { allPieces(c, can); continue; }
            if (fast) { if (card) speed(c, i == 0); continue; }
            RenderSetup s;
            if (card) {
                numbers(c, s, "h264.mp4", "h264");
                s.quick = true;
                numbers(c, s, "quick.mkv", "h264");
                s.quick = false;
                s.codec = RenderCodec::H265;
                if (can.h265.on) numbers(c, s, "h265.mov", "hevc");
                if (can.h265.ten) { s.ten = true; numbers(c, s, "h265-10.mp4", "hevc"); colors(c, s, "flag10.mp4"); s.ten = false; }
                s.codec = RenderCodec::Av1;
                if (can.av1.on) numbers(c, s, "av1.mp4", "av1");
                s = {};
            } else {
                { auto *was = indexes; filled(c); indexes = was; }
                s.cpu = s.quick = true;
                s.codec = RenderCodec::Vp9;
                s.box = RenderBox::WebM;
                numbers(c, s, "vp9.webm", "vp9");
                s.box = RenderBox::Mp4;
                s.codec = RenderCodec::Av1;
                numbers(c, s, "av1.mp4", "av1");
                s.ten = true;
                numbers(c, s, "av1-10.mp4", "av1");
                s.ten = false;
                // Процессор без ffmpeg.exe H.264 не пишет — об этом говорят сразу
                RenderSetup no; no.cpu = true;
                auto j = job(c, two(), no, "no.mp4");
                j.coder.clear();
                CHECK(render::makeFilm(j).fail == render::FilmFail::NoMaker);
                processor(c);
            }
            allPieces(c, can);
            colors(c, s, "flag.mp4");
            together(c, s, "aac.mp4", 0);
            together(c, s, "aac-part.mp4", .5);
            {
                RenderSetup x = s;
                x.box = RenderBox::Mkv; x.sound = RenderSound::Opus;
                together(c, x, "opus.mkv", 0);
                x.sound = RenderSound::Plain;
                together(c, x, "pcm.mkv", 0);
                if (card) { x.box = RenderBox::Mov; together(c, x, "pcm.mov", 0); }
                x.box = RenderBox::WebM; x.codec = RenderCodec::Vp9; x.cpu = true; x.sound = RenderSound::Opus;
                together(c, x, "opus.webm", .5);
            }
            bars(c, s);
            parts(c, s);
            backwards(c, s);
            trouble(c, s);
            same(c);
            shortcut(c);
        }
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("Рендер кадров: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
