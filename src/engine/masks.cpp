#include "masks.h"
#include "mask_whole.h"
#include "mask_tinted.h"
#include "mask_hazed.h"
#include "mask_bared.h"
#include "mask_cleaned.h"
#include "mask_patched.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace engine {
namespace {
constexpr std::size_t kKeep = 24;                  // готовых форм в запасе
constexpr double kPi = 3.14159265358979323846;
double part(const std::string &s, std::size_t i, double def) { return s.size() >= i + 2 ? std::strtol(s.substr(i, 2).c_str(), nullptr, 16) / 255. : def; }
}  // namespace

Masks::Masks(ID3D11Device *device, ID3D11DeviceContext *context) : m_device(device), m_context(context) {
    static_assert(sizeof(Args) == 64);
    ok(device->CreateVertexShader(g_whole, sizeof g_whole, nullptr, &m_whole));
    ok(device->CreatePixelShader(g_tinted, sizeof g_tinted, nullptr, &m_tinted));
    ok(device->CreatePixelShader(g_hazed, sizeof g_hazed, nullptr, &m_hazed));
    ok(device->CreatePixelShader(g_bared, sizeof g_bared, nullptr, &m_bared));
    ok(device->CreatePixelShader(g_cleaned, sizeof g_cleaned, nullptr, &m_cleaned));
    ok(device->CreatePixelShader(g_patched, sizeof g_patched, nullptr, &m_patched));
    D3D11_BLEND_DESC d{};
    d.RenderTarget[0] = {TRUE, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC1_COLOR, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC1_ALPHA, D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL};
    ok(device->CreateBlendState(&d, &m_mix));
    D3D11_RASTERIZER_DESC r{D3D11_FILL_SOLID, D3D11_CULL_NONE};
    r.DepthClipEnable = TRUE;
    r.ScissorEnable = TRUE;
    ok(device->CreateRasterizerState(&r, &m_raster));
    D3D11_SAMPLER_DESC s{};
    s.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
    s.ComparisonFunc = D3D11_COMPARISON_NEVER;
    s.MaxLOD = D3D11_FLOAT32_MAX;
    ok(device->CreateSamplerState(&s, &m_smooth));
    const D3D11_BUFFER_DESC b{sizeof(Args), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE};
    ok(device->CreateBuffer(&b, nullptr, &m_args));
}

const Masks::Ready *Masks::cover(const core::MaskLook &l, const core::MaskBox &b, int w, int h, bool soft) {
    soft = soft && core::softDots(l, w, h) > 1e-6;
    const bool own = soft && !b.free && !core::spills(l.mesh);                  // считается в своей рамке: место и поворот не важны
    std::vector<double> k{double(w), double(h), soft ? l.soft : 0., double(l.form), own ? 1. : 0.};
    if (own) { k.push_back(b.w); k.push_back(b.h); }
    else for (const core::Spot &s : b.at) { k.push_back(s.x); k.push_back(s.y); }
    if (l.form == core::MaskForm::Poly) for (const core::Spot &s : l.points) { k.push_back(s.x); k.push_back(s.y); }
    for (const core::MaskStroke &s : l.strokes) { for (const double v : {double(s.cut), s.rx, s.ry, double(s.dots.size())}) k.push_back(v); for (const core::Spot &d : s.dots) { k.push_back(d.x); k.push_back(d.y); } }
    if (l.mesh.bent()) { for (const auto *v : {&l.mesh.us, &l.mesh.vs}) { k.push_back(double(v->size())); k.insert(k.end(), v->begin(), v->end()); } for (const core::Spot &s : l.mesh.off) { k.push_back(s.x); k.push_back(s.y); } }
    const auto i = std::find_if(m_ready.begin(), m_ready.end(), [&](const Ready &r) { return r.key == k; });
    if (i != m_ready.end()) m_ready.splice(m_ready.begin(), m_ready, i);
    else {
        Ready r;
        r.key = std::move(k);
        r.cover = core::coverOf(l, b, w, h, soft);
        ++m_made;
        if (r.cover.a.empty() && own) return nullptr;      // за кадром — это про место, запоминать нельзя
        if (!r.cover.a.empty()) {
            const D3D11_TEXTURE2D_DESC d{UINT(r.cover.w), UINT(r.cover.h), 1, 1, DXGI_FORMAT_R16_UNORM, {1, 0}, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE};
            const D3D11_SUBRESOURCE_DATA s{r.cover.a.data(), UINT(r.cover.w) * 2, 0};
            Com<ID3D11Texture2D> t;
            if (!ok(m_device->CreateTexture2D(&d, &s, &t)) || !ok(m_device->CreateShaderResourceView(t.Get(), nullptr, &r.view))) return nullptr;
            r.cover.a = {0};                               // точки уже в видеокарте
        }
        while (m_ready.size() >= kKeep) m_ready.pop_back();
        m_ready.push_front(std::move(r));
    }
    Ready &r = m_ready.front();
    if (!r.view) return nullptr;
    if (own) { r.cover.x = b.at[0].x; r.cover.y = b.at[0].y; r.cover.turn = b.turn; }
    return &r;
}

