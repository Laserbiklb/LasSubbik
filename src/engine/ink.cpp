#include "ink.h"
#include "drawing.h"
#include "ink_line_.h"
#include "ink_lined.h"
#include "ink_whole.h"
#include "ink_tinted.h"
#include "ink_stamp.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace engine {
namespace {
constexpr std::size_t kKeep = 8;                   // готовых рисунков в запасе
double part(const std::string &s, std::size_t i, double def) { return s.size() >= i + 2 ? std::strtol(s.substr(i, 2).c_str(), nullptr, 16) / 255. : def; }
}  // namespace

Inks::Inks(ID3D11Device *device, ID3D11DeviceContext *context) : m_device(device) {
    static_assert(sizeof(Ink) == 48 && sizeof(Args) == 48);
    ok(context->QueryInterface(IID_PPV_ARGS(&m_context)));
    ok(device->CreateVertexShader(g_line_, sizeof g_line_, nullptr, &m_line));
    ok(device->CreateVertexShader(g_whole, sizeof g_whole, nullptr, &m_whole));
    ok(device->CreatePixelShader(g_lined, sizeof g_lined, nullptr, &m_lined));
    ok(device->CreatePixelShader(g_tinted, sizeof g_tinted, nullptr, &m_tinted));
    ok(device->CreatePixelShader(g_stamp, sizeof g_stamp, nullptr, &m_stamp));
    const auto blend = [&](D3D11_BLEND to, D3D11_BLEND_OP op, Com<ID3D11BlendState> &s) {
        D3D11_BLEND_DESC d{};
        d.RenderTarget[0] = {TRUE, D3D11_BLEND_ONE, to, op, D3D11_BLEND_ONE, to, op, D3D11_COLOR_WRITE_ENABLE_ALL};
        ok(device->CreateBlendState(&d, &s));
    };
    blend(D3D11_BLEND_ONE, D3D11_BLEND_OP_MAX, m_most);
    blend(D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, m_over);
    D3D11_RASTERIZER_DESC r{D3D11_FILL_SOLID, D3D11_CULL_NONE};
    r.DepthClipEnable = TRUE;
    r.ScissorEnable = TRUE;
    ok(device->CreateRasterizerState(&r, &m_raster));
    const D3D11_BUFFER_DESC b{sizeof(Args), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE};
    ok(device->CreateBuffer(&b, nullptr, &m_args));
}

bool Inks::sheet(Sheet &s, int w, int h, DXGI_FORMAT f) {
    if (s.texture && s.w >= w && s.h >= h) return true;
    s = {};
    const D3D11_TEXTURE2D_DESC d{UINT(w), UINT(h), 1, 1, f, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET};
    if (!ok(m_device->CreateTexture2D(&d, nullptr, &s.texture)) || !ok(m_device->CreateShaderResourceView(s.texture.Get(), nullptr, &s.view)) || !ok(m_device->CreateRenderTargetView(s.texture.Get(), nullptr, &s.target))) { s = {}; return false; }
    s.w = w;
    s.h = h;
    return true;
}

