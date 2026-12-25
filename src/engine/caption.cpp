#include "caption.h"
#include "caption_whole.h"
#include "caption_blurred.h"
#include "caption_hazed.h"
#include "caption_larger.h"
#include "caption_smaller.h"
#include "caption_cover.h"
#include "caption_covered.h"
#include "caption_near_.h"
#include "caption_nearest.h"
#include "caption_paint.h"
#include "caption_silhouette.h"
#include "caption_stamp.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <utility>

namespace engine {
struct Captions::Look {
    float toX[4], toY[4], inX[4], inY[4], area[4];
    float reach, less, uneven, part;
    float shift[2], softAt[2], softSize[2], softDots[2];
    int mode, kind, dots, reversed;
    float shape[4], round[2], turn[2];
    float power, plus, half, scale;
    float lean[2], unused[2];
    float color[10][4], at[12];
};

// Место в надписи → точка холста
struct Captions::Turn {
    double a = 1, b = 0, c = 0, d = 1, x = 0, y = 0;           // X = a·x + c·y + x; Y = b·x + d·y + y
    letters::Point operator()(double px, double py) const { return {a * px + c * py + x, b * px + d * py + y}; }
    Turn then(const Turn &t) const { return {t.a * a + t.c * b, t.b * a + t.d * b, t.a * c + t.c * d, t.b * c + t.d * d, t.a * x + t.c * y + t.x, t.b * x + t.d * y + t.y}; }
    Turn back() const { const double q = a * d - b * c; Turn r{d / q, -b / q, -c / q, a / q, 0, 0}; r.x = -(r.a * x + r.c * y); r.y = -(r.b * x + r.d * y); return r; }
    std::pair<double, double> stretch() const {                // наименьшее и наибольшее растяжение
        const double s = a * a + b * b + c * c + d * d, q = a * d - b * c, e = std::sqrt(std::max(0., s * s / 4 - q * q));
        return {std::sqrt(std::max(0., s / 2 - e)), std::sqrt(s / 2 + e)};
    }
};
struct Captions::Moved {
    struct One { bool seen = true; bool still = true; Turn turn; std::string tint; };      // turn — в точках кадра
    struct Span { double left, right; };
    std::map<std::size_t, One> all;                // по месту в тексте; пусто — буквы стоят
    letters::Contours cursor;
    int cursorPiece = -1;
    std::vector<std::vector<Span>> spans;          // у каждого куска: где видны его буквы — там подчёркивание и маркер
    const One *of(std::size_t at) const { const auto i = all.find(at); return i == all.end() ? nullptr : &i->second; }
};

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr std::size_t kKeep = 24;                  // готовых надписей в запасе
constexpr int kLoose = 4;                          // из них — тех, что меняются каждый кадр
struct Rgba { double r = 0, g = 0, b = 0, a = 1; };
Rgba colorOf(const std::string &s, double alpha = 1) {
    const auto two = [&](std::size_t i) { return s.size() >= i + 2 ? std::strtol(s.substr(i, 2).c_str(), nullptr, 16) / 255. : 0.; };
    return {two(1), two(3), two(5), s.size() >= 9 ? two(7) : alpha};
}
void put(float (&to)[4], const Rgba &c, double k = 1) { const double a = c.a * k; to[0] = float(c.r * a); to[1] = float(c.g * a); to[2] = float(c.b * a); to[3] = float(a); }

template <class T> void put(float (&x)[4], float (&y)[4], const T &t) { x[0] = float(t.a); x[1] = float(t.c); x[2] = float(t.x); x[3] = 0; y[0] = float(t.b); y[1] = float(t.d); y[2] = float(t.y); y[3] = 0; }
letters::Bounds grown(letters::Bounds b, double x, double y) { return {b.left - x, b.top - y, b.right + x, b.bottom + y}; }
letters::Bounds both(const letters::Bounds &a, const letters::Bounds &b) { return a.empty() ? b : b.empty() ? a : letters::Bounds{std::min(a.left, b.left), std::min(a.top, b.top), std::max(a.right, b.right), std::max(a.bottom, b.bottom)}; }
template <class T> letters::Bounds moved(const letters::Bounds &b, const T &t) {
    letters::Bounds r{1e300, 1e300, -1e300, -1e300};
    for (int i = 0; i < 4; ++i) { const auto p = t(i & 1 ? b.right : b.left, i & 2 ? b.bottom : b.top); r = {std::min(r.left, p.x), std::min(r.top, p.y), std::max(r.right, p.x), std::max(r.bottom, p.y)}; }
    return r;
}
double even(double v) { return std::nearbyint(v); }            // к ближайшему, половины — к чётному
}  // namespace

