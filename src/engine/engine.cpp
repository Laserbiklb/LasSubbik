#include "engine.h"
#include "failure.h"
#include "layout.h"
#include <algorithm>
#include <dwmapi.h>
#include <cmath>
#include <cstring>
#include <utility>

namespace engine {
namespace {
constexpr UINT kChainFlags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;

D2D1_COLOR_F color(UINT rgb, float a = 1) { return D2D1::ColorF(rgb, a); }
}  // namespace

double nowMs() {
    static const double freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return double(f.QuadPart); }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart * 1000.0 / freq;
}

Engine::Engine(Adapter adapter) : m_adapter(adapter) {
    m_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    // Устройство создаётся в своём потоке: окно появляется, не дожидаясь видеокарты
    m_thread = std::thread([this] { run(); });
}

Engine::~Engine() {
    m_stop = true;
    SetEvent(m_wake);
    m_thread.join();
    CloseHandle(m_wake);
}

void Engine::createDevice() {
    check("CreateDXGIFactory2", CreateDXGIFactory2(0, IID_PPV_ARGS(m_factory.ReleaseAndGetAddressOf())));
    Com<IDXGIAdapter1> pick;
    if (m_adapter != Adapter::Warp) {
        const UINT vendor = m_adapter == Adapter::Nvidia ? 0x10DE : m_adapter == Adapter::Intel ? 0x8086 : 0;
        Com<IDXGIAdapter1> a;
        for (UINT i = 0; m_factory->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                                                               IID_PPV_ARGS(a.ReleaseAndGetAddressOf())) == S_OK; ++i) {
            DXGI_ADAPTER_DESC1 d{};
            a->GetDesc1(&d);
            if (!(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) && (!vendor || d.VendorId == vendor)) { pick = a; break; }
        }
        if (!pick && m_adapter != Adapter::Auto) throw Failure("Нужной видеокарты нет", E_FAIL);
    }
    // Видеокарты нет совсем — программная видеокарта Windows, как в плане.
    const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    Com<ID3D11DeviceContext> context;
    check("D3D11CreateDevice",
          D3D11CreateDevice(pick.Get(), pick ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_WARP, nullptr,
                            D3D11_CREATE_DEVICE_BGRA_SUPPORT, &level, 1, D3D11_SDK_VERSION, &m_device, nullptr, &context));
    check("ID3D11DeviceContext1", context.As(&m_context));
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
    // Direct2D на том же устройстве: надписи и фигуры таймлайна
    if (!m_d2dFactory)
        check("D2D1CreateFactory", D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED, IID_PPV_ARGS(&m_d2dFactory)));
    check("ID2D1Device", m_d2dFactory->CreateDevice(dxgi.Get(), &m_d2dDevice));
    check("ID2D1DeviceContext", m_d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &m_d2d));
    m_d2d->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    check("CreateSolidColorBrush", m_d2d->CreateSolidColorBrush(color(0xffffff), &m_brush));
    std::lock_guard g(m_lock);
    m_name = d.Description;
    m_error.clear();
}

void Engine::closeView(View &v) {
    v.bitmap.Reset();
    v.target.Reset();
    v.chain.Reset();
    if (v.ready) CloseHandle(v.ready);
    v.ready = nullptr;
    v.w = v.h = 0;
    v.held = 0;
    v.dirty = true;
}

void Engine::dropDevice() {
    if (m_d2d) m_d2d->SetTarget(nullptr);
    for (auto &[hwnd, v] : m_views) {
        if (const auto *s = std::get_if<PreviewScene>(&v.scene); s && s->painter) s->painter->lost();
        closeView(v);
    }
    m_art.reset();
    m_brush.Reset();
    m_d2d.Reset();
    m_d2dDevice.Reset();
    if (m_context) {
        m_context->ClearState();
        m_context->Flush();
    }
    m_context.Reset();
    m_device.Reset();
}

