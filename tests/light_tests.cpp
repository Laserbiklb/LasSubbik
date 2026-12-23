// Лёгкие копии: столько же кадров под теми же номерами, те же цвета и место, прозрачность, HDR, поворот, чересстрочное.
#include "lightcopy.h"
#include "files.h"
#include "picture.h"
#include <d3d11_4.h>
#include <dxgi1_6.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>

static int failed = 0, total = 0;
#define CHECK(x) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;
static double nowMs() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

static fs::path dir;
static bool ffmpeg(const std::string &args) {
    const std::string line = "\"" LAS_FFMPEG_EXE "\" -hide_banner -loglevel error -y " + args;
    std::wstring w(line.begin(), line.end());
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, w.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, dir.c_str(), &si, &pi)) return false;
    DWORD code = 1;
    if (WaitForSingleObject(pi.hProcess, 90000) == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code); else TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code == 0;
}

struct Card { ComPtr<ID3D11Device> device; ComPtr<ID3D11DeviceContext> context; std::string name; std::vector<std::string> encoders; };
static std::vector<Card> cards() {
    std::vector<Card> r;
    ComPtr<IDXGIFactory6> f;
    CreateDXGIFactory2(0, IID_PPV_ARGS(&f));
    const auto add = [&](IDXGIAdapter1 *a, const std::string &name, std::vector<std::string> e) {
        Card c{{}, {}, name, std::move(e)};
        if (FAILED(D3D11CreateDevice(a, a ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT | (a ? D3D11_CREATE_DEVICE_VIDEO_SUPPORT : 0), nullptr, 0, D3D11_SDK_VERSION, &c.device, nullptr, &c.context))) return;
        ComPtr<ID3D11Multithread> m;
        if (SUCCEEDED(c.context.As(&m))) m->SetMultithreadProtected(TRUE);
        r.push_back(std::move(c));
    };
    ComPtr<IDXGIAdapter1> a;
    for (UINT i = 0; f->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(a.ReleaseAndGetAddressOf())) == S_OK; ++i) {
        DXGI_ADAPTER_DESC1 d;
        a->GetDesc1(&d);
        if (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
        if (d.VendorId == 0x10DE) add(a.Get(), "NVIDIA", {"h264_nvenc", "h264_mf"});
        else if (d.VendorId == 0x8086) add(a.Get(), "Intel", {"h264_qsv"});
        else add(a.Get(), "видеокарта", {""});
    }
    add(nullptr, "программная", {"libopenh264"});
    return r;
}

static std::shared_ptr<const core::FrameIndex> index(const fs::path &p, int video = -1) {
    auto x = std::make_shared<core::FrameIndex>();
    return media::indexFile(p, *x, {}, {}, true, video) == media::Fail::None ? x : nullptr;
}

// Кадр файла на прозрачном холсте 320×180: у копии и оригинала должно выйти одно и то же
struct Looker {
    Card &c;
    media::Reader reader, mask;
    media::Info info;
    engine::Composer composer{c.device.Get(), c.context.Get()};
    media::Pictures pictures{c.device.Get(), c.context.Get()};
    bool light = false, ok = false, masked = false;
    int count = 0;
    Looker(Card &card, const fs::path &p) : c(card) {
        const auto x = index(p);
        if (!x || reader.open(p, c.device.Get()) != media::Fail::None) return;
        reader.setIndex(x);
        count = x->size();
        info = reader.info();
        media::LightTag t;
        if (light = media::lightTag(info, t); light) {
            info.showWidth = t.showWidth;
            info.showHeight = t.showHeight;
            if (masked = t.alpha; masked) {
                if (mask.open(p, c.device.Get(), 1) != media::Fail::None) return;
                mask.setIndex(index(p, 1));
            }
        }
        ok = true;
    }
    std::vector<float> see(int i) {
        media::Frame f = reader.read(i), a, b;
        if (!f) return {};
        media::Info x = reader.info();
        x.showWidth = info.showWidth;
        x.showHeight = info.showHeight;
        if (masked) { const media::Frame m = mask.read(i); if (!m) return {}; f.mask = std::make_shared<const media::Frame>(m); }
        if (x.interlaced) { a = i ? reader.read(i - 1) : media::Frame(); b = i + 1 < count ? reader.read(i + 1) : media::Frame(); }
        const auto canvas = composer.canvas(320, 180, true);
        composer.add(canvas, composer.convert(pictures.make(f, x, a, b)));
        return composer.read(canvas);
    }
};
struct Gap { double mean = 0, most = 0; };
static Gap gap(const std::vector<float> &a, const std::vector<float> &b) {
    if (a.empty() || a.size() != b.size()) return {1e9, 1e9};
    Gap g;
    for (std::size_t i = 0; i < a.size(); ++i) { const double d = std::abs(double(a[i]) - double(b[i])) * 255; g.mean += d; g.most = std::max(g.most, d); }
    g.mean /= double(a.size());
    return g;
}