Captions::Captions(ID3D11Device *device, ID3D11DeviceContext *context, std::shared_ptr<letters::Fonts> fonts) : m_device(device), m_context(context), m_fonts(std::move(fonts)) {
    static_assert(sizeof(Look) % 16 == 0);
    ok(device->CreateVertexShader(g_cover, sizeof g_cover, nullptr, &m_coverV));
    ok(device->CreateVertexShader(g_near_, sizeof g_near_, nullptr, &m_nearV));
    ok(device->CreateVertexShader(g_whole, sizeof g_whole, nullptr, &m_allV));
    ok(device->CreatePixelShader(g_covered, sizeof g_covered, nullptr, &m_covered));
    ok(device->CreatePixelShader(g_nearest, sizeof g_nearest, nullptr, &m_nearest));
    ok(device->CreatePixelShader(g_paint, sizeof g_paint, nullptr, &m_paint));
    ok(device->CreatePixelShader(g_silhouette, sizeof g_silhouette, nullptr, &m_silhouette));
    ok(device->CreatePixelShader(g_blurred, sizeof g_blurred, nullptr, &m_blurred));
    ok(device->CreatePixelShader(g_stamp, sizeof g_stamp, nullptr, &m_stamp));
    ok(device->CreatePixelShader(g_smaller, sizeof g_smaller, nullptr, &m_smaller));
    ok(device->CreatePixelShader(g_hazed, sizeof g_hazed, nullptr, &m_hazed));
    ok(device->CreatePixelShader(g_larger, sizeof g_larger, nullptr, &m_larger));
    const auto blend = [&](D3D11_BLEND to, D3D11_BLEND_OP op, Com<ID3D11BlendState> &s, D3D11_BLEND from = D3D11_BLEND_ONE) {
        D3D11_BLEND_DESC d{};
        d.RenderTarget[0] = {TRUE, from, to, op, from, to, op, D3D11_COLOR_WRITE_ENABLE_ALL};
        ok(device->CreateBlendState(&d, &s));
    };
    blend(D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD, m_sum);
    blend(D3D11_BLEND_ONE, D3D11_BLEND_OP_MIN, m_least);
    blend(D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, m_over);
    blend(D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_OP_ADD, m_keep, D3D11_BLEND_ZERO);     // оставить от нарисованного эту долю
    D3D11_RASTERIZER_DESC r{D3D11_FILL_SOLID, D3D11_CULL_NONE};
    r.DepthClipEnable = TRUE;
    r.ScissorEnable = TRUE;
    ok(device->CreateRasterizerState(&r, &m_raster));
    const D3D11_BUFFER_DESC b{sizeof(Look), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE};
    ok(device->CreateBuffer(&b, nullptr, &m_args));
}

bool Captions::plate(Plate &p, int w, int h, DXGI_FORMAT f) {
    if (p.texture && p.w == w && p.h == h && p.format == f) return true;
    p = {};
    const D3D11_TEXTURE2D_DESC d{UINT(w), UINT(h), 1, 1, f, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET};
    if (!ok(m_device->CreateTexture2D(&d, nullptr, &p.texture)) || !ok(m_device->CreateShaderResourceView(p.texture.Get(), nullptr, &p.view)) || !ok(m_device->CreateRenderTargetView(p.texture.Get(), nullptr, &p.target))) { p = {}; return false; }
    p.w = w; p.h = h; p.format = f;
    return true;
}

// Кривые — отрезками; fine — наибольшее отклонение. k — во сколько раз крупнее
void Captions::segments(const letters::Contours &c, double k, double fine, std::vector<Segment> &to) const {
    if (c.empty()) return;
    const letters::Bounds b = letters::boundsOf(c);
    const float box[4]{float(b.left * k), float(b.top * k), float(b.right * k), float(b.bottom * k)};
    letters::Point first, last;
    const auto line = [&](const letters::Point &p) {
        if (p.x != last.x || p.y != last.y) to.push_back({{float(last.x), float(last.y)}, {float(p.x), float(p.y)}, {box[0], box[1], box[2], box[3]}});
        last = p;
    };
    std::size_t i = 0;
    const auto next = [&] { const letters::Point p = c.points[i++]; return letters::Point{p.x * k, p.y * k}; };
    for (const letters::Contours::Kind kind : c.kinds) {
        if (kind == letters::Contours::Move) { line(first); first = last = next(); continue; }
        if (kind == letters::Contours::Line) { line(next()); continue; }
        const letters::Point a = last, p = next(), q = next(), z = kind == letters::Contours::Cubic ? next() : q;
        // Сколько отрезков нужно, чтобы отклонение было не больше fine
        const double bend = kind == letters::Contours::Quad ? std::hypot(a.x - 2 * p.x + q.x, a.y - 2 * p.y + q.y) / 4
                                                         : std::max(std::hypot(a.x - 2 * p.x + q.x, a.y - 2 * p.y + q.y), std::hypot(p.x - 2 * q.x + z.x, p.y - 2 * q.y + z.y)) * .75;
        const int n = std::clamp(int(std::ceil(std::sqrt(bend / fine))), 1, 64);
        for (int j = 1; j <= n; ++j) {
            const double t = double(j) / n, u = 1 - t;
            if (j == n) line(z);
            else if (kind == letters::Contours::Quad) line({u * u * a.x + 2 * u * t * p.x + t * t * q.x, u * u * a.y + 2 * u * t * p.y + t * t * q.y});
            else line({u * u * u * a.x + 3 * u * u * t * p.x + 3 * u * t * t * q.x + t * t * t * z.x, u * u * u * a.y + 3 * u * u * t * p.y + 3 * u * t * t * q.y + t * t * t * z.y});
        }
    }
    line(first);
}

