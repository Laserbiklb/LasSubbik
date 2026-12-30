#include "caption.h"
#include "letterlook.h"
#include "picturelook.h"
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
#include "caption_melted.h"
#include "caption_risen.h"
#include "caption_worn.h"
#include "caption_laid.h"
#include "caption_sheet.h"
#include "caption_blended.h"
#include "captionform.h"
#include "sheet.h"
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
    float lean[2], choke[2];           // choke — во сколько раз круче спад у свечения внутри и у внутренней тени
    float color[10][4], at[12];
    float innerAt[3][4], innerDots[4][2];
    float glowed[4], shaded[4], lighted[4], darkened[4], sun[4];
    int glowOn, shadeOn, bevelOn, across;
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
void tint(float (&to)[4], const Rgba &c, double k) { to[0] = float(c.r); to[1] = float(c.g); to[2] = float(c.b); to[3] = float(c.a * k); }
void put(float (&to)[4], const Rgba &c, double k = 1) { const double a = c.a * k; to[0] = float(c.r * a); to[1] = float(c.g * a); to[2] = float(c.b * a); to[3] = float(a); }

template <class T> void put(float (&x)[4], float (&y)[4], const T &t) { x[0] = float(t.a); x[1] = float(t.c); x[2] = float(t.x); x[3] = 0; y[0] = float(t.b); y[1] = float(t.d); y[2] = float(t.y); y[3] = 0; }
letters::Bounds grown(letters::Bounds b, double x, double y) { return {b.left - x, b.top - y, b.right + x, b.bottom + y}; }
letters::Bounds both(const letters::Bounds &a, const letters::Bounds &b) { return a.empty() ? b : b.empty() ? a : letters::Bounds{std::min(a.left, b.left), std::min(a.top, b.top), std::max(a.right, b.right), std::max(a.bottom, b.bottom)}; }
// Шторка: какая часть открыта
letters::Bounds opened(const letters::Bounds &whole, const core::Motion &m) {
    const double v = std::max(0., m.open);
    const double wide = whole.right - whole.left, high = whole.bottom - whole.top, far_ = 4 * high + wide;
    letters::Bounds b{whole.left - far_, whole.top - far_, whole.right + far_, whole.bottom + far_};
    using M = core::Enter;
    if (m.from == M::WipeLeft) b.left = whole.right - wide * v;
    else if (m.from == M::WipeUp) b.top = whole.bottom - high * v;
    else if (m.from == M::WipeDown) b.bottom = whole.top + high * v;
    else if (m.from == M::WipeMiddle) { b.left = whole.left + wide * (1 - v) / 2; b.right = whole.right - wide * (1 - v) / 2; }
    else b.right = whole.left + wide * v;
    return b;
}
template <class T> letters::Bounds moved(const letters::Bounds &b, const T &t) {
    letters::Bounds r{1e300, 1e300, -1e300, -1e300};
    for (int i = 0; i < 4; ++i) { const auto p = t(i & 1 ? b.right : b.left, i & 2 ? b.bottom : b.top); r = {std::min(r.left, p.x), std::min(r.top, p.y), std::max(r.right, p.x), std::max(r.bottom, p.y)}; }
    return r;
}
// Маркер под куском строки
letters::Bounds markOf(const letters::Piece &p, double left, double right) { const double side = (p.metrics.up + p.metrics.down) * .08; return {left - side, p.base - p.metrics.up * .92, right + side, p.base + p.metrics.down * 1.1}; }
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
    ok(device->CreatePixelShader(g_melted, sizeof g_melted, nullptr, &m_melted));
    ok(device->CreatePixelShader(g_risen, sizeof g_risen, nullptr, &m_risen));
    ok(device->CreatePixelShader(g_worn, sizeof g_worn, nullptr, &m_worn));
    ok(device->CreatePixelShader(g_sheet, sizeof g_sheet, nullptr, &m_sheet));
    ok(device->CreatePixelShader(g_blended, sizeof g_blended, nullptr, &m_blended));
    ok(device->CreateVertexShader(g_laid, sizeof g_laid, nullptr, &m_laidV));
    CD3D11_SAMPLER_DESC fine(D3D11_DEFAULT);
    fine.Filter = D3D11_FILTER_ANISOTROPIC;
    fine.MaxAnisotropy = 16;
    fine.MipLODBias = -.5f;
    fine.AddressU = fine.AddressV = D3D11_TEXTURE_ADDRESS_BORDER;                  // за краем пусто
    fine.BorderColor[0] = fine.BorderColor[1] = fine.BorderColor[2] = fine.BorderColor[3] = 0;
    ok(device->CreateSamplerState(&fine, &m_fine));
    fine.MipLODBias = -1;
    ok(device->CreateSamplerState(&fine, &m_crisp));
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

bool Captions::plate(Plate &p, int w, int h, DXGI_FORMAT f, bool mips) {
    if (p.texture && p.w == w && p.h == h && p.format == f) return true;
    p = {};
    const D3D11_TEXTURE2D_DESC d{UINT(w), UINT(h), mips ? 0u : 1u, 1, f, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET, 0, mips ? UINT(D3D11_RESOURCE_MISC_GENERATE_MIPS) : 0u};
    if (!ok(m_device->CreateTexture2D(&d, nullptr, &p.texture)) || !ok(m_device->CreateShaderResourceView(p.texture.Get(), nullptr, &p.view)) || !ok(m_device->CreateRenderTargetView(p.texture.Get(), nullptr, &p.target))) { p = {}; return false; }
    p.w = w; p.h = h; p.format = f;
    return true;
}

letters::Contours Captions::pill(const letters::Bounds &b, double rx, double ry) {
    rx = std::clamp(rx, 0., (b.right - b.left) / 2);
    ry = std::clamp(ry, 0., (b.bottom - b.top) / 2);
    letters::Contours c;
    if (rx <= 0 || ry <= 0) { c.box(b.left, b.top, b.right - b.left, b.bottom - b.top); return c; }
    constexpr double a = 1 - .5522847498;
    using C = letters::Contours;
    const auto line = [&](double x, double y) { c.kinds.push_back(C::Line); c.points.push_back({x, y}); };
    const auto arc = [&](letters::Point p, letters::Point q, letters::Point z) { c.kinds.push_back(C::Cubic); c.points.insert(c.points.end(), {p, q, z}); };
    c.kinds.push_back(C::Move);
    c.points.push_back({b.left + rx, b.top});
    line(b.right - rx, b.top);
    arc({b.right - rx * a, b.top}, {b.right, b.top + ry * a}, {b.right, b.top + ry});
    line(b.right, b.bottom - ry);
    arc({b.right, b.bottom - ry * a}, {b.right - rx * a, b.bottom}, {b.right - rx, b.bottom});
    line(b.left + rx, b.bottom);
    arc({b.left + rx * a, b.bottom}, {b.left, b.bottom - ry * a}, {b.left, b.bottom - ry});
    line(b.left, b.top + ry);
    arc({b.left, b.top + ry * a}, {b.left + rx * a, b.top}, {b.left + rx, b.top});
    return c;
}