static void same(Card &c, const std::string &encoder, const char *file, int w, int h, double mean, int less = 1080, bool deep = true) {
    const fs::path from = dir / file, to = dir / ("light " + c.name.substr(0, 1) + encoder + file + ".mp4");
    media::LightJob j;
    j.from = from;
    j.to = to;
    j.index = index(from);
    CHECK(bool(j.index));
    if (!j.index) return;
    j.device = c.device.Get();
    j.context = c.context.Get();
    j.less = less;
    j.encoder = encoder;
    double part = 0;
    j.progress = [&](double p) { CHECK(p >= part && p <= 1); part = p; };
    const double t = nowMs();
    const auto r = media::makeLight(j);
    const double spent = nowMs() - t;
    if (r.fail != media::Fail::None) std::printf("      %s %s %s: %s\n", c.name.c_str(), encoder.c_str(), file, r.detail.c_str());
    CHECK(r.fail == media::Fail::None && r.w == w && r.h == h);
    if (r.fail != media::Fail::None) return;
    CHECK(part > .5 && !fs::exists(fs::path(to) += L".part"));
    Looker a(c, from), b(c, to);
    CHECK(a.ok && b.ok && b.light && a.count == b.count && b.info.width == w && b.info.height == h && b.info.codec == "h264" && b.info.bits == 8 && !b.info.turn && !b.info.interlaced);
    CHECK(b.info.showWidth == a.info.showWidth && b.info.showHeight == a.info.showHeight && b.masked == a.info.alpha);
    const auto x = index(to);
    CHECK(x && x->keys() == (x->size() + 14) / 15);
    for (int i = 0; x && i < x->size(); ++i) if (x->keyOf(i) != i / 15) { CHECK(!"опорные кадры"); break; }
    Gap worst;
    std::vector<int> list{0, 1, a.count / 2, a.count - 1, 14, 15, 7};
    for (const int i : list) {
        if (i >= a.count) continue;
        const auto now = a.see(i);
        const Gap g = gap(now, b.see(i));
        worst.mean = std::max(worst.mean, g.mean);
        worst.most = std::max(worst.most, g.most);
        // Соседний кадр дальше: номера не съехали
        if (deep && i + 1 < a.count) CHECK(gap(now, b.see(i + 1)).mean > g.mean * 1.3);
    }
    std::printf("  %s, %s, %s: %d×%d, %d кадров за %.0f мс, %.1f МБ, отличие в среднем %.2f, до %.0f из 255\n", c.name.c_str(), r.encoder.c_str(), file, r.w, r.h, a.count, spent, double(fs::file_size(to)) / 1e6, worst.mean, worst.most);
    CHECK(worst.mean < mean);
}

