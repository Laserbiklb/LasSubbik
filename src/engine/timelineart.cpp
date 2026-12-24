#include "timelineart.h"
#include "failure.h"
#include "timecode.h"
#include "timeline_bar.h"
#include "timeline_bars.h"
#include <algorithm>
#include <cmath>

namespace engine {
namespace {
constexpr UINT kBack = 0x1b1b1b, kPanel = 0x232323;

struct Paint { UINT fill, edge = 0; };
// Цвета — с листов «Таймлайн: как выглядят куски» и «Звук: выбран кусок»
Paint paintOf(core::Look l) {
    switch (l) {
    case core::Look::Video: return {0x364250};
    case core::Look::Voice: return {0x262d2a};
    case core::Look::Music: return {0x272b2f};
    case core::Look::Record: return {0x33282a};
    case core::Look::Subs: return {0x3b4450, 0x8ea6c4};
    case core::Look::Image: return {0x2c4260};
    case core::Look::Mask: return {0x413a59};
    }
    return {0x364250};
}
void put(float (&to)[4], UINT rgb, double k, double alpha) {
    for (int i = 0; i < 3; ++i) to[i] = float(std::min(1., (rgb >> (16 - i * 8) & 255) / 255. * k));
    to[3] = float(alpha);
}
std::wstring wide(const std::string &s) {
    std::wstring w(std::size_t(MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), int(w.size()));
    return w;
}
// Подпись длинной реплики всё равно не видна дальше края
std::string shortened(std::string s) {
    std::size_t n = 300;
    if (s.size() <= n) return s;
    while (n && (s[n] & 0xc0) == 0x80) --n;
    s.resize(n);
    return s;
}
}  // namespace

double TimelineScene::place(double at) const {
    if (!clock) return cursor;
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&f);
    const double now = double(t.QuadPart) * 1000 / double(f.QuadPart);
    return std::clamp(clock() + (at - now) / 1000 * rate, 0., open ? 1e9 : std::max(end(), cursor));
}

core::TimeView TimelineScene::seen(double at, double width) const {
    core::TimeView to = view;
    if (clock && follow) { const double now = place(at); to = core::followView(view, now, std::max(end(), now), width); }
    if (lasts <= 0 || at >= since + lasts) return to;
    const double k = 1 - std::clamp((at - since) / lasts, 0., 1.);
    return core::between(from, to, 1 - k * k * k);
}

TimelineArt::TimelineArt(const Tools &t) {
    check("таймлайн, вершины", t.device->CreateVertexShader(g_bars, sizeof g_bars, nullptr, &m_vs));
    check("таймлайн, точки", t.device->CreatePixelShader(g_bar, sizeof g_bar, nullptr, &m_ps));
    const CD3D11_BUFFER_DESC view(16, D3D11_BIND_CONSTANT_BUFFER, D3D11_USAGE_DYNAMIC, D3D11_CPU_ACCESS_WRITE);
    check("таймлайн, размер", t.device->CreateBuffer(&view, nullptr, &m_view));
    CD3D11_BLEND_DESC blend{CD3D11_DEFAULT{}};
    blend.RenderTarget[0].BlendEnable = TRUE;
    blend.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    blend.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    check("таймлайн, смешивание", t.device->CreateBlendState(&blend, &m_blend));
    CD3D11_RASTERIZER_DESC raster{CD3D11_DEFAULT{}};
    raster.CullMode = D3D11_CULL_NONE;
    raster.ScissorEnable = TRUE;
    check("таймлайн, обрезка", t.device->CreateRasterizerState(&raster, &m_raster));
    // Замок: значок lock, поле 16×16
    check("замок", t.shapes->CreatePathGeometry(&m_lock));
    Com<ID2D1GeometrySink> g;
    check("замок", m_lock->Open(&g));
    g->BeginFigure({5.5f, 7}, D2D1_FIGURE_BEGIN_HOLLOW);
    g->AddLine({5.5f, 5});
    g->AddArc(D2D1::ArcSegment({10.5f, 5}, {2.5f, 2.5f}, 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
    g->EndFigure(D2D1_FIGURE_END_OPEN);
    check("замок", g->Close());
    check("линия", t.shapes->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND), nullptr, 0, &m_round));
}