// Кривые — отрезками; fine — наибольшее отклонение. k — во сколько раз крупнее. bow гнёт готовые отрезки: длинные делятся
void Captions::segments(const letters::Contours &c, double k, double fine, std::vector<Segment> &to, const Bow &bow) const {
    if (c.empty()) return;
    const letters::Bounds b = letters::boundsOf(c);
    const float box[4]{float(b.left * k), float(b.top * k), float(b.right * k), float(b.bottom * k)};
    const std::size_t begin_ = to.size();
    letters::Point first, last, bowed;
    const auto put = [&](const letters::Point &a, const letters::Point &z) { if (a.x != z.x || a.y != z.y) to.push_back({{float(a.x), float(a.y)}, {float(z.x), float(z.y)}, {box[0], box[1], box[2], box[3]}}); };
    const auto curved = [&](const letters::Point &p) { const letters::Point q = bow(p.x / k, p.y / k); return letters::Point{q.x * k, q.y * k}; };
    const auto line = [&](const letters::Point &p) {
        if (!bow) { put(last, p); last = p; return; }
        if (p.x == last.x && p.y == last.y) return;
        const auto between = [&](double t) { return curved({last.x + (p.x - last.x) * t, last.y + (p.y - last.y) * t}); };
        const letters::Point z = curved(p);
        // Насколько согнутый отрезок отходит от прямого — в трёх местах: «Волна» посередине прямая
        double off = 0;
        for (const double t : {.25, .5, .75}) { const letters::Point q = between(t); off = std::max(off, std::hypot(q.x - bowed.x - (z.x - bowed.x) * t, q.y - bowed.y - (z.y - bowed.y) * t)); }
        const int n = std::clamp(int(std::ceil(std::sqrt(off * 1.5 / fine))), 1, 256);
        letters::Point a = bowed;
        for (int j = 1; j <= n; ++j) { const letters::Point q = j == n ? z : between(double(j) / n); put(a, q); a = q; }
        last = p;
        bowed = z;
    };
    std::size_t i = 0;
    const auto next = [&] { const letters::Point p = c.points[i++]; return letters::Point{p.x * k, p.y * k}; };
    for (const letters::Contours::Kind kind : c.kinds) {
        if (kind == letters::Contours::Move) { line(first); first = last = next(); if (bow) bowed = curved(last); continue; }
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
    if (!bow || to.size() == begin_) return;
    float at[4]{to[begin_].a[0], to[begin_].a[1], to[begin_].a[0], to[begin_].a[1]};         // где контур оказался
    for (std::size_t j = begin_; j < to.size(); ++j) for (const float *p : {to[j].a, to[j].b}) { at[0] = std::min(at[0], p[0]); at[1] = std::min(at[1], p[1]); at[2] = std::max(at[2], p[0]); at[3] = std::max(at[3], p[1]); }
    for (std::size_t j = begin_; j < to.size(); ++j) std::copy(at, at + 4, to[j].box);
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
    ID3D11ShaderResourceView *none[8]{};
    m_context->PSSetShaderResources(0, 8, none);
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

void Captions::fill(const Plate &to, ID3D11PixelShader *ps, ID3D11BlendState *how, const Look &l, std::array<ID3D11ShaderResourceView *, 8> in) {
    begin(to, m_allV.Get(), ps, how, l);
    m_context->PSSetShaderResources(0, 8, in.data());
    m_context->Draw(4, 0);
    ID3D11ShaderResourceView *none[8]{};
    m_context->PSSetShaderResources(0, 8, none);
}

// Сияние и мягкая тень: силуэт с обводкой мельче в shrink раз, три размытия. Готовое — в m_softs[0], место — в l
bool Captions::soft(UINT count, const letters::Bounds &ink, double k, double, double width, double shrink, double margin, int radius, double gain, double top, Look &l) {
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
    contour(m_smallCover, false, s, 0, count);
    if (width > 0) contour(m_smallNear, true, s, 0, count);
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

// Для эффектов на буквах: размытые буквы или, если rise больше нуля, их высота. Место — в l
bool Captions::melt(Plate &to, UINT count, const letters::Bounds &ink, double k, double sigma, double rise, Look &l, int slot) {
    const double shrink = rise > 0 ? std::max(1., rise / 64) : std::max(1., sigma / 3), margin = 3 * sigma + 2 * shrink;
    const letters::Bounds r = grown({ink.left * k, ink.top * k, ink.right * k, ink.bottom * k}, margin, margin);
    const double wide = r.right - r.left, high = r.bottom - r.top;
    const int w = std::clamp(int(std::ceil(wide / shrink)), 4, 8192), h = std::clamp(int(std::ceil(high / shrink)), 4, 8192);
    if (!plate(m_smallCover, w, h, DXGI_FORMAT_R32_FLOAT) || (rise > 0 && !plate(m_smallNear, w, h, DXGI_FORMAT_R32_FLOAT))) return false;
    for (Plate &p : m_melts) if (!plate(p, w, h, DXGI_FORMAT_R32_FLOAT)) return false;
    Look s{};
    put(s.toX, s.toY, Turn{w / wide, 0, 0, h / high, -r.left * w / wide, -r.top * h / high});
    s.area[2] = float(w);
    s.area[3] = float(h);
    s.less = 1;
    s.reach = float(rise + 2 * shrink);
    contour(m_smallCover, false, s, 0, count);
    if (rise > 0) contour(m_smallNear, true, s, 0, count);
    s.scale = float(rise > 0 ? 1 / rise : 1);
    fill(m_melts[0], rise > 0 ? m_risen.Get() : m_silhouette.Get(), nullptr, s, {m_smallCover.view.Get(), m_smallNear.view.Get()});
    if (const double own = sigma / shrink; own >= .3) {
        s.power = float(own);
        s.kind = int(std::ceil(own * 3));
        for (int i = 0; i < 2; ++i) {
            s.shift[0] = float(!i);
            s.shift[1] = float(i);
            fill(m_melts[1], m_melted.Get(), nullptr, s, {nullptr, nullptr, m_melts[0].view.Get()});
            std::swap(m_melts[0], m_melts[1]);
        }
    }
    std::swap(to, m_melts[0]);
    l.innerAt[slot][0] = float(r.left);
    l.innerAt[slot][1] = float(r.top);
    l.innerAt[slot][2] = float(wide);
    l.innerAt[slot][3] = float(high);
    l.innerDots[slot][0] = float(w);
    l.innerDots[slot][1] = float(h);
    return true;
}

// Ровная надпись из m_flat — на лист. Узлы — в точках холста, ещё не поделённые на глубину
bool Captions::sheet(Ready &r, const std::vector<Node> &nodes, int across, int down, const Look &look, const D3D11_RECT &clip, int beyond) {
    double left = 1e9, top = 1e9, right = -1e9, bottom = -1e9;
    bool behind = false;
    for (const Node &n : nodes) {
        if (n.pos[3] < 1e-3f) { behind = true; continue; }
        const double x = n.pos[0] / n.pos[3], y = n.pos[1] / n.pos[3];
        left = std::min(left, x); right = std::max(right, x); top = std::min(top, y); bottom = std::max(bottom, y);
    }
    if (behind) { left = clip.left - beyond; top = clip.top - beyond; right = clip.right + beyond; bottom = clip.bottom + beyond; }
    const int x0 = std::max(int(clip.left) - beyond, int(std::floor(std::max(left, -1e6))) - 1), y0 = std::max(int(clip.top) - beyond, int(std::floor(std::max(top, -1e6))) - 1);
    const int x1 = std::min(int(clip.right) + beyond, int(std::ceil(std::min(right, 1e6))) + 1), y1 = std::min(int(clip.bottom) + beyond, int(std::ceil(std::min(bottom, 1e6))) + 1);
    if (x0 >= x1 || y0 >= y1 || x0 >= clip.right || y0 >= clip.bottom || x1 <= clip.left || y1 <= clip.top) { r.layer = {}; return true; }
    r.x = x0;
    r.y = y0;
    const int step = r.moves ? 128 : 1, W = std::min((x1 - x0 + step - 1) / step * step, 16384), H = std::min((y1 - y0 + step - 1) / step * step, 16384);
    if (!plate(r.layer, W, H, DXGI_FORMAT_R16G16B16A16_FLOAT)) return false;
    const float clear[4]{};
    m_context->ClearRenderTargetView(r.layer.target.Get(), clear);
    std::vector<Node> all = nodes;
    for (Node &n : all) {
        const float w = n.pos[3];
        n.pos[0] = (n.pos[0] - x0 * w) * 2 / W - w;
        n.pos[1] = w - (n.pos[1] - y0 * w) * 2 / H;
        n.pos[2] = 0;
    }
    m_context->OMSetRenderTargets(0, nullptr, nullptr);
    m_context->GenerateMips(m_flat.view.Get());
    return leaf(r.layer, m_flat, all, across, down, look, (across > 1 ? m_crisp : m_fine).Get());
}

bool Captions::leaf(const Plate &to, const Plate &from, const std::vector<Node> &all, int across, int down, const Look &look, ID3D11SamplerState *how) {
    if (UINT(all.size()) > m_nodeRoom) {
        m_nodeRoom = UINT(all.size());
        m_nodes.Reset();
        m_nodesView.Reset();
        const D3D11_BUFFER_DESC d{m_nodeRoom * UINT(sizeof(Node)), D3D11_USAGE_DYNAMIC, D3D11_BIND_SHADER_RESOURCE, D3D11_CPU_ACCESS_WRITE, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, sizeof(Node)};
        if (!ok(m_device->CreateBuffer(&d, nullptr, &m_nodes)) || !ok(m_device->CreateShaderResourceView(m_nodes.Get(), nullptr, &m_nodesView))) { m_nodeRoom = 0; return false; }
    }
    D3D11_MAPPED_SUBRESOURCE m;
    if (!ok(m_context->Map(m_nodes.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return false;
    std::memcpy(m.pData, all.data(), all.size() * sizeof(Node));
    m_context->Unmap(m_nodes.Get(), 0);
    Look q = look;
    q.across = across;
    begin(to, m_laidV.Get(), m_sheet.Get(), m_over.Get(), q);
    m_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    m_context->VSSetShaderResources(0, 1, m_nodesView.GetAddressOf());
    m_context->PSSetShaderResources(3, 1, from.view.GetAddressOf());
    m_context->PSSetSamplers(0, 1, &how);
    m_context->Draw(UINT(across * down * 6), 0);
    ID3D11ShaderResourceView *none = nullptr;
    m_context->VSSetShaderResources(0, 1, &none);
    m_context->PSSetShaderResources(3, 1, &none);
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

#pragma warning(push)
#pragma warning(disable : 4456)     // у каждого вида букв — свои обводка, тень и границы под теми же именами
bool Captions::make(Ready &r, const std::string &text, const letters::Laid &l, const core::CueStyle &style, const core::Motion &m, const D3D11_RECT &frame, const D3D11_RECT &clip, double k, const core::Ride *ride) {
    const double shown = k;                        // точек холста на точку кадра; ровная надпись для листа рисуется крупнее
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
    const double sx = std::max(.05, s.wide / 100), sy = std::max(.05, s.high / 100);
    // Место: растяжение букв от нижней середины рамки, потом поворот вокруг её середины
    const double cx = (l.frame.left + l.frame.right) / 2, cy = (l.frame.top + l.frame.bottom) / 2, angle = (s.turn + m.turn) * kPi / 180;
    // Едет за маской: без перспективы — ещё один сдвиг, поворот и размер, с ней надпись ложится на лист
    const bool riding = ride && !ride->still(), tilted = riding && !ride->level;
    const double grown_ = riding && !tilted ? ride->size : 1, mist = m.blur * u * grown_;
    Turn t{sx, 0, 0, sy, cx - sx * cx, l.frame.bottom - sy * l.frame.bottom};
    t = t.then({std::cos(angle), std::sin(angle), -std::sin(angle), std::cos(angle), cx - std::cos(angle) * cx + std::sin(angle) * cy, cy - std::sin(angle) * cx - std::cos(angle) * cy});
    if (m.scale != 1) t = t.then({m.scale, 0, 0, m.scale, cx * (1 - m.scale), cy * (1 - m.scale)});
    t.x += m.dx * u;
    t.y += m.dy * u;
    if (riding && !tilted) { const auto &a = ride->plane.m; t = t.then({a[0], a[3], a[1], a[4], a[2], a[5]}); }
    t.x = t.x * k + frame.left;
    t.y = t.y * k + frame.top;                                      // место в надписи уже в точках холста

    // Лист: сетка, потом перспектива. Ровная надпись рисуется во столько раз крупнее, во сколько её растянули
    const core::Mesh mesh = s.bend ? core::Mesh() : core::Mesh(s.mesh);
    // У картинки гнётся её видимая часть, а крутится она вокруг своей середины
    letters::Laid shown_;
    if (m_figure) {
        const double fw = l.frame.right - l.frame.left, fh = l.frame.bottom - l.frame.top;
        shown_.frame = {l.frame.left + m_figure->seen.left * fw, l.frame.top + m_figure->seen.top * fh, l.frame.left + m_figure->seen.right * fw, l.frame.top + m_figure->seen.bottom * fh};
        shown_.scale = l.scale;
    }
    const letters::Laid &leaf_ = m_figure ? shown_ : l;
    const core::Frame flatFrame{leaf_.frame.left, leaf_.frame.top, leaf_.frame.right, leaf_.frame.bottom};
    core::Plane lean;
    const bool bent = mesh.bent() && flatFrame.wide() >= 1 && flatFrame.high() >= 1, leaning = core::perspective(flatFrame, s.corners, u, lean), onSheet = bent || leaning || tilted;
    const core::Plane after = tilted ? ride->plane.zoomed(k, frame.left, frame.top) : core::Plane();          // точка холста → куда её увела маска
    const Turn there = t;
    // Изгиб гнёт сами контуры: края резкие, обводка всюду одной толщины. С сеткой вместе не бывает
    const core::Mesh arch = letters::bendOf(leaf_, s);
    const bool arched = arch.bent();
    const letters::Bounds spread = arched ? letters::bentFrame(leaf_, s) : l.frame;            // где согнутая рамка
    Bow bow;
    double swell = 1;                              // во сколько раз изгиб самое большее растягивает
    if (arched) {
        bow = [&arch, f = flatFrame](double x, double y) { const core::Spot q = arch.beyond((x - f.left) / f.wide(), (y - f.top) / f.high()); return letters::Point{f.left + q.x * f.wide(), f.top + q.y * f.high()}; };
        constexpr int n = 16;
        for (int j = 0; j <= n; ++j) for (int i = 0; i <= n; ++i) {
            const double x = flatFrame.left + flatFrame.wide() * i / n, y = flatFrame.top + flatFrame.high() * j / n;
            const letters::Point p = bow(x, y), a = bow(x + .01, y), z = bow(x, y + .01);
            swell = std::max({swell, std::hypot(a.x - p.x, a.y - p.y) * 100, std::hypot(z.x - p.x, z.y - p.y) * 100});
        }
    }
    const auto curved = [&](double x, double y) {              // точка кадра → она же после сетки
        if (!bent) return core::Spot{x, y};
        const core::Spot q = mesh.at((x - flatFrame.left) / flatFrame.wide(), (y - flatFrame.top) / flatFrame.high());
        return core::Spot{flatFrame.left + q.x * flatFrame.wide(), flatFrame.top + q.y * flatFrame.high()};
    };
    const bool quick = onSheet && m_hurry && r.moves;
    if (onSheet) {
        constexpr int n = 12;
        const auto spot = [&](int i, int j) { const double x = flatFrame.left + flatFrame.wide() * i / n, y = flatFrame.top + flatFrame.high() * j / n; const letters::Point z = arched ? bow(x, y) : letters::Point{x, y}; const core::Spot q = curved(z.x, z.y), w = lean(q.x, q.y); const letters::Point to = there(w.x * shown, w.y * shown); const core::Spot e = after(to.x, to.y); return letters::Point{e.x, e.y}; };
        double most = 0;
        for (int j = 0; j <= n; ++j) for (int i = 0; i <= n; ++i) {
            const letters::Point p = spot(i, j);
            if (i < n) { const letters::Point q = spot(i + 1, j); most = std::max(most, std::hypot(q.x - p.x, q.y - p.y) / (flatFrame.wide() / n)); }
            if (j < n) { const letters::Point q = spot(i, j + 1); most = std::max(most, std::hypot(q.x - p.x, q.y - p.y) / (flatFrame.high() / n)); }
        }
        if (!std::isfinite(most)) most = shown;
        if (quick) most = std::min(most, shown * 6);
        const double room = 2 * l.px + 2 * core::strokesWide(s) * u, wide = spread.right - spread.left + room, high = spread.bottom - spread.top + room;
        k = std::clamp(most * (quick ? 1 : 1.5), .05, std::min(std::sqrt((quick ? 3e6 : 24e6) / (wide * high)), 15000 / std::max(wide, high)));
        t = {};
    }

    // Контуры в точках холста без поворота: расстояния — в них же
    struct Group { std::string color; UINT first = 0, count = 0; letters::Bounds ink; };
    // Буквы со своим видом рисуются отдельно, каждый вид — со своими обводками, тенью и сиянием
    struct Run {
        std::string style;
        core::CueStyle s;
        bool own = false;                          // градиент свой
        std::vector<Group> groups;
        std::vector<Segment> all;
        letters::Bounds ink, rest, form;
        UINT plain = 0, full = 0;
        bool one = false, outlined = false, shadowed = false, shining = false, deep = false;
        double firstIn = 0, firstLine = 0, line = 0, drop = 0, haze = 0, shine = 0, dropX = 0, dropY = 0, lightX = 0, lightY = 0;
    };
    std::vector<Run> runs(1);
    runs[0].s = s;
    std::vector<std::size_t> runOf;                // у каждого куска
    for (const letters::Piece &p : l.pieces) {
        const std::string key = p.look.style.empty() ? std::string() : p.look.style + p.look.color;
        std::size_t n = 0;
        while (n < runs.size() && runs[n].style != key) ++n;
        if (n == runs.size()) { runs.emplace_back(); runs[n].style = key; runs[n].s = core::letterStyle(s, p.look); runs[n].own = core::ownGradient(p.look); }
        runOf.push_back(n);
    }
    const auto spread_ = [](double percent) { return std::clamp(percent / 100, 0., 1.) * .98; };
    const double fine = .04 / std::max({1., sx, sy});
    static const std::string usual;
    const auto tone = [&](std::size_t piece) -> const std::string & { return runs[runOf[piece]].own ? usual : l.pieces[piece].look.color; };
    const auto colorFor = [&](const letters::Letter &x) -> const std::string & { const auto *one = spell.of(x.at); return one && !one->tint.empty() ? one->tint : tone(std::size_t(x.piece)); };
    for (std::size_t n = 0; n < runs.size(); ++n) {
    Run &now = runs[n];
    const core::CueStyle &look_ = now.s;
    std::vector<Group> &groups = now.groups;
    std::vector<Segment> &all = now.all;
    const auto group = [&](const std::string &c) { if (std::none_of(groups.begin(), groups.end(), [&](const Group &g) { return g.color == c; })) groups.push_back({c}); };
    if (m_figure) groups.push_back({});
    for (std::size_t i = 0; i < l.pieces.size(); ++i) if (runOf[i] == n) group(tone(i));
    for (const letters::Letter &x : l.letters) if (runOf[std::size_t(x.piece)] == n) group(colorFor(x));
    std::stable_sort(groups.begin(), groups.end(), [](const Group &a, const Group &b) { return a.color.empty() > b.color.empty(); });    // слова своего цвета — поверх
    letters::Bounds &ink = now.ink, &rest = now.rest;                     // rest — где буквы стоят без анимации: от него градиент, чтобы не плыл
    for (Group &g : groups) {
        g.first = UINT(all.size());
        const auto add = [&](const letters::Contours &c) {
            if (c.empty()) return;
            const std::size_t first = all.size();
            segments(c, k, fine / swell, all, bow);
            if (all.size() == first) return;
            const float *at = all[first].box;
            const letters::Bounds b = arched ? letters::Bounds{at[0] / k, at[1] / k, at[2] / k, at[3] / k} : letters::boundsOf(c);
            ink = both(ink, b);
            g.ink = both(g.ink, b);
            // Все контуры — в одну сторону: где буквы разных шрифтов или бока перекрываются, дыр нет
            double area = 0;
            for (std::size_t i = first; i < all.size(); ++i) area += double(all[i].a[0]) * all[i].b[1] - double(all[i].b[0]) * all[i].a[1];
            if (area < 0) for (std::size_t i = first; i < all.size(); ++i) for (int j = 0; j < 2; ++j) std::swap(all[i].a[j], all[i].b[j]);
        };
        if (m_figure && m_figure->shape) {
            letters::Contours c = *m_figure->shape;
            for (letters::Point &q : c.points) q = {l.frame.left + q.x * (l.frame.right - l.frame.left), l.frame.top + q.y * (l.frame.bottom - l.frame.top)};
            add(c);
        }
        for (const letters::Letter &x : l.letters) if (runOf[std::size_t(x.piece)] == n && colorFor(x) == g.color) {
            const Moved::One *one = spell.of(x.at);
            letters::Contours c;
            c.add(*x.face->outline(x.glyph), x.px, x.x, x.y);
            if (one && !c.empty()) {
                if (!arched) rest = both(rest, letters::boundsOf(c));
                else {
                    std::vector<Segment> still;
                    segments(c, k, .5, still, bow);
                    if (!still.empty()) { const float *at = still[0].box; rest = both(rest, {at[0] / k, at[1] / k, at[2] / k, at[3] / k}); }
                }
                if (!one->seen) continue;
                if (!one->still) for (letters::Point &q : c.points) q = one->turn(q.x, q.y);
            }
            add(c);
        }
        for (std::size_t i = 0; i < l.pieces.size(); ++i) if (const letters::Piece &p = l.pieces[i]; runOf[i] == n && tone(i) == g.color) {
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
    const UINT plain = now.plain = UINT(all.size());
    const bool one_ = core::drawn(look_.outline), outlined = core::strokesWide(look_) > 0;
    // Обводка снаружи края, на нём или внутри букв
    const double firstIn = one_ ? look_.outline.width * u * look_.outline.place / 2 : 0;
    const double firstLine = one_ ? look_.outline.width * u - firstIn : 0, line = firstLine + (core::strokesWide(look_) - (one_ ? look_.outline.width : 0)) * u, drop = look_.shadowShift * u, haze = look_.shadowBlur * u, shine = look_.glowWidth * u;
    const bool shadowed = look_.shadow && (drop > 0 || haze > 0) && !all.empty(), shining = look_.glow && look_.glowPower > 0 && shine > 0 && !all.empty();

    // Тень падает от света; «Сдвиг» — как при 45°: так он записан у прежних проектов
    const double dropX = -std::cos(look_.shadowAngle * kPi / 180) * std::sqrt(2.) * drop, dropY = -std::sin(look_.shadowAngle * kPi / 180) * std::sqrt(2.) * drop;
    // Бока объёма: всё, что буквы заметают, уходя от света. Точно, без ступенек: у каждого отрезка — свой четырёхугольник
    const double sunAt = look_.light * kPi / 180, lightX = std::cos(sunAt), lightY = std::sin(sunAt), depth = look_.volumeDepth * u;
    const bool deep = look_.volume && depth > 0 && plain;
    letters::Bounds &form = now.form;
    form = ink;                    // от чего тень и сияние: буквы вместе с боками
    if (deep) {
        const float dx = float(-lightX * depth * k), dy = float(-lightY * depth * k);
        form = both(ink, {ink.left + dx / k, ink.top + dy / k, ink.right + dx / k, ink.bottom + dy / k});
        all.reserve(std::size_t(plain) * 5);
        for (UINT i = 0; i < plain; ++i) {
            const Segment e = all[i];
            const float ax = e.a[0], ay = e.a[1], bx = e.b[0], by = e.b[1], turn = (bx - ax) * dy - (by - ay) * dx;
            if (turn == 0) continue;
            const float box[4]{std::min({ax, bx, ax + dx, bx + dx}), std::min({ay, by, ay + dy, by + dy}), std::max({ax, bx, ax + dx, bx + dx}), std::max({ay, by, ay + dy, by + dy})};
            const float at[4][2]{{ax, ay}, {bx, by}, {bx + dx, by + dy}, {ax + dx, ay + dy}};
            for (int j = 0; j < 4; ++j) {
                const float *p = at[turn > 0 ? j : (j + 1) % 4], *q = at[turn > 0 ? (j + 1) % 4 : j];
                all.push_back({{p[0], p[1]}, {q[0], q[1]}, {box[0], box[1], box[2], box[3]}});
            }
        }
    }
    now.full = UINT(all.size());
    now.one = one_; now.outlined = outlined; now.shadowed = shadowed; now.shining = shining; now.deep = deep;
    now.firstIn = firstIn; now.firstLine = firstLine; now.line = line; now.drop = drop; now.haze = haze; now.shine = shine;
    now.dropX = dropX; now.dropY = dropY; now.lightX = lightX; now.lightY = lightY;
    }
    // Градиент строки тянется по всей надписи, даже если часть букв — со своим видом
    if (runs.size() > 1) {
        letters::Bounds whole;
        for (const Run &w : runs) whole = both(whole, w.rest);
        for (Run &w : runs) if (!w.own) w.rest = whole;
    }
    std::vector<Segment> all;                      // плашка и маркеры
    double line = 0, reach = 0;                    // самая широкая обводка и самая дальняя тень
    bool shadowed = false;
    for (const Run &w : runs) { line = std::max(line, w.line); if (w.shadowed) { shadowed = true; reach = std::max(reach, w.drop); } }

    // Плашка и маркеры на изгибе — тоже контуры
    const double pad = s.boxPad * u;
    const letters::Bounds back = grown(leaf_.frame, pad, pad * .45);        // у картинки — по видимой части
    struct Card { UINT first, count; Rgba color; double alpha; };
    std::vector<Card> cards;
    letters::Bounds under_;                        // сколько они займут
    if (arched) {
        const auto card = [&](const letters::Bounds &b, double r, const Rgba &c, double alpha) {
            const std::size_t first = all.size();
            segments(pill(b, r, r), k, fine / swell, all, bow);
            if (all.size() == first) return;
            const float *at = all[first].box;
            under_ = both(under_, {at[0] / k, at[1] / k, at[2] / k, at[3] / k});
            cards.push_back({UINT(first), UINT(all.size() - first), c, alpha});
        };
        if (s.box) card(back, s.boxRadius * u, colorOf(s.boxColor), s.boxOpacity / 100);
        for (std::size_t i = 0; i < l.pieces.size(); ++i) for (const Moved::Span &z : spell.spans[i]) if (const letters::Piece &p = l.pieces[i]; !p.look.back.empty()) {
            const letters::Bounds b = markOf(p, z.left, z.right);
            card(b, (b.bottom - b.top) * .12, colorOf(p.look.back), 1);
        }
    }

    // Сколько холста займёт
    letters::Bounds need;
    for (const Run &w : runs) {
    if (w.form.empty()) continue;
    const double line = w.line, haze = w.haze;
    const letters::Bounds &form = w.form;
    need = both(need, grown(form, line, line));
    if (w.shadowed) { letters::Bounds q = grown(form, line + haze * 2.5 + 2, line + haze * 2.5 + 2); q = {q.left + w.dropX, q.top + w.dropY, q.right + w.dropX, q.bottom + w.dropY}; need = both(need, q); }
    if (w.shining) need = both(need, grown(form, line + w.shine * 2.2 + 2, line + w.shine * 2.2 + 2));
    }
    if (!cards.empty()) need = both(need, under_);
    if (s.box && !arched) need = both(need, back);
    if (!arched) for (const letters::Piece &p : l.pieces) if (!p.look.back.empty()) need = both(need, grown({p.x, p.base - p.metrics.up, p.x + p.width, p.base + p.metrics.down}, p.px * .2, p.px * .2));
    letters::Bounds faces;                         // где эмодзи до изгиба
    for (const letters::Emoji &e : l.emojis) {
        const Moved::One *one = spell.of(e.at);
        const letters::Bounds b{e.x - e.px * .2, e.base - e.px * 1.3, e.x + e.width + e.px * .2, e.base + e.px * .5};
        if (one && !one->seen) continue;
        const letters::Bounds q = one ? moved(b, one->turn) : b;
        faces = both(faces, q);
        if (!arched) { need = both(need, q); continue; }
        constexpr int n = 8;
        for (int i = 0; i < n * n; ++i) {
            const letters::Bounds part{q.left + (q.right - q.left) * (i % n) / n, q.top + (q.bottom - q.top) * (i / n) / n, q.left + (q.right - q.left) * (i % n + 1) / n, q.top + (q.bottom - q.top) * (i / n + 1) / n};
            need = both(need, moved(part, bow));
        }
    }
    if (mist > 0 && !need.empty()) need = grown(need, mist * 3, mist * 3);
    if (need.empty()) { r.layer = {}; return true; }
    const letters::Bounds seen = moved({need.left * k, need.top * k, need.right * k, need.bottom * k}, t);
    // За краем кадра — столько, сколько нужно тени, которая оттуда падает
    const int beyond = (shadowed ? int(std::ceil(reach * k * 1.5 * std::max({1., sx * m.scale * grown_, sy * m.scale * grown_}))) + 2 : 0) + int(std::ceil(mist * shown * 3));
    const D3D11_RECT open = onSheet ? D3D11_RECT{-20000, -20000, 20000, 20000} : clip;        // лист нужен целиком
    const int x0 = std::max(int(open.left) - beyond, int(std::floor(std::max(seen.left, -1e6))) - 1), y0 = std::max(int(open.top) - beyond, int(std::floor(std::max(seen.top, -1e6))) - 1);
    const int x1 = std::min(int(open.right) + beyond, int(std::ceil(std::min(seen.right, 1e6))) + 1), y1 = std::min(int(open.bottom) + beyond, int(std::ceil(std::min(seen.bottom, 1e6))) + 1);
    if (x0 >= x1 || y0 >= y1 || x0 >= open.right || y0 >= open.bottom || x1 <= open.left || y1 <= open.top) { r.layer = {}; return true; }
    r.x = x0;
    r.y = y0;
    // Каждый кадр — другой размер: ступенями, чтобы не заводить картинку заново
    const int step = r.moves ? 128 : 1, W = std::min((x1 - x0 + step - 1) / step * step, 16384), H = std::min((y1 - y0 + step - 1) / step * step, 16384);
    Plate &paper = onSheet ? m_flat : r.layer;
    if (!plate(paper, W, H, DXGI_FORMAT_R16G16B16A16_FLOAT, onSheet)) return false;
    const float clear[4]{};
    m_context->ClearRenderTargetView(paper.target.Get(), clear);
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
        fill(paper, m_paint.Get(), m_over.Get(), q, {});
    };
    for (const Card &c : cards) {
        if (!plate(m_group, W, H, DXGI_FORMAT_R32_FLOAT)) return false;
        contour(m_group, false, look, c.first, c.count);
        Look q = look;
        q.dots = 1;
        put(q.color[0], c.color, c.alpha);
        fill(paper, m_paint.Get(), m_over.Get(), q, {m_group.view.Get()});
    }
    if (s.box && !arched) rect(back, s.boxRadius * u, s.boxRadius * u, colorOf(s.boxColor), s.boxOpacity / 100);
    if (!arched) for (std::size_t i = 0; i < l.pieces.size(); ++i) for (const Moved::Span &z : spell.spans[i]) if (const letters::Piece &p = l.pieces[i]; !p.look.back.empty()) {
        const letters::Bounds b = markOf(p, z.left, z.right);
        rect(b, (b.bottom - b.top) * .12, (b.bottom - b.top) * .12, colorOf(p.look.back), 1);
    }

    for (const Run &w : runs) {
        if (w.all.empty()) continue;
        if (!load(w.all)) return false;
        const core::CueStyle &look_ = w.s;
        const std::vector<Group> &groups = w.groups;
        const letters::Bounds &ink = w.ink, &rest = w.rest, &form = w.form;
        const UINT plain = w.plain, full = w.full;
        const bool one_ = w.one, outlined = w.outlined, deep = w.deep;
        const double firstIn = w.firstIn, firstLine = w.firstLine, line = w.line, haze = w.haze, shine = w.shine, dropX = w.dropX, dropY = w.dropY, lightX = w.lightX, lightY = w.lightY;
        // ---- сияние
        if (w.shining) {
            Look q = look;
            const double part = spread_(look_.glowSpread), a = shine * k * (1 - part), b = (line + shine * part) * k, tiny = std::max({1., a / 5, b / 30}), power = look_.glowPower / 100;
            q.mode = 3;
            put(q.color[0], colorOf(look_.glowColor));
            if (!soft(full, form, k, a, b, tiny, a * 2.2 + b + 2, std::max(1, int(even(a / tiny * .55))), .6 + power * 2.6, std::min(1., .25 + power), q)) return false;
            fill(paper, m_paint.Get(), m_over.Get(), q, {nullptr, nullptr, m_softs[0].view.Get(), nullptr});
        }
        // ---- буквы целиком и расстояние до них. Толстой обводке расстояние хватает мельче
        const double b = line * k, less = std::max(1., std::floor(b * most / (quick ? 8 : 32)));
        if (!plate(m_cover, W, H, DXGI_FORMAT_R32_FLOAT)) return false;
        contour(m_cover, false, look, 0, plain);
        Look wide = look;
        wide.less = float(less);
        wide.reach = float(std::max(b, firstIn * k) + 2 * less / std::max(least, 1e-3) + 1);
        if (outlined) {
            if (!plate(m_near, int(std::ceil(W / less)), int(std::ceil(H / less)), DXGI_FORMAT_R32_FLOAT)) return false;
            contour(m_near, true, wide, 0, plain, less);
        }
        // ---- тень
        if (w.shadowed) {
            Look q = wide;
            const Rgba c = colorOf(look_.shadowColor);
            put(q.color[0], c);
            const double dx = (t.a * dropX + t.c * dropY) * k, dy = (t.b * dropX + t.d * dropY) * k;
            if (haze > 0) {
                const double part = spread_(look_.shadowSpread), a = haze * k * (1 - part), thick = (line + haze * part) * k, tiny = std::max({1., a / 4, thick / 30});
                q.mode = 3;
                if (!soft(full, form, k, a, thick, tiny, a * 2.5 + thick + 2, std::max(1, int(even(a / tiny * .5))), 1, 1, q)) return false;
                q.softAt[0] += float(dropX * k);
                q.softAt[1] += float(dropY * k);
                fill(paper, m_paint.Get(), m_over.Get(), q, {nullptr, nullptr, m_softs[0].view.Get(), nullptr});
            } else {
                q.mode = 2;
                q.power = float(b);
                if (std::abs(dx - std::round(dx)) < 1e-3 && std::abs(dy - std::round(dy)) < 1e-3 && !deep) {
                    q.shift[0] = float(std::round(dx));
                    q.shift[1] = float(std::round(dy));
                    fill(paper, m_paint.Get(), m_over.Get(), q, {m_cover.view.Get(), m_near.view.Get(), nullptr, nullptr});
                } else {                           // не на целую точку: силуэт заново на своём месте, иначе край мылится
                    Look own = q;
                    own.toX[2] += float(dx);
                    own.toY[2] += float(dy);
                    if (!plate(m_group, W, H, DXGI_FORMAT_R32_FLOAT) || (outlined && !plate(m_far, m_near.w, m_near.h, DXGI_FORMAT_R32_FLOAT))) return false;
                    contour(m_group, false, own, 0, full);
                    if (outlined) contour(m_far, true, own, 0, full, less);
                    fill(paper, m_paint.Get(), m_over.Get(), q, {m_group.view.Get(), m_far.view.Get(), nullptr, nullptr});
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
        const double inked = paint(inkLook, look_.gradient, look_.color, rest), thin = m_figure ? (m_figure->glass ? 0 : 1) : inked;
        // ---- бока, обводки от дальней к ближней. Под полупрозрачными буквами их не видно
        if (deep) {
            Look q = wide;
            q.mode = 1;
            q.power = float(b);
            q.part = thin < 1;
            q.dots = 1;
            put(q.color[0], colorOf(look_.volumeColor));
            if (!plate(m_group, W, H, DXGI_FORMAT_R32_FLOAT) || (outlined && !plate(m_far, m_near.w, m_near.h, DXGI_FORMAT_R32_FLOAT))) return false;
            contour(m_group, false, look, 0, full);
            if (outlined) contour(m_far, true, wide, 0, full, less);
            fill(paper, m_paint.Get(), m_over.Get(), q, {m_group.view.Get(), m_far.view.Get(), nullptr, nullptr, m_cover.view.Get()});
        }
        Look ring = wide;
        ring.mode = 1;
        ring.part = thin < 1;                      // полупрозрачные буквы: обводка только снаружи
        const double clear_ = one_ ? paint(ring, look_.outline.gradient, look_.outline.color, grown(rest, firstLine, firstLine)) : 1;
        const auto stroke = [&](const Look &q) { fill(paper, m_paint.Get(), m_over.Get(), q, {m_cover.view.Get(), m_near.view.Get(), nullptr, nullptr, m_cover.view.Get()}); };
        std::vector<Look> outer;
        bool through = clear_ < 1;                 // ближняя прозрачна: дальняя сквозь неё не видна
        double edge = firstLine;
        for (int i = 1; i < core::strokeCount(look_); ++i) if (const core::Outline &o = *core::strokeAt(look_, i); core::drawn(o)) {
            Look q = wide;
            q.mode = 1;
            q.part = ring.part;
            if (through) q.plus = float(edge * k);
            edge += o.width * u;
            q.power = float(edge * k);
            through = paint(q, o.gradient, o.color, grown(rest, edge, edge)) < 1 || through;
            outer.push_back(q);
        }
        for (auto i = outer.rbegin(); i != outer.rend(); ++i) stroke(*i);
        if (firstLine > 0) { ring.power = float(firstLine * k); stroke(ring); }
        // ---- эффекты на самих буквах
        if (look_.innerGlow && look_.innerGlowPower > 0 && look_.innerGlowWidth > 0) {
            if (!melt(m_glowed, plain, ink, k, look_.innerGlowWidth * u * k / 2, 0, inkLook, 0)) return false;
            tint(inkLook.glowed, colorOf(look_.innerGlowColor), look_.innerGlowPower / 100);
            inkLook.glowOn = look_.innerGlowCenter ? 2 : 1;
            inkLook.choke[0] = float(1 / (1 - spread_(look_.innerGlowChoke)));
        }
        if (look_.innerShadow && (look_.innerShadowShift > 0 || look_.innerShadowBlur > 0)) {
            const double from_ = (look_.innerShadowOwn ? look_.innerShadowAngle : look_.light) * kPi / 180, dx = -std::cos(from_) * look_.innerShadowShift * u * k, dy = -std::sin(from_) * look_.innerShadowShift * u * k;
            inkLook.choke[1] = float(1 / (1 - spread_(look_.innerShadowChoke)));
            tint(inkLook.shaded, colorOf(look_.innerShadowColor), 1);
            if (look_.innerShadowBlur > 0) {
                if (!melt(m_shaded, plain, ink, k, look_.innerShadowBlur * u * k / 2, 0, inkLook, 1)) return false;
                inkLook.innerAt[1][0] += float(dx);
                inkLook.innerAt[1][1] += float(dy);
                inkLook.shadeOn = 1;
            } else {
                Look own = look;
                own.toX[2] += float(t.a * dx + t.c * dy);
                own.toY[2] += float(t.b * dx + t.d * dy);
                if (!plate(m_shaded, W, H, DXGI_FORMAT_R32_FLOAT)) return false;
                contour(m_shaded, false, own, 0, plain);
                inkLook.shadeOn = 2;
            }
        }
        if (look_.bevel && look_.bevelSize > 0) {
            const double size = look_.bevelSize * u * k;
            if (!melt(m_height, plain, ink, k, std::max(.7, look_.bevelSoft) * u * k, size, inkLook, 2)) return false;
            tint(inkLook.lighted, colorOf(look_.bevelLight), 1);
            tint(inkLook.darkened, colorOf(look_.bevelDark), 1);
            const double high_ = std::clamp(look_.bevelHigh, 5., 85.) * kPi / 180;     // обычно 30°, как в Photoshop
            inkLook.sun[0] = float(lightX * std::cos(high_));
            inkLook.sun[1] = float(lightY * std::cos(high_));
            inkLook.sun[2] = float(std::sin(high_));
            inkLook.sun[3] = float((look_.bevelDown ? -1 : 1) * look_.bevelDepth / 100 * .4 * size);
            inkLook.bevelOn = 1;
        }
        for (const Group &g : groups) {
            const Plate *from = &m_cover;
            if (!g.count || (m_figure && !m_skin)) continue;   // сама картинка ложится сверху
            if (m_skin) {
                Look q = inkLook;
                q.mode = 5;
                fill(paper, m_paint.Get(), m_over.Get(), q, {m_cover.view.Get(), nullptr, nullptr, m_skin->view.Get(), nullptr, m_glowed.view.Get(), m_shaded.view.Get(), m_height.view.Get()});
                continue;
            }
            if (groups.size() > 1) {
                const letters::Bounds z = moved({g.ink.left * k, g.ink.top * k, g.ink.right * k, g.ink.bottom * k}, t);
                m_part = D3D11_RECT{std::max(0L, LONG(std::floor(z.left)) - x0 - 2), std::max(0L, LONG(std::floor(z.top)) - y0 - 2), LONG(std::clamp(std::ceil(z.right) - x0 + 2, 0., 16384.)), LONG(std::clamp(std::ceil(z.bottom) - y0 + 2, 0., 16384.))};
                if (!plate(m_group, W, H, DXGI_FORMAT_R32_FLOAT)) return false;
                contour(m_group, false, look, g.first, g.count);
                from = &m_group;
            }
            Look q = inkLook;
            if (!g.color.empty()) { q.dots = 1; put(q.color[0], colorOf(g.color, colorOf(look_.color).a)); }
            q.mode = 0;
            fill(paper, m_paint.Get(), m_over.Get(), q, {from->view.Get(), nullptr, nullptr, nullptr, nullptr, m_glowed.view.Get(), m_shaded.view.Get(), m_height.view.Get()});
            m_part.reset();
        }
        if (firstIn > 0) {                         // часть обводки внутри букв — поверх их краски
            Look q = wide;
            paint(q, look_.outline.gradient, look_.outline.color, grown(rest, firstLine, firstLine));
            q.mode = 6;
            q.power = float(firstIn * k);
            fill(paper, m_paint.Get(), m_over.Get(), q, {m_cover.view.Get(), m_near.view.Get(), nullptr, nullptr});
        }
    }
    if (!faces.empty() && arched) {                // эмодзи на изгибе — листом: нарисованы ровно, потом согнуты
        const double fk = std::min({k * std::min(swell, 3.), 8000 / (faces.right - faces.left), 8000 / (faces.bottom - faces.top)});
        const int fx = int(std::floor(faces.left * fk)), fy = int(std::floor(faces.top * fk)), fw = int(std::ceil(faces.right * fk)) - fx + 1, fh = int(std::ceil(faces.bottom * fk)) - fy + 1;
        if (!plate(m_colored, fw, fh, DXGI_FORMAT_B8G8R8A8_UNORM) || !plate(m_leaf, fw, fh, DXGI_FORMAT_B8G8R8A8_UNORM, true)) return false;
        const Rgba c = colorOf(s.color);
        const UINT rgb = UINT(std::lround(c.r * 255)) << 16 | UINT(std::lround(c.g * 255)) << 8 | UINT(std::lround(c.b * 255));
        Look flat{};
        put(flat.toX, flat.toY, Turn{});
        flat.area[0] = float(fx); flat.area[1] = float(fy); flat.area[2] = float(fw); flat.area[3] = float(fh);
        if (emojis(l, spell, flat, m_colored, rgb, float(c.a), fk)) {
            m_context->OMSetRenderTargets(0, nullptr, nullptr);
            m_context->CopySubresourceRegion(m_leaf.texture.Get(), 0, 0, 0, 0, m_colored.texture.Get(), 0, nullptr);
            m_context->GenerateMips(m_leaf.view.Get());
            const int across = std::clamp(int(fw / 8), 8, 128), down = std::clamp(int(fh / 8), 8, 128);
            std::vector<Node> nodes;
            nodes.reserve(std::size_t(across + 1) * (down + 1));
            for (int j = 0; j <= down; ++j) for (int i = 0; i <= across; ++i) {
                const float gu = float(i) / across, gv = float(j) / down;
                const letters::Point q = bow((fx + gu * fw) / fk, (fy + gv * fh) / fk), p = t(q.x * k, q.y * k);
                nodes.push_back({{gu, gv}, {0, 0}, {float((p.x - x0) * 2 / W - 1), float(1 - (p.y - y0) * 2 / H), 0, 1}});
            }
            if (!leaf(paper, m_leaf, nodes, across, down, Look{}, m_fine.Get())) return false;
        }
    } else if (!faces.empty()) {
        if (!plate(m_colored, W, H, DXGI_FORMAT_B8G8R8A8_UNORM)) return false;
        const Rgba c = colorOf(s.color);
        const UINT rgb = UINT(std::lround(c.r * 255)) << 16 | UINT(std::lround(c.g * 255)) << 8 | UINT(std::lround(c.b * 255));
        if (emojis(l, spell, look, m_colored, rgb, float(c.a), k)) {
            Look q{};
            q.power = 1;
            fill(paper, m_stamp.Get(), m_over.Get(), q, {nullptr, nullptr, nullptr, m_colored.view.Get()});
        }
    }
    if (s.wear > 0) {                              // стёрта вся краска: и обводка, и тень, и плашка
        Look q = look;
        q.kind = s.wearSeed > 0 ? s.wearSeed : 1;
        q.scale = float(1 / k);
        q.shape[0] = float(l.frame.left);
        q.shape[1] = float(l.frame.top);
        q.half = float(s.size * u);                // кегль стиля, не подобранный под рамку
        q.power = float(-.15 + std::clamp(s.wear, 0., 100.) / 100 * .75);
        fill(paper, m_worn.Get(), m_keep.Get(), q, {});
    }
    const auto foggy = [&](const Plate &p, double by) { return mist <= 0 || this->haze(p, std::max(.3, mist * by)); };
    const bool before = !onSheet || bent || tilted;
    if (before && !foggy(paper, k)) return false;     // у надписи с сеткой размытие — до сетки, а у той, что едет за маской, — до её перспективы
    Look curtain = look;
    const bool half = m.open < 1;
    if (half) {                                    // шторка: видна только открытая полоса, она лежит и крутится вместе с надписью
        const double more = (s.size * .25 + line / u + (s.shadow ? s.shadowShift * std::max(std::abs(std::cos(s.shadowAngle * kPi / 180)), std::abs(std::sin(s.shadowAngle * kPi / 180))) * std::sqrt(2.) : 0)) * u;
        const letters::Bounds whole = grown(spread, more, more);
        const letters::Bounds b = opened(whole, m);
        curtain.mode = 4;
        curtain.shape[0] = float(b.left * shown); curtain.shape[1] = float(b.top * shown); curtain.shape[2] = float(b.right * shown); curtain.shape[3] = float(b.bottom * shown);
        curtain.color[0][0] = curtain.color[0][1] = curtain.color[0][2] = curtain.color[0][3] = 1;
        if (!onSheet) fill(paper, m_paint.Get(), m_keep.Get(), curtain, {});
    }
    if (!onSheet) return true;
    if (!half) curtain.mode = 0;
    // Узлы листа: у сетки — по краям рамки и линиям, между ними часто; одной перспективе хватает углов
    std::vector<double> xs{(x0 + .5) / k, (x0 + W - .5) / k}, ys{(y0 + .5) / k, (y0 + H - .5) / k};
    if (bent) {
        const auto lines = [&](std::vector<double> &to, const std::vector<double> &knots, double from, double size) {
            std::vector<double> marks = to;
            for (const double q : knots) if (const double at = from + q * size; at > to.front() && at < to.back()) marks.push_back(at);
            std::sort(marks.begin(), marks.end());
            to = {marks.front()};
            for (std::size_t i = 1; i < marks.size(); ++i) {
                const int n = std::clamp(int(std::ceil((marks[i] - marks[i - 1]) * shown / 8)), 1, 128);
                for (int j = 1; j <= n; ++j) to.push_back(marks[i - 1] + (marks[i] - marks[i - 1]) * j / n);
            }
        };
        lines(xs, mesh.us, flatFrame.left, flatFrame.wide());
        lines(ys, mesh.vs, flatFrame.top, flatFrame.high());
    }
    std::vector<Node> nodes;
    nodes.reserve(xs.size() * ys.size());
    for (const double y : ys) for (const double x : xs) {
        const core::Spot q = curved(x, y);
        const auto &a = lean.m;
        const double px = (a[0] * q.x + a[1] * q.y + a[2]) * shown, py = (a[3] * q.x + a[4] * q.y + a[5]) * shown, w = lean.depth(q.x, q.y);
        const double X = there.a * px + there.c * py + there.x * w, Y = there.b * px + there.d * py + there.y * w;
        const auto &z = after.m;
        nodes.push_back({{float((x * k - x0) / W), float((y * k - y0) / H)}, {float(q.x * shown), float(q.y * shown)},
                         {float(z[0] * X + z[1] * Y + z[2] * w), float(z[3] * X + z[4] * Y + z[5] * w), 0, float(z[6] * X + z[7] * Y + z[8] * w)}});
    }
    return sheet(r, nodes, int(xs.size()) - 1, int(ys.size()) - 1, curtain, clip, int(std::ceil(mist * shown * 3))) && (before || !r.layer.texture || foggy(r.layer, shown));
}

#pragma warning(pop)

bool Captions::press(ID3D11RenderTargetView *target, ID3D11ShaderResourceView *layer, int x, int y, const D3D11_RECT &at, double power, int blend) {
    Look l{};
    l.area[0] = float(x);
    l.area[1] = float(y);
    l.power = float(power);
    Plate to;
    to.target = target;
    const D3D11_VIEWPORT v{float(at.left), float(at.top), float(at.right - at.left), float(at.bottom - at.top), 0, 1};
    if (blend > 0) {                             // цвет под надписью — отдельной копией: себя картинка читать не может
        Com<ID3D11Resource> all;
        Com<ID3D11Texture2D> whole;
        target->GetResource(&all);
        if (!ok(all.As(&whole))) return false;
        D3D11_TEXTURE2D_DESC d;
        whole->GetDesc(&d);
        if (!plate(m_back, int(at.right - at.left), int(at.bottom - at.top), d.Format)) return false;
        m_context->OMSetRenderTargets(0, nullptr, nullptr);
        const D3D11_BOX box{UINT(at.left), UINT(at.top), 0, UINT(at.right), UINT(at.bottom), 1};
        m_context->CopySubresourceRegion(m_back.texture.Get(), 0, 0, 0, 0, whole.Get(), 0, &box);
        l.kind = blend;
        l.shift[0] = float(at.left);
        l.shift[1] = float(at.top);
        begin(to, m_allV.Get(), m_blended.Get(), nullptr, l, &v);
        m_context->PSSetShaderResources(2, 1, m_back.view.GetAddressOf());
    } else begin(to, m_allV.Get(), m_stamp.Get(), blend < 0 ? nullptr : m_over.Get(), l, &v);
    m_context->PSSetShaderResources(3, 1, &layer);
    m_context->Draw(4, 0);
    ID3D11ShaderResourceView *none[2]{};
    m_context->PSSetShaderResources(2, 2, none);
    ID3D11RenderTargetView *off = nullptr;
    m_context->OMSetRenderTargets(1, &off, nullptr);
    return true;
}

bool Captions::draw(ID3D11RenderTargetView *target, const D3D11_RECT &frame, int targetW, int targetH, const core::RichText &t, const core::CueStyle &s, int frameW, int frameH, const core::Motion &m, bool moves, const core::Ride *ride) {
    const D3D11_RECT seen{std::max(0L, frame.left), std::max(0L, frame.top), std::min(LONG(targetW), frame.right), std::min(LONG(targetH), frame.bottom)};
    if (!target || !m_fonts) return false;
    const double part = std::clamp(s.opacity / 100, 0., 1.) * std::clamp(m.alpha, 0., 1.);
    if (part <= 0 || seen.left >= seen.right || seen.top >= seen.bottom || frameW <= 0) return true;
    std::string key = std::to_string(m_fonts->version()) + ' ';
    for (const long long v : {(long long)frame.left, (long long)frame.top, (long long)frame.right, (long long)frame.bottom, (long long)targetW, (long long)targetH, (long long)frameW, (long long)frameH}) key += std::to_string(v) + ' ';
    key += t.text;
    key += '\n';
    if (!t.words.empty()) core::toJson(t.words).dump(key);
    core::CueStyle solid = s;
    solid.opacity = 100;
    solid.blend = 0;
    core::toJson(solid).dump(key);
    core::Motion same = m;
    same.alpha = 1;
    if (!same.still()) {
        moves = true;
        for (const double v : {m.scale, m.dx, m.dy, m.turn, m.blur, m.open, m.value, m.glow, double(m.from), double(m.spell)}) { char b[32]; std::snprintf(b, sizeof b, " %.9g", v); key += b; }
    }
    if (ride && ride->still()) ride = nullptr;
    if (ride) { key += ride->level ? " за маской" : " за маской в перспективе"; for (const double v : ride->plane.m) { char b[32]; std::snprintf(b, sizeof b, " %.9g", v); key += b; } }
    if (moves && m_hurry && (!s.corners.isNull() || !s.mesh.isNull() || (ride && !ride->level))) key += " быстро";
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
        else if (!make(n, t.text, l, s, m, frame, seen, double(frame.right - frame.left) / frameW, ride)) return false;
        n.key = std::move(key);
        m_ready.push_front(std::move(n));
    } else m_ready.splice(m_ready.begin(), m_ready, r);
    const Ready &now = m_ready.front();
    if (!now.layer.texture) return true;
    // Только место надписи, и не дальше края кадра
    const D3D11_RECT at{std::max(seen.left, LONG(now.x)), std::max(seen.top, LONG(now.y)), std::min(seen.right, LONG(now.x + now.layer.w)), std::min(seen.bottom, LONG(now.y + now.layer.h))};
    if (at.left >= at.right || at.top >= at.bottom) return true;
    return press(target, now.layer.view.Get(), now.x, now.y, at, part, s.blend);
}

bool Captions::dress(Composer &composer, const Composer::Image &canvas, const Composer::Image &picture, const Place &place, const Figure &f, const core::CueStyle &s, const core::Motion &m, const std::string &stamp, bool moves) {
    const double part = std::clamp(place.opacity, 0., 1.) * std::clamp(m.alpha, 0., 1.);
    if (!canvas || !picture || part <= 0 || place.size <= 0) return true;
    const bool half = m.open < 1, formed = f.shape && !f.shape->empty(), under = formed && core::dressed(s), over = formed && core::painted(s);
    Place at = place;
    if (!under && !over && !half && m.blur <= 0 && s.wear <= 0 && s.blend <= 0 && !s.bend && s.corners.isNull() && s.mesh.isNull()) { at.opacity = part; composer.add(canvas, picture, at); return true; }
    at.opacity = 1;
    Composer::Image bare = canvas;
    bare.padX = bare.padY = 0;
    const int W = canvas.width - 2 * canvas.padX, H = canvas.height - 2 * canvas.padY;
    // Место картинки — как у Composer::add
    const double fit = std::min(double(W) / picture.showWidth, double(H) / picture.showHeight), u = std::min(W, H) / 1080.;
    double w = picture.showWidth * fit, h = picture.showHeight * fit;
    if (W - w < 2) w = W;
    if (H - h < 2) h = H;
    w *= at.size;
    h *= at.size;
    const double cx = canvas.width / 2. + at.x * u, cy = canvas.height / 2. + at.y * u;
    letters::Laid l;
    l.frame = {cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2};
    l.scale = u;
    ID3D11RenderTargetView *off = nullptr;
    letters::Laid visible;                                 // её видимая часть: по ней и форма
    visible.frame = {l.frame.left + f.seen.left * w, l.frame.top + f.seen.top * h, l.frame.left + f.seen.right * w, l.frame.top + f.seen.bottom * h};
    visible.scale = u;
    const letters::Bounds &z = visible.frame;
    const core::Frame flat{z.left, z.top, z.right, z.bottom};
    const double around = at.turn * kPi / 180, co = std::cos(around), si = std::sin(around);
    const Turn t{co, si, -si, co, cx - co * cx + si * cy, cy - si * cx - co * cy};         // лежит и крутится вместе с картинкой
    // Окно вокруг картинки, как если бы кадр был крупнее в z раз: room — поле, точек кадра
    const auto window = [&](double zoom, double room, double &kx, double &ky) {
        const int bigW = std::max(1, int(std::lround(W * zoom))), bigH = std::max(1, int(std::lround(H * zoom)));
        int ww = std::min(16384, int(std::ceil((w + 2 * room) * zoom)) + 4), hh = std::min(16384, int(std::ceil((h + 2 * room) * zoom)) + 4);
        ww += (ww - bigW) & 1;
        hh += (hh - bigH) & 1;
        Composer::Image i = composer.canvas(ww, hh, true);
        i.padX = (ww - bigW) / 2;
        i.padY = (hh - bigH) / 2;
        kx = double(bigW) / W;
        ky = double(bigH) / H;
        return i;
    };
    // Нарисованное в таком окне — на холст: map — ровная точка кадра → куда она ушла, с глубиной
    const auto warp = [&](const Composer::Image &to, const Composer::Image &from, double kx, double ky, int cells, const std::vector<double> &us, const std::vector<double> &vs, const std::function<std::array<double, 3>(double, double)> &map) {
        m_context->OMSetRenderTargets(1, &off, nullptr);
        if (!plate(m_flat, from.width, from.height, DXGI_FORMAT_R16G16B16A16_FLOAT, true)) return false;
        m_context->CopySubresourceRegion(m_flat.texture.Get(), 0, 0, 0, 0, from.texture.Get(), 0, nullptr);
        m_context->GenerateMips(m_flat.view.Get());
        const auto marks = [&](int size, double k, double middle, const std::vector<double> &knots, double start, double wide) {
            std::vector<double> r{middle - size / 2. / k, middle + size / 2. / k}, all;
            for (const double q : knots) if (const double x = start + q * wide; x > r[0] && x < r[1]) r.push_back(x);
            std::sort(r.begin(), r.end());
            all = {r.front()};
            for (std::size_t i = 1; i < r.size(); ++i) {
                const int n = cells > 1 ? std::clamp(int(std::ceil((r[i] - r[i - 1]) / 8)), 1, cells) : 1;
                for (int j = 1; j <= n; ++j) all.push_back(r[i - 1] + (r[i] - r[i - 1]) * j / n);
            }
            return all;
        };
        const std::vector<double> xs = marks(from.width, kx, cx, us, flat.left, flat.wide()), ys = marks(from.height, ky, cy, vs, flat.top, flat.high());
        std::vector<Node> nodes;
        nodes.reserve(xs.size() * ys.size());
        for (const double y : ys) for (const double x : xs) {
            const auto [X, Y, depth] = map(x, y);
            nodes.push_back({{float(((x - cx) * kx + from.width / 2.) / from.width), float(((y - cy) * ky + from.height / 2.) / from.height)}, {0, 0}, {float(X * 2 / to.width - depth), float(depth - Y * 2 / to.height), 0, float(depth)}});
        }
        Plate p;
        p.target = to.target;
        p.w = to.width;
        p.h = to.height;
        const bool good = leaf(p, m_flat, nodes, int(xs.size()) - 1, int(ys.size()) - 1, Look{}, (cells > 1 ? m_crisp : m_fine).Get());
        m_context->OMSetRenderTargets(1, &off, nullptr);
        return good;
    };
    const auto finish = [&](const Composer::Image &done) {
        if (s.blend > 0) return lay(canvas, done, part, s.blend);
        Place whole;
        whole.opacity = part;
        composer.add(bare, done, whole);
        return SUCCEEDED(m_error);
    };

    // Углы и сетка: всё вместе рисуется ровным, потом ложится на лист. Углы записаны для картинки «Целиком» и растут с ней
    const core::Mesh mesh = s.bend ? core::Mesh() : core::Mesh(s.mesh);
    core::Plane lean;
    const bool folded = mesh.bent() && flat.wide() >= 1 && flat.high() >= 1, leaning = core::perspective(flat, s.corners, u * at.size, lean);
    if (folded || leaning) {
        const auto map = [&](double x, double y) -> std::array<double, 3> {
            if (folded) { const core::Spot q = mesh.at((x - flat.left) / flat.wide(), (y - flat.top) / flat.high()); x = flat.left + q.x * flat.wide(); y = flat.top + q.y * flat.high(); }
            const auto &a = lean.m;
            const double X = leaning ? a[0] * x + a[1] * y + a[2] : x, Y = leaning ? a[3] * x + a[4] * y + a[5] : y, d = leaning ? lean.depth(x, y) : 1;
            return {t.a * X + t.c * Y + t.x * d, t.b * X + t.d * Y + t.y * d, d};
        };
        // Где лист растянут, ровная картинка нужна крупнее
        constexpr int n = 12;
        double most = 1;
        const auto spot = [&](int i, int j) { const auto q = map(flat.left + flat.wide() * i / n, flat.top + flat.high() * j / n); const double d = std::max(1e-3, q[2]); return letters::Point{q[0] / d, q[1] / d}; };
        for (int j = 0; j <= n; ++j) for (int i = 0; i <= n; ++i) {
            const letters::Point p = spot(i, j);
            if (i < n) { const letters::Point q = spot(i + 1, j); most = std::max(most, std::hypot(q.x - p.x, q.y - p.y) / (flat.wide() / n)); }
            if (j < n) { const letters::Point q = spot(i, j + 1); most = std::max(most, std::hypot(q.x - p.x, q.y - p.y) / (flat.high() / n)); }
        }
        const double room = (core::strokesWide(s) + (s.shadow ? s.shadowShift * 1.5 + s.shadowBlur * 2.5 : 0) + (s.glow || m.glow >= 0 ? s.glowWidth * 2.2 : 0) + (s.box ? s.boxPad : 0) + (s.volume ? s.volumeDepth : 0) + m.blur * 3) * u + 2
            + (s.bend ? std::max(w, h) : 0), wide = w + 2 * room, high = h + 2 * room;
        const double zoom = std::clamp(most, .05, std::min(std::sqrt((m_hurry && moves ? 3e6 : 24e6) / (wide * high)), 15000 / std::max(wide, high)));
        double kx, ky;
        const Composer::Image level = window(zoom, room, kx, ky), all = composer.canvas(canvas.width, canvas.height, true);
        if (!level || !all) return false;
        core::CueStyle own = s;
        own.corners = own.mesh = core::Json();
        own.blend = 0;
        Place straight = at;
        straight.x = straight.y = straight.turn = 0;
        core::Motion still = m;
        still.alpha = 1;
        if (!dress(composer, level, picture, straight, f, own, still, stamp.empty() ? stamp : stamp + " лист", moves)) return false;
        return warp(all, level, kx, ky, folded ? 128 : 1, folded ? mesh.us : std::vector<double>{}, folded ? mesh.vs : std::vector<double>{}, map) && finish(all);
    }
    // Изгиб гнёт и контур, и саму картинку одним и тем же
    const core::Mesh arch = letters::bendOf(visible, s);
    const bool arched = arch.bent();
    const auto lie = [&](const Composer::Image &to) {
        if (!arched) { composer.add(to, picture, at); return true; }
        double kx, ky;
        const Composer::Image level = window(std::clamp(std::sqrt(12e6 / std::max(1., w * h)), .05, 1.5), 0, kx, ky);
        if (!level) return false;
        Place straight = at;
        straight.x = straight.y = straight.turn = 0;
        composer.add(level, picture, straight);
        return warp(to, level, kx, ky, 128, {}, {}, [&](double x, double y) -> std::array<double, 3> {
            const core::Spot q = arch.beyond((x - flat.left) / flat.wide(), (y - flat.top) / flat.high());
            const letters::Point p = t(flat.left + q.x * flat.wide(), flat.top + q.y * flat.high());
            return {p.x, p.y, 1};
        });
    };
    Composer::Image all = composer.canvas(canvas.width, canvas.height, true);
    if (!all) return false;
    all.padX = canvas.padX;
    all.padY = canvas.padY;
    // Слой под картинкой или она сама с эффектами: готовый, если такой уже рисовали
    const auto ready = [&](const core::CueStyle &own, const core::Motion &motion, const char *what, const Composer::Image *skin) -> const Ready * {
        std::string key = what + f.key;
        for (const double v : {double(canvas.width), double(canvas.height), u, l.frame.left, l.frame.top, l.frame.right, l.frame.bottom, m.glow}) { char b[32]; std::snprintf(b, sizeof b, " %.9g", v); key += b; }
        core::toJson(own).dump(key);
        if (skin) key += stamp;
        auto r = std::find_if(m_ready.begin(), m_ready.end(), [&](const Ready &x) { return x.key == key; });
        if (r == m_ready.end() || (skin && stamp.empty())) {
            if (r != m_ready.end()) m_ready.erase(r);
            const bool loose = moves || core::animated(s);
            Ready n;
            auto old = m_ready.end();
            if (loose && std::count_if(m_ready.begin(), m_ready.end(), [](const Ready &x) { return x.moves; }) >= kLoose) for (auto i = m_ready.begin(); i != m_ready.end(); ++i) if (i->moves) old = i;
            if (old == m_ready.end() && m_ready.size() >= kKeep) old = std::prev(m_ready.end());
            if (old != m_ready.end()) { n = std::move(*old); m_ready.erase(old); }
            n.moves = loose;
            ++m_made;
            const D3D11_RECT whole{0, 0, canvas.width, canvas.height};
            m_figure = &f;
            m_skin = skin;
            const bool good = make(n, {}, l, own, motion, whole, whole, 1);
            m_figure = nullptr;
            m_skin = nullptr;
            if (!good) return nullptr;
            n.key = std::move(key);
            m_ready.push_front(std::move(n));
        } else m_ready.splice(m_ready.begin(), m_ready, r);
        return &m_ready.front();
    };
    const auto stamped = [&](const Ready &now, const Composer::Image &to, int blend) {
        if (!now.layer.texture) return true;
        const D3D11_RECT seen{std::max(0L, LONG(now.x)), std::max(0L, LONG(now.y)), std::min(LONG(canvas.width), LONG(now.x + now.layer.w)), std::min(LONG(canvas.height), LONG(now.y + now.layer.h))};
        return seen.left >= seen.right || seen.top >= seen.bottom || press(to.target.Get(), now.layer.view.Get(), now.x, now.y, seen, 1, blend);
    };
    core::CueStyle bared = s;                              // чего у картинки в этих слоях не бывает
    bared.turn = at.turn;
    bared.high = bared.wide = 100;
    bared.opacity = 100;
    bared.blend = 0;
    bared.corners = bared.mesh = core::Json();
    bared.wear = 0;
    if (under) {
        core::CueStyle own = bared;
        own.innerGlow = own.innerShadow = own.bevel = false;
        core::Motion glow;
        glow.glow = m.glow;
        const Ready *now = ready(own, glow, "картинка ", nullptr);
        if (!now || !stamped(*now, all, 0)) return false;
    }
    m_context->OMSetRenderTargets(1, &off, nullptr);
    if (over) {
        Composer::Image one = composer.canvas(canvas.width, canvas.height, true);
        if (!one) return false;
        one.padX = canvas.padX;
        one.padY = canvas.padY;
        if (!lie(one)) return false;
        core::CueStyle own = bared;
        own.rings.clear();
        own.outline.on = own.second.on = own.shadow = own.box = own.glow = own.volume = false;
        const Ready *now = ready(own, {}, "поверх картинки ", &one);
        if (!now || !stamped(*now, one, -1)) return false;
        m_context->OMSetRenderTargets(1, &off, nullptr);
        Composer::Image plain_ = all;
        plain_.padX = plain_.padY = one.padX = one.padY = 0;
        composer.add(plain_, one, Place{});
    } else if (!lie(all)) return false;
    Look across{};
    put(across.toX, across.toY, t);
    put(across.inX, across.inY, t.back());
    across.area[2] = float(canvas.width);
    across.area[3] = float(canvas.height);
    across.less = across.lean[0] = across.lean[1] = across.scale = across.half = 1;
    Plate paper;
    paper.target = all.target;
    paper.w = canvas.width;
    paper.h = canvas.height;
    if (s.wear > 0) {                                      // стёрто всё вместе, как у надписи
        Look q = across;
        q.kind = s.wearSeed > 0 ? s.wearSeed : 1;
        q.shape[0] = float(l.frame.left);
        q.shape[1] = float(l.frame.top);
        q.half = float(s.size * u);
        q.power = float(-.15 + std::clamp(s.wear, 0., 100.) / 100 * .75);
        fill(paper, m_worn.Get(), m_keep.Get(), q, {});
        m_context->OMSetRenderTargets(1, &off, nullptr);
    }
    if (half) {
        const double line = (core::strokesWide(s) + (s.shadow ? s.shadowShift * 1.5 + s.shadowBlur * 2.5 : 0) + (s.glow ? s.glowWidth * 2.2 : 0) + (s.box ? s.boxPad : 0) + (s.volume ? s.volumeDepth : 0)) * u;
        const letters::Bounds b = opened(grown(arched ? letters::bentFrame(visible, s) : l.frame, line, line), m);
        Look q = across;
        q.mode = 4;
        q.shape[0] = float(b.left); q.shape[1] = float(b.top); q.shape[2] = float(b.right); q.shape[3] = float(b.bottom);
        q.color[0][0] = q.color[0][1] = q.color[0][2] = q.color[0][3] = 1;
        fill(paper, m_paint.Get(), m_keep.Get(), q, {});
        m_context->OMSetRenderTargets(1, &off, nullptr);
    }
    if (m.blur > 0) all = composer.blur(all, m.blur * std::min(W, H) / std::min(canvas.width, canvas.height));
    return all && finish(all);
}

bool Captions::lay(const Composer::Image &canvas, const Composer::Image &layer, double opacity, int blend) {
    if (!canvas || !layer) return false;
    ID3D11RenderTargetView *off = nullptr;
    m_context->OMSetRenderTargets(1, &off, nullptr);
    return press(canvas.target.Get(), layer.view.Get(), 0, 0, {0, 0, std::min(canvas.width, layer.width), std::min(canvas.height, layer.height)}, opacity, blend) && SUCCEEDED(m_error);
}

bool Captions::tilt(const Composer::Image &canvas, const Composer::Image &layer, const core::Plane &plane) {
    if (!canvas || !layer) return false;
    std::vector<Node> nodes;
    const auto &a = plane.m;
    for (int j = 0; j < 2; ++j) for (int i = 0; i < 2; ++i) {
        const double x = double(i) * layer.width - layer.padX, y = double(j) * layer.height - layer.padY;
        const double X = a[0] * x + a[1] * y + a[2], Y = a[3] * x + a[4] * y + a[5], w = plane.depth(x, y);
        nodes.push_back({{float(i), float(j)}, {0, 0}, {float(X * 2 / canvas.width - w), float(w - Y * 2 / canvas.height), 0, float(w)}});
    }
    Plate to, from;
    to.target = canvas.target;
    to.w = canvas.width;
    to.h = canvas.height;
    from.view = layer.view;
    ID3D11RenderTargetView *off = nullptr;
    m_context->OMSetRenderTargets(1, &off, nullptr);
    const bool r = leaf(to, from, nodes, 1, 1, Look{}, m_fine.Get());
    m_context->OMSetRenderTargets(1, &off, nullptr);
    return r;
}

}  // namespace engine
