// Проверка движка без показа на экране: окно создаётся, но остаётся невидимым.
#include "engine.h"
#include <algorithm>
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

static void run(Adapter adapter, const char *name) {
    Engine e(adapter);
    std::ifstream f(LAS_FONT, std::ios::binary);
    std::vector<char> s((std::istreambuf_iterator<char>(f)), {});
    std::vector<std::byte> font(s.size());
    std::memcpy(font.data(), s.data(), s.size());
    CHECK(font.size() > 100000);
    e.setFont(font);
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
    if (argc > 4 && !std::strcmp(argv[1], "--load")) return load(std::atoi(argv[2]), std::atoi(argv[3]), std::atof(argv[4]));
    if (argc > 1 && !std::strcmp(argv[1], "--screen")) return onScreen();
    run(Adapter::Auto, "основная видеокарта");
    run(Adapter::Warp, "программная видеокарта");
    std::printf("Движок: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