const TimelineArt::Text &TimelineArt::text(const Tools &t, const std::string &s, double px, bool bold) {
    const int size = int(std::lround(px * 20)) * 2 + bold;
    if (m_text.size() > 4000) m_text.clear();
    const auto [i, fresh] = m_text.try_emplace({size, s});
    if (!fresh) return i->second;
    auto &f = m_formats[size];
    if (!f) {
        check("CreateTextFormat", t.write->CreateTextFormat(L"Inter", t.fonts, bold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
                                                            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, float(size / 2) / 20.f, L"ru", &f));
        f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    }
    const std::wstring w = wide(s);
    Text &r = i->second;
    check("CreateTextLayout", t.write->CreateTextLayout(w.c_str(), UINT32(w.size()), f.Get(), 100000, 100, &r.layout));
    Com<IDWriteTypography> tnum;                       // цифры одной ширины, как во всём окне
    check("CreateTypography", t.write->CreateTypography(&tnum));
    tnum->AddFontFeature({DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES, 1});
    r.layout->SetTypography(tnum.Get(), {0, UINT32(w.size())});
    DWRITE_TEXT_METRICS m{};
    r.layout->GetMetrics(&m);
    r.width = m.widthIncludingTrailingWhitespace;
    r.height = m.height;
    return r;
}

void TimelineArt::flush(const Tools &t, ID3D11RenderTargetView *target, int width, int height, int top) {
    m_drawn = int(m_quads.size());
    if (m_quads.empty()) return;
    if (m_quads.size() > m_room) {
        m_room = std::max<std::size_t>(1024, m_quads.size() * 2);
        CD3D11_BUFFER_DESC d(UINT(m_room * sizeof(Quad)), D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DYNAMIC, D3D11_CPU_ACCESS_WRITE, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, sizeof(Quad));
        check("таймлайн, список", t.device->CreateBuffer(&d, nullptr, m_buffer.ReleaseAndGetAddressOf()));
        check("таймлайн, список", t.device->CreateShaderResourceView(m_buffer.Get(), nullptr, m_list.ReleaseAndGetAddressOf()));
    }
    D3D11_MAPPED_SUBRESOURCE m{};
    check("таймлайн, запись", t.context->Map(m_buffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m));
    std::memcpy(m.pData, m_quads.data(), m_quads.size() * sizeof(Quad));
    t.context->Unmap(m_buffer.Get(), 0);
    check("таймлайн, запись", t.context->Map(m_view.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m));
    const float size[4] = {float(width), float(height), 0, 0};
    std::memcpy(m.pData, size, sizeof size);
    t.context->Unmap(m_view.Get(), 0);
    ID3D11DeviceContext *c = t.context;
    const CD3D11_VIEWPORT port(0.f, 0.f, float(width), float(height));
    const D3D11_RECT cut{0, top, width, height};
    c->OMSetRenderTargets(1, &target, nullptr);
    c->OMSetBlendState(m_blend.Get(), nullptr, ~0u);
    c->RSSetState(m_raster.Get());
    c->RSSetViewports(1, &port);
    c->RSSetScissorRects(1, &cut);
    c->IASetInputLayout(nullptr);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    c->VSSetShader(m_vs.Get(), nullptr, 0);
    c->PSSetShader(m_ps.Get(), nullptr, 0);
    c->VSSetConstantBuffers(0, 1, m_view.GetAddressOf());
    c->VSSetShaderResources(0, 1, m_list.GetAddressOf());
    c->PSSetShaderResources(0, 1, m_list.GetAddressOf());
    c->DrawInstanced(4, UINT(m_quads.size()), 0, 0);
    c->ClearState();
}

