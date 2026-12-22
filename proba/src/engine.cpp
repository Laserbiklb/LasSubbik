#include "engine.h"
#include <d3dcompiler.h>
#include <cstdio>
#include <iterator>
#include <stdexcept>

namespace {
constexpr UINT kChainFlags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;

const char kShader[] = R"(
cbuffer C : register(b0) { float2 size; uint frame; uint scene; };
float4 vsMain(uint id : SV_VertexID) : SV_Position {
    float2 p = float2((id << 1) & 2, id & 2);
    return float4(p * float2(2, -2) + float2(-1, 1), 0, 1);
}
static const uint kDigits[10] = {0x3F,0x06,0x5B,0x4F,0x66,0x6D,0x7D,0x07,0x7F,0x6F};
bool box(float2 p, float2 a, float2 b) { return all(p >= a) && all(p < b); }
bool digit(uint d, float2 p) {
    uint m = kDigits[d];
    return ((m & 1)  && box(p, float2(3,0),  float2(17,3)))  || ((m & 2)  && box(p, float2(17,3),  float2(20,16)))
        || ((m & 4)  && box(p, float2(17,19),float2(20,32))) || ((m & 8)  && box(p, float2(3,32),  float2(17,35)))
        || ((m & 16) && box(p, float2(0,19), float2(3,32)))  || ((m & 32) && box(p, float2(0,3),   float2(3,16)))
        || ((m & 64) && box(p, float2(3,16), float2(17,19)));
}
float3 preview(float2 p) {
    float3 c = lerp(float3(.17,.23,.28), float3(.26,.34,.40), p.y / size.y);
    float t = frame * .03;
    float2 ball = size * float2(.5 + .38 * sin(t), .42 + .16 * cos(t * 1.7));
    float r = min(size.x, size.y) * .09;
    c = lerp(float3(.94,.53,.35), c, saturate(length(p - ball) - r + .5));
    // рамка с ручками: её рисует движок, а не Qt
    float2 a = floor(size * float2(.25,.74)), b = floor(size * float2(.75,.88));
    if (box(p, a, b) && !box(p, a + 2, b - 2)) c = float3(.30,.58,1);
    float2 q = float2(abs(p.x - a.x) < abs(p.x - b.x) ? a.x : b.x, abs(p.y - a.y) < abs(p.y - b.y) ? a.y : b.y);
    c = lerp(float3(1,1,1), c, saturate(length(p - q) - 6 + .5));
    // счётчик кадров
    uint n = frame, i;
    [unroll] for (i = 0; i < 6; ++i) { if (digit(n % 10, p - float2(20 + (5 - i) * 27, 20))) c = float3(1,1,1); n /= 10; }
    // шахматка в 1 пиксель: малейшее растягивание её испортит
    float2 k = p - float2(16, size.y - 80);
    if (box(k, 0, 64)) c = ((uint(k.x) + uint(k.y)) & 1) ? float3(1,1,1) : float3(0,0,0);
    return c;
}
float3 timeline(float2 p) {
    float3 c = float3(.106,.106,.106);
    uint row = uint(p.y / 30);
    float x = p.x + frame * 2 + row * 71;
    float w = 150 + row * 37;
    if (frac(p.y / 30) > .1 && fmod(x, w) > 6)
        c = row % 3 == 0 ? float3(.43,.24,.16) : row % 3 == 1 ? float3(.13,.36,.33) : float3(.25,.23,.35);
    if (abs(p.x - floor(size.x * .4)) < 1) c = float3(1,.35,.35);
    return c;
}
float4 psMain(float4 pos : SV_Position) : SV_Target {
    return float4(scene == 0 ? preview(pos.xy) : timeline(pos.xy), 1);
}
)";

struct Constants { float w, h; UINT frame, scene; };

void check(const char *what, HRESULT hr) {
    if (FAILED(hr)) {
        char s[160];
        std::snprintf(s, sizeof s, "%s: 0x%08lX", what, static_cast<unsigned long>(hr));
        throw std::runtime_error(s);
    }
}
}  // namespace

double nowMs() {
    static const double freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return double(f.QuadPart); }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart * 1000.0 / freq;
}

Engine::Engine(Adapter adapter, UINT queue, UINT interval) : m_queue(queue), m_interval(interval) {
    createDevice(adapter);
    createShaders();
    m_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    m_thread = std::thread([this] { run(); });
}

Engine::~Engine() {
    m_stop = true;
    SetEvent(m_wake);
    m_thread.join();
    CloseHandle(m_wake);
}