bool Captions::load(const std::vector<Segment> &s) {
    if (s.empty()) return true;
    if (UINT(s.size()) > m_room) {
        m_room = UINT(s.size()) * 3 / 2 + 256;
        m_pieces.Reset();
        m_piecesView.Reset();
        const D3D11_BUFFER_DESC d{m_room * UINT(sizeof(Segment)), D3D11_USAGE_DYNAMIC, D3D11_BIND_SHADER_RESOURCE, D3D11_CPU_ACCESS_WRITE, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, sizeof(Segment)};
        if (!ok(m_device->CreateBuffer(&d, nullptr, &m_pieces)) || !ok(m_device->CreateShaderResourceView(m_pieces.Get(), nullptr, &m_piecesView))) { m_room = 0; return false; }
    }
    D3D11_MAPPED_SUBRESOURCE m;
    if (!ok(m_context->Map(m_pieces.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return false;
    std::memcpy(m.pData, s.data(), s.size() * sizeof(Segment));
    m_context->Unmap(m_pieces.Get(), 0);
    return true;
}

void Captions::begin(const Plate &to, ID3D11VertexShader *vs, ID3D11PixelShader *ps, ID3D11BlendState *blend, const Look &l, const D3D11_VIEWPORT *view) {
    D3D11_MAPPED_SUBRESOURCE m;
    if (ok(m_context->Map(m_args.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) { std::memcpy(m.pData, &l, sizeof l); m_context->Unmap(m_args.Get(), 0); }
    ID3D11ShaderResourceView *none[4]{};
    m_context->PSSetShaderResources(0, 4, none);
    m_context->OMSetRenderTargets(1, to.target.GetAddressOf(), nullptr);
    m_context->OMSetBlendState(blend, nullptr, ~0u);
    const D3D11_VIEWPORT v{0, 0, float(to.w), float(to.h), 0, 1};
    m_context->RSSetViewports(1, view ? view : &v);
    m_context->RSSetState(m_raster.Get());
    const D3D11_RECT everywhere{0, 0, D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION, D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION};
    m_context->RSSetScissorRects(1, m_part ? &*m_part : &everywhere);
    m_context->IASetInputLayout(nullptr);
    m_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    m_context->VSSetShader(vs, nullptr, 0);
    m_context->PSSetShader(ps, nullptr, 0);
    m_context->VSSetConstantBuffers(0, 1, m_args.GetAddressOf());
    m_context->PSSetConstantBuffers(0, 1, m_args.GetAddressOf());
}

void Captions::contour(const Plate &to, bool distance, const Look &l, UINT first, UINT count, double less) {
    const float clear[4]{distance ? 1e4f : 0.f, 0, 0, 0};
    m_context->ClearRenderTargetView(to.target.Get(), clear);
    if (!count) return;
    // Картинка расстояний бывает мельче: её точка стоит посередине своего квадрата
    const D3D11_VIEWPORT v{0, 0, float(l.area[2] / less), float(l.area[3] / less), 0, 1};
    begin(to, distance ? m_nearV.Get() : m_coverV.Get(), distance ? m_nearest.Get() : m_covered.Get(), distance ? m_least.Get() : m_sum.Get(), l, &v);
    m_context->VSSetShaderResources(0, 1, m_piecesView.GetAddressOf());
    // SV_InstanceID всегда с нуля, поэтому часть списка — отдельным видом
    Com<ID3D11ShaderResourceView> some;
    if (first) { const CD3D11_SHADER_RESOURCE_VIEW_DESC d(D3D11_SRV_DIMENSION_BUFFER, DXGI_FORMAT_UNKNOWN, first, count); if (ok(m_device->CreateShaderResourceView(m_pieces.Get(), &d, &some))) m_context->VSSetShaderResources(0, 1, some.GetAddressOf()); }
    m_context->DrawInstanced(4, count, 0, 0);
    ID3D11ShaderResourceView *none = nullptr;
    m_context->VSSetShaderResources(0, 1, &none);
}

void Captions::fill(const Plate &to, ID3D11PixelShader *ps, ID3D11BlendState *how, const Look &l, std::array<ID3D11ShaderResourceView *, 4> in) {
    begin(to, m_allV.Get(), ps, how, l);
    m_context->PSSetShaderResources(0, 4, in.data());
    m_context->Draw(4, 0);
    ID3D11ShaderResourceView *none[4]{};
    m_context->PSSetShaderResources(0, 4, none);
}

// Сияние и мягкая тень: силуэт с обводкой мельче в shrink раз, три размытия. Готовое — в m_softs[0], место — в l
bool Captions::soft(const std::vector<Segment> &all, const letters::Bounds &ink, double k, double, double width, double shrink, double margin, int radius, double gain, double top, Look &l) {
    const letters::Bounds r = grown({ink.left * k, ink.top * k, ink.right * k, ink.bottom * k}, margin, margin);
    const double wide = r.right - r.left, high = r.bottom - r.top;
    const int w = std::clamp(int(std::ceil(wide / shrink)), 4, 8192), h = std::clamp(int(std::ceil(high / shrink)), 4, 8192);
    if (!plate(m_smallCover, w, h, DXGI_FORMAT_R32_FLOAT) || !plate(m_smallNear, w, h, DXGI_FORMAT_R32_FLOAT) || !plate(m_softs[0], w, h, DXGI_FORMAT_R16_FLOAT) || !plate(m_softs[1], w, h, DXGI_FORMAT_R16_FLOAT)) return false;
    Look s{};
    put(s.toX, s.toY, Turn{w / wide, 0, 0, h / high, -r.left * w / wide, -r.top * h / high});
    s.area[2] = float(w);
    s.area[3] = float(h);
    s.less = 1;
    s.reach = float(width + 2 * shrink);
    contour(m_smallCover, false, s, 0, UINT(all.size()));
    if (width > 0) contour(m_smallNear, true, s, 0, UINT(all.size()));
    s.power = float(width / shrink);
    s.scale = float(1 / shrink);                   // расстояние считалось в точках надписи
    fill(m_softs[0], m_silhouette.Get(), nullptr, s, {m_smallCover.view.Get(), m_smallNear.view.Get(), nullptr, nullptr});
    s.kind = radius;
    for (int i = 0; i < 3; ++i) {
        s.power = float(i == 2 ? gain : 1);
        s.plus = float(i == 2 ? top : 1);
        fill(m_softs[1], m_blurred.Get(), nullptr, s, {nullptr, nullptr, m_softs[0].view.Get(), nullptr});
        std::swap(m_softs[0], m_softs[1]);
    }
    l.softAt[0] = float(r.left);
    l.softAt[1] = float(r.top);
    l.softSize[0] = float(wide);
    l.softSize[1] = float(high);
    l.softDots[0] = float(w);
    l.softDots[1] = float(h);
    return true;
}

// Размыть нарисованную надпись. Большое размытие считается мельче: разницы не видно, а быстрее в разы
bool Captions::haze(const Plate &layer, double sigma) {
    const int less = std::clamp(int(sigma / 3), 1, 8), w = (layer.w + less - 1) / less + 1, h = (layer.h + less - 1) / less + 1;
    for (Plate &p : m_hazes) if (!plate(p, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT)) return false;
    Look q{};
    q.kind = less;
    fill(m_hazes[0], m_smaller.Get(), nullptr, q, {nullptr, nullptr, nullptr, layer.view.Get()});
    q.power = float(sigma / less);
    q.kind = int(std::ceil(q.power * 3));
    q.shift[0] = 1;
    fill(m_hazes[1], m_hazed.Get(), nullptr, q, {nullptr, nullptr, nullptr, m_hazes[0].view.Get()});
    q.shift[0] = 0;
    q.shift[1] = 1;
    fill(m_hazes[0], m_hazed.Get(), nullptr, q, {nullptr, nullptr, nullptr, m_hazes[1].view.Get()});
    q.kind = less;
    fill(layer, m_larger.Get(), nullptr, q, {nullptr, nullptr, nullptr, m_hazes[0].view.Get()});
    return true;
}

bool Captions::emojis(const letters::Laid &l, const Moved &all, const Look &look, const Plate &to, UINT rgb, float alpha, double k) {
    if (!m_d2d) {
        Com<IDXGIDevice> dxgi;
        Com<ID2D1Device> d;
        if (!ok(m_device.As(&dxgi)) || !ok(D2D1CreateDevice(dxgi.Get(), D2D1::CreationProperties(D2D1_THREADING_MODE_SINGLE_THREADED, D2D1_DEBUG_LEVEL_NONE, D2D1_DEVICE_CONTEXT_OPTIONS_NONE), &d)) ||
            !ok(d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &m_d2d)) || !ok(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), &m_write))) { m_d2d.Reset(); return false; }
        m_d2d->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        m_d2d->SetUnitMode(D2D1_UNIT_MODE_PIXELS);
    }
    Com<IDXGISurface> surface;
    Com<ID2D1Bitmap1> bitmap;
    Com<ID2D1SolidColorBrush> brush;
    if (!ok(to.texture.As(&surface)) || !ok(m_d2d->CreateBitmapFromDxgiSurface(surface.Get(), D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED)), &bitmap)) ||
        !ok(m_d2d->CreateSolidColorBrush(D2D1::ColorF(rgb, alpha), &brush))) return false;
    m_context->OMSetRenderTargets(0, nullptr, nullptr);
    m_d2d->SetTarget(bitmap.Get());
    m_d2d->BeginDraw();
    m_d2d->Clear(D2D1::ColorF(0, 0.f));
    const D2D1::Matrix3x2F whole(look.toX[0], look.toY[0], look.toX[1], look.toY[1], look.toX[2] - look.area[0], look.toY[2] - look.area[1]);
    for (const letters::Emoji &e : l.emojis) {
        const Moved::One *one = all.of(e.at);
        if (one && !one->seen) continue;
        const Turn z = one ? one->turn : Turn{};
        m_d2d->SetTransform(D2D1::Matrix3x2F(float(z.a), float(z.b), float(z.c), float(z.d), float(z.x * k), float(z.y * k)) * whole);
        Com<IDWriteTextFormat> f;
        Com<IDWriteTextLayout> t;
        const std::u32string u = core::decode(e.what);
        std::wstring w;
        for (const char32_t c : u) if (c < 0x10000) w += wchar_t(c); else { w += wchar_t(0xD7C0 + (c >> 10)); w += wchar_t(0xDC00 + (c & 0x3FF)); }
        if (!ok(m_write->CreateTextFormat(L"Segoe UI Emoji", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, float(e.px * k), L"ru-ru", &f)) ||
            !ok(m_write->CreateTextLayout(w.c_str(), UINT32(w.size()), f.Get(), 1e5f, 1e5f, &t))) continue;
        t->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        DWRITE_LINE_METRICS m{};
        UINT32 n = 0;
        t->GetLineMetrics(&m, 1, &n);
        m_d2d->DrawTextLayout(D2D1::Point2F(float(e.x * k), float(e.base * k) - m.baseline), t.Get(), brush.Get(), D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
    }
    const HRESULT hr = m_d2d->EndDraw();
    m_d2d->SetTarget(nullptr);
    return ok(hr);
}

namespace {
// Какое по счёту слово у этого места текста, и сколько их всего
struct WordCount {
    std::vector<std::size_t> starts;
    explicit WordCount(const std::string &text) {
        bool gap = true;
        std::size_t at = 0;
        for (const char32_t c : core::decode(text)) {
            std::string one;
            core::append(one, c);
            if (core::isSpace(c)) gap = true;
            else if (std::exchange(gap, false)) starts.push_back(at);
            at += one.size();
        }
    }
    int of(std::size_t at) const { return std::max(0, int(std::upper_bound(starts.begin(), starts.end(), at) - starts.begin()) - 1); }
};
}  // namespace

bool Captions::make(Ready &r, const std::string &text, const letters::Laid &l, const core::CueStyle &style, const core::Motion &m, const D3D11_RECT &frame, const D3D11_RECT &clip, double k) {
    const double u = l.scale;                      // единица стиля в точках кадра
    core::CueStyle s = style;
    if (m.glow >= 0) { s.glow = true; s.glowPower = m.glow; }
    // Буквы анимации. Буква — то, что в тексте одно целое: лигатура и знак с ударением не рвутся
    Moved spell;
    if (m.spell != core::Spell::None) {
        std::set<std::size_t> marks;
        for (const letters::Letter &x : l.letters) if (!x.face->outline(x.glyph)->empty()) marks.insert(x.at);
        for (const letters::Emoji &e : l.emojis) marks.insert(e.at);
        const WordCount words(text);
        const core::LetterMoves moves(m.spell, m.value, int(marks.size()), int(words.starts.size()));
        struct Place { double x; std::size_t at; double right; };
        std::vector<std::vector<Place>> places(l.pieces.size());         // у каждого куска — слева направо
        for (const letters::Letter &x : l.letters) places[std::size_t(x.piece)].push_back({x.x, x.at, x.x + x.width});
        for (const letters::Emoji &e : l.emojis) places[std::size_t(e.piece)].push_back({e.x, e.at, e.x + e.width});
        std::map<std::size_t, core::LetterMove> now;
        int n = 0;
        for (const std::size_t at : marks) now[at] = moves.at(n++, words.of(at));
        spell.spans.resize(l.pieces.size());
        for (std::size_t i = 0; i < l.pieces.size(); ++i) {
            const letters::Piece &p = l.pieces[i];
            auto &all = places[i];
            std::sort(all.begin(), all.end(), [](const Place &a, const Place &b) { return a.x < b.x; });
            const auto seen = [&](std::size_t q) { const auto it = now.find(all[q].at); return it == now.end() || it->second.seen; };
            for (std::size_t q = 0; q < all.size();) {
                std::size_t next = q + 1;
                double right = all[q].right;                     // своя ширина: пробел за буквой в неё не входит
                while (next < all.size() && all[next].at == all[q].at) right = std::max(right, all[next++].right);       // несколько знаков одной буквы
                if (const auto it = now.find(all[q].at); it != now.end()) {
                    const core::LetterMove &z = it->second;
                    const double cx = (all[q].x + right) / 2, cy = p.base - p.metrics.up * .35, a = z.turn * kPi / 180, co = std::cos(a) * z.size, si = std::sin(a) * z.size;
                    Turn t{co, si, -si, co, 0, 0};
                    t.x = cx + z.dx * l.px - co * cx + si * cy;
                    t.y = cy + z.dy * l.px - si * cx - co * cy;
                    spell.all[all[q].at] = {z.seen, !z.dx && !z.dy && !z.turn && z.size == 1, t, z.tint};
                    if (z.cursor) { spell.cursor.box(right + l.px * .06, p.base - p.metrics.up * .82, std::max(1., l.px * .07), p.metrics.up * .82 + p.metrics.down * .35); spell.cursorPiece = int(i); }
                }
                if (seen(q)) {                                   // линия идёт сплошь до следующей видимой буквы, через пробел
                    const double left = q ? all[q].x : p.x, end = next == all.size() ? p.x + p.width : seen(next) ? all[next].x : right;
                    if (!spell.spans[i].empty() && spell.spans[i].back().right == left) spell.spans[i].back().right = end; else spell.spans[i].push_back({left, end});
                }
                q = next;
            }
        }
    } else for (const letters::Piece &p : l.pieces) spell.spans.push_back({{p.x, p.x + p.width}});
    // Контуры в точках холста без поворота: расстояния — в них же
    struct Group { std::string color; UINT first = 0, count = 0; letters::Bounds ink; };
    std::vector<Group> groups;
    std::vector<Segment> all;
    const double sx = std::max(.05, s.wide / 100), sy = std::max(.05, s.high / 100), fine = .04 / std::max({1., sx, sy});
    const auto colorFor = [&](const letters::Letter &x) -> const std::string & { const auto *one = spell.of(x.at); return one && !one->tint.empty() ? one->tint : l.pieces[std::size_t(x.piece)].look.color; };
    const auto group = [&](const std::string &c) { if (std::none_of(groups.begin(), groups.end(), [&](const Group &g) { return g.color == c; })) groups.push_back({c}); };
    for (const auto &p : l.pieces) group(p.look.color);
    for (const letters::Letter &x : l.letters) group(colorFor(x));
    std::stable_sort(groups.begin(), groups.end(), [](const Group &a, const Group &b) { return a.color.empty() > b.color.empty(); });    // слова своего цвета — поверх
    letters::Bounds ink, rest;                     // rest — где буквы стоят без анимации: от него градиент, чтобы не плыл
    for (Group &g : groups) {
        g.first = UINT(all.size());
        const auto add = [&](const letters::Contours &c) {
            if (c.empty()) return;
            const letters::Bounds b = letters::boundsOf(c);
            ink = both(ink, b);
            g.ink = both(g.ink, b);
            segments(c, k, fine, all);
        };
        for (const letters::Letter &x : l.letters) if (colorFor(x) == g.color) {
            const Moved::One *one = spell.of(x.at);
            letters::Contours c;
            c.add(*x.face->outline(x.glyph), x.px, x.x, x.y);
            if (one && !c.empty()) {
                rest = both(rest, letters::boundsOf(c));
                if (!one->seen) continue;
                if (!one->still) for (letters::Point &q : c.points) q = one->turn(q.x, q.y);
            }
            add(c);
        }
        for (std::size_t i = 0; i < l.pieces.size(); ++i) if (const letters::Piece &p = l.pieces[i]; p.look.color == g.color) {
            for (const Moved::Span &q : spell.spans[i]) {
                letters::Contours under, strike;
                if (p.look.under) under.box(q.left, p.base + p.metrics.under, q.right - q.left, p.metrics.thick);
                if (p.look.strike) strike.box(q.left, p.base - p.metrics.strike - p.metrics.thick / 2, q.right - q.left, p.metrics.thick);
                add(under);
                add(strike);
            }
            if (spell.cursorPiece == int(i)) add(spell.cursor);
        }
        g.count = UINT(all.size()) - g.first;
    }
    if (rest.empty()) rest = ink;
    const bool outlined = s.outline.on && s.outline.width > 0;
    const double line = outlined ? s.outline.width * u : 0, drop = s.shadowShift * u, haze = s.shadowBlur * u, shine = s.glowWidth * u;
    const bool shadowed = s.shadow && (drop > 0 || haze > 0) && !all.empty(), shining = s.glow && s.glowPower > 0 && shine > 0 && !all.empty();

    // Место: растяжение букв от нижней середины рамки, потом поворот вокруг её середины
    const double cx = (l.frame.left + l.frame.right) / 2, cy = (l.frame.top + l.frame.bottom) / 2, angle = (s.turn + m.turn) * kPi / 180, mist = m.blur * u;
    Turn t{sx, 0, 0, sy, cx - sx * cx, l.frame.bottom - sy * l.frame.bottom};
    t = t.then({std::cos(angle), std::sin(angle), -std::sin(angle), std::cos(angle), cx - std::cos(angle) * cx + std::sin(angle) * cy, cy - std::sin(angle) * cx - std::cos(angle) * cy});
    if (m.scale != 1) t = t.then({m.scale, 0, 0, m.scale, cx * (1 - m.scale), cy * (1 - m.scale)});
    t.x += m.dx * u;
    t.y += m.dy * u;
    t.x = t.x * k + frame.left;
    t.y = t.y * k + frame.top;                                      // место в надписи уже в точках холста

    // Сколько холста займёт
    letters::Bounds need = ink.empty() ? ink : grown(ink, line, line);
    if (shadowed) { letters::Bounds q = grown(ink, line + haze * 2.5 + 2, line + haze * 2.5 + 2); q = {q.left + drop, q.top + drop, q.right + drop, q.bottom + drop}; need = both(need, q); }
    if (shining) need = both(need, grown(ink, line + shine * 2.2 + 2, line + shine * 2.2 + 2));
    const double pad = s.boxPad * u;
    const letters::Bounds back = grown(l.frame, pad, pad * .45);
    if (s.box) need = both(need, back);
    for (const letters::Piece &p : l.pieces) if (!p.look.back.empty()) need = both(need, grown({p.x, p.base - p.metrics.up, p.x + p.width, p.base + p.metrics.down}, p.px * .2, p.px * .2));
    for (const letters::Emoji &e : l.emojis) {
        const Moved::One *one = spell.of(e.at);
        const letters::Bounds b{e.x - e.px * .2, e.base - e.px * 1.3, e.x + e.width + e.px * .2, e.base + e.px * .5};
        if (!one || one->seen) need = both(need, one ? moved(b, one->turn) : b);
    }
    if (mist > 0 && !need.empty()) need = grown(need, mist * 3, mist * 3);
    if (need.empty()) { r.layer = {}; return true; }
    const letters::Bounds seen = moved({need.left * k, need.top * k, need.right * k, need.bottom * k}, t);
    // За краем кадра — столько, сколько нужно тени, которая оттуда падает
    const int beyond = (shadowed ? int(std::ceil(drop * k * 1.5 * std::max({1., sx * m.scale, sy * m.scale}))) + 2 : 0) + int(std::ceil(mist * k * 3));
    const int x0 = std::max(int(clip.left) - beyond, int(std::floor(std::max(seen.left, -1e6))) - 1), y0 = std::max(int(clip.top) - beyond, int(std::floor(std::max(seen.top, -1e6))) - 1);
    const int x1 = std::min(int(clip.right) + beyond, int(std::ceil(std::min(seen.right, 1e6))) + 1), y1 = std::min(int(clip.bottom) + beyond, int(std::ceil(std::min(seen.bottom, 1e6))) + 1);
    if (x0 >= x1 || y0 >= y1 || x0 >= clip.right || y0 >= clip.bottom || x1 <= clip.left || y1 <= clip.top) { r.layer = {}; return true; }
    r.x = x0;
    r.y = y0;
    // Каждый кадр — другой размер: ступенями, чтобы не заводить картинку заново
    const int step = r.moves ? 128 : 1, W = std::min((x1 - x0 + step - 1) / step * step, 16384), H = std::min((y1 - y0 + step - 1) / step * step, 16384);
    if (!plate(r.layer, W, H, DXGI_FORMAT_R16G16B16A16_FLOAT)) return false;
    const float clear[4]{};
    m_context->ClearRenderTargetView(r.layer.target.Get(), clear);
    if (!load(all)) return false;

    const auto [least, most] = t.stretch();
    Look look{};
    put(look.toX, look.toY, t);
    put(look.inX, look.inY, t.back());
    look.area[0] = float(x0); look.area[1] = float(y0); look.area[2] = float(W); look.area[3] = float(H);
    look.less = 1;
    look.uneven = most - least > 1e-4;
    look.lean[0] = float(std::max(least, 1e-3));
    look.lean[1] = float(most);
    look.scale = look.half = 1;

    // ---- плашка и маркеры
    const auto rect = [&](const letters::Bounds &b, double rx, double ry, const Rgba &c, double alpha) {
        Look q = look;
        q.mode = 4;
        q.shape[0] = float(b.left * k); q.shape[1] = float(b.top * k); q.shape[2] = float(b.right * k); q.shape[3] = float(b.bottom * k);
        q.round[0] = float(std::min(rx, (b.right - b.left) / 2) * k);
        q.round[1] = float(std::min(ry, (b.bottom - b.top) / 2) * k);
        put(q.color[0], c, alpha);
        fill(r.layer, m_paint.Get(), m_over.Get(), q, {});
    };
    if (s.box) rect(back, s.boxRadius * u, s.boxRadius * u, colorOf(s.boxColor), s.boxOpacity / 100);
    for (std::size_t i = 0; i < l.pieces.size(); ++i) for (const Moved::Span &z : spell.spans[i]) if (const letters::Piece &p = l.pieces[i]; !p.look.back.empty()) {
        const double side = (p.metrics.up + p.metrics.down) * .08;
        const letters::Bounds b{z.left - side, p.base - p.metrics.up * .92, z.right + side, p.base + p.metrics.down * 1.1};
        rect(b, (b.bottom - b.top) * .12, (b.bottom - b.top) * .12, colorOf(p.look.back), 1);
    }

    if (!all.empty()) {
        // ---- сияние
        if (shining) {
            Look q = look;
            const double a = shine * k, b = line * k, tiny = std::max({1., a / 5, b / 30}), power = s.glowPower / 100;
            q.mode = 3;
            put(q.color[0], colorOf(s.glowColor));
            if (!soft(all, ink, k, a, b, tiny, a * 2.2 + b + 2, std::max(1, int(even(a / tiny * .55))), .6 + power * 2.6, std::min(1., .25 + power), q)) return false;
            fill(r.layer, m_paint.Get(), m_over.Get(), q, {nullptr, nullptr, m_softs[0].view.Get(), nullptr});
        }
        // ---- буквы целиком и расстояние до них. Толстой обводке расстояние хватает мельче
        const double b = line * k, less = std::max(1., std::floor(b * most / 32));
        if (!plate(m_cover, W, H, DXGI_FORMAT_R32_FLOAT)) return false;
        contour(m_cover, false, look, 0, UINT(all.size()));
        Look wide = look;
        wide.less = float(less);
        wide.reach = float(b + 2 * less / std::max(least, 1e-3) + 1);
        if (outlined) {
            if (!plate(m_near, int(std::ceil(W / less)), int(std::ceil(H / less)), DXGI_FORMAT_R32_FLOAT)) return false;
            contour(m_near, true, wide, 0, UINT(all.size()), less);
        }
        // ---- тень
        if (shadowed) {
            Look q = wide;
            const Rgba c = colorOf(s.shadowColor);
            put(q.color[0], c);
            const double dx = (t.a + t.c) * drop * k, dy = (t.b + t.d) * drop * k;
            if (haze > 0) {
                const double a = haze * k, tiny = std::max({1., a / 4, b / 30});
                q.mode = 3;
                if (!soft(all, ink, k, a, b, tiny, a * 2.5 + b + 2, std::max(1, int(even(a / tiny * .5))), 1, 1, q)) return false;
                q.softAt[0] += float(drop * k);
                q.softAt[1] += float(drop * k);
                fill(r.layer, m_paint.Get(), m_over.Get(), q, {nullptr, nullptr, m_softs[0].view.Get(), nullptr});
            } else {
                q.mode = 2;
                q.power = float(b);
                if (std::abs(dx - std::round(dx)) < 1e-3 && std::abs(dy - std::round(dy)) < 1e-3) {
                    q.shift[0] = float(std::round(dx));
                    q.shift[1] = float(std::round(dy));
                    fill(r.layer, m_paint.Get(), m_over.Get(), q, {m_cover.view.Get(), m_near.view.Get(), nullptr, nullptr});
                } else {                           // не на целую точку: силуэт заново на своём месте, иначе край мылится
                    Look own = q;
                    own.toX[2] += float(dx);
                    own.toY[2] += float(dy);
                    if (!plate(m_group, W, H, DXGI_FORMAT_R32_FLOAT) || (outlined && !plate(m_far, m_near.w, m_near.h, DXGI_FORMAT_R32_FLOAT))) return false;
                    contour(m_group, false, own, 0, UINT(all.size()));
                    if (outlined) contour(m_far, true, own, 0, UINT(all.size()), less);
                    fill(r.layer, m_paint.Get(), m_over.Get(), q, {m_group.view.Get(), m_far.view.Get(), nullptr, nullptr});
                }
            }
        }
        // ---- краски
        const auto paint = [&](Look &q, const core::Gradient &g, const std::string &plain, const letters::Bounds &over) {
            double thin = 1;                       // самая прозрачная точка
            if (g.on && g.dots.size() >= 2) {
                q.dots = int(std::min<std::size_t>(10, g.dots.size()));
                for (int i = 0; i < q.dots; ++i) { const Rgba c = colorOf(g.dots[std::size_t(i)].color); put(q.color[i], c); q.at[i] = float(g.dots[std::size_t(i)].at); thin = std::min(thin, c.a); }
                q.kind = g.kind;
                q.reversed = g.reversed;
                const double co = std::cos(g.angle * kPi / 180), si = std::sin(g.angle * kPi / 180);
                q.turn[0] = float(co);
                q.turn[1] = float(si);
                q.half = float(std::max(1e-3, (std::abs((over.right - over.left) * co) + std::abs((over.bottom - over.top) * si)) / 2 * k));
                q.scale = float(g.scale / 100);
                q.shape[0] = float(over.left * k); q.shape[1] = float(over.top * k); q.shape[2] = float(over.right * k); q.shape[3] = float(over.bottom * k);
            } else { const Rgba c = colorOf(plain); put(q.color[0], c); q.dots = 1; thin = c.a; }
            return thin;
        };
        Look inkLook = look;
        const double thin = paint(inkLook, s.gradient, s.color, rest);
        if (outlined) {
            Look q = wide;
            q.mode = 1;
            q.power = float(b);
            q.part = thin < 1;                     // полупрозрачные буквы: обводка только снаружи
            paint(q, s.outline.gradient, s.outline.color, grown(rest, line, line));
            fill(r.layer, m_paint.Get(), m_over.Get(), q, {m_cover.view.Get(), m_near.view.Get(), nullptr, nullptr});
        }
        for (const Group &g : groups) {
            const Plate *from = &m_cover;
            if (!g.count) continue;
            if (groups.size() > 1) {
                const letters::Bounds z = moved({g.ink.left * k, g.ink.top * k, g.ink.right * k, g.ink.bottom * k}, t);
                m_part = D3D11_RECT{std::max(0L, LONG(std::floor(z.left)) - x0 - 2), std::max(0L, LONG(std::floor(z.top)) - y0 - 2), LONG(std::clamp(std::ceil(z.right) - x0 + 2, 0., 16384.)), LONG(std::clamp(std::ceil(z.bottom) - y0 + 2, 0., 16384.))};
                if (!plate(m_group, W, H, DXGI_FORMAT_R32_FLOAT)) return false;
                contour(m_group, false, look, g.first, g.count);
                from = &m_group;
            }
            Look q = inkLook;
            if (!g.color.empty()) { q = look; q.dots = 1; put(q.color[0], colorOf(g.color, colorOf(s.color).a)); }
            q.mode = 0;
            fill(r.layer, m_paint.Get(), m_over.Get(), q, {from->view.Get(), nullptr, nullptr, nullptr});
            m_part.reset();
        }
    }
    if (!l.emojis.empty()) {
        if (!plate(m_colored, W, H, DXGI_FORMAT_B8G8R8A8_UNORM)) return false;
        const Rgba c = colorOf(s.color);
        const UINT rgb = UINT(std::lround(c.r * 255)) << 16 | UINT(std::lround(c.g * 255)) << 8 | UINT(std::lround(c.b * 255));
        if (emojis(l, spell, look, m_colored, rgb, float(c.a), k)) {
            Look q{};
            q.power = 1;
            fill(r.layer, m_stamp.Get(), m_over.Get(), q, {nullptr, nullptr, nullptr, m_colored.view.Get()});
        }
    }
    if (mist > 0 && !this->haze(r.layer, std::max(.3, mist * k))) return false;
    if (m.open < 1) {                              // шторка: видна только открытая полоса, она лежит и крутится вместе с надписью
        const double more = (s.size * .25 + line / u + (s.shadow ? s.shadowShift : 0)) * u, v = std::max(0., m.open);
        const letters::Bounds full = grown(l.frame, more, more);
        const double wide = full.right - full.left, high = full.bottom - full.top, far_ = 4 * high + wide;
        letters::Bounds b{full.left - far_, full.top - far_, full.right + far_, full.bottom + far_};
        using M = core::Enter;
        if (m.from == M::WipeLeft) b.left = full.right - wide * v;
        else if (m.from == M::WipeUp) b.top = full.bottom - high * v;
        else if (m.from == M::WipeDown) b.bottom = full.top + high * v;
        else if (m.from == M::WipeMiddle) { b.left = full.left + wide * (1 - v) / 2; b.right = full.right - wide * (1 - v) / 2; }
        else b.right = full.left + wide * v;
        Look q = look;
        q.mode = 4;
        q.shape[0] = float(b.left * k); q.shape[1] = float(b.top * k); q.shape[2] = float(b.right * k); q.shape[3] = float(b.bottom * k);
        q.color[0][0] = q.color[0][1] = q.color[0][2] = q.color[0][3] = 1;
        fill(r.layer, m_paint.Get(), m_keep.Get(), q, {});
    }
    return true;
}

bool Captions::draw(ID3D11RenderTargetView *target, const D3D11_RECT &frame, int targetW, int targetH, const core::RichText &t, const core::CueStyle &s, int frameW, int frameH, const core::Motion &m, bool moves) {
    const D3D11_RECT seen{std::max(0L, frame.left), std::max(0L, frame.top), std::min(LONG(targetW), frame.right), std::min(LONG(targetH), frame.bottom)};
    if (!target || !m_fonts) return false;
    const double part = std::clamp(s.opacity / 100, 0., 1.) * std::clamp(m.alpha, 0., 1.);
    if (part <= 0 || seen.left >= seen.right || seen.top >= seen.bottom || frameW <= 0) return true;
    std::string key;
    for (const long long v : {(long long)frame.left, (long long)frame.top, (long long)frame.right, (long long)frame.bottom, (long long)targetW, (long long)targetH, (long long)frameW, (long long)frameH}) key += std::to_string(v) + ' ';
    key += t.text;
    key += '\n';
    if (!t.words.empty()) core::toJson(t.words).dump(key);
    core::CueStyle solid = s;
    solid.opacity = 100;
    core::toJson(solid).dump(key);
    core::Motion same = m;
    same.alpha = 1;
    if (!same.still()) {
        moves = true;
        for (const double v : {m.scale, m.dx, m.dy, m.turn, m.blur, m.open, m.value, m.glow, double(m.from), double(m.spell)}) { char b[32]; std::snprintf(b, sizeof b, " %.9g", v); key += b; }
    }
    auto r = std::find_if(m_ready.begin(), m_ready.end(), [&](const Ready &x) { return x.key == key; });
    if (r == m_ready.end()) {
        Ready n;
        // Меняющиеся каждый кадр делят несколько мест и готовые из запаса не вытесняют
        auto old = m_ready.end();
        if (moves && std::count_if(m_ready.begin(), m_ready.end(), [](const Ready &x) { return x.moves; }) >= kLoose) for (auto i = m_ready.begin(); i != m_ready.end(); ++i) if (i->moves) old = i;
        if (old == m_ready.end() && m_ready.size() >= kKeep) old = std::prev(m_ready.end());
        if (old != m_ready.end()) { n = std::move(*old); m_ready.erase(old); }
        n.moves = moves;
        const letters::Laid l = letters::lay(t, s, frameW, frameH, *m_fonts);
        ++m_made;
        if (l.empty()) n.layer = {};
        else if (!make(n, t.text, l, s, m, frame, seen, double(frame.right - frame.left) / frameW)) return false;
        n.key = std::move(key);
        m_ready.push_front(std::move(n));
    } else m_ready.splice(m_ready.begin(), m_ready, r);
    const Ready &now = m_ready.front();
    if (!now.layer.texture) return true;
    // Только место надписи, и не дальше края кадра
    const D3D11_RECT at{std::max(seen.left, LONG(now.x)), std::max(seen.top, LONG(now.y)), std::min(seen.right, LONG(now.x + now.layer.w)), std::min(seen.bottom, LONG(now.y + now.layer.h))};
    if (at.left >= at.right || at.top >= at.bottom) return true;
    Look l{};
    l.area[0] = float(now.x);
    l.area[1] = float(now.y);
    l.power = float(part);
    Plate to;
    to.target = target;
    const D3D11_VIEWPORT v{float(at.left), float(at.top), float(at.right - at.left), float(at.bottom - at.top), 0, 1};
    begin(to, m_allV.Get(), m_stamp.Get(), m_over.Get(), l, &v);
    m_context->PSSetShaderResources(3, 1, now.layer.view.GetAddressOf());
    m_context->Draw(4, 0);
    ID3D11ShaderResourceView *none = nullptr;
    m_context->PSSetShaderResources(3, 1, &none);
    ID3D11RenderTargetView *off = nullptr;
    m_context->OMSetRenderTargets(1, &off, nullptr);
    return true;
}

}  // namespace engine