void TimelineArt::draw(const Tools &t, ID3D11RenderTargetView *target, ID2D1Bitmap1 *bitmap, int width, int height, const TimelineScene &s, double at) {
    const double k = s.scale, wide_ = width / k;
    const core::TimeView v = s.seen(at, wide_);
    const int ruler = int(std::lround(s.ruler * k));
    // Начало — на целой точке экрана: при прокрутке клипы не дрожат друг относительно друга
    const double dots = v.scale * k, base = std::round(v.start * dots);
    const auto dot = [&](double seconds) { return std::round(seconds * dots) - base; };
    const auto flick = [&](std::int64_t f) { return std::round(double(f) / double(core::kFlicks) * dots) - base; };
    const float back[4] = {(kBack >> 16 & 255) / 255.f, (kBack >> 8 & 255) / 255.f, (kBack & 255) / 255.f, 1};
    t.context->ClearRenderTargetView(target, back);

    struct Label { const core::Bar *bar; float x, y, w, h, alpha; bool locked, lost; };
    std::vector<Label> labels;
    m_quads.clear();
    const std::size_t rows = s.rows ? std::min(s.rows->rows.size(), s.lanes.size()) : 0;
    const std::int64_t from = std::int64_t(v.start * double(core::kFlicks));
    for (std::size_t r = 0; r < rows; ++r) {
        const core::Lane &lane = s.lanes[r];
        const core::TrackRow &row = *s.rows->rows[r];
        const double top = ruler + std::round((lane.y - s.scroll + 1) * k), bottom = ruler + std::round((lane.y - s.scroll + lane.h - 1) * k);
        if (bottom <= ruler || top >= height) continue;
        const bool sound = row.track->type == int(core::TrackType::Audio), shown = sound ? !row.track->muted : row.track->visible;
        double last = -1e18;                           // докуда уже закрашено: клипы мельче точки не повторяются
        for (std::size_t i = row.from(from); i < row.bars.size(); ++i) {
            const core::Bar &b = row.bars[i];
            const double x = flick(b.start);
            if (x >= width) break;
            double end = std::max(flick(b.end), x + 1);
            if (end <= last) continue;
            last = end;
            if (end - x > 4 * k) end -= std::max(1., std::round(k));      // между соседями видна щель
            const Paint c = paintOf(b.look);
            const bool lost = b.media && s.lost && s.lost->contains(b.media->id);
            const double alpha = (shown && !b.off ? 1. : .4) * (row.track->locked ? .7 : 1.), light = b.id == s.hover ? 1.2 : 1;
            Quad q{};
            // За краями окна — запас, чтобы скругление не появлялось на краю
            const double left = std::max(x, -64.), right = std::min(end, width + 64.);
            q.rect[0] = float(left); q.rect[1] = float(top); q.rect[2] = float(right - left); q.rect[3] = float(bottom - top);
            put(q.a, lost ? 0x5a2b2b : c.fill, light, alpha);
            put(q.b, lost ? 0x4a2424 : c.fill, light * (lost ? 1 : .886), alpha);
            q.stripe = float(lost ? 7 * k : row.track->locked ? 8 * k : 0);
            put(q.edge, c.edge, light, alpha);
            q.left = c.edge && end - x > 6 * k ? float(x + 3 * k - left) : 0.f;
            q.radius = float(std::min({4 * k, (end - x) / 2, (bottom - top) / 2}));
            if (end - x < 3) q.radius = 0;
            m_quads.push_back(q);
            if (b.look != core::Look::Voice && b.look != core::Look::Music && b.look != core::Look::Record && end - std::max(x, 0.) > 22 * k && bottom - top >= 14 * k)
                labels.push_back({&b, float(x), float(top), float(end - x), float(bottom - top), float(alpha), row.track->locked, lost});
            else if (lost && end - std::max(x, 0.) > 22 * k && bottom - top >= 14 * k)
                labels.push_back({&b, float(x), float(top), float(end - x), float(bottom - top), float(alpha), row.track->locked, lost});
        }
    }
    flush(t, target, width, height, ruler);

    ID2D1DeviceContext *d = t.d2d;
    d->SetTarget(bitmap);
    d->BeginDraw();
    const auto color = [&](UINT rgb, float a = 1) { t.brush->SetColor(D2D1::ColorF(rgb, a)); };
    const auto fill = [&](double x, double y, double w, double h, UINT rgb, float a = 1) {
        color(rgb, a);
        d->FillRectangle(D2D1::RectF(float(x), float(y), float(x + w), float(y + h)), t.brush);
    };
    if (t.fonts) for (const Label &l : labels) {
        const double size = (l.bar->look == core::Look::Subs ? 12 : 11.5) * k;
        // Имя остаётся на виду, когда начало клипа ушло за край
        const double seen = std::max(0.f, l.x);
        double x = seen + 7 * k + (l.bar->look == core::Look::Subs && l.x >= 0 ? 3 * k : 0);
        const double right = l.x + l.w - 4 * k;
        if (right - x < 6 * k) continue;
        d->PushAxisAlignedClip(D2D1::RectF(float(seen), std::max(l.y, float(ruler)), float(right), l.y + l.h), D2D1_ANTIALIAS_MODE_ALIASED);
        const auto say = [&](const std::string &what, bool bold, UINT rgb) {
            const Text &z = text(t, what, size, bold);
            color(rgb, l.alpha);
            d->DrawTextLayout(D2D1::Point2F(float(std::round(x)), std::round(l.y + (l.h - z.height) / 2)), z.layout.Get(), t.brush);
            x += z.width;
        };
        if (l.locked) {
            const float side = float(12 * k / 16), y = std::round(l.y + (l.h - float(12 * k)) / 2);
            d->SetTransform(D2D1::Matrix3x2F::Scale(side, side) * D2D1::Matrix3x2F::Translation(float(std::round(x)), y));
            color(0xffffff, l.alpha);
            d->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(3.5f, 7, 12.5f, 13.5f), 1.5f, 1.5f), t.brush, 1.5f);
            d->DrawGeometry(m_lock.Get(), t.brush, 1.5f, m_round.Get());
            d->SetTransform(D2D1::Matrix3x2F::Identity());
            x += 16 * k;
        }
        say(shortened(core::barName(*l.bar)) + (l.lost ? s.lostText : std::string()), false, 0xffffff);
        if (const std::string speed = core::barSpeed(*l.bar); !speed.empty() && !l.lost) { x += 4 * k; say(speed, true, 0xa9c8ff); }
        d->PopAxisAlignedClip();
    }

    // Линейка: чёрточка 1×12, подпись правее на 5 точек
    fill(0, 0, width, ruler, kPanel);
    const double one = std::max(1., std::round(k));
    const double step = core::markStep(v.scale, 90);
    for (const core::Mark &m : core::marks(v.start, v.scale, wide_)) {
        const double x = dot(m.seconds);
        fill(x, std::round(6 * k), one, std::round(12 * k), 0x4a4a4a);
        if (!t.fonts) continue;
        const Text &z = text(t, core::formatMark(m.seconds, step), 11 * k, false);
        color(0xa6a6a6);
        d->DrawTextLayout(D2D1::Point2F(float(x + std::round(5 * k)), float(std::round(5 * k))), z.layout.Get(), t.brush);
    }
    for (const TimelineScene::Stripe &z : s.stripes) {
        const double a = std::max(0., dot(z.from)), b = std::min(double(width), dot(z.to)), thick = std::max(1., std::round(2 * k));
        if (b > a) fill(a, ruler - thick, b - a, thick, z.ready ? 0x4d94ff : 0x5e5e5e);
    }
    // Полоса прокрутки дорожек — поверх, когда они не помещаются
    if (const int all = core::lanesHeight(s.lanes); all > (height - ruler) / k + .5) {
        const double room = height - ruler, h = std::max(24 * k, room * room / (all * k)), y = ruler + (room - h) * s.scroll / std::max(1., all - room / k);
        color(0x555555);
        d->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(float(width - 8 * k), float(y), float(width - 3 * k), float(y + h)), float(2.5 * k), float(2.5 * k)), t.brush);
    }
    const auto line = [&](double seconds, UINT rgb) {
        const double x = dot(seconds), w = std::max(1., std::round((s.bright ? 2.5 : 1.5) * k));
        if (x > -3 && x < width) fill(x - (s.bright ? std::round(.5 * k) : 0), ruler, w, height - ruler, rgb);
    };
    line(s.clock && !s.line ? s.place(at) : s.cursor, s.bright && !(s.clock && s.line) ? 0xff8080 : 0xff5a5a);
    if (s.clock && s.line) line(s.place(at), 0xf2f2f2);
    const HRESULT hr = d->EndDraw();
    d->SetTarget(nullptr);
    check("EndDraw", hr);
}

}  // namespace engine
