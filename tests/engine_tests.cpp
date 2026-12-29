// Проверка движка без показа на экране: окно создаётся, но остаётся невидимым.
#include "engine.h"
#include "crashes.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
#include <d3dcompiler.h>

static int failed = 0, total = 0;
#define CHECK(x) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
using namespace engine;

template <class F> static bool until(F f, int ms = 20000) {
    for (const double end = nowMs() + ms; nowMs() < end; Sleep(5)) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        if (f()) return true;
    }
    return false;
}

static HWND window() {
    return CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP, 0, 0, 800, 300, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
}

static std::vector<std::vector<std::byte>> fonts() {
    std::vector<std::vector<std::byte>> r;
    for (const char *name : {"Regular.ttf", "SemiBold.ttf"}) {
        std::ifstream f(std::string(LAS_FONT) + name, std::ios::binary);
        const std::vector<char> s((std::istreambuf_iterator<char>(f)), {});
        CHECK(s.size() > 100000);
        r.emplace_back(s.size());
        std::memcpy(r.back().data(), s.data(), s.size());
    }
    return r;
}

struct Shot { int w = 0, h = 0; std::vector<UINT> dots; UINT at(int x, int y) const { return dots[std::size_t(y) * std::size_t(w) + std::size_t(x)] & 0xffffff; } };
static Shot shoot(Engine &e, HWND h) {
    auto s = std::make_shared<Shot>();
    auto done = std::make_shared<std::atomic<bool>>(false);
    e.capture(h, [=](int w, int hh, std::vector<UINT> d) { *s = {w, hh, std::move(d)}; *done = true; });
    CHECK(until([&] { return done->load(); }));
    return *s;
}
static std::string shots;
static void save(const Shot &s, const std::string &name) {
    if (shots.empty()) return;
    BITMAPFILEHEADER f{0x4d42, DWORD(54 + s.dots.size() * 4), 0, 0, 54};
    BITMAPINFOHEADER i{40, s.w, -s.h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    std::ofstream o(shots + "/" + name + ".bmp", std::ios::binary);
    o.write(reinterpret_cast<const char *>(&f), 14).write(reinterpret_cast<const char *>(&i), 40).write(reinterpret_cast<const char *>(s.dots.data()), std::streamsize(s.dots.size() * 4));
}

// Клипы на дорожках: места, цвета, обрезка, скорость рисования
static core::Project project(int clips) {
    core::Project p;
    const auto flicks = [](double s) { return std::int64_t(s * double(core::kFlicks)); };
    const auto track = [&](int n, core::TrackType t, bool on = true, bool locked = false) { core::Track x; x.id = {2, std::uint64_t(n)}; x.type = int(t); x.order = n; x.visible = on; x.muted = !on; x.locked = locked; p.put(x); };
    track(1, core::TrackType::Subs); track(2, core::TrackType::Image, true, true); track(3, core::TrackType::Mask); track(4, core::TrackType::Video); track(5, core::TrackType::Audio); track(6, core::TrackType::Audio, false);
    const auto media = [&](int n, core::MediaType t, const char *path) { core::Media m; m.id = {1, std::uint64_t(n)}; m.type = int(t); m.path = path; p.put(m); };
    media(1, core::MediaType::Video, "интервью.mp4"); media(2, core::MediaType::Audio, "музыка.mp3"); media(3, core::MediaType::Image, "стрелка.png"); media(4, core::MediaType::Video, "нет.mp4");
    int n = 0;
    const auto clip = [&](int on, int m, double from, double to) { core::Clip c; c.id = {3, std::uint64_t(++n)}; c.track = {2, std::uint64_t(on)}; c.media = {1, std::uint64_t(m)}; c.start = flicks(from); c.length = flicks(to) - flicks(from); return c; };
    core::Clip a = clip(4, 1, 0, 20);
    p.put(a);
    a = clip(4, 1, 20, 30); a.speedNum = 3; a.speedDen = 2; p.put(a);
    p.put(clip(4, 4, 32, 40));
    p.put(clip(5, 1, 0, 20)); p.put(clip(5, 2, 20, 40)); p.put(clip(6, 2, 5, 25)); p.put(clip(2, 3, 10, 18));
    core::Mask k; k.id = {5, 1}; k.track = {2, 3}; k.start = flicks(2); k.end = flicks(12); p.put(k);
    for (int i = 0; i < clips; ++i) { core::Cue c; c.id = {4, std::uint64_t(i)}; c.track = {2, 1}; c.start = flicks(i * 2); c.end = flicks(i * 2 + 1.5); c.text = "Сначала проверим звук " + std::to_string(i); p.put(c); }
    return p;
}

static void timeline(Adapter adapter, const char *name) {
    Engine e(adapter);
    e.setFont(fonts());
    const HWND h = window();
    for (const double k : {1., 1.25, 2.}) {
        e.attach(h, UINT(800 * k), UINT(200 * k));
        TimelineScene s;
        s.scale = k;
        s.rows = std::make_shared<core::Rows>(core::rowsOf(project(20)));
        s.lanes = core::lanes(*s.rows, 176);
        s.view = {0, 20};
        s.cursor = 15;
        s.lost = std::make_shared<std::set<core::Id>>(std::set<core::Id>{{1, 4}});
        s.lostText = ": нет файла";
        e.setScene(h, s);
        const Shot p = shoot(e, h);
        save(p, std::string("таймлайн_") + name + "_" + std::to_string(int(k * 100)));
        CHECK(p.w == int(800 * k) && p.h == int(200 * k));
        const auto at = [&](double seconds, int row, double part = .8) { return p.at(int(seconds * 20 * k), int((24 + s.lanes[std::size_t(row)].y + s.lanes[std::size_t(row)].h * part) * k)); };
        CHECK(at(19.5, 3) == 0x364250 && at(29, 3) == 0x364250 && at(31, 3) == 0x1b1b1b && at(19, 4) == 0x262d2a && at(39, 4) == 0x272b2f);
        CHECK(at(1.3, 0) == 0x3b4450 && at(1.8, 0) == 0x1b1b1b && at(11, 2) == 0x413a59 && at(0, 0, .5) == 0x8ea6c4);
        CHECK(at(24, 5) != 0x272b2f && at(24, 5) != 0x1b1b1b);         // выключенная дорожка бледная
        CHECK(at(39, 3) == 0x5a2b2b || at(39, 3) == 0x4a2424 || (at(39, 3) >> 16) > 0x40);     // файла нет — красная
        CHECK(p.at(int(std::round(15 * 20 * k)), int(100 * k)) == 0xff5a5a && p.at(int(700 * k), int(3 * k)) == 0x232323);
        // Линейка закрывает дорожки, когда они прокручены
        s.scroll = 30;
        e.setScene(h, s);
        CHECK(shoot(e, h).at(int(700 * k), int(3 * k)) == 0x232323);
        // Линия во время воспроизведения стоит посередине, клипы едут
        s.scroll = 0;
        s.view = {0, 40};
        s.clock = [] { return 30.; };
        s.rate = 0;
        e.setScene(h, s);
        const Shot run = shoot(e, h);
        CHECK(run.at(int(std::round(400 * k)) + (k > 1 ? 1 : 0), int(100 * k)) == 0xf2f2f2 || run.at(int(std::round(400 * k)), int(100 * k)) == 0xf2f2f2);
        CHECK(e.error().empty());
        e.detachAndWait(h);
    }
    // 30 000 реплик: мелко — сливаются, крупно — рисуются только видимые
    e.attach(h, 1600, 400);
    TimelineScene s;
    s.scale = 1.25;
    s.rows = std::make_shared<core::Rows>(core::rowsOf(project(30000)));
    s.lanes = core::lanes(*s.rows, 176);
    const auto t0 = nowMs();
    double at = 0;
    s.clock = [t0] { return (nowMs() - t0) * 5; };     // проносится весь ролик
    for (const double scale : {.02, 1., 20., 200.}) {
        s.view = {0, scale};
        e.setScene(h, s);
        e.setRunning(h, true);
        const double from = nowMs();
        until([&] { return nowMs() - from > 1500; });
        const auto f = e.frames(h, from + 300, 1e18);
        double worst = 0;
        std::vector<double> gaps;
        for (std::size_t i = 1; i < f.size(); ++i) gaps.push_back(f[i].time - f[i - 1].time);
        std::sort(gaps.begin(), gaps.end());
        if (!gaps.empty()) worst = gaps[gaps.size() * 99 / 100];
        std::printf("      30 000 реплик, %.2f точек в секунде: кадров %zu, промежуток обычно %.1f мс, в худшем проценте %.1f мс\n", scale, f.size(), gaps.empty() ? 0 : gaps[gaps.size() / 2], worst);
        CHECK(!gaps.empty() && gaps[gaps.size() / 2] < 40);
        at = worst;
    }
    (void)at;
    CHECK(e.error().empty());
    e.detachAndWait(h);
    DestroyWindow(h);
}

static void run(Adapter adapter, const char *name) {
    Engine e(adapter);
    e.setFont(fonts());
    const HWND a = window(), b = window();
    auto count = [&](HWND h) { return e.frames(h, 0, 1e18).size(); };
    e.attach(a, 800, 300);
    e.setScene(a, PreviewScene{});
    e.attach(b, 800, 300);
    e.setScene(b, TimelineScene{1.25});
    CHECK(until([&] { return count(a) && count(b); }));
    CHECK(e.error().empty() && !e.adapterName().empty());
    Sleep(300);
    // Ничего не меняется — новых кадров нет
    double slowest = 0;
    size_t still = count(a) + count(b);
    Sleep(500);
    CHECK(count(a) + count(b) == still);
    // Воспроизведение и пауза много раз: очередь не копится, на паузе кадр один и рисуется сразу
    for (int i = 0; i < 20; ++i) {
        const size_t was = count(a);
        e.setRunning(a, true);
        e.setRunning(b, true);
        CHECK(until([&] { return count(a) > was + 8; }));
        e.setRunning(a, false);
        e.setRunning(b, false);
        const auto settled = [&](int quiet) {  // кадры кончились: столько мс нового нет
            size_t end = count(a);
            for (double t = nowMs(); nowMs() - t < quiet; Sleep(5)) if (const size_t n = count(a); n != end) { end = n; t = nowMs(); }
            return end;
        };
        // На занятом компьютере последний кадр воспроизведения может опоздать и прийти вместе с новым.
        // Тогда ещё раз: опаздывать уже нечему, и кадр обязан быть ровно один
        size_t more = 0;
        for (int again = 0; again < 2 && more != 1; ++again) {
            const size_t end = settled(again ? 500 : 60);
            const double t0 = nowMs();
            PreviewScene next;
            next.back = UINT(i * 2 + again);
            e.setScene(a, next);
            CHECK(until([&] { return count(a) > end; }));
            if (!again) slowest = std::max(slowest, nowMs() - t0);
            more = settled(60) - end;
            if (more != 1) std::printf("      пауза %d, раз %d: кадров стало больше на %zu вместо 1\n", i, again + 1, more);
        }
        CHECK(more == 1);
    }
    Sleep(100);
    still = count(a) + count(b);
    // Новая сцена и новый размер — новый кадр
    TimelineScene t;
    t.cursor = 3;
    e.setScene(b, t);
    CHECK(until([&] { return count(a) + count(b) > still; }));
    e.resize(a, 1000, 555);
    CHECK(until([&] { return e.bufferSize(a).cx == 1000 && e.bufferSize(a).cy == 555; }));
    // Сброс видеокарты: всё создаётся заново и рисуется дальше
    const double t0 = nowMs();
    e.loseDeviceForTest();
    const bool back = until([&] { return e.restarts() == 1 && !e.frames(a, t0 + 1, 1e18).empty() && !e.frames(b, t0 + 1, 1e18).empty(); });  // занятый драйвер отдаёт видеокарту до 9 с
    CHECK(back);
    if (!back)
        for (int i = 0; i < 6; ++i, Sleep(1000))
            std::printf("      сброс: через %.0f мс перезапусков %d, кадров %zu и %zu, ошибка «%s»\n", nowMs() - t0, e.restarts(),
                        e.frames(a, t0 + 1, 1e18).size(), e.frames(b, t0 + 1, 1e18).size(), e.error().c_str());
    CHECK(e.error().empty());
    // Сто раз сменить размер и пять раз забрать окно
    for (int i = 0; i < 100; ++i) e.resize(a, 300 + i * 7, 200 + i * 3);
    CHECK(until([&] { return e.bufferSize(a).cx == 993 && e.bufferSize(a).cy == 497; }));
    for (int i = 0; i < 5; ++i) {
        e.detachAndWait(a);
        CHECK(e.bufferSize(a).cx == 0);
        e.attach(a, 640, 360);
        CHECK(until([&] { return count(a) > 0; }));
    }
    CHECK(e.error().empty());
    std::printf("Движок, %s: %ls %s, кадр на паузе после воспроизведения — за %.0f мс\n", name, e.adapterName().c_str(), e.error().c_str(), slowest);
    e.detachAndWait(a);
    e.detach(b);
    DestroyWindow(a);
    DestroyWindow(b);
}

// Чужая программа, которая занимает видеокарту: каждый её кадр считается заметное время
static int load(int work, int fps, double seconds) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IDXGIFactory6> f;
    ComPtr<IDXGIAdapter1> a;
    ComPtr<ID3D11Device> d;
    ComPtr<ID3D11DeviceContext> x;
    if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&f))) ||
        FAILED(f->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&a))) ||
        FAILED(D3D11CreateDevice(a.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &d, nullptr, &x))) return 1;
    const CD3D11_TEXTURE2D_DESC td(DXGI_FORMAT_R16G16B16A16_FLOAT, 1920, 1080, 1, 1, D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11Texture2D> t;
    ComPtr<ID3D11RenderTargetView> r;
    const std::string vs = "float4 main(uint i:SV_VertexID):SV_Position{return float4(i==2?3:-1,i==1?3:-1,0,1);}";
    const std::string ps = "float4 main(float4 p:SV_Position):SV_Target{float s=p.x*.01;[loop]for(int i=0;i<" + std::to_string(work) +
                           ";++i)s=sin(s+p.y*.001)*1.7;return s;}";
    ComPtr<ID3DBlob> vb, pb;
    ComPtr<ID3D11VertexShader> v;
    ComPtr<ID3D11PixelShader> pix;
    ComPtr<ID3D11Query> q;
    const CD3D11_QUERY_DESC qd(D3D11_QUERY_EVENT);
    if (FAILED(d->CreateTexture2D(&td, nullptr, &t)) || FAILED(d->CreateRenderTargetView(t.Get(), nullptr, &r)) ||
        FAILED(D3DCompile(vs.data(), vs.size(), nullptr, nullptr, nullptr, "main", "vs_5_0", 0, 0, &vb, nullptr)) ||
        FAILED(D3DCompile(ps.data(), ps.size(), nullptr, nullptr, nullptr, "main", "ps_5_0", 0, 0, &pb, nullptr)) ||
        FAILED(d->CreateVertexShader(vb->GetBufferPointer(), vb->GetBufferSize(), nullptr, &v)) ||
        FAILED(d->CreatePixelShader(pb->GetBufferPointer(), pb->GetBufferSize(), nullptr, &pix)) || FAILED(d->CreateQuery(&qd, &q))) return 1;
    const D3D11_VIEWPORT vp{0, 0, 1920, 1080, 0, 1};
    x->RSSetViewports(1, &vp);
    x->OMSetRenderTargets(1, r.GetAddressOf(), nullptr);
    x->VSSetShader(v.Get(), nullptr, 0);
    x->PSSetShader(pix.Get(), nullptr, 0);
    x->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    std::vector<double> took;
    for (const double end = nowMs() + seconds * 1000; nowMs() < end;) {
        const double t0 = nowMs();
        x->Draw(3, 0);
        x->End(q.Get());
        while (x->GetData(q.Get(), nullptr, 0, 0) == S_FALSE) YieldProcessor();
        took.push_back(nowMs() - t0);
        while (fps && nowMs() < t0 + 1000. / fps) Sleep(1);
    }
    std::sort(took.begin(), took.end());
    std::printf("  чужая программа: кадр %.1f мс, %.0f в секунду\n", took[took.size() / 2], double(took.size()) / seconds);
    return 0;
}