bool Inks::load(const std::vector<Ink> &all) {
    if (UINT(all.size()) > m_room) {
        m_room = UINT(all.size()) * 3 / 2 + 256;
        m_inks.Reset();
        m_inksView.Reset();
        const D3D11_BUFFER_DESC d{m_room * UINT(sizeof(Ink)), D3D11_USAGE_DYNAMIC, D3D11_BIND_SHADER_RESOURCE, D3D11_CPU_ACCESS_WRITE, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, sizeof(Ink)};
        if (!ok(m_device->CreateBuffer(&d, nullptr, &m_inks)) || !ok(m_device->CreateShaderResourceView(m_inks.Get(), nullptr, &m_inksView))) { m_room = 0; return false; }
    }
    D3D11_MAPPED_SUBRESOURCE m;
    if (!ok(m_context->Map(m_inks.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return false;
    std::memcpy(m.pData, all.data(), all.size() * sizeof(Ink));
    m_context->Unmap(m_inks.Get(), 0);
    return true;
}

void Inks::pass(ID3D11RenderTargetView *to, ID3D11VertexShader *vs, ID3D11PixelShader *ps, ID3D11BlendState *how, const D3D11_VIEWPORT &view, const D3D11_RECT &clip, const Args &a, ID3D11ShaderResourceView *in, UINT count) {
    D3D11_MAPPED_SUBRESOURCE m;
    if (!ok(m_context->Map(m_args.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
    std::memcpy(m.pData, &a, sizeof a);
    m_context->Unmap(m_args.Get(), 0);
    ID3D11ShaderResourceView *const none = nullptr;
    m_context->VSSetShaderResources(0, 1, &none);
    m_context->PSSetShaderResources(0, 1, &none);
    m_context->OMSetRenderTargets(1, &to, nullptr);
    m_context->OMSetBlendState(how, nullptr, 0xffffffff);
    m_context->RSSetState(m_raster.Get());
    m_context->RSSetViewports(1, &view);
    m_context->RSSetScissorRects(1, &clip);
    m_context->IASetInputLayout(nullptr);
    m_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    m_context->VSSetShader(vs, nullptr, 0);
    m_context->PSSetShader(ps, nullptr, 0);
    m_context->VSSetConstantBuffers(0, 1, m_args.GetAddressOf());
    m_context->PSSetConstantBuffers(0, 1, m_args.GetAddressOf());
    if (vs == m_line.Get()) m_context->VSSetShaderResources(0, 1, &in);
    m_context->PSSetShaderResources(0, 1, &in);
    m_context->DrawInstanced(4, count, 0, 0);
    m_context->VSSetShaderResources(0, 1, &none);
    m_context->PSSetShaderResources(0, 1, &none);
    ID3D11RenderTargetView *const no = nullptr;
    m_context->OMSetRenderTargets(1, &no, nullptr);
}

bool Inks::make(Ready &r) {
    struct Layer { UINT first, count; float color[4]; std::string name; int mark; bool solid; float box[4]; };
    std::vector<Ink> all;
    std::vector<Layer> layers;
    const double least = std::min(r.w, r.h);
    for (const core::Stroke &s : *r.strokes) {
        if (s.dots.empty()) continue;
        const double alpha = part(s.color, 7, 1);
        if (alpha <= 0) continue;
        // Части одного штриха — один слой; непрозрачные одного цвета подряд тоже: выглядит так же, а рисуется разом
        const bool solid = alpha >= 1;
        if (layers.empty() || !((s.mark && s.mark == layers.back().mark && s.color == layers.back().name) || (solid && layers.back().solid && s.color == layers.back().name)))
            layers.push_back({UINT(all.size()), 0, {float(part(s.color, 1, 0) * alpha), float(part(s.color, 3, 0) * alpha), float(part(s.color, 5, 0) * alpha), float(alpha)}, s.color, s.mark, solid, {1e9f, 1e9f, -1e9f, -1e9f}});
        Layer &l = layers.back();
        const auto add = [&](const Ink &i) {
            all.push_back(i);
            ++l.count;
            const float more = std::max(i.ra, i.rb) * 1.5f + 1;
            for (const float *p : {i.a, i.b}) { l.box[0] = std::min(l.box[0], p[0] - more); l.box[1] = std::min(l.box[1], p[1] - more); l.box[2] = std::max(l.box[2], p[0] + more); l.box[3] = std::max(l.box[3], p[1] + more); }
        };
        const auto x = [&](const core::Dot &d) { return float(d.x * r.w); };
        const auto y = [&](const core::Dot &d) { return float(d.y * r.h); };
        const auto wide = [&](const core::Dot &d) { return float(core::inkWidth(s.width, d.press, least) / 2); };
        if (s.fill && s.dots.size() >= 3) {        // фигуры выпуклые: от середины — ломтями
            double cx = 0, cy = 0;
            for (const core::Dot &d : s.dots) { cx += d.x; cy += d.y; }
            const core::Dot c{cx / double(s.dots.size()), cy / double(s.dots.size())};
            for (std::size_t i = 0; i < s.dots.size(); ++i) {
                const core::Dot &a = s.dots[i], &b = s.dots[(i + 1) % s.dots.size()];
                if (a.x == b.x && a.y == b.y) continue;
                add({{x(a), y(a)}, {x(b), y(b)}, {x(c), y(c)}, 0, 0, 2, {}});
            }
        }
        if (s.dots.size() == 1) add({{x(s.dots[0]), y(s.dots[0])}, {x(s.dots[0]), y(s.dots[0])}, {}, wide(s.dots[0]), wide(s.dots[0]), 0, {}});
        for (std::size_t i = 1; i < s.dots.size(); ++i) add({{x(s.dots[i - 1]), y(s.dots[i - 1])}, {x(s.dots[i]), y(s.dots[i])}, {}, wide(s.dots[i - 1]), wide(s.dots[i]), s.sharp ? 1.f : 0.f, {}});
    }
    float box[4]{1e9f, 1e9f, -1e9f, -1e9f};
    for (const Layer &l : layers) { box[0] = std::min(box[0], l.box[0]); box[1] = std::min(box[1], l.box[1]); box[2] = std::max(box[2], l.box[2]); box[3] = std::max(box[3], l.box[3]); }
    const auto edge = [](float v, int most) { return int(std::clamp(v, 0.f, float(most))); };
    const int left = edge(std::floor(box[0]), r.w), top = edge(std::floor(box[1]), r.h), right = edge(std::ceil(box[2]), r.w), bottom = edge(std::ceil(box[3]), r.h);
    r.x = left;
    r.y = top;
    if (right <= left || bottom <= top) return true;   // весь за кадром
    const int w = right - left, h = bottom - top;
    if (!sheet(r.sheet, w, h, DXGI_FORMAT_R16G16B16A16_FLOAT) || !sheet(m_cover, w, h, DXGI_FORMAT_R8_UNORM) || !load(all)) return false;
    const float none[4]{};
    m_context->ClearRenderTargetView(r.sheet.target.Get(), none);
    for (const Layer &l : layers) {
        const D3D11_RECT clip{std::max<LONG>(0, LONG(std::floor(l.box[0])) - left), std::max<LONG>(0, LONG(std::floor(l.box[1])) - top), std::min<LONG>(w, LONG(std::ceil(l.box[2])) - left), std::min<LONG>(h, LONG(std::ceil(l.box[3])) - top)};
        if (clip.right <= clip.left || clip.bottom <= clip.top) continue;
        const D3D11_VIEWPORT view{0, 0, float(w), float(h), 0, 1};
        Args a{{float(left), float(top)}, {float(w), float(h)}, {l.color[0], l.color[1], l.color[2], l.color[3]}, l.first, {}};
        m_context->ClearView(m_cover.target.Get(), none, &clip, 1);
        pass(m_cover.target.Get(), m_line.Get(), m_lined.Get(), m_most.Get(), view, clip, a, m_inksView.Get(), l.count);
        pass(r.sheet.target.Get(), m_whole.Get(), m_tinted.Get(), m_over.Get(), view, clip, a, m_cover.view.Get(), 1);
    }
    ++m_made;
    return SUCCEEDED(m_error);
}

bool Inks::draw(const Composer::Image &canvas, const std::shared_ptr<const core::Strokes> &s) {
    if (!s || s->empty()) return true;
    if (FAILED(m_error) || !canvas) return false;
    auto i = std::find_if(m_ready.begin(), m_ready.end(), [&](const Ready &r) { return r.strokes == s && r.w == canvas.width && r.h == canvas.height; });
    if (i != m_ready.end()) m_ready.splice(m_ready.begin(), m_ready, i);
    else {
        Ready r;
        if (m_ready.size() >= kKeep) m_ready.pop_back();
        r.strokes = s;
        r.w = canvas.width;
        r.h = canvas.height;
        if (!make(r)) return false;
        m_ready.push_front(std::move(r));
    }
    const Ready &r = m_ready.front();
    if (!r.sheet.texture) return true;
    const D3D11_VIEWPORT view{0, 0, float(canvas.width), float(canvas.height), 0, 1};
    const D3D11_RECT clip{r.x, r.y, r.x + r.sheet.w, r.y + r.sheet.h};
    pass(canvas.target.Get(), m_whole.Get(), m_stamp.Get(), m_over.Get(), view, clip, {{float(r.x), float(r.y)}, {}, {}, 0, {}}, r.sheet.view.Get(), 1);
    return SUCCEEDED(m_error);
}

}  // namespace engine
