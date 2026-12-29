#include "compose.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <DirectXPackedVector.h>
#include "compose_full.h"
#include "compose_convert.h"
#include "compose_weave.h"
#include "compose_resize.h"
#include "compose_turned.h"
#include "compose_copied.h"
#include "compose_drafted.h"
#include "compose_luma.h"
#include "compose_paired.h"
#include "compose_veil.h"

namespace engine {
namespace {
struct ConvertArgs {
    float row[3][4];
    int size[2], chroma[2];
    float sub[2], site[2];
    float unit, alphaUnit;
    int turn, mirror;
    int semi, alpha, light, wide;
    float peak;
    int premultiplied, less, pad;
};
struct WeaveArgs { int lines[2], keep, pad; };
struct ResizeArgs {
    float box[4];
    float scale[2], origin[2];
    int keep[4];
    int offset[2];
    float opacity;
    int axis, last, dither;
    int first[2];                          // первая строка, которая есть в промежуточной картинке
    float invX[4], invY[4];
};
static_assert(sizeof(ConvertArgs) == 128 && sizeof(ResizeArgs) == 112 && sizeof(WeaveArgs) == 16 && sizeof(ConvertArgs) <= Composer::kArgs);
constexpr double kPi = 3.14159265358979323846;

double pq(double nits) {
    const double p = std::pow(nits / 10000, 2610 / 16384.);
    return std::pow((3424 / 4096. + 2413 / 128. * p) / (1 + 2392 / 128. * p), 2523 / 32.);
}
}  // namespace

double fillSize(int w, int h, int frameW, int frameH) {
    const double a = double(frameW) / w, b = double(frameH) / h;
    return std::max(a, b) / std::min(a, b);
}

Composer::Composer(ID3D11Device *device, ID3D11DeviceContext *context) : m_device(device), m_context(context) {
    ok(device->CreateVertexShader(g_full, sizeof g_full, nullptr, &m_full));
    ok(device->CreatePixelShader(g_convert, sizeof g_convert, nullptr, &m_convert));
    ok(device->CreatePixelShader(g_drafted, sizeof g_drafted, nullptr, &m_drafted));
    ok(device->CreatePixelShader(g_weave, sizeof g_weave, nullptr, &m_weave));
    ok(device->CreatePixelShader(g_resize, sizeof g_resize, nullptr, &m_resize));
    ok(device->CreatePixelShader(g_copied, sizeof g_copied, nullptr, &m_copied));
    ok(device->CreatePixelShader(g_turned, sizeof g_turned, nullptr, &m_turned));
    ok(device->CreatePixelShader(g_luma, sizeof g_luma, nullptr, &m_luma));
    ok(device->CreatePixelShader(g_paired, sizeof g_paired, nullptr, &m_paired));
    ok(device->CreatePixelShader(g_veil, sizeof g_veil, nullptr, &m_veil));
    const D3D11_BUFFER_DESC b{kArgs, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE};
    ok(device->CreateBuffer(&b, nullptr, &m_args));
    D3D11_BLEND_DESC d{};
    d.RenderTarget[0] = {TRUE, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD,
                         D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL};
    ok(device->CreateBlendState(&d, &m_over));
    D3D11_RASTERIZER_DESC r{D3D11_FILL_SOLID, D3D11_CULL_NONE};
    r.ScissorEnable = TRUE;
    r.DepthClipEnable = TRUE;
    ok(device->CreateRasterizerState(&r, &m_raster));
    D3D11_SAMPLER_DESC e{};
    e.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    e.AddressU = e.AddressV = e.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    ok(device->CreateSamplerState(&e, &m_exact));
    prepareEffects();
}

Composer::Image Composer::make(int w, int h, DXGI_FORMAT format, bool write) {
    Image i;
    i.width = i.showWidth = w;
    i.height = i.showHeight = h;
    const std::array<int, 4> key{w, h, int(format), write};
    const auto [a, z] = m_free.equal_range(key);
    for (auto it = a; it != z; ++it) {
        it->second->AddRef();
        if (it->second->Release() == 1) { i.texture = it->second; break; }   // держит только запас
    }
    if (!i.texture) {
        // Запас не растёт без конца: свободное другого размера уходит
        if (m_free.size() > 12)
            std::erase_if(m_free, [](auto &e) { e.second->AddRef(); return e.second->Release() == 1; });
        const D3D11_TEXTURE2D_DESC d{UINT(w), UINT(h), 1, 1, format, {1, 0}, D3D11_USAGE_DEFAULT, UINT(D3D11_BIND_SHADER_RESOURCE | (write ? D3D11_BIND_UNORDERED_ACCESS : D3D11_BIND_RENDER_TARGET))};
        if (!ok(m_device->CreateTexture2D(&d, nullptr, &i.texture))) return {};
        m_free.emplace(key, i.texture);
    }
    // У чересстрочных плоскостей вид — массив, как у декодера
    const bool plane = format != DXGI_FORMAT_R16G16B16A16_FLOAT;
    const CD3D11_SHADER_RESOURCE_VIEW_DESC sd(plane ? D3D11_SRV_DIMENSION_TEXTURE2DARRAY : D3D11_SRV_DIMENSION_TEXTURE2D, format, 0, 1, 0, 1);
    ok(m_device->CreateShaderResourceView(i.texture.Get(), &sd, &i.view));
    if (write) ok(m_device->CreateUnorderedAccessView(i.texture.Get(), nullptr, &i.write));
    else ok(m_device->CreateRenderTargetView(i.texture.Get(), nullptr, &i.target));
    return i;
}

bool Composer::put(const void *args, UINT size) {
    D3D11_MAPPED_SUBRESOURCE m;
    if (!ok(m_context->Map(m_args.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return false;
    std::memcpy(m.pData, args, size);
    m_context->Unmap(m_args.Get(), 0);
    return true;
}

void Composer::pass(ID3D11PixelShader *ps, ID3D11RenderTargetView *target, const D3D11_RECT &view, const D3D11_RECT &clip,
                    const void *args, UINT size, ID3D11ShaderResourceView *const *in, UINT count, bool blend) {
    if (!put(args, size)) return;
    ID3D11ShaderResourceView *none[4]{};
    m_context->PSSetShaderResources(0, 4, none);
    m_context->OMSetRenderTargets(1, &target, nullptr);
    m_context->OMSetBlendState(blend ? m_over.Get() : nullptr, nullptr, ~0u);
    const D3D11_VIEWPORT v{float(view.left), float(view.top), float(view.right - view.left), float(view.bottom - view.top), 0, 1};
    m_context->RSSetViewports(1, &v);
    m_context->RSSetScissorRects(1, &clip);
    m_context->RSSetState(m_raster.Get());
    m_context->IASetInputLayout(nullptr);
    m_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    m_context->VSSetShader(m_full.Get(), nullptr, 0);
    m_context->PSSetShader(ps, nullptr, 0);
    m_context->PSSetConstantBuffers(0, 1, m_args.GetAddressOf());
    m_context->PSSetShaderResources(0, count, in);
    m_context->PSSetSamplers(0, 1, m_exact.GetAddressOf());
    m_context->Draw(3, 0);
    m_context->PSSetShaderResources(0, 4, none);
    ID3D11RenderTargetView *off = nullptr;
    m_context->OMSetRenderTargets(1, &off, nullptr);
}

Composer::Image Composer::convert(const Source &s, int less) {
    less = std::clamp(less, 1, std::max(1, std::min({4, s.width, s.height})));
    const int cw = (s.width + s.subX - 1) / s.subX, ch = (s.height + s.subY - 1) / s.subY;
    std::array<ID3D11ShaderResourceView *, 4> in{s.plane[0].Get(), s.plane[1].Get(), s.plane[2].Get(), s.plane[3].Get()};
    std::array<Image, 3> woven;
    if (s.interlaced) {
        const Source &a = s.before ? *s.before : s, &b = s.after ? *s.after : s;
        for (int i = 0; i < (s.semi ? 2 : 3); ++i) {
            const int w = i ? cw : s.width, h = i ? ch : s.height;
            woven[size_t(i)] = make(w, h, i && s.semi ? DXGI_FORMAT_R16G16_UNORM : DXGI_FORMAT_R16_UNORM);
            if (!woven[size_t(i)]) return {};
            const WeaveArgs args{{w, h}, s.topFirst ? 0 : 1, 0};
            ID3D11ShaderResourceView *t[3]{s.plane[size_t(i)].Get(), a.plane[size_t(i)].Get(), b.plane[size_t(i)].Get()};
            const D3D11_RECT all{0, 0, w, h};
            pass(m_weave.Get(), woven[size_t(i)].target.Get(), all, all, &args, sizeof args, t, 3, false);
            in[size_t(i)] = woven[size_t(i)].view.Get();
        }
    }
    ConvertArgs a{};
    // Матрица: R = Y + 2(1 − Kr)V, B = Y + 2(1 − Kb)U; диапазон — сразу в ней
    if (s.matrix == YuvMatrix::Rgb) {
        for (int i = 0; i < 3; ++i) {
            const double top = std::pow(2, s.bits) - 1, step = std::pow(2, s.bits - 8);
            a.row[i][i] = float(s.full ? 1 : top / (219 * step));
            a.row[i][3] = float(s.full ? 0 : -16. / 219);
        }
    } else {
        const double kr = s.matrix == YuvMatrix::Bt601 ? .299 : s.matrix == YuvMatrix::Bt709 ? .2126 : .2627;
        const double kb = s.matrix == YuvMatrix::Bt601 ? .114 : s.matrix == YuvMatrix::Bt709 ? .0722 : .0593, kg = 1 - kr - kb;
        const double top = std::pow(2, s.bits) - 1, step = std::pow(2, s.bits - 8);
        const double y = s.full ? 1 : top / (219 * step), y0 = s.full ? 0 : 16. / 219;
        const double c = s.full ? 1 : top / (224 * step), c0 = 128 * step / top * c;
        const double u[3]{0, -2 * (1 - kb) * kb / kg, 2 * (1 - kb)}, v[3]{2 * (1 - kr), -2 * (1 - kr) * kr / kg, 0};
        for (int i = 0; i < 3; ++i) {
            a.row[i][0] = float(y);
            a.row[i][1] = float(u[i] * c);
            a.row[i][2] = float(v[i] * c);
            a.row[i][3] = float(-y0 - (u[i] + v[i]) * c0);
        }
    }
    a.size[0] = s.width;
    a.size[1] = s.height;
    a.chroma[0] = cw;
    a.chroma[1] = ch;
    a.sub[0] = float(s.subX);
    a.sub[1] = float(s.subY);
    a.site[0] = s.subX > 1 ? float(s.siteX) : 0;
    a.site[1] = s.subY > 1 ? float(s.siteY) : 0;
    a.unit = float(s.unit);
    a.alphaUnit = float(s.alphaUnit);
    a.turn = s.turn;
    a.mirror = s.mirror;
    a.semi = s.semi;
    a.alpha = s.alpha;
    a.light = int(s.light);
    a.wide = s.wide;
    a.peak = float(pq(s.light == Light::Hlg ? 1000 : std::clamp(s.nits, 203., 10000.)));
    a.premultiplied = s.premultiplied;
    const bool side = s.turn % 180 != 0;
    a.less = less;
    const int w = (s.width + less - 1) / less, h = (s.height + less - 1) / less;
    Image r = make(side ? h : w, side ? w : h);
    if (!r) return {};
    r.solid = !s.alpha;
    r.showWidth = s.showWidth ? s.showWidth : side ? s.height : s.width;
    r.showHeight = s.showHeight ? s.showHeight : side ? s.width : s.height;
    const D3D11_RECT all{0, 0, r.width, r.height};
    pass(less > 1 ? m_drafted.Get() : m_convert.Get(), r.target.Get(), all, all, &a, sizeof a, in.data(), 4, false);
    return r;
}

Composer::Image Composer::canvas(int w, int h, bool transparent) {
    Image i = make(w, h);
    const float back[4]{0, 0, 0, transparent ? 0.f : 1.f};
    if (i) m_context->ClearRenderTargetView(i.target.Get(), back);
    return i;
}

// Без поворота: два прохода, поперёк и вдоль, сразу на точное место
void Composer::straight(ID3D11RenderTargetView *target, const D3D11_RECT &clip, const Image &p, const double crop[4],
                        double x0, double y0, double sx, double sy, double opacity, bool blend, bool dither, bool edge) {
    ResizeArgs a{};
    // edge = false: обрезанное не подмешивается, но сама картинка остаётся целой
    const double box[4]{x0 + (edge ? crop[0] : 0) * sx, y0 + (edge ? crop[1] : 0) * sy, x0 + (edge ? crop[2] : p.width) * sx, y0 + (edge ? crop[3] : p.height) * sy};
    for (int i = 0; i < 4; ++i) a.box[i] = float(box[i]);
    // Край в пределах тысячной точки от целого — ровный
    for (float &v : a.box) if (std::abs(v - std::round(v)) < 1e-3f) v = std::round(v);
    const D3D11_RECT r{std::max(clip.left, LONG(std::floor(a.box[0]))), std::max(clip.top, LONG(std::floor(a.box[1]))),
                       std::min(clip.right, LONG(std::ceil(a.box[2]))), std::min(clip.bottom, LONG(std::ceil(a.box[3])))};
    if (r.left >= r.right || r.top >= r.bottom) return;
    // Непрозрачное с ровными краями закрывает всё под собой: смешивать незачем, а стоит это встроенной видеокарте дорого
    if (p.solid && opacity == 1 && std::all_of(std::begin(a.box), std::end(a.box), [](float v) { return v == std::round(v); })) blend = false;
    a.scale[0] = float(sx);
    a.scale[1] = float(sy);
    a.origin[0] = float(x0 - r.left);      // считаем от видимого края: у сильного увеличения не теряется точность
    a.origin[1] = float(y0 - r.top);
    for (int i = 0; i < 2; ++i) {
        a.keep[i] = std::clamp(int(std::floor(crop[i] + 1e-6)), 0, (i ? p.height : p.width) - 1);
        a.keep[i + 2] = std::clamp(int(std::ceil(crop[i + 2] - 1e-6)) - 1, a.keep[i], (i ? p.height : p.width) - 1);
    }
    if (sx == 1 && sy == 1 && std::abs(x0 - std::round(x0)) < 1e-6 && std::abs(y0 - std::round(y0)) < 1e-6) {
        a.origin[0] = float(std::round(x0));
        a.origin[1] = float(std::round(y0));
        a.opacity = float(opacity);
        a.dither = dither;
        return pass(m_copied.Get(), target, r, r, &a, sizeof a, p.view.GetAddressOf(), 1, blend);
    }
    a.opacity = 1;
    // Нужны только строки, из которых соберётся видимая часть
    const double reach = 3 / std::min(sy, 1.) + 1;
    const int top = std::clamp(int(std::floor((r.top - y0) / sy - reach)), a.keep[1], a.keep[3]);
    const int bottom = std::clamp(int(std::ceil((r.bottom - y0) / sy + reach)), top, a.keep[3]) + 1;
    const int w = int(r.right - r.left), h = bottom - top;
    const Image mid = make(w, h);
    if (!mid) return;
    a.offset[0] = 0;
    a.offset[1] = top;
    const D3D11_RECT all{0, 0, w, h};
    pass(m_resize.Get(), mid.target.Get(), all, all, &a, sizeof a, p.view.GetAddressOf(), 1, false);
    a.axis = 1;
    a.last = 1;
    a.dither = dither;
    a.opacity = float(opacity);
    a.first[0] = top;
    a.keep[1] = top;
    a.keep[3] = bottom - 1;
    a.offset[1] = 0;
    a.box[0] -= float(r.left);
    a.box[2] -= float(r.left);
    a.box[1] -= float(r.top);
    a.box[3] -= float(r.top);
    // Область вывода начинается с r, поэтому SV_Position сдвинут на неё
    a.offset[0] = -int(r.left);
    a.offset[1] = -int(r.top);
    pass(m_resize.Get(), target, r, r, &a, sizeof a, mid.view.GetAddressOf(), 1, blend);
}

// Перед поворотом: уменьшить без муара до нужного размера; увеличивает уже сам поворот
Composer::Image Composer::shrink(const Image &p, const double crop[4], double sx, double sy) {
    const int w = sx < 1 ? std::max(1, int(std::ceil(p.width * sx))) : p.width, h = sy < 1 ? std::max(1, int(std::ceil(p.height * sy))) : p.height;
    if (w == p.width && h == p.height) return p;
    Image r = make(w, h);
    if (!r) return {};
    straight(r.target.Get(), {0, 0, w, h}, p, crop, 0, 0, double(w) / p.width, double(h) / p.height, 1, false, false, false);
    return r;
}

void Composer::add(const Image &c, const Image &p, const Place &at) {
    if (!c || !p || at.opacity <= 0 || at.size <= 0) return;
    const double left = std::clamp(at.left, 0., 1.), top = std::clamp(at.top, 0., 1.);
    const double crop[4]{left * p.width, top * p.height, (1 - std::clamp(at.right, 0., 1.)) * p.width, (1 - std::clamp(at.bottom, 0., 1.)) * p.height};
    if (crop[0] >= crop[2] || crop[1] >= crop[3]) return;
    const int W = c.width - 2 * c.padX, H = c.height - 2 * c.padY;
    const double fit = std::min(double(W) / p.showWidth, double(H) / p.showHeight);
    double w = p.showWidth * fit, h = p.showHeight * fit;
    // Пропорции почти те же (854×480 в 1920×1080): без тонкой щели по краю
    if (W - w < 2) w = W;
    if (H - h < 2) h = H;
    w *= at.size;
    h *= at.size;
    const double k = std::min(W, H) / 1080., cx = c.width / 2. + at.x * k, cy = c.height / 2. + at.y * k;
    const double sx = w / p.width, sy = h / p.height, opacity = std::min(at.opacity, 1.);
    const D3D11_RECT all{0, 0, c.width, c.height};
    const double turn = std::remainder(at.turn, 360);
    if (std::abs(turn) < 1e-6) return straight(c.target.Get(), all, p, crop, cx - w / 2, cy - h / 2, sx, sy, opacity, true, false);

    Image from = p;
    double cut[4]{crop[0], crop[1], crop[2], crop[3]};
    if (sx < 1 || sy < 1) from = shrink(p, crop, sx, sy);
    if (!from) return;
    const double qx = double(from.width) / p.width, qy = double(from.height) / p.height;
    for (int i = 0; i < 4; ++i) cut[i] *= i % 2 ? qy : qx;
    const double tx = w / from.width, ty = h / from.height, co = std::cos(turn * kPi / 180), si = std::sin(turn * kPi / 180);
    ResizeArgs a{};
    for (int i = 0; i < 4; ++i) a.box[i] = float(cut[i]);
    a.scale[0] = float(tx);
    a.scale[1] = float(ty);
    for (int i = 0; i < 2; ++i) {
        a.keep[i] = std::clamp(int(std::floor(cut[i] + 1e-6)), 0, (i ? from.height : from.width) - 1);
        a.keep[i + 2] = std::clamp(int(std::ceil(cut[i + 2] - 1e-6)) - 1, a.keep[i], (i ? from.height : from.width) - 1);
    }
    a.opacity = float(opacity);
    const double ix[3]{co / tx, si / tx, from.width / 2. - (cx * co + cy * si) / tx}, iy[3]{-si / ty, co / ty, from.height / 2. - (-cx * si + cy * co) / ty};
    for (int i = 0; i < 3; ++i) { a.invX[i] = float(ix[i]); a.invY[i] = float(iy[i]); }
    // Только прямоугольник вокруг повёрнутой картинки
    double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
    for (int i = 0; i < 4; ++i) {
        const double x = (cut[i & 1 ? 2 : 0] - from.width / 2.) * tx, y = (cut[i & 2 ? 3 : 1] - from.height / 2.) * ty;
        const double X = cx + x * co - y * si, Y = cy + x * si + y * co;
        x0 = std::min(x0, X); x1 = std::max(x1, X); y0 = std::min(y0, Y); y1 = std::max(y1, Y);
    }
    const D3D11_RECT r{std::max(0L, LONG(std::floor(x0 - 1))), std::max(0L, LONG(std::floor(y0 - 1))),
                       std::min(LONG(c.width), LONG(std::ceil(x1 + 1))), std::min(LONG(c.height), LONG(std::ceil(y1 + 1)))};
    if (r.left < r.right && r.top < r.bottom) pass(m_turned.Get(), c.target.Get(), all, r, &a, sizeof a, from.view.GetAddressOf(), 1, true);
}

void Composer::show(const Image &c, ID3D11RenderTargetView *target, const D3D11_RECT &r) {
    if (!c || !target) return;
    // Только то, что попадает в окно: в сильном приближении кадр целиком шире, чем видеокарта умеет держать картинку, и выходила чернота
    Microsoft::WRL::ComPtr<ID3D11Resource> all;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    target->GetResource(&all);
    D3D11_RECT seen = r;
    if (SUCCEEDED(all.As(&texture))) {
        D3D11_TEXTURE2D_DESC d;
        texture->GetDesc(&d);
        seen = {std::max(r.left, 0L), std::max(r.top, 0L), std::min(r.right, LONG(d.Width)), std::min(r.bottom, LONG(d.Height))};
    }
    if (seen.left >= seen.right || seen.top >= seen.bottom) return;
    const double crop[4]{0, 0, double(c.width), double(c.height)};
    straight(target, seen, c, crop, r.left, r.top, double(r.right - r.left) / c.width, double(r.bottom - r.top) / c.height, 1, false, true);
}

bool Composer::save(const Image &c, const std::function<bool(const void *, std::size_t)> &to) {
    if (!c) return false;
    const Image flat = make(c.width, c.height, DXGI_FORMAT_R10G10B10A2_UNORM);
    if (!flat) return false;
    const double crop[4]{0, 0, double(c.width), double(c.height)};
    straight(flat.target.Get(), {0, 0, c.width, c.height}, c, crop, 0, 0, 1, 1, 1, false, false);
    const CD3D11_TEXTURE2D_DESC d(DXGI_FORMAT_R10G10B10A2_UNORM, UINT(c.width), UINT(c.height), 1, 1, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ);
    D3D11_TEXTURE2D_DESC now{};
    if (m_out) m_out->GetDesc(&now);
    if ((now.Width != d.Width || now.Height != d.Height) && !ok(m_device->CreateTexture2D(&d, nullptr, m_out.ReleaseAndGetAddressOf()))) return false;
    m_context->CopyResource(m_out.Get(), flat.texture.Get());
    D3D11_MAPPED_SUBRESOURCE m;
    if (!ok(m_context->Map(m_out.Get(), 0, D3D11_MAP_READ, 0, &m))) return false;
    const bool r = to(m.pData, m.RowPitch);
    m_context->Unmap(m_out.Get(), 0);
    return r;
}

Composer::Image Composer::load(const void *data, std::size_t pitch, int w, int h) {
    Image i = make(w, h, DXGI_FORMAT_R10G10B10A2_UNORM);
    if (!i) return i;
    const CD3D11_SHADER_RESOURCE_VIEW_DESC v(D3D11_SRV_DIMENSION_TEXTURE2D, DXGI_FORMAT_R10G10B10A2_UNORM);
    if (!ok(m_device->CreateShaderResourceView(i.texture.Get(), &v, i.view.ReleaseAndGetAddressOf()))) return {};
    if (!m_shared) {
        D3D11_FEATURE_DATA_D3D11_OPTIONS2 o{};
        m_shared = SUCCEEDED(m_device->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS2, &o, sizeof o)) && o.UnifiedMemoryArchitecture;
    }
    // Встроенная видеокарта: память общая, лишнее копирование только мешает
    if (*m_shared) { m_context->UpdateSubresource(i.texture.Get(), 0, nullptr, data, UINT(pitch), 0); return i; }
    // Свои буферы по кругу: у драйвера они копятся, и раз в 20 кадров 4K он разбирал их по 60–130 мс
    Texture &t = m_in[m_turn++ % m_in.size()];
    D3D11_TEXTURE2D_DESC now{};
    if (t) t->GetDesc(&now);
    const CD3D11_TEXTURE2D_DESC d(DXGI_FORMAT_R10G10B10A2_UNORM, UINT(w), UINT(h), 1, 1, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_WRITE);
    if ((now.Width != d.Width || now.Height != d.Height) && !ok(m_device->CreateTexture2D(&d, nullptr, t.ReleaseAndGetAddressOf()))) return {};
    D3D11_MAPPED_SUBRESOURCE m;
    if (!ok(m_context->Map(t.Get(), 0, D3D11_MAP_WRITE, 0, &m))) return {};
    const auto *from = static_cast<const std::uint8_t *>(data);
    auto *to = static_cast<std::uint8_t *>(m.pData);
    if (m.RowPitch == pitch) std::memcpy(to, from, pitch * std::size_t(h));
    else for (int y = 0; y < h; ++y) std::memcpy(to + std::size_t(y) * m.RowPitch, from + std::size_t(y) * pitch, std::size_t(w) * 4);
    m_context->Unmap(t.Get(), 0);
    m_context->CopyResource(i.texture.Get(), t.Get());
    return i;
}

namespace {
std::array<float, 8> packing(bool ten, bool grain, Composer::Chroma c = Composer::Chroma::Half, bool straight = false) {
    return {ten ? 4.f : 1.f, ten ? 64 / 65535.f : 1 / 255.f, grain ? 1.f : 0.f, ten ? 1.f : 0.f,
            c == Composer::Chroma::Full ? 1.f : 2.f, c == Composer::Chroma::Half ? 2.f : 1.f, straight ? 1.f : 0.f, 0};
}
}  // namespace

bool Composer::film(const Image &c, ID3D11Texture2D *to, UINT slice, bool ten) {
    if (!c || !to || c.width % 2 || c.height % 2) return false;
    D3D11_TEXTURE2D_DESC d;
    to->GetDesc(&d);
    const auto args = packing(ten, true);
    for (int i = 0; i < 2; ++i) {
        const DXGI_FORMAT format = ten ? i ? DXGI_FORMAT_R16G16_UNORM : DXGI_FORMAT_R16_UNORM : i ? DXGI_FORMAT_R8G8_UNORM : DXGI_FORMAT_R8_UNORM;
        const CD3D11_RENDER_TARGET_VIEW_DESC v(D3D11_RTV_DIMENSION_TEXTURE2DARRAY, format, 0, slice, 1);
        Com<ID3D11RenderTargetView> target;
        if (!ok(m_device->CreateRenderTargetView(to, &v, &target))) return false;
        const D3D11_RECT all{0, 0, LONG(i ? d.Width / 2 : d.Width), LONG(i ? d.Height / 2 : d.Height)};
        pass(i ? m_paired.Get() : m_luma.Get(), target.Get(), all, all, args.data(), sizeof args, c.view.GetAddressOf(), 1, false);
    }
    m_context->Flush();
    return true;
}

bool Composer::pack(const Image &c, bool alpha, Packed &to, bool ten, bool grain, Chroma chroma, bool straight) {
    if (!c || c.width % 2 || c.height % 2) return false;
    const auto args = packing(ten, grain, chroma, straight);
    for (int i = 0; i < (alpha ? 3 : 2); ++i) {
        const int w = i == 1 && chroma != Chroma::Full ? c.width / 2 : c.width, h = i == 1 && chroma == Chroma::Half ? c.height / 2 : c.height;
        const DXGI_FORMAT format = ten ? i == 1 ? DXGI_FORMAT_R16G16_UNORM : DXGI_FORMAT_R16_UNORM : i == 1 ? DXGI_FORMAT_R8G8_UNORM : DXGI_FORMAT_R8_UNORM;
        const Image flat = make(w, h, format);
        if (!flat) return false;
        const D3D11_RECT all{0, 0, w, h};
        pass(i == 0 ? m_luma.Get() : i == 1 ? m_paired.Get() : m_veil.Get(), flat.target.Get(), all, all, args.data(), sizeof args, c.view.GetAddressOf(), 1, false);
        Texture &t = to.plane[std::size_t(i)];
        if (to.width != c.width || to.height != c.height || to.ten != ten || !t) {
            const CD3D11_TEXTURE2D_DESC d(format, UINT(w), UINT(h), 1, 1, 0, D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ);
            if (!ok(m_device->CreateTexture2D(&d, nullptr, t.ReleaseAndGetAddressOf()))) return false;
        }
        m_context->CopyResource(t.Get(), flat.texture.Get());
    }
    if (!alpha) to.plane[2].Reset();
    to.width = c.width;
    to.height = c.height;
    to.ten = ten;
    m_context->Flush();
    return true;
}

bool Composer::unpack(const Packed &p, const std::function<void(const std::uint8_t *, std::size_t, const std::uint8_t *, std::size_t, const std::uint8_t *, std::size_t)> &to) {
    std::array<D3D11_MAPPED_SUBRESOURCE, 3> m{};
    int open = 0;
    bool good = true;
    for (; open < 3 && p.plane[std::size_t(open)]; ++open) if (!ok(m_context->Map(p.plane[std::size_t(open)].Get(), 0, D3D11_MAP_READ, 0, &m[std::size_t(open)]))) { good = false; break; }
    const auto data = [&](std::size_t i) { return static_cast<const std::uint8_t *>(m[i].pData); };
    if (good && open >= 2) to(data(0), m[0].RowPitch, data(1), m[1].RowPitch, data(2), m[2].RowPitch);
    while (open-- > 0) m_context->Unmap(p.plane[std::size_t(open)].Get(), 0);
    return good;
}

std::vector<float> Composer::read(const Image &image) {
    std::vector<float> out;
    if (!image) return out;
    D3D11_TEXTURE2D_DESC d;
    image.texture->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING;
    d.BindFlags = 0;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    Texture t;
    D3D11_MAPPED_SUBRESOURCE m;
    if (!ok(m_device->CreateTexture2D(&d, nullptr, &t))) return out;
    m_context->CopyResource(t.Get(), image.texture.Get());
    if (!ok(m_context->Map(t.Get(), 0, D3D11_MAP_READ, 0, &m))) return out;
    out.resize(size_t(d.Width) * d.Height * 4);
    if (d.Format == DXGI_FORMAT_R10G10B10A2_UNORM) {
        for (UINT y = 0; y < d.Height; ++y) {
            const auto *in = reinterpret_cast<const std::uint32_t *>(static_cast<const std::uint8_t *>(m.pData) + size_t(y) * m.RowPitch);
            for (UINT x = 0; x < d.Width; ++x) {
                float *o = &out[(size_t(y) * d.Width + x) * 4];
                for (int c = 0; c < 3; ++c) o[c] = float(in[x] >> c * 10 & 1023) / 1023;
                o[3] = 1;
            }
        }
    } else for (UINT y = 0; y < d.Height; ++y)
        DirectX::PackedVector::XMConvertHalfToFloatStream(&out[size_t(y) * d.Width * 4], 4,
            reinterpret_cast<const DirectX::PackedVector::HALF *>(static_cast<const std::uint8_t *>(m.pData) + size_t(y) * m.RowPitch), 2, size_t(d.Width) * 4);
    m_context->Unmap(t.Get(), 0);
    return out;
}

void Composer::begin() {
    Clock &c = m_clocks[m_nextClock];
    if (m_clock >= 0 || c.busy) { spent(); if (m_clock >= 0 || c.busy) return; }   // все часы ждут ответа
    if (!c.whole) {
        const D3D11_QUERY_DESC w{D3D11_QUERY_TIMESTAMP_DISJOINT}, t{D3D11_QUERY_TIMESTAMP};
        if (FAILED(m_device->CreateQuery(&t, &c.from)) || FAILED(m_device->CreateQuery(&t, &c.to)) || FAILED(m_device->CreateQuery(&w, &c.whole))) { c.whole.Reset(); return; }
    }
    m_context->Begin(c.whole.Get());
    m_context->End(c.from.Get());
    m_clock = int(m_nextClock);
}

void Composer::end() {
    if (m_clock < 0) return;
    Clock &c = m_clocks[std::size_t(m_clock)];
    m_context->End(c.to.Get());
    m_context->End(c.whole.Get());
    c.busy = true;
    m_nextClock = (m_nextClock + 1) % m_clocks.size();
    m_clock = -1;
}

double Composer::spent() {
    while (m_clocks[m_oldClock].busy) {
        Clock &c = m_clocks[m_oldClock];
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT w{};
        UINT64 from = 0, to = 0;
        const auto got = [&](ID3D11Query *q, void *p, UINT n) { return m_context->GetData(q, p, n, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK; };
        if (!got(c.whole.Get(), &w, sizeof w) || !got(c.from.Get(), &from, sizeof from) || !got(c.to.Get(), &to, sizeof to)) break;
        if (!w.Disjoint && w.Frequency && to >= from) m_spent = double(to - from) / double(w.Frequency) * 1000;
        c.busy = false;
        m_oldClock = (m_oldClock + 1) % m_clocks.size();
    }
    return m_spent;
}

void Composer::finish() {
    const D3D11_QUERY_DESC d{D3D11_QUERY_EVENT};
    Com<ID3D11Query> q;
    if (!ok(m_device->CreateQuery(&d, &q))) return;
    m_context->End(q.Get());
    while (m_context->GetData(q.Get(), nullptr, 0, 0) == S_FALSE) YieldProcessor();
}

}  // namespace engine
