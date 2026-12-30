#include "compose.h"
#include <algorithm>
#include <cmath>
#include "effects_blur.h"
#include "effects_effects.h"
#include "effects_joined.h"

namespace engine {
namespace {
struct Step { int kind[4]; float a[4], b[4], c[4]; };
struct StepsArgs { int size[2], flip[2]; float unit[2], sharp; int count, last, unused[3]; Step steps[16]; };
struct BoxArgs { int extent[2], down, whole; float part, share; int unused[2]; };
struct JoinArgs { int frame[2], kind; float k; int side, unused[3]; };
static_assert(sizeof(StepsArgs) == 48 + 16 * 64 && sizeof(StepsArgs) <= Composer::kArgs && sizeof(BoxArgs) == 32 && sizeof(JoinArgs) == 32);

float pct(double v) { return float(v / 100); }

Step stepOf(const Effect &e) {
    Step s{};
    s.kind[0] = e.kind;
    const auto &v = e.v;
    switch (e.kind) {
    case Effect::Color: {
        const double k = v[1] / 100;
        s.a[0] = float(std::exp2(v[0] / 100));
        s.a[1] = float(k >= 0 ? 1 + k : 1 + .8 * k);
        s.a[2] = 1 + pct(v[2]);
        s.a[3] = pct(v[3]);
        s.b[0] = pct(v[4]);
        s.b[1] = pct(v[5]);
        break;
    }
    case Effect::Cube:
        s.kind[1] = e.lut->line;
        s.kind[2] = e.lut->side;
        for (std::size_t i = 0; i < 3; ++i) { s.a[i] = e.lut->min[i]; s.b[i] = 1 / (e.lut->max[i] - e.lut->min[i]); }
        s.a[3] = pct(v[0]);
        break;
    case Effect::Grain:
        s.kind[1] = int(std::uint32_t(e.frame));
        s.kind[2] = int(e.seed);
        s.a[0] = pct(v[0]);
        s.a[1] = float(1 / std::max(v[1], .1));
        break;
    case Effect::Edges:
        s.a[0] = pct(v[0]);
        s.a[1] = .2f + 1.2f * pct(v[1]);
        s.a[2] = s.a[1] + .02f + pct(v[2]);
        break;
    case Effect::Key: {
        const double r = e.color[0] / 255, g = e.color[1] / 255, b = e.color[2] / 255, y = .2126 * r + .7152 * g + .0722 * b;
        const double cb = (b - y) / 1.8556, cr = (r - y) / 1.5748, n = std::hypot(cb, cr);
        s.a[0] = pct(v[0]) / 2;
        s.a[1] = s.a[0] + std::max(.001f, pct(v[1]) / 2);
        s.a[2] = pct(v[2]);
        s.b[0] = float(cb);
        s.b[1] = float(cr);
        if (n > 1e-4) { s.b[2] = float(cb / n); s.b[3] = float(cr / n); }   // у серого фона отблеска нет
        break;
    }
    default: break;
    }
    return s;
}
}  // namespace

std::shared_ptr<const Lut> makeLut(ID3D11Device *device, std::span<const std::array<float, 4>> points, int line, int side,
                                   const std::array<float, 3> &min, const std::array<float, 3> &max) {
    auto r = std::make_shared<Lut>();
    r->line = line;
    r->side = side;
    r->min = min;
    r->max = max;
    const D3D11_BUFFER_DESC d{UINT(points.size_bytes()), D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE};
    const D3D11_SUBRESOURCE_DATA data{points.data()};
    Microsoft::WRL::ComPtr<ID3D11Buffer> b;
    const CD3D11_SHADER_RESOURCE_VIEW_DESC v(D3D11_SRV_DIMENSION_BUFFER, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, UINT(points.size()));
    if (points.empty() || FAILED(device->CreateBuffer(&d, &data, &b)) || FAILED(device->CreateShaderResourceView(b.Get(), &v, &r->view))) return nullptr;
    return r;
}

void Composer::prepareEffects() {
    ok(m_device->CreateComputeShader(g_blur, sizeof g_blur, nullptr, &m_blur));
    ok(m_device->CreatePixelShader(g_effects, sizeof g_effects, nullptr, &m_effects));
    ok(m_device->CreatePixelShader(g_joined, sizeof g_joined, nullptr, &m_joined));
}

Composer::Image Composer::blur(const Image &p, double radius) {
    const double k = std::min(p.showWidth, p.showHeight) / 1080.;
    Image now = p;
    for (const int down : {0, 1}) {
        const double r = radius * k * (down ? double(p.height) / p.showHeight : double(p.width) / p.showWidth);
        if (r < 1e-3) continue;
        const int lines = down ? p.width : p.height;
        BoxArgs a{{p.width, p.height}, down, int(std::floor(r)), 0, float(1 / (2 * r + 1)), {}};
        a.part = float(r - a.whole);
        for (int i = 0; i < 3; ++i) {                          // три прохода — почти гауссово
            Image to = make(p.width, p.height, DXGI_FORMAT_R16G16B16A16_FLOAT, true);
            if (!to || !put(&a, sizeof a)) return {};
            m_context->CSSetShader(m_blur.Get(), nullptr, 0);
            m_context->CSSetConstantBuffers(0, 1, m_args.GetAddressOf());
            m_context->CSSetShaderResources(0, 1, now.view.GetAddressOf());
            m_context->CSSetUnorderedAccessViews(0, 1, to.write.GetAddressOf(), nullptr);
            m_context->Dispatch(UINT(lines + 63) / 64, 1, 1);
            ID3D11ShaderResourceView *none = nullptr;
            ID3D11UnorderedAccessView *off = nullptr;
            m_context->CSSetShaderResources(0, 1, &none);
            m_context->CSSetUnorderedAccessViews(0, 1, &off, nullptr);
            to.showWidth = p.showWidth;
            to.showHeight = p.showHeight;
            now = std::move(to);
        }
    }
    return now;
}

Composer::Image Composer::effects(const Image &picture, std::span<const Effect> list) {
    if (!picture) return {};
    Image now = picture;
    bool bright = false;                                       // мог появиться свет вне 0…1
    const auto usable = [](const Effect &e) { return e.kind != Effect::Cube || e.lut; };
    for (std::size_t i = 0; i < list.size() || bright;) {
        while (i < list.size() && !usable(list[i])) ++i;
        if (i < list.size() && list[i].kind == Effect::Blur) {
            now = blur(now, list[i++].v[0]);
            if (!now) return {};
            continue;
        }
        if (i == list.size() && !bright) break;
        StepsArgs a{};
        a.size[0] = now.width;
        a.size[1] = now.height;
        const double k = std::min(now.showWidth, now.showHeight) / 1080.;
        a.unit[0] = float(now.showWidth / k / now.width);
        a.unit[1] = float(now.showHeight / k / now.height);
        Image soft;
        const Lut *lut = nullptr;
        if (i < list.size() && list[i].kind == Effect::Sharpen) {
            soft = blur(now, 1.5);
            if (!soft) return {};
            a.sharp = pct(list[i++].v[0]);
            bright = true;
        }
        while (i < list.size() && list[i].kind == Effect::Mirror && !a.sharp) { auto &f = a.flip[list[i++].v[0] > .5 ? 1 : 0]; f = !f; }
        for (; i < list.size() && a.count < 16; ++i) {
            const Effect &e = list[i];
            if (!usable(e)) continue;
            if (e.kind == Effect::Blur || e.kind == Effect::Sharpen || e.kind == Effect::Mirror) break;
            if (e.kind == Effect::Cube) { if (lut && lut != e.lut.get()) break; lut = e.lut.get(); }
            a.steps[a.count++] = stepOf(e);
            bright = true;
        }
        a.last = std::none_of(list.begin() + std::ptrdiff_t(i), list.end(), usable);
        if (a.last) bright = false;
        Image to = make(now.width, now.height);
        if (!to) return {};
        to.showWidth = now.showWidth;
        to.showHeight = now.showHeight;
        ID3D11ShaderResourceView *in[3]{now.view.Get(), soft.view.Get(), lut ? lut->view.Get() : nullptr};
        const D3D11_RECT all{0, 0, now.width, now.height};
        pass(m_effects.Get(), to.target.Get(), all, all, &a, UINT(48 + a.count * sizeof(Step)), in, 3, false);
        now = std::move(to);
    }
    return now;
}

void Composer::join(const Image &c, const Image &from, const Place &a, const Image &to, const Place &b, Join kind, double part, int side) {
    if (!c) return;
    Image was = canvas(c.width, c.height, true), next = canvas(c.width, c.height, true);
    if (!was || !next) return;
    add(was, from, a);
    add(next, to, b);
    const double k = std::clamp(part, 0., 1.);
    if (kind == Join::Blur) {                      // оба размываются к середине, там один растворяется в другом
        const double r = .06 * std::min(c.width, c.height) * std::sin(3.14159265358979323846 * k);
        if (r >= .5) {
            if (k < .75) was = blur(was, r);
            if (k > .25) next = blur(next, r);
            if (!was || !next) return;
        }
    }
    const JoinArgs args{{c.width, c.height}, int(kind), float(k), std::clamp(side, 0, 3), {}};
    ID3D11ShaderResourceView *in[2]{was.view.Get(), next.view.Get()};
    const D3D11_RECT all{0, 0, c.width, c.height};
    pass(m_joined.Get(), c.target.Get(), all, all, &args, sizeof args, in, 2, true);
}

}  // namespace engine