void Engine::createFont() {
    if (!m_write)
        check("DWriteCreateFactory", DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory5), &m_write));
    if (m_art) m_art->forgetText();
    if (m_fontLoader) m_write->UnregisterFontFileLoader(m_fontLoader.Get());
    m_fontLoader.Reset();
    check("CreateInMemoryFontFileLoader", m_write->CreateInMemoryFontFileLoader(&m_fontLoader));
    check("RegisterFontFileLoader", m_write->RegisterFontFileLoader(m_fontLoader.Get()));
    Com<IDWriteFontSetBuilder1> builder;
    check("CreateFontSetBuilder", m_write->CreateFontSetBuilder(&builder));
    for (const auto &f : m_ttf) {
        Com<IDWriteFontFile> file;
        check("CreateInMemoryFontFileReference", m_fontLoader->CreateInMemoryFontFileReference(m_write.Get(), f.data(), UINT32(f.size()), nullptr, &file));
        check("AddFontFile", builder->AddFontFile(file.Get()));
    }
    Com<IDWriteFontSet> set;
    check("CreateFontSet", builder->CreateFontSet(&set));
    check("CreateFontCollection", m_write->CreateFontCollectionFromFontSet(set.Get(), &m_fonts));
}

void Engine::post(std::function<void()> job) {
    { std::lock_guard g(m_lock); m_jobs.push_back(std::move(job)); }
    SetEvent(m_wake);
}

void Engine::setFont(std::vector<std::vector<std::byte>> ttf) {
    post([this, data = std::move(ttf)]() mutable {
        m_ttf = std::move(data);
        createFont();
        for (auto &[hwnd, v] : m_views) v.dirty = true;
    });
}

void Engine::attach(HWND hwnd, UINT w, UINT h) {
    post([=, this] { View &v = m_views[hwnd]; v.wantW = w; v.wantH = h; v.dirty = true; });
}

void Engine::setScene(HWND hwnd, Scene scene) {
    post([this, hwnd, scene = std::move(scene)]() mutable { if (auto it = m_views.find(hwnd); it != m_views.end()) { it->second.scene = std::move(scene); it->second.dirty = true; } });
}

void Engine::resize(HWND hwnd, UINT w, UINT h) {
    post([=, this] {
        if (auto it = m_views.find(hwnd); it != m_views.end()) { it->second.wantW = w; it->second.wantH = h; it->second.dirty = true; }
    });
}

void Engine::setRunning(HWND hwnd, bool on) {
    post([=, this] { if (auto it = m_views.find(hwnd); it != m_views.end()) { it->second.running = on; it->second.dirty = true; } });
}

void Engine::refresh(HWND hwnd) { post([=, this] { if (auto it = m_views.find(hwnd); it != m_views.end()) it->second.dirty = true; }); }

void Engine::capture(HWND hwnd, std::function<void(int, int, std::vector<UINT>)> to) {
    post([=, this] { if (auto it = m_views.find(hwnd); it != m_views.end()) { it->second.capture = to; it->second.dirty = true; } });
}

void Engine::setAhead(int frames) { post([=, this] { m_ahead = std::clamp(frames, 1, 8); }); }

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

void Engine::release(HWND hwnd) {
    auto it = m_views.find(hwnd);
    if (it != m_views.end()) {
        if (m_d2d) m_d2d->SetTarget(nullptr);
        closeView(it->second);
        m_views.erase(it);
        if (m_context) {
            m_context->ClearState();
            m_context->Flush();  // без этого Direct3D 11 держит цепочку кадров и дальше
        }
    }
    std::lock_guard g(m_lock);  // Windows может отдать тот же номер новому окну
    m_log.erase(hwnd);
    m_sizes.erase(hwnd);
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
        v.ahead = m_ahead;
        d.BufferCount = UINT(std::max(3, v.ahead + 1));
        d.Scaling = DXGI_SCALING_NONE;  // при смене размера кадр не растягивается
        d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        d.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        d.Flags = kChainFlags;
        Com<IDXGISwapChain1> c;
        check("CreateSwapChainForHwnd", m_factory->CreateSwapChainForHwnd(m_device.Get(), hwnd, &d, nullptr, nullptr, &c));
        check("IDXGISwapChain2", c.As(&v.chain));
        const float back = v.scene.index() == 0 ? 0x15 / 255.f : 0x1b / 255.f;
        const DXGI_RGBA rgba{back, back, back, 1};
        v.chain->SetBackgroundColor(&rgba);
        // Уменьшить очередь на ходу Windows не даёт, поэтому на паузе лишние места придерживает run()
        v.chain->SetMaximumFrameLatency(UINT(v.ahead));
        v.ready = v.chain->GetFrameLatencyWaitableObject();
        m_factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
    } else {
        m_d2d->SetTarget(nullptr);
        v.bitmap.Reset();
        v.target.Reset();
        m_context->ClearState();
        check("ResizeBuffers", v.chain->ResizeBuffers(0, v.wantW, v.wantH, DXGI_FORMAT_UNKNOWN, kChainFlags));
    }
    v.w = v.wantW;
    v.h = v.wantH;
    Com<ID3D11Texture2D> tex;
    check("GetBuffer", v.chain->GetBuffer(0, IID_PPV_ARGS(&tex)));
    check("CreateRenderTargetView", m_device->CreateRenderTargetView(tex.Get(), nullptr, &v.target));
    Com<IDXGISurface> surface;
    check("IDXGISurface", tex.As(&surface));
    const auto bp = D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
                                            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
    check("CreateBitmapFromDxgiSurface", m_d2d->CreateBitmapFromDxgiSurface(surface.Get(), &bp, &v.bitmap));
    std::lock_guard g(m_lock);
    m_sizes[hwnd] = {LONG(v.w), LONG(v.h)};
}