void Engine::createDevice(Adapter adapter) {
    check("CreateDXGIFactory2", CreateDXGIFactory2(0, IID_PPV_ARGS(&m_factory)));
    Com<IDXGIAdapter1> pick;
    if (adapter != Adapter::Warp) {
        const UINT vendor = adapter == Adapter::Nvidia ? 0x10DE : adapter == Adapter::Intel ? 0x8086 : 0;
        Com<IDXGIAdapter1> a;
        for (UINT i = 0; m_factory->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                                                               IID_PPV_ARGS(&a)) == S_OK; ++i) {
            DXGI_ADAPTER_DESC1 d{};
            a->GetDesc1(&d);
            if (!(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) && (!vendor || d.VendorId == vendor)) { pick = a; break; }
        }
        if (!pick && adapter != Adapter::Auto) throw std::runtime_error("Нужной видеокарты нет");
    }
    // Видеокарты нет совсем — программная видеокарта Windows, как в плане.
    const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    check("D3D11CreateDevice",
          D3D11CreateDevice(pick.Get(), pick ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_WARP, nullptr,
                            D3D11_CREATE_DEVICE_BGRA_SUPPORT, &level, 1, D3D11_SDK_VERSION, &m_device, nullptr,
                            &m_context));
    // Замок устройства: позже из своих потоков придут декодер и кодировщик.
    Com<ID3D11Multithread> mt;
    check("ID3D11Multithread", m_context.As(&mt));
    mt->SetMultithreadProtected(TRUE);
    // Устройство должно брать фабрику той видеокарты, на которой создано.
    Com<IDXGIDevice> dxgi;
    Com<IDXGIAdapter> used;
    check("IDXGIDevice", m_device.As(&dxgi));
    check("GetAdapter", dxgi->GetAdapter(&used));
    check("GetParent", used->GetParent(IID_PPV_ARGS(m_factory.ReleaseAndGetAddressOf())));
    DXGI_ADAPTER_DESC d{};
    used->GetDesc(&d);
    m_name = d.Description;
}

void Engine::createShaders() {
    auto compile = [](const char *entry, const char *target) {
        Com<ID3DBlob> code, log;
        const HRESULT hr = D3DCompile(kShader, sizeof kShader - 1, "proba", nullptr, nullptr, entry, target,
                                      D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &log);
        if (FAILED(hr)) throw std::runtime_error(log ? static_cast<char *>(log->GetBufferPointer()) : "D3DCompile");
        return code;
    };
    const auto vs = compile("vsMain", "vs_5_0"), ps = compile("psMain", "ps_5_0");
    check("CreateVertexShader", m_device->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &m_vs));
    check("CreatePixelShader", m_device->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &m_ps));
    const CD3D11_BUFFER_DESC bd(sizeof(Constants), D3D11_BIND_CONSTANT_BUFFER);
    check("CreateBuffer", m_device->CreateBuffer(&bd, nullptr, &m_constants));
}

void Engine::post(std::function<void()> job) {
    { std::lock_guard g(m_lock); m_jobs.push_back(std::move(job)); }
    SetEvent(m_wake);
}

void Engine::attach(HWND hwnd, Scene scene, UINT w, UINT h) {
    post([=, this] {
        View &v = m_views[hwnd];
        v.scene = scene;
        v.wantW = w;
        v.wantH = h;
    });
}

void Engine::resize(HWND hwnd, UINT w, UINT h) {
    post([=, this] {
        if (auto it = m_views.find(hwnd); it != m_views.end()) { it->second.wantW = w; it->second.wantH = h; }
    });
}

void Engine::detach(HWND hwnd) { post([=, this] { release(hwnd); }); }