void Masks::pass(ID3D11RenderTargetView *to, ID3D11PixelShader *ps, int w, int h, const D3D11_RECT &clip, const Args &a, std::array<ID3D11ShaderResourceView *, 4> in) {
    D3D11_MAPPED_SUBRESOURCE m;
    if (!ok(m_context->Map(m_args.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
    std::memcpy(m.pData, &a, sizeof a);
    m_context->Unmap(m_args.Get(), 0);
    ID3D11ShaderResourceView *const none[4]{};
    m_context->PSSetShaderResources(0, 4, none);
    m_context->OMSetRenderTargets(1, &to, nullptr);
    m_context->OMSetBlendState(m_mix.Get(), nullptr, 0xffffffff);
    const D3D11_VIEWPORT view{0, 0, float(w), float(h), 0, 1};
    m_context->RSSetViewports(1, &view);
    m_context->RSSetScissorRects(1, &clip);
    m_context->RSSetState(m_raster.Get());
    m_context->IASetInputLayout(nullptr);
    m_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    m_context->VSSetShader(m_whole.Get(), nullptr, 0);
    m_context->PSSetShader(ps, nullptr, 0);
    m_context->PSSetConstantBuffers(0, 1, m_args.GetAddressOf());
    m_context->PSSetSamplers(0, 1, m_smooth.GetAddressOf());
    m_context->PSSetShaderResources(0, 4, in.data());
    m_context->Draw(3, 0);
    m_context->PSSetShaderResources(0, 4, none);
    ID3D11RenderTargetView *const no = nullptr;
    m_context->OMSetRenderTargets(1, &no, nullptr);
}

bool Masks::draw(Composer &composer, const Composer::Image &canvas, const Composer::Image &video, const core::MaskLook &l, const core::MaskBox &b, bool blind, const Patch &patch) {
    using W = core::MaskWay;
    if (FAILED(m_error) || !canvas) return false;
    const int w = canvas.width, h = canvas.height;
    const bool hides = bool(video) && l.way != W::Color, haze = (l.way == W::Blur || l.way == W::Erase) && !blind, tint = l.way == W::Color || (blind && l.way != W::Lead);
    if (!hides && !haze && !tint) return true;
    Args a{};
    a.turn[0] = a.step = 1;
    a.plain = 1;
    // Что может задеть: мягкий край не выходит за рамку, у повёрнутой рамка — по её углам
    const auto area = [&](const Ready &r) {
        const core::MaskCover &c = r.cover;
        double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
        const double q = c.turn * kPi / 180, k = std::cos(q), s = std::sin(q);
        for (const auto &[u, v] : {std::pair{0., 0.}, {double(c.w), 0.}, {0., double(c.h)}, {double(c.w), double(c.h)}}) {
            const double x = c.x + (u * k - v * s) * c.step, y = c.y + (u * s + v * k) * c.step;
            x0 = std::min(x0, x); y0 = std::min(y0, y); x1 = std::max(x1, x); y1 = std::max(y1, y);
        }
        const auto edge = [](double v, int most) { return LONG(std::clamp(v, 0., double(most))); };
        return D3D11_RECT{edge(std::floor(x0 - 1), w), edge(std::floor(y0 - 1), h), edge(std::ceil(x1 + 1), w), edge(std::ceil(y1 + 1), h)};
    };
    const auto empty = [](const D3D11_RECT &r) { return r.left >= r.right || r.top >= r.bottom; };
    D3D11_RECT hardBox{}, softBox{};
    Com<ID3D11ShaderResourceView> hard, soft;              // второй вызов cover может выбросить первую форму из запаса
    if (hides) if (const Ready *r = cover(l, b, w, h, false)) {
        hard = r->view;
        hardBox = {LONG(r->cover.x), LONG(r->cover.y), LONG(r->cover.x) + r->cover.w, LONG(r->cover.y) + r->cover.h};
        a.hardAt[0] = int(r->cover.x);
        a.hardAt[1] = int(r->cover.y);
    }
    if (haze || tint) if (const Ready *r = cover(l, b, w, h, true)) {
        soft = r->view;
        softBox = area(*r);
        const core::MaskCover &c = r->cover;
        a.origin[0] = float(c.x);
        a.origin[1] = float(c.y);
        a.turn[0] = float(std::cos(c.turn * kPi / 180));
        a.turn[1] = float(std::sin(c.turn * kPi / 180));
        a.softSize[0] = float(c.w);
        a.softSize[1] = float(c.h);
        a.step = float(c.step);
        a.plain = c.straight() && c.x == std::floor(c.x) && c.y == std::floor(c.y);
    }
    if (haze && soft && !empty(softBox)) {
        // Размывается только кусок: маска и место, откуда к ней доходит размытие
        const double dots = core::blurDots(l, w, h);
        const int more = int(std::ceil(dots * 3)) + 4;
        const auto low = [&](LONG v) { return std::max(0, (int(v) - more) / 64 * 64); };
        const auto high = [&](LONG v, int most) { return std::min(most, (int(v) + more + 63) / 64 * 64); };
        const int x = low(softBox.left), y = low(softBox.top), rw = high(softBox.right, w) - x, rh = high(softBox.bottom, h) - y;
        const Composer::Image from = composer.canvas(rw, rh, true);
        if (!from) return false;
        const D3D11_BOX box{UINT(x), UINT(y), 0, UINT(x + rw), UINT(y + rh), 1};
        m_context->CopySubresourceRegion(from.texture.Get(), 0, 0, 0, 0, (video ? video : canvas).texture.Get(), 0, &box);
        Composer::Image blurred;
        if (l.way == W::Erase && patch.dots) {             // место уже дорисовано: кусок ложится на то же видео
            auto i = std::find_if(m_patches.begin(), m_patches.end(), [&](const auto &x) { return x.first == patch.dots; });
            if (i == m_patches.end()) {
                const D3D11_TEXTURE2D_DESC t{UINT(patch.dots->w), UINT(patch.dots->h), 1, 1, DXGI_FORMAT_R10G10B10A2_UNORM, {1, 0}, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE};
                const D3D11_SUBRESOURCE_DATA s{patch.dots->data.data(), UINT(patch.dots->w) * 4, 0};
                Com<ID3D11Texture2D> texture;
                Com<ID3D11ShaderResourceView> view;
                if (!ok(m_device->CreateTexture2D(&t, &s, &texture)) || !ok(m_device->CreateShaderResourceView(texture.Get(), nullptr, &view))) return false;
                m_patches.emplace_front(patch.dots, view);
                if (m_patches.size() > 8) m_patches.pop_back();
                i = m_patches.begin();
            }
            const double kx = double(w) / patch.w, ky = double(h) / patch.h;
            Args c{};
            c.turn[0] = c.step = 1;
            c.origin[0] = float(patch.x * kx - x);
            c.origin[1] = float(patch.y * ky - y);
            c.softSize[0] = float(patch.dots->w * kx);
            c.softSize[1] = float(patch.dots->h * ky);
            const auto edge = [](double v, int most) { return LONG(std::clamp(v, 0., double(most))); };
            const D3D11_RECT where{edge(std::floor(c.origin[0]), rw), edge(std::floor(c.origin[1]), rh), edge(std::ceil(double(c.origin[0]) + c.softSize[0]), rw), edge(std::ceil(double(c.origin[1]) + c.softSize[1]), rh)};
            if (!empty(where)) pass(from.target.Get(), m_patched.Get(), rw, rh, where, c, {nullptr, nullptr, nullptr, i->second.Get()});
            blurred = from;
        } else blurred = composer.blur(from, dots * 1080 / std::min(rw, rh));
        if (!blurred) return false;
        a.regionAt[0] = x;
        a.regionAt[1] = y;
        if (hides) {
            D3D11_RECT all = hard ? D3D11_RECT{std::min(hardBox.left, softBox.left), std::min(hardBox.top, softBox.top), std::max(hardBox.right, softBox.right), std::max(hardBox.bottom, softBox.bottom)} : softBox;
            // Чёткая форма не шире рамки, а кусок взят с запасом: за него не выйти
            pass(canvas.target.Get(), m_cleaned.Get(), w, h, all, a, {soft.Get(), hard.Get(), video.view.Get(), blurred.view.Get()});
            pass(video.target.Get(), m_hazed.Get(), w, h, softBox, a, {soft.Get(), nullptr, nullptr, blurred.view.Get()});
        } else pass(canvas.target.Get(), m_hazed.Get(), w, h, softBox, a, {soft.Get(), nullptr, nullptr, blurred.view.Get()});
        return SUCCEEDED(m_error);
    }
    if (hides && hard) pass(canvas.target.Get(), m_bared.Get(), w, h, hardBox, a, {nullptr, hard.Get(), video.view.Get(), nullptr});
    if (tint && soft && !empty(softBox)) {
        const std::string color = l.way == W::Color ? l.color : "#80808096";
        const double alpha = part(color, 7, 1);
        for (int i = 0; i < 3; ++i) a.color[i] = float(part(color, std::size_t(1 + i * 2), 0) * alpha);
        a.color[3] = float(alpha);
        a.regionAt[0] = color == core::kVeil ? 1 + h / 1080 : 0;       // черта по краю, толще у больших кадров
        pass(canvas.target.Get(), m_tinted.Get(), w, h, softBox, a, {soft.Get(), nullptr, nullptr, nullptr});
    }
    return SUCCEEDED(m_error);
}

}  // namespace engine