namespace {
template <class T> using Com = Microsoft::WRL::ComPtr<T>;
template <class F> Com<ID2D1PathGeometry> pathOf(ID2D1Factory1 *f, const std::vector<core::Spot> &dots, bool closed, bool filled, const F &there) {
    Com<ID2D1PathGeometry> g;
    Com<ID2D1GeometrySink> to;
    check("контур", f->CreatePathGeometry(&g));
    check("контур", g->Open(&to));
    to->BeginFigure(there(dots[0]), filled ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW);
    for (std::size_t i = 1; i < dots.size(); ++i) to->AddLine(there(dots[i]));
    if (dots.size() == 1) { const D2D1_POINT_2F q = there(dots[0]); to->AddLine(D2D1::Point2F(q.x + .01f, q.y)); }
    to->EndFigure(closed ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
    check("контур", to->Close());
    return g;
}
}  // namespace

// Лист StCleanDraw: пунктир 7/5, к мыши — точки 2/4, белые кружки
void Engine::draft(const PreviewScene::Grips &g, const std::function<D2D1_POINT_2F(const core::Spot &)> &there, float k) {
    if (!m_dash) {
        const auto style = [&](float on, float off, Com<ID2D1StrokeStyle1> &to) {
            const float dash[]{on, off};
            check("пунктир", m_d2dFactory->CreateStrokeStyle(D2D1::StrokeStyleProperties1(D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_LINE_JOIN_ROUND, 10, D2D1_DASH_STYLE_CUSTOM), dash, 2, &to));
        };
        style(3.5f, 2.5f, m_dash);
        style(1.35f, 2.7f, m_dots);
        check("линия", m_d2dFactory->CreateStrokeStyle(D2D1::StrokeStyleProperties1(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND), nullptr, 0, &m_wide));
    }
    const auto line = pathOf(m_d2dFactory.Get(), g.draft.line, g.draft.closed, g.draft.line.size() > 2, there);
    if (g.draft.line.size() > 2) { m_brush->SetColor(D2D1::ColorF(0xffb347, .16f)); m_d2d->FillGeometry(line.Get(), m_brush.Get()); }
    m_brush->SetColor(color(0xffb347));
    if (g.draft.line.size() > 1) m_d2d->DrawGeometry(line.Get(), m_brush.Get(), 2 * k, m_dash.Get());
    if (g.draft.next) m_d2d->DrawLine(there(g.draft.line.back()), there(*g.draft.next), m_brush.Get(), 1.5f * k, m_dots.Get());
    for (const core::Spot &s : g.draft.dots) {
        const D2D1_ELLIPSE e = D2D1::Ellipse(there(s), 4.5f * k, 4.5f * k);
        m_brush->SetColor(D2D1::ColorF(1, 1, 1));
        m_d2d->FillEllipse(e, m_brush.Get());
        m_brush->SetColor(color(0xffb347));
        m_d2d->DrawEllipse(e, m_brush.Get(), 2 * k);
    }
}

void Engine::brush(const PreviewScene::Grips &g, const std::function<D2D1_POINT_2F(const core::Spot &)> &there, float scale, float k) {
    const auto &b = *g.brush;
    const float r = std::max(.5f, float(b.radius) * scale);
    if (!b.trail.empty()) {
        if (!m_wide) check("линия", m_d2dFactory->CreateStrokeStyle(D2D1::StrokeStyleProperties1(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND), nullptr, 0, &m_wide));
        m_brush->SetColor(b.cut ? D2D1::ColorF(229 / 255.f, 72 / 255.f, 77 / 255.f, 110 / 255.f) : D2D1::ColorF(47 / 255.f, 191 / 255.f, 113 / 255.f, 110 / 255.f));
        m_d2d->DrawGeometry(pathOf(m_d2dFactory.Get(), b.trail, false, false, there).Get(), m_brush.Get(), 2 * r, m_wide.Get());
    }
    if (!b.shown) return;
    const D2D1_POINT_2F q = there(b.at);
    const D2D1_ELLIPSE e = D2D1::Ellipse(q, r, r);
    for (const auto &[w, c] : {std::pair(2.2f, D2D1::ColorF(0, 0, 0)), std::pair(1.1f, D2D1::ColorF(1, 1, 1))}) {
        m_brush->SetColor(c);
        m_d2d->DrawEllipse(e, m_brush.Get(), w * k);
        if (b.cut) m_d2d->DrawLine(D2D1::Point2F(q.x - std::min(4 * k, r * .6f), q.y), D2D1::Point2F(q.x + std::min(4 * k, r * .6f), q.y), m_brush.Get(), w * k);
    }
}

void Engine::draw(View &v, const PreviewScene &s) {
    const float back[4] = {(s.back >> 16 & 255) / 255.f, (s.back >> 8 & 255) / 255.f, (s.back & 255) / 255.f, 1};
    const float black[4] = {0, 0, 0, 1};
    m_context->ClearRenderTargetView(v.target.Get(), back);
    const core::Rect f = core::zoomedFrame(int(v.w), int(v.h), s.frameW, s.frameH, s.zoom);
    const D3D11_RECT r{f.x, f.y, f.x + f.w, f.y + f.h};
    const D3D11_RECT seen{std::max(r.left, 0L), std::max(r.top, 0L), std::min(r.right, LONG(v.w)), std::min(r.bottom, LONG(v.h))};
    if (seen.left < seen.right && seen.top < seen.bottom) m_context->ClearView(v.target.Get(), black, &seen, 1);
    if (s.painter) {
        s.painter->paint(m_device.Get(), m_context.Get(), v.target.Get(), r, v.at);
        m_context->ClearState();
    }
    if (s.corner > 0 && s.zoom.k >= 1 && seen.right - seen.left > 40 && seen.bottom - seen.top > 40) {      // углы — цветом поля
        const D2D1_RECT_F box = D2D1::RectF(float(seen.left), float(seen.top), float(seen.right), float(seen.bottom));
        const float round = float(s.corner * s.scale);
        Com<ID2D1RectangleGeometry> square;
        Com<ID2D1RoundedRectangleGeometry> soft;
        Com<ID2D1GeometryGroup> corners;
        check("RectangleGeometry", m_d2dFactory->CreateRectangleGeometry(box, &square));
        check("RoundedRectangleGeometry", m_d2dFactory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(box, round, round), &soft));
        ID2D1Geometry *both[] = {square.Get(), soft.Get()};
        check("GeometryGroup", m_d2dFactory->CreateGeometryGroup(D2D1_FILL_MODE_ALTERNATE, both, 2, &corners));
        m_d2d->SetTarget(v.bitmap.Get());
        m_d2d->BeginDraw();
        m_brush->SetColor(D2D1::ColorF(back[0], back[1], back[2]));
        m_d2d->FillGeometry(corners.Get(), m_brush.Get());
        check("EndDraw", m_d2d->EndDraw());
        m_d2d->SetTarget(nullptr);
    }
    if (s.zoom.k < 1) {                            // где кончается кадр: за чертой — то, чего в готовом видео нет
        m_d2d->SetTarget(v.bitmap.Get());
        m_d2d->BeginDraw();
        m_brush->SetColor(D2D1::ColorF(1, 1, 1, .45f));
        m_d2d->DrawRectangle(D2D1::RectF(float(f.x) - .5f, float(f.y) - .5f, float(f.x + f.w) + .5f, float(f.y + f.h) + .5f), m_brush.Get(), 1);
        check("EndDraw", m_d2d->EndDraw());
        m_d2d->SetTarget(nullptr);
    }
    if (s.grips) {
        const PreviewScene::Grips &g = *s.grips;
        const float k = float(s.scale);
        const core::FrameBox b = core::boxInView(g.box, g.frame, f, int(v.w), int(v.h), PreviewScene::kGripInset * s.scale);
        const auto at = [&](int i) { return D2D1::Point2F(float(b.x[i]), float(b.y[i])); };
        const double sides = g.free ? core::kFree : PreviewScene::kGripInset * s.scale;
        const core::FrameBox whole = core::boxInView(g.box, g.frame, f, int(v.w), int(v.h), sides);
        const auto side = [&](int i) { return D2D1::Point2F(float(whole.x[i]), float(whole.y[i])); };
        double tx, ty;
        core::turnGrip(b, v.w, v.h, PreviewScene::kTurnFar * s.scale, tx, ty);
        m_d2d->SetTarget(v.bitmap.Get());
        m_d2d->BeginDraw();
        m_brush->SetColor(color(0xffd15c));
        if (g.lineX) { const float x = float(f.x + *g.lineX * f.w / g.frame.width); m_d2d->DrawLine(D2D1::Point2F(x, float(f.y)), D2D1::Point2F(x, float(f.y + f.h)), m_brush.Get(), 1.5f * k); }
        if (g.lineY) { const float y = float(f.y + *g.lineY * f.h / g.frame.height); m_d2d->DrawLine(D2D1::Point2F(float(f.x), y), D2D1::Point2F(float(f.x + f.w), y), m_brush.Get(), 1.5f * k); }
        m_brush->SetColor(color(0x4d94ff));
        for (const core::FrameBox &z : g.more) {
            const core::FrameBox q = core::boxInView(z, g.frame, f, int(v.w), int(v.h), sides);
            for (int i = 0; i < 4; ++i) m_d2d->DrawLine(D2D1::Point2F(float(q.x[i]), float(q.y[i])), D2D1::Point2F(float(q.x[(i + 1) % 4]), float(q.y[(i + 1) % 4])), m_brush.Get(), 1.5f * k);
        }
        const auto there = [&](const core::Spot &q) { return D2D1::Point2F(float(f.x + std::clamp(q.x, -1e5, 1e5) * f.w / g.frame.width), float(f.y + std::clamp(q.y, -1e5, 1e5) * f.h / g.frame.height)); };
        for (const auto &l : g.lines) for (std::size_t i = 1; i < l.size(); ++i) m_d2d->DrawLine(there(l[i - 1]), there(l[i]), m_brush.Get(), 1.3f * k);
        if (!g.pins.empty()) {
            m_brush->SetColor(D2D1::ColorF(1, 1, 1));
            for (std::size_t i = 0; i < g.pins.size(); ++i) { const float wide = (g.knots.size() != g.pins.size() ? 3.5f : g.knots[i] ? 4.5f : 2.5f) * k; m_d2d->FillEllipse(D2D1::Ellipse(there(g.pins[i]), wide, wide), m_brush.Get()); }      // узлы крупнее ручек
            m_brush->SetColor(color(0x4d94ff));
        }
        for (const auto &h : g.hints) {
            const D2D1_ELLIPSE e = D2D1::Ellipse(there(h.at), 5 * k, 5 * k);
            m_brush->SetColor(color(h.yes ? 0x2fbf71 : 0xe5484d));
            m_d2d->FillEllipse(e, m_brush.Get());
            m_brush->SetColor(D2D1::ColorF(1, 1, 1));
            m_d2d->DrawEllipse(e, m_brush.Get(), 1.5f * k);
        }
        m_brush->SetColor(color(0x4d94ff));
        for (const core::FrameBox &z : g.squares) {
            const auto dot = [&](int i) { return there({z.x[i], z.y[i]}); };
            for (int i = 0; i < 4; ++i) m_d2d->DrawLine(dot(i), dot((i + 1) % 4), m_brush.Get(), 1.5f * k);
            for (int i = 0; i < 4; ++i) {
                const D2D1_RECT_F spot = D2D1::RectF(dot(i).x - 4 * k, dot(i).y - 4 * k, dot(i).x + 4 * k, dot(i).y + 4 * k);
                m_brush->SetColor(D2D1::ColorF(1, 1, 1));
                m_d2d->FillRectangle(spot, m_brush.Get());
                m_brush->SetColor(color(0x4d94ff));
                m_d2d->DrawRectangle(spot, m_brush.Get(), 1.5f * k);
            }
        }
        if (g.ring) {
            const auto &[x, y, far_] = *g.ring;
            const D2D1_ELLIPSE e = D2D1::Ellipse(there({x, y}), float(far_ * f.w / g.frame.width), float(far_ * f.h / g.frame.height));
            m_brush->SetColor(D2D1::ColorF(1, 1, 1, 60 / 255.f));
            m_d2d->FillEllipse(e, m_brush.Get());
            m_brush->SetColor(D2D1::ColorF(0, 0, 0, 200 / 255.f));
            m_d2d->DrawEllipse(e, m_brush.Get(), 1);
            m_brush->SetColor(color(0x4d94ff));
        }
        if (g.field) {                             // лист WinBurn: у целого кадра обводка внутрь, у обведённого — наружу
            const auto a = there({g.field->at[0], g.field->at[1]}), z = there({g.field->at[2], g.field->at[3]});
            const float by = g.field->dots ? -k : k;
            m_brush->SetColor(color(0x4d94ff, .07f));
            m_d2d->FillRectangle(D2D1::RectF(a.x, a.y, z.x, z.y), m_brush.Get());
            m_brush->SetColor(color(0x4d94ff));
            m_d2d->DrawRectangle(D2D1::RectF(a.x + by, a.y + by, z.x - by, z.y - by), m_brush.Get(), 2 * k);
            m_brush->SetColor(D2D1::ColorF(1, 1, 1));
            if (g.field->dots) for (const float x : {a.x, z.x}) for (const float y : {a.y, z.y}) m_d2d->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), 4.5f * k, 4.5f * k), m_brush.Get());
        }
        if (!g.draft.line.empty()) draft(g, there, k);
        if (g.brush) brush(g, there, float(f.w) / float(g.frame.width), k);
        m_brush->SetColor(color(0x4d94ff));
        if (g.handles && !(g.corners && !g.lines.empty())) for (int i = 0; i < 4; ++i) m_d2d->DrawLine(side(i), side((i + 1) % 4), m_brush.Get(), 1.5f * k);
        if (g.handles && g.corners) for (int i = 0; i < 4; ++i) {
            const D2D1_RECT_F spot = D2D1::RectF(at(i).x - 5 * k, at(i).y - 5 * k, at(i).x + 5 * k, at(i).y + 5 * k);
            m_brush->SetColor(D2D1::ColorF(1, 1, 1));
            m_d2d->FillRectangle(spot, m_brush.Get());
            m_brush->SetColor(color(0x4d94ff));
            m_d2d->DrawRectangle(spot, m_brush.Get(), 1.5f * k);
        }
        if (g.handles && !g.corners) {
            const D2D1_POINT_2F turn = D2D1::Point2F(float(tx), float(ty));
            m_d2d->DrawLine(D2D1::Point2F(float((b.x[0] + b.x[1]) / 2), float((b.y[0] + b.y[1]) / 2)), turn, m_brush.Get(), 1.5f * k);
            m_brush->SetColor(D2D1::ColorF(1, 1, 1));
            for (int i = 0; i < 4; ++i) m_d2d->FillEllipse(D2D1::Ellipse(at(i), 4.5f * k, 4.5f * k), m_brush.Get());
            m_d2d->FillEllipse(D2D1::Ellipse(turn, 4.5f * k, 4.5f * k), m_brush.Get());
        }
        check("EndDraw", m_d2d->EndDraw());
        m_d2d->SetTarget(nullptr);
    }
    if (s.zoom.k <= 1) return;
    // Карта кадра: видно, какая часть на экране, остальное притемнено
    const core::Rect m = core::zoomMap(int(v.w), int(v.h), s.frameW, s.frameH, s.scale);
    const D3D11_RECT map{m.x, m.y, m.x + m.w, m.y + m.h};
    m_context->ClearView(v.target.Get(), black, &map, 1);
    if (s.painter) { s.painter->again(v.target.Get(), map); m_context->ClearState(); }
    const float k = float(s.scale);
    const auto at = [](double a, int from, int size) { return float(from + std::clamp(a, 0., 1.) * size); };
    const D2D1_RECT_F all = D2D1::RectF(float(m.x), float(m.y), float(m.x + m.w), float(m.y + m.h));
    const D2D1_RECT_F in = D2D1::RectF(at(double(-f.x) / f.w, m.x, m.w), at(double(-f.y) / f.h, m.y, m.h), at(double(int(v.w) - f.x) / f.w, m.x, m.w), at(double(int(v.h) - f.y) / f.h, m.y, m.h));
    m_d2d->SetTarget(v.bitmap.Get());
    m_d2d->BeginDraw();
    m_brush->SetColor(D2D1::ColorF(0, .47f));
    m_d2d->FillRectangle(D2D1::RectF(all.left, all.top, all.right, in.top), m_brush.Get());
    m_d2d->FillRectangle(D2D1::RectF(all.left, in.bottom, all.right, all.bottom), m_brush.Get());
    m_d2d->FillRectangle(D2D1::RectF(all.left, in.top, in.left, in.bottom), m_brush.Get());
    m_d2d->FillRectangle(D2D1::RectF(in.right, in.top, all.right, in.bottom), m_brush.Get());
    const auto line = [&](D2D1_RECT_F q, float width, D2D1_COLOR_F c) {
        q.left += width / 2; q.top += width / 2; q.right -= width / 2; q.bottom -= width / 2;
        m_brush->SetColor(c);
        m_d2d->DrawRectangle(q, m_brush.Get(), width);
    };
    line(all, k, D2D1::ColorF(0, .55f));
    line(in, 1.5f * k, color(0x4d94ff));
    check("EndDraw", m_d2d->EndDraw());
    m_d2d->SetTarget(nullptr);
}