void Engine::detachAndWait(HWND hwnd) {
    const HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    post([=, this] { release(hwnd); SetEvent(done); });
    // DXGI может прислать окну сообщение из потока видеокарты, поэтому во время ожидания их пропускаем.
    while (MsgWaitForMultipleObjects(1, &done, FALSE, INFINITE, QS_SENDMESSAGE) == WAIT_OBJECT_0 + 1) {
        MSG m;
        PeekMessageW(&m, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
    }
    CloseHandle(done);
}

void Engine::bench(HWND hwnd, std::function<void(Bench)> done) {
    post([=, this] { done(runBench(hwnd)); });
}

void Engine::release(HWND hwnd) {
    auto it = m_views.find(hwnd);
    if (it == m_views.end()) return;
    if (it->second.ready) CloseHandle(it->second.ready);
    m_views.erase(it);
    m_context->ClearState();
    m_context->Flush();  // без этого Direct3D 11 держит цепочку кадров и дальше
}

void Engine::applySize(HWND hwnd, View &v) {
    if (v.chain && v.w == v.wantW && v.h == v.wantH) return;
    if (!v.chain) {
        DXGI_SWAP_CHAIN_DESC1 d{};
        d.Width = v.wantW;
        d.Height = v.wantH;
        d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        d.SampleDesc.Count = 1;
        d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        d.BufferCount = 3;
        d.Scaling = DXGI_SCALING_NONE;  // при смене размера кадр не растягивается
        d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        d.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        d.Flags = kChainFlags;
        Com<IDXGISwapChain1> c;
        check("CreateSwapChainForHwnd", m_factory->CreateSwapChainForHwnd(m_device.Get(), hwnd, &d, nullptr, nullptr, &c));
        check("IDXGISwapChain2", c.As(&v.chain));
        const DXGI_RGBA back{.17f, .23f, .28f, 1};
        v.chain->SetBackgroundColor(&back);
        v.chain->SetMaximumFrameLatency(m_queue);
        v.ready = v.chain->GetFrameLatencyWaitableObject();
        m_factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
    } else {
        v.target.Reset();
        m_context->ClearState();
        check("ResizeBuffers", v.chain->ResizeBuffers(0, v.wantW, v.wantH, DXGI_FORMAT_UNKNOWN, kChainFlags));
    }
    v.w = v.wantW;
    v.h = v.wantH;
    Com<ID3D11Texture2D> tex;
    check("GetBuffer", v.chain->GetBuffer(0, IID_PPV_ARGS(&tex)));
    check("CreateRenderTargetView", m_device->CreateRenderTargetView(tex.Get(), nullptr, &v.target));
    std::lock_guard g(m_lock);
    m_sizes[hwnd] = {LONG(v.w), LONG(v.h)};
}

void Engine::drawScene(ID3D11RenderTargetView *target, Scene scene, UINT w, UINT h) {
    const Constants c{float(w), float(h), m_frame, UINT(scene)};
    m_context->UpdateSubresource(m_constants.Get(), 0, nullptr, &c, 0, 0);
    const CD3D11_VIEWPORT vp(0.f, 0.f, float(w), float(h));
    m_context->RSSetViewports(1, &vp);
    m_context->OMSetRenderTargets(1, &target, nullptr);
    m_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    m_context->VSSetShader(m_vs.Get(), nullptr, 0);
    m_context->PSSetShader(m_ps.Get(), nullptr, 0);
    m_context->PSSetConstantBuffers(0, 1, m_constants.GetAddressOf());
    m_context->Draw(3, 0);
}

void Engine::renderView(HWND hwnd, View &v) {
    if (v.scene == Scene::Preview) ++m_frame;
    drawScene(v.target.Get(), v.scene, v.w, v.h);
    const double t0 = nowMs();
    const HRESULT hr = v.chain->Present(m_interval, 0);
    const double t1 = nowMs();
    check("Present", hr);
    std::lock_guard g(m_lock);
    auto &log = m_log[hwnd];
    if (log.size() > 60000) log.erase(log.begin(), log.begin() + 30000);
    log.push_back({t1, t1 - t0});
}

void Engine::run() {
    try {
        while (!m_stop) {
            std::vector<std::function<void()>> jobs;
            { std::lock_guard g(m_lock); jobs.swap(m_jobs); }
            for (auto &j : jobs) j();

            // Новый размер ставится сразу, а кадр рисуется, когда экран готов его взять.
            std::vector<HANDLE> wait{m_wake};
            std::vector<HWND> who{nullptr};
            for (auto &[hwnd, v] : m_views) {
                if (!v.wantW || !v.wantH) continue;
                applySize(hwnd, v);
                wait.push_back(v.ready);
                who.push_back(hwnd);
            }
            const DWORD r = WaitForMultipleObjects(DWORD(wait.size()), wait.data(), FALSE, 1000);
            if (r == WAIT_FAILED) check("WaitForMultipleObjects", HRESULT_FROM_WIN32(GetLastError()));
            if (r == WAIT_TIMEOUT || r == WAIT_OBJECT_0) continue;
            // Готовым может быть не одно окно: рисуем все, чтобы ни одно не ждало очереди.
            const size_t first = r - WAIT_OBJECT_0;
            for (size_t i = first; i < wait.size(); ++i)
                if (i == first || WaitForSingleObject(wait[i], 0) == WAIT_OBJECT_0)
                    renderView(who[i], m_views[who[i]]);
        }
    } catch (const std::exception &e) {
        { std::lock_guard g(m_lock); m_error = e.what(); }
        // Дальше только выполняем задания, чтобы закрытие окна не зависло.
        while (!m_stop) {
            std::vector<std::function<void()>> jobs;
            { std::lock_guard g(m_lock); jobs.swap(m_jobs); }
            for (auto &j : jobs) try { j(); } catch (const std::exception &) {}
            WaitForSingleObject(m_wake, 1000);
        }
    }
    for (auto &[hwnd, v] : m_views) if (v.ready) CloseHandle(v.ready);
    m_views.clear();
    m_context->ClearState();
    m_context->Flush();
}

Bench Engine::runBench(HWND hwnd) {
    Bench b;
    auto it = m_views.find(hwnd);
    if (it == m_views.end() || !it->second.target) return b;
    View &v = it->second;
    b.width = v.w;
    b.height = v.h;

    // 1. Только сборка кадра: ждём, пока видеокарта его закончит.
    Com<ID3D11Texture2D> tex;
    const CD3D11_TEXTURE2D_DESC td(DXGI_FORMAT_B8G8R8A8_UNORM, v.w, v.h, 1, 1, D3D11_BIND_RENDER_TARGET);
    check("CreateTexture2D", m_device->CreateTexture2D(&td, nullptr, &tex));
    Com<ID3D11RenderTargetView> rt;
    check("CreateRenderTargetView", m_device->CreateRenderTargetView(tex.Get(), nullptr, &rt));
    Com<ID3D11Query> q;
    const CD3D11_QUERY_DESC qd(D3D11_QUERY_EVENT);
    check("CreateQuery", m_device->CreateQuery(&qd, &q));
    auto finish = [&] {
        m_context->End(q.Get());
        while (m_context->GetData(q.Get(), nullptr, 0, 0) == S_FALSE) YieldProcessor();
    };
    constexpr int warm = 100, count = 500;
    double t = 0;
    for (int i = 0; i < warm + count; ++i) {
        if (i == warm) t = nowMs();
        ++m_frame;
        drawScene(rt.Get(), v.scene, v.w, v.h);
        finish();
    }
    b.offscreenMs = (nowMs() - t) / count;

    // 2. То же с показом: сюда входит передача кадра видеокарте экрана.
    // Готовности экрана не ждём, иначе замер упрётся в его частоту.
    for (int i = 0; i < warm + count; ++i) {
        if (i == warm) t = nowMs();
        ++m_frame;
        drawScene(v.target.Get(), v.scene, v.w, v.h);
        check("Present", v.chain->Present(0, 0));
        finish();
    }
    b.presentMs = (nowMs() - t) / count;

    // Лишние сигналы готовности, накопленные выше, выбираем.
    while (WaitForSingleObject(v.ready, 50) == WAIT_OBJECT_0) {}
    m_context->Flush();
    check("Present", v.chain->Present(1, 0));

    // 3. Задержка от Present до экрана по отметкам Windows.
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    std::map<UINT, double> sent;
    double sum = 0;
    UINT last = 0;
    for (int i = 0; i < 90; ++i) {
        WaitForSingleObject(v.ready, 100);
        ++m_frame;
        drawScene(v.target.Get(), v.scene, v.w, v.h);
        const double t0 = nowMs();
        check("Present", v.chain->Present(1, 0));
        UINT id = 0;
        v.chain->GetLastPresentCount(&id);
        sent[id] = t0;
        DXGI_FRAME_STATISTICS s{};
        if (v.chain->GetFrameStatistics(&s) == S_OK && s.PresentCount != last && sent.count(s.PresentCount)) {
            last = s.PresentCount;
            const double d = s.SyncQPCTime.QuadPart * 1000.0 / f.QuadPart - sent[last];
            if (d > 0 && d < 500) { sum += d; ++b.latencyCount; }
        }
    }
    if (b.latencyCount) b.latencyMs = sum / b.latencyCount;
    return b;
}

std::vector<FrameInfo> Engine::frames(HWND hwnd, double from, double to) const {
    std::lock_guard g(m_lock);
    std::vector<FrameInfo> r;
    if (auto it = m_log.find(hwnd); it != m_log.end())
        for (const auto &f : it->second) if (f.time >= from && f.time <= to) r.push_back(f);
    return r;
}

SIZE Engine::bufferSize(HWND hwnd) const {
    std::lock_guard g(m_lock);
    const auto it = m_sizes.find(hwnd);
    return it == m_sizes.end() ? SIZE{} : it->second;
}

std::string Engine::error() const { std::lock_guard g(m_lock); return m_error; }