int main() {
    SetConsoleOutputCP(CP_UTF8);
    dir = fs::temp_directory_path() / ("lassubbik-light-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    const std::string src = "-f lavfi -i testsrc2=s=1280x720:r=30 -frames:v 40 ";
    CHECK(ffmpeg(src + "-vf scale=2560:1440 -c:v libopenh264 -g 250 -b:v 30M big.mp4"));
    CHECK(ffmpeg(src + "-c:v ffv1 -pix_fmt yuv422p10le ten.mkv"));
    CHECK(ffmpeg("-f lavfi -i testsrc2=s=720x576:r=25 -frames:v 40 -vf setsar=16/15 -c:v mpeg2video -g 12 -q:v 2 -flags +ildct+ilme -field_order tt lines.mpg"));
    CHECK(ffmpeg(src + "-c:v ffv1 -pix_fmt yuv420p10le -color_primaries bt2020 -color_trc smpte2084 -colorspace bt2020nc hdr.mkv"));
    CHECK(ffmpeg(src + "-vf \"format=rgba,geq=r='r(X,Y)':g='g(X,Y)':b='b(X,Y)':a='255*X/W'\" -c:v prores_ks -profile:v 4444 -pix_fmt yuva444p10le clear.mov"));
    CHECK(ffmpeg(src + "-c:v libopenh264 -b:v 8M flat.mp4") && ffmpeg("-display_rotation 90 -i flat.mp4 -c copy side.mp4"));
    // Кадры стоят неровно
    CHECK(ffmpeg("-f lavfi -i testsrc2=s=1280x720:r=30 -t 2 -vf \"select='lt(mod(n,7),3)'\" -fps_mode vfr -c:v ffv1 loose.mkv"));
    for (Card &c : cards()) {
        for (const std::string &e : c.encoders) {
            same(c, e, "big.mp4", 1920, 1080, 2.5);
            same(c, e, "clear.mov", 1280, 720, 2.5);
        }
        const std::string e = c.encoders[0];
        same(c, e, "ten.mkv", 1280, 720, 2.5);
        same(c, e, "hdr.mkv", 1280, 720, 2.5);
        same(c, e, "lines.mpg", 768, 576, 4, 1080, false);
        same(c, e, "side.mp4", 720, 1280, 2.5);
        same(c, e, "loose.mkv", 1280, 720, 2.5);
        same(c, e, "big.mp4", 1280, 720, 2.5, 720);
    }
    // Сама подбирает кодировщик; остановка и сбой ничего не оставляют
    Card c = std::move(cards().front());
    media::LightJob j;
    j.from = dir / "big.mp4";
    j.to = dir / "own.mp4";
    j.index = index(j.from);
    j.device = c.device.Get();
    j.context = c.context.Get();
    const auto clean = [&] { return !fs::exists(j.to) && !fs::exists(fs::path(j.to) += L".part"); };
    {
        std::stop_source stop;
        media::LightJob s = j;
        s.progress = [&](double p) { if (p > .4) stop.request_stop(); };
        CHECK(media::makeLight(s, stop.get_token()).fail == media::Fail::Stopped && clean());
        s = j;
        s.encoder = "h264_none";
        CHECK(media::makeLight(s).fail != media::Fail::None && clean());
        s = j;
        s.from = dir / "нет.mp4";
        CHECK(media::makeLight(s).fail == media::Fail::NotFound && clean());
        // Пока идёт воспроизведение, стоит
        s = j;
        const double t = nowMs();
        s.wait = [&] { return nowMs() - t < 700; };
        CHECK(media::makeLight(s).fail == media::Fail::None && nowMs() - t > 700 && fs::exists(j.to));
    }
    // Кому копия поможет
    media::Info i;
    i.video = true;
    i.codec = "h264";
    std::vector<core::Packet> p;
    for (int k = 0; k < 300; ++k) p.push_back({k, k, 1, k % 30 == 0});
    const auto often = core::FrameIndex::build(p, 1, 30, 0);
    for (int k = 1; k < 300; ++k) p[std::size_t(k)].key = false;
    const auto rare = core::FrameIndex::build(p, 1, 30, 0);
    const auto helps = [&](int w, int h, const char *codec, const core::FrameIndex &x, bool gpu, int bits = 8) { i.width = w; i.height = h; i.codec = codec; i.bits = bits; return media::lightHelps(i, x, gpu); };
    CHECK(helps(3840, 2160, "h264", often, true) && helps(1920, 1080, "hevc", often, true) && helps(1920, 1080, "h264", rare, true) && helps(1920, 1080, "h264", often, false) && helps(1920, 1080, "h264", often, false, 10));
    CHECK(!helps(1920, 1080, "h264", often, true) && !helps(1280, 720, "h264", often, false) && !helps(320, 240, "hevc", rare, true));
    int w, h;
    const auto size = [&](int a, int b, int less) { i.showWidth = a; i.showHeight = b; media::lightSize(i, less, w, h); return std::pair{w, h}; };
    CHECK(size(3840, 2160, 1080) == std::pair(1920, 1080) && size(2160, 3840, 1080) == std::pair(1080, 1920) && size(4096, 1716, 1080) == std::pair(1920, 804));
    CHECK(size(3840, 2160, 720) == std::pair(1280, 720) && size(854, 480, 1080) == std::pair(854, 480) && size(3000, 3000, 1080) == std::pair(1080, 1080));
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("Лёгкие копии: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