void Engine::draw(View &v, const TimelineScene &s) {
    const TimelineArt::Tools t{m_device.Get(), m_context.Get(), m_d2dFactory.Get(), m_d2d.Get(), m_brush.Get(), m_write.Get(), m_fonts.Get()};
    if (!m_art) m_art = std::make_unique<TimelineArt>(t);
    m_art->draw(t, v.target.Get(), v.bitmap.Get(), int(v.w), int(v.h), s, v.at);
}

// Кадр встанет в очередь за уже отданными: Windows говорит, какой из них и когда был показан последним
double Engine::showTime(View &v) {
    static const double tick = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return 1000. / double(f.QuadPart); }();
    const double now = nowMs();
    DXGI_FRAME_STATISTICS st{};
    UINT last = 0;
    DWM_TIMING_INFO t{sizeof t};
    if (!v.running || FAILED(v.chain->GetFrameStatistics(&st)) || !st.SyncQPCTime.QuadPart || FAILED(v.chain->GetLastPresentCount(&last)) ||
        FAILED(DwmGetCompositionTimingInfo(nullptr, &t)) || !t.qpcRefreshPeriod) return now;
    const double period = double(t.qpcRefreshPeriod) * tick, shown = double(st.SyncQPCTime.QuadPart) * tick;
    double at = shown + double(int(last + 1 - st.PresentCount)) * period;
    while (at < now) at += period;             // очередь опустела: ближайшее обновление экрана
    return at > now + 200 ? now : at;
}