// Замер на настоящем экране: сколько обновлений экрана осталось без нового кадра
static int onScreen() {
    const struct { const char *name; int work, fps; } loads[] = {{"видеокарта свободна", 0, 0}, {"занята на треть", 3000, 30}, {"занята сильно", 3000, 60}, {"занята целиком", 1000, 0}};
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    const HWND h = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP, 200, 200, 1205, 576, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    ShowWindow(h, SW_SHOWNOACTIVATE);
    for (const auto &l : loads) {
        std::printf("%s\n", l.name);
        PROCESS_INFORMATION pi{};
        if (l.work) {
            std::wstring cmd = L"\"" + std::wstring(self) + L"\" --load " + std::to_wstring(l.work) + L" " + std::to_wstring(l.fps) + L" 13";
            STARTUPINFOW si{sizeof si};
            if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi)) return 1;
            Sleep(700);
        }
        for (int ahead : {1, 2, 3, 4, 6}) {
            Engine e;
            e.setAhead(ahead);
            e.attach(h, 1205, 576);
            e.setScene(h, PreviewScene{});
            e.setRunning(h, true);
            until([&] { return e.frames(h, 0, 1e18).size() > 20; });
            const double t0 = nowMs();
            until([] { return false; }, 1700);
            const auto f = e.frames(h, t0, 1e18);
            UINT missed = 0, longest = 0, seen = 0;
            for (size_t i = 1; i < f.size(); ++i) {
                if (!f[i].shown || !f[i - 1].shown || f[i].shown == f[i - 1].shown) continue;
                const int gap = int(f[i].refresh - f[i - 1].refresh) - int(f[i].shown - f[i - 1].shown);
                seen += f[i].shown - f[i - 1].shown;
                if (gap > 0) { missed += UINT(gap); longest = std::max(longest, UINT(gap)); }
            }
            std::printf("  запас %d: кадров %zu, на экране %u, пропущено %u, подряд %u %s\n", ahead, f.size(), seen, missed, longest, e.error().c_str());
            e.detachAndWait(h);
        }
        if (pi.hProcess) { WaitForSingleObject(pi.hProcess, 15000); CloseHandle(pi.hProcess); CloseHandle(pi.hThread); }
    }
    DestroyWindow(h);
    return 0;
}

int main(int argc, char **argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    traceCrashes();
    if (argc > 4 && !std::strcmp(argv[1], "--load")) return load(std::atoi(argv[2]), std::atoi(argv[3]), std::atof(argv[4]));
    if (argc > 1 && !std::strcmp(argv[1], "--screen")) return onScreen();
    if (argc > 1) shots = argv[1];
    timeline(Adapter::Auto, "карта");
    timeline(Adapter::Warp, "программная");
    run(Adapter::Auto, "основная видеокарта");
    run(Adapter::Warp, "программная видеокарта");
    std::printf("Движок: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