void Engine::renderView(HWND hwnd, View &v) {
    v.dirty = v.running;
    v.at = showTime(v);
    std::visit([&](const auto &s) { draw(v, s); }, v.scene);
    if (v.capture) {
        const auto to = std::exchange(v.capture, {});
        Com<ID3D11Texture2D> from, copy;
        check("GetBuffer", v.chain->GetBuffer(0, IID_PPV_ARGS(&from)));
        const CD3D11_TEXTURE2D_DESC d(DXGI_FORMAT_B8G8R8A8_UNORM, v.w, v.h, 1, 1, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ);
        check("снимок", m_device->CreateTexture2D(&d, nullptr, &copy));
        m_context->CopyResource(copy.Get(), from.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        check("снимок", m_context->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &m));
        std::vector<UINT> dots(std::size_t(v.w) * v.h);
        for (UINT y = 0; y < v.h; ++y) {
            std::memcpy(&dots[std::size_t(y) * v.w], static_cast<const char *>(m.pData) + std::size_t(y) * m.RowPitch, std::size_t(v.w) * 4);
            for (UINT x = 0; x < v.w; ++x) dots[std::size_t(y) * v.w + x] |= 0xff000000;
        }
        m_context->Unmap(copy.Get(), 0);
        to(int(v.w), int(v.h), std::move(dots));
    }
    const double t0 = nowMs();
    const HRESULT hr = v.chain->Present(1, 0);
    const double t1 = nowMs();
    check("Present", hr);
    DXGI_FRAME_STATISTICS st{};
    if (!v.running || FAILED(v.chain->GetFrameStatistics(&st))) st = {};
    std::lock_guard g(m_lock);
    auto &log = m_log[hwnd];
    if (log.size() >= 4000) log.erase(log.begin(), log.begin() + 2000);
    log.push_back({t1, t1 - t0, st.PresentCount, st.PresentRefreshCount});
}

void Engine::run() {
    auto takeJobs = [this] {
        std::vector<std::function<void()>> jobs;
        { std::lock_guard g(m_lock); jobs.swap(m_jobs); }
        return jobs;
    };
    double failedAt = -1e9;
    int row = 0;  // неудач подряд
    while (!m_stop) {
        try {
            if (!m_device) createDevice();
            for (auto &j : takeJobs()) j();
            if (m_lose.exchange(false)) throw Failure("Видеокарта сброшена для проверки", DXGI_ERROR_DEVICE_REMOVED);

            std::vector<HANDLE> wait{m_wake};
            std::vector<HWND> who{nullptr};
            bool drawn = false;
            for (auto &[hwnd, v] : m_views) {
                if (!v.dirty || !v.wantW || !v.wantH) continue;
                applySize(hwnd, v);
                while (!v.running && v.held < v.ahead - 1 && WaitForSingleObject(v.ready, 0) == WAIT_OBJECT_0) ++v.held;
                if (v.running && v.held) {  // придержанное место: экрана ждать не нужно
                    --v.held;
                    renderView(hwnd, v);
                    drawn = true;
                    continue;
                }
                wait.push_back(v.ready);
                who.push_back(hwnd);
            }
            // Рисовать нечего — спим до следующего задания
            const DWORD r = WaitForMultipleObjects(DWORD(wait.size()), wait.data(), FALSE, drawn ? 0 : wait.size() > 1 ? 1000 : INFINITE);
            if (r == WAIT_FAILED) check("WaitForMultipleObjects", HRESULT_FROM_WIN32(GetLastError()));
            if (r == WAIT_TIMEOUT || r == WAIT_OBJECT_0) continue;
            // Готовым может быть не одно окно: рисуем все, чтобы ни одно не ждало очереди.
            const size_t first = r - WAIT_OBJECT_0;
            for (size_t i = first; i < wait.size(); ++i)
                if (i == first || WaitForSingleObject(wait[i], 0) == WAIT_OBJECT_0) {
                    View &v = m_views[who[i]];
                    if (!v.running && v.held < v.ahead - 1) ++v.held;  // очередь после воспроизведения ещё не разошлась
                    else renderView(who[i], v);
                }
        } catch (const Failure &e) {
            // Видеокарта сбросилась или обновился драйвер — создаём всё заново и рисуем дальше.
            const double now = nowMs();
            row = now - failedAt < 5000 ? row + 1 : 1;
            failedAt = now;
            dropDevice();
            if (e.lost()) ++m_restarts;
            if (row >= 3 || !e.lost()) { std::lock_guard g(m_lock); m_error = e.what(); }
            // Не получилось — пробуем реже, но задания (в том числе закрытие окон) выполняем всегда
            if (row > 1 || !e.lost()) {
                WaitForSingleObject(m_wake, row > 5 ? 2000 : 200);
                for (auto &j : takeJobs()) try { j(); } catch (const Failure &) {}
            }
        }
    }
    for (auto &j : takeJobs()) try { j(); } catch (const Failure &) {}
    dropDevice();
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

std::wstring Engine::adapterName() const { std::lock_guard g(m_lock); return m_name; }
std::string Engine::error() const { std::lock_guard g(m_lock); return m_error; }

void Engine::loseDeviceForTest() { m_lose = true; SetEvent(m_wake); }

}  // namespace engine
