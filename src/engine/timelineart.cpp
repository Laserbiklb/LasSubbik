#include "timelineart.h"
#include "cross.h"
#include "level.h"
#include "levelgrip.h"
#include "person.h"
#include "failure.h"
#include "timecode.h"
#include "timeline_bar.h"
#include "timeline_bars.h"
#include "timeline_tile.h"
#include "timeline_tiles.h"
#include "timeline_wave.h"
#include "timeline_waved.h"
#include <algorithm>
#include <iterator>
#include <cmath>
#include <cstring>

namespace engine {
namespace {
constexpr UINT kBack = 0x1b1b1b, kPanel = 0x232323;
constexpr UINT kMarkFill = 0x2f4b4a;                   // полоска водяного знака

struct Paint { UINT fill, edge = 0, ink = 0; };
// Цвета — с листов «Таймлайн: как выглядят куски» и «Звук: выбран кусок»
Paint paintOf(core::Look l) {
    switch (l) {
    case core::Look::Video: return {0x364250};
    case core::Look::Voice: return {0x262d2a, 0, 0x7d9c8e};
    case core::Look::Music: return {0x272b2f, 0, 0x75899a};
    case core::Look::Record: return {0x33282a, 0, 0xb38a8a};
    case core::Look::Subs: return {0x3b4450, 0x8ea6c4};
    case core::Look::Image: return {0x2c4260};
    case core::Look::Mask: return {0x413a59};
    case core::Look::Drawing: return {0x5b3350};
    case core::Look::Compound: return {0x5a4a2c, 0, 0xc4a66a};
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
core::Id groupOf(const core::Bar &b) { return b.kind == core::Kind::Clip ? static_cast<const core::Clip &>(*b.what).group : b.kind == core::Kind::Cue ? static_cast<const core::Cue &>(*b.what).group : static_cast<const core::Block &>(*b.what).group; }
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
    check("миниатюры, вершины", t.device->CreateVertexShader(g_tiles, sizeof g_tiles, nullptr, &m_tileVs));
    check("миниатюры, точки", t.device->CreatePixelShader(g_tile, sizeof g_tile, nullptr, &m_tilePs));
    check("волна, вершины", t.device->CreateVertexShader(g_wave, sizeof g_wave, nullptr, &m_waveVs));
    check("волна, точки", t.device->CreatePixelShader(g_waved, sizeof g_waved, nullptr, &m_wavePs));
    static_assert(sizeof(Sound) % 16 == 0);
    const CD3D11_BUFFER_DESC sound(sizeof(Sound), D3D11_BIND_CONSTANT_BUFFER, D3D11_USAGE_DYNAMIC, D3D11_CPU_ACCESS_WRITE);
    check("волна, настройки", t.device->CreateBuffer(&sound, nullptr, &m_sound));
    CD3D11_SAMPLER_DESC smooth{CD3D11_DEFAULT{}};
    smooth.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    check("миниатюры, сглаживание", t.device->CreateSamplerState(&smooth, &m_smooth));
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
    // Маркер: значок mrk
    check("маркер", t.shapes->CreatePathGeometry(&m_flag));
    check("маркер", m_flag->Open(&g));
    g->BeginFigure({4.5f, 2.5f}, D2D1_FIGURE_BEGIN_FILLED);
    g->AddLine({11.5f, 2.5f});
    g->AddLine({11.5f, 10.5f});
    g->AddLine({8, 13.5f});
    g->AddLine({4.5f, 10.5f});
    g->EndFigure(D2D1_FIGURE_END_CLOSED);
    check("маркер", g->Close());
    // Наконечник красной линии: 13×15, остриём вниз, верхние углы скруглены
    check("наконечник", t.shapes->CreatePathGeometry(&m_head));
    check("наконечник", m_head->Open(&g));
    g->BeginFigure({-4, 0}, D2D1_FIGURE_BEGIN_FILLED);
    g->AddLine({4, 0});
    g->AddArc(D2D1::ArcSegment({6.5f, 2.5f}, {2.5f, 2.5f}, 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
    g->AddLine({6.5f, 8});
    g->AddLine({0, 15});
    g->AddLine({-6.5f, 8});
    g->AddLine({-6.5f, 2.5f});
    g->AddArc(D2D1::ArcSegment({-4, 0}, {2.5f, 2.5f}, 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
    g->EndFigure(D2D1_FIGURE_END_CLOSED);
    check("наконечник", g->Close());
    // Слои у составного: значок lay
    check("слои", t.shapes->CreatePathGeometry(&m_layers));
    check("слои", m_layers->Open(&g));
    g->BeginFigure({8, 2}, D2D1_FIGURE_BEGIN_HOLLOW);
    for (const D2D1_POINT_2F q : {D2D1_POINT_2F{14, 5.5f}, {8, 9}, {2, 5.5f}}) g->AddLine(q);
    g->EndFigure(D2D1_FIGURE_END_CLOSED);
    for (const float y : {8.3f, 11.f}) {
        g->BeginFigure({2.5f, y}, D2D1_FIGURE_BEGIN_HOLLOW);
        g->AddLine({8, y + 3.2f});
        g->AddLine({13.5f, y});
        g->EndFigure(D2D1_FIGURE_END_OPEN);
    }
    check("слои", g->Close());
    // Цепочка у соединённых
    check("цепочка", t.shapes->CreatePathGeometry(&m_chain));
    check("цепочка", m_chain->Open(&g));
    const auto arc = [](float x, float y) { return D2D1::ArcSegment({x, y}, {2.3f, 2.3f}, 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL); };
    g->BeginFigure({7, 9.5f}, D2D1_FIGURE_BEGIN_HOLLOW);
    g->AddLine({9, 6.5f});
    g->EndFigure(D2D1_FIGURE_END_OPEN);
    g->BeginFigure({6.5f, 11.5f}, D2D1_FIGURE_BEGIN_HOLLOW);
    g->AddLine({5.5f, 12.5f});
    g->AddArc(arc(2.2f, 9.2f));
    g->AddLine({4.2f, 7.2f});
    g->AddArc(arc(7.5f, 7));
    g->EndFigure(D2D1_FIGURE_END_OPEN);
    g->BeginFigure({9.5f, 4.5f}, D2D1_FIGURE_BEGIN_HOLLOW);
    g->AddLine({10.5f, 3.5f});
    g->AddArc(arc(13.8f, 6.8f));
    g->AddLine({11.8f, 8.8f});
    g->AddArc(arc(8.5f, 9));
    g->EndFigure(D2D1_FIGURE_END_OPEN);
    check("цепочка", g->Close());
    check("линия", t.shapes->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND), nullptr, 0, &m_round));
    const float dashes[] = {3, 2.5f};
    check("пунктир", t.shapes->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_LINE_JOIN_MITER, 10, D2D1_DASH_STYLE_CUSTOM), dashes, 2, &m_dash));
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

template <class T> void TimelineArt::fillList(const Tools &t, List<T> &l, const std::vector<T> &v) {
    if (v.size() > l.room) {
        l.room = std::max<std::size_t>(1024, v.size() * 2);
        const CD3D11_BUFFER_DESC d(UINT(l.room * sizeof(T)), D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_DYNAMIC, D3D11_CPU_ACCESS_WRITE, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, sizeof(T));
        check("таймлайн, список", t.device->CreateBuffer(&d, nullptr, l.buffer.ReleaseAndGetAddressOf()));
        check("таймлайн, список", t.device->CreateShaderResourceView(l.buffer.Get(), nullptr, l.view.ReleaseAndGetAddressOf()));
    }
    D3D11_MAPPED_SUBRESOURCE m{};
    check("таймлайн, запись", t.context->Map(l.buffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m));
    std::memcpy(m.pData, v.data(), v.size() * sizeof(T));
    t.context->Unmap(l.buffer.Get(), 0);
}

void TimelineArt::setUp(const Tools &t, ID3D11RenderTargetView *target, int width, int height, int top) {
    D3D11_MAPPED_SUBRESOURCE m{};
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
    c->VSSetConstantBuffers(0, 1, m_view.GetAddressOf());
}

void TimelineArt::flush(const Tools &t, ID3D11RenderTargetView *target, int width, int height, int top) {
    m_shown = {int(m_quads.size()), int(m_tiles.size()), int(m_waves.size())};
    m_drawn = m_shown.bars;
    if (m_quads.empty()) return;
    ID3D11DeviceContext *c = t.context;
    fillList(t, m_quadList, m_quads);
    if (!m_tiles.empty()) fillList(t, m_tileList, m_tiles);
    setUp(t, target, width, height, top);
    c->VSSetShader(m_vs.Get(), nullptr, 0);
    c->PSSetShader(m_ps.Get(), nullptr, 0);
    c->VSSetShaderResources(0, 1, m_quadList.view.GetAddressOf());
    c->PSSetShaderResources(0, 1, m_quadList.view.GetAddressOf());
    c->DrawInstanced(4, UINT(m_quads.size()), 0, 0);
    if (!m_tiles.empty()) {
        c->VSSetShader(m_tileVs.Get(), nullptr, 0);
        c->PSSetShader(m_tilePs.Get(), nullptr, 0);
        c->VSSetShaderResources(0, 1, m_tileList.view.GetAddressOf());
        ID3D11ShaderResourceView *in[2] = {m_tileList.view.Get(), m_atlasView.Get()};
        c->PSSetShaderResources(0, 2, in);
        c->PSSetSamplers(0, 1, m_smooth.GetAddressOf());
        c->DrawInstanced(4, UINT(m_tiles.size()), 0, 0);
    }
    if (!m_waves.empty()) {
        c->VSSetShader(m_waveVs.Get(), nullptr, 0);
        c->PSSetShader(m_wavePs.Get(), nullptr, 0);
        c->VSSetConstantBuffers(1, 1, m_sound.GetAddressOf());
        c->PSSetConstantBuffers(1, 1, m_sound.GetAddressOf());
        for (const WaveJob &j : m_waves) {
            ID3D11ShaderResourceView *v = peaksOf(t, j.wave);
            D3D11_MAPPED_SUBRESOURCE m{};
            check("волна, запись", c->Map(m_sound.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m));
            std::memcpy(m.pData, &j.args, sizeof j.args);
            c->Unmap(m_sound.Get(), 0);
            c->PSSetShaderResources(2, 1, &v);
            c->Draw(4, 0);
        }
    }
    c->ClearState();
    // Волны, которых давно нет на экране, видеопамять не занимают
    std::erase_if(m_peaks, [&](const auto &x) { return x.second.used + 120 < m_tick; });
}

int TimelineArt::cellOf(const Tools &t, const Strips::PicturePtr &p) {
    if (const auto i = m_where.find(p.get()); i != m_where.end()) { m_cells[std::size_t(i->second)].used = m_tick; return i->second; }
    if (!m_atlas) {
        const CD3D11_TEXTURE2D_DESC d(DXGI_FORMAT_B8G8R8A8_UNORM, UINT(kCellsX * Strips::kPictureW), UINT(kCellsY * Strips::kPictureH), kSlices, kLevels);
        check("миниатюры", t.device->CreateTexture2D(&d, nullptr, &m_atlas));
        check("миниатюры", t.device->CreateShaderResourceView(m_atlas.Get(), nullptr, &m_atlasView));
        m_cells.assign(std::size_t(kCellsX * kCellsY * kSlices), {});
    }
    int at = -1;
    for (int i = 0; i < int(m_cells.size()); ++i) {
        const Cell &c = m_cells[std::size_t(i)];
        if (!c.picture) { at = i; break; }
        if (c.used < m_tick && (at < 0 || c.used < m_cells[std::size_t(at)].used)) at = i;
    }
    if (at < 0) return -1;
    Cell &c = m_cells[std::size_t(at)];
    if (c.picture) m_where.erase(c.picture.get());
    c = {p, m_tick};
    m_where[p.get()] = at;
    // Уменьшенные копии считаем сами: в общей картинке соседи не должны смешиваться
    std::vector<std::uint32_t> now = p->dots, next;
    int w = p->w, h = p->h;
    const int x = at % (kCellsX * kCellsY) % kCellsX * Strips::kPictureW, y = at % (kCellsX * kCellsY) / kCellsX * Strips::kPictureH;
    for (int l = 0; l < kLevels; ++l) {
        const D3D11_BOX box{UINT(x >> l), UINT(y >> l), 0, UINT((x >> l) + w), UINT((y >> l) + h), 1};
        t.context->UpdateSubresource(m_atlas.Get(), D3D11CalcSubresource(UINT(l), UINT(at / (kCellsX * kCellsY)), kLevels), &box, now.data(), UINT(w * 4), 0);
        const int nw = std::max(1, (w + 1) / 2), nh = std::max(1, (h + 1) / 2);
        next.assign(std::size_t(nw) * std::size_t(nh), 0);
        for (int j = 0; j < nh; ++j)
            for (int i = 0; i < nw; ++i) {
                std::uint32_t r = 0;
                const int x1 = std::min(w - 1, i * 2 + 1), y1 = std::min(h - 1, j * 2 + 1);
                const std::uint32_t q[4] = {now[std::size_t(j * 2 * w + i * 2)], now[std::size_t(j * 2 * w + x1)], now[std::size_t(y1 * w + i * 2)], now[std::size_t(y1 * w + x1)]};
                for (int s = 0; s < 32; s += 8) r |= (((q[0] >> s & 255) + (q[1] >> s & 255) + (q[2] >> s & 255) + (q[3] >> s & 255) + 2) / 4) << s;
                next[std::size_t(j * nw + i)] = r;
            }
        now.swap(next);
        w = nw;
        h = nh;
    }
    return at;
}

ID3D11ShaderResourceView *TimelineArt::peaksOf(const Tools &t, const std::shared_ptr<const core::Wave> &w) {
    Peaks &p = m_peaks[w.get()];
    p.used = m_tick;
    if (!p.view) {
        p.wave = w;
        const auto &v = w->peaks();
        const CD3D11_BUFFER_DESC d(UINT(v.size() * sizeof(core::Peak)), D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_IMMUTABLE);
        const D3D11_SUBRESOURCE_DATA data{v.data(), 0, 0};
        check("волна", t.device->CreateBuffer(&d, &data, &p.buffer));
        const CD3D11_SHADER_RESOURCE_VIEW_DESC vd(p.buffer.Get(), DXGI_FORMAT_R16G16_SNORM, 0, UINT(v.size()));
        check("волна", t.device->CreateShaderResourceView(p.buffer.Get(), &vd, &p.view));
    }
    return p.view.Get();
}

// Миниатюры стоят на местах файла, а не клипа: подрезали край или разрезали — остальные не сдвинулись
void TimelineArt::pictures(const Tools &t, Strips &s, const core::Bar &b, const float bar[4], double x, double end, double dots, float alpha, float radius, int width) {
    const double shape = s.shape(*b.media);
    if (shape <= 0 || b.kind != core::Kind::Clip) return;
    const auto &c = static_cast<const core::Clip &>(*b.what);
    const double high = bar[3], wide_ = std::max(8., std::round(high * std::min(shape, double(Strips::kPictureW) / Strips::kPictureH * 1.6)));
    const double speed = double(c.speedNum) / double(c.speedDen), perDot = speed * double(core::kFlicks) / dots;     // времени файла в точке
    const std::int64_t step = std::int64_t(wide_ * perDot), pieceEnd = core::pieceEnd(c);
    // Где на экране начало файла: у идущего назад оно справа
    const double zero = c.reversed ? x + double(pieceEnd) / perDot : x - double(c.in) / perDot;
    const double left = std::max(x, 0.), right = std::min(end, double(width));
    const auto number = [&](double at) { return std::floor((c.reversed ? zero - at : at - zero) / wide_); };
    double first = number(c.reversed ? right : left), last = number(c.reversed ? left : right);
    if (b.media->type == int(core::MediaType::Image)) { first = std::floor((left - x) / wide_); last = std::floor((right - x) / wide_); }
    const bool still = b.media->type == int(core::MediaType::Image);
    for (double n = first; n <= last && n < first + 2000; ++n) {
        const double from = still ? x + n * wide_ : c.reversed ? zero - (n + 1) * wide_ : zero + n * wide_;
        if (from >= right || from + wide_ <= left) continue;
        const std::int64_t time = still ? 0 : std::clamp<std::int64_t>(std::int64_t(n * wide_ * perDot), c.in, std::max(c.in, pieceEnd - 1));
        const auto p = s.picture(*b.media, time, step);
        if (!p) continue;
        const int cell = cellOf(t, p);
        if (cell < 0) return;
        const double a = std::max(std::round(from), double(bar[0])), z = std::min(std::round(from + wide_), double(bar[0] + bar[2]));
        if (z <= a) continue;
        Tile q{};
        q.rect[0] = float(a); q.rect[1] = bar[1]; q.rect[2] = float(z - a); q.rect[3] = bar[3];
        std::copy(bar, bar + 4, q.bar);
        // Картинка заполняет своё место целиком; лишнее по высоте или ширине — за краем
        const double fit = std::max(wide_ / p->w, high / p->h), w = kCellsX * Strips::kPictureW, h = kCellsY * Strips::kPictureH;
        const double cx = cell % (kCellsX * kCellsY) % kCellsX * Strips::kPictureW + (p->w - wide_ / fit) / 2, cy = cell % (kCellsX * kCellsY) / kCellsX * Strips::kPictureH + (p->h - high / fit) / 2;
        q.uv[0] = float((cx + (a - std::round(from)) / fit) / w);
        q.uv[1] = float(cy / h);
        q.uv[2] = float((z - a) / fit / w);
        q.uv[3] = float(high / fit / h);
        q.radius = radius;
        q.alpha = alpha * .75f;
        q.slice = float(cell / (kCellsX * kCellsY));
        q.level = float(std::clamp(std::log2(1 / fit), 0., double(kLevels - 1)));
        m_tiles.push_back(q);
    }
}

void TimelineArt::waves(Strips &s, const core::Bar &b, const float bar[4], double x, double end, double dots, UINT ink, float alpha, float radius, int width) {
    if (b.kind != core::Kind::Clip || end - x < 2) return;
    const auto &c = static_cast<const core::Clip &>(*b.what);
    const auto whole = s.wave(*b.media, c);
    const double perDot = double(c.speedNum) / double(c.speedDen) * 48000 / dots;    // отсчётов файла в точке
    const double head = c.reversed ? double(core::pieceEnd(c)) / 14700 : double(c.in) / 14700;
    const double left = std::max(x, 0.), right = std::min(end, double(width));
    if (right <= left) return;
    const auto job = [&](const std::shared_ptr<const core::Wave> &w, double from, double to, double origin, bool fine) {
        WaveJob j{w, {}};
        Sound &a = j.args;
        a.place[0] = float(from); a.place[1] = bar[1]; a.place[2] = float(to - from); a.place[3] = bar[3];
        std::copy(bar, bar + 4, a.whole);
        for (int i = 0; i < 3; ++i) a.ink[i] = float(ink >> (16 - i * 8) & 255) / 255.f;
        a.ink[3] = alpha;
        const double at = head + (c.reversed ? -1 : 1) * (from - x) * perDot - origin, base = std::floor(at);
        a.start = std::int32_t(base);
        a.part = float(at - base);
        a.step = float(c.reversed ? -perDot : perDot);
        const int level = w->levelFor(perDot);
        a.first = std::int32_t(w->step(level));
        a.offset = std::int32_t(w->offset(level));
        a.count = std::int32_t(w->count(level));
        a.radius = radius;
        a.single = fine && perDot < 2;
        if (c.levels.empty()) { a.gain = float(c.volume); m_waves.push_back(std::move(j)); return; }
        // Точки громкости: волна идёт за линией кусочками
        const core::ClipLevel level_(c);
        const double whole_ = head + (c.reversed ? -1 : 1) * (from - x) * perDot;
        for (double at_ = from; at_ < to; at_ += 6) {
            WaveJob piece = j;
            const double wide = std::min(6., to - at_), skip = (c.reversed ? -1 : 1) * (at_ - from) * perDot;
            piece.args.place[0] = float(at_);
            piece.args.place[2] = float(wide);
            const double begin = at + skip, low = std::floor(begin);
            piece.args.start = std::int32_t(low);
            piece.args.part = float(begin - low);
            piece.args.gain = float(level_.line(whole_ + skip + (c.reversed ? -1 : 1) * wide / 2 * perDot));
            m_waves.push_back(std::move(piece));
        }
    };
    if (perDot >= core::Wave(1, 256).first()) { if (whole) job(whole, left, right, 0, false); return; }
    // Крупно: куски по отсчётам; пока кусок считается — то, что есть, погрубее
    const auto fileAt = [&](double dot) { return head + (c.reversed ? -1 : 1) * (dot - x) * perDot; };
    const auto dotAt = [&](double sample) { return x + (c.reversed ? head - sample : sample - head) / perDot; };
    const double a = std::max(0., std::min(fileAt(left), fileAt(right))), z = std::max(fileAt(left), fileAt(right));
    for (std::int64_t n = std::int64_t(a) / Strips::kBlock; double(n) * Strips::kBlock < z; ++n) {
        const double d1 = dotAt(double(n) * Strips::kBlock), d2 = dotAt(double(n + 1) * Strips::kBlock);
        const double from = std::max(left, std::round(std::min(d1, d2))), to = std::min(right, std::round(std::max(d1, d2)));
        if (to <= from) continue;
        if (const auto w = s.block(*b.media, c, n)) job(w, from, to, double(n) * Strips::kBlock, true);
        else if (whole) job(whole, from, to, 0, false);
    }
}

// Сколько длится перекрёстное затухание с соседом: записано у левого
static std::int64_t crossWith(const core::TrackRow &row, const core::Bar &b, bool out) {
    const std::size_t i = std::size_t(&b - row.bars.data());
    if (out ? i + 1 >= row.bars.size() : !i) return 0;
    const core::Bar &a = out ? b : row.bars[i - 1], &z = out ? row.bars[i + 1] : b;
    if (a.kind != core::Kind::Clip || z.kind != core::Kind::Clip) return 0;
    const auto &c = static_cast<const core::Clip &>(*a.what);
    return c.joinTo && c.joinTo == z.id ? c.joinLength : 0;
}

static bool crossHush(const core::TrackRow &row, const core::Bar &b, bool out) {
    if (!crossWith(row, b, out)) return false;
    const core::Bar &a = out ? b : *(&b - 1);
    return static_cast<const core::Clip &>(*a.what).joinType == core::kHush;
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

    struct Label { const core::Bar *bar; float x, y, w, h, alpha; bool locked, lost, low = false, quiet = false; };    // low — в нижней строке; quiet — только значки
    std::vector<Label> labels;
    struct Note { const std::string *what; float x, y, right, h, alpha; };
    std::vector<Note> notes;
    struct Outline { float x, y, w, h, radius; bool ghost, chosen; const std::string *badge; };
    std::vector<Outline> outlines;
    struct Level { const core::Clip *clip; core::ClipBox box; float alpha; bool hover; std::int64_t before, after; bool hushIn = false, hushOut = false; };      // before и after — перекрёстное затухание с соседом слева и справа
    std::vector<Level> levels;
    m_quads.clear();
    m_tiles.clear();
    m_waves.clear();
    ++m_tick;
    if (s.strips) s.strips->begin(t.device);
    const std::size_t rows = s.rows ? std::min(s.rows->rows.size(), s.lanes.size()) : 0;
    const std::int64_t from = std::int64_t(v.start * double(core::kFlicks));
    for (std::size_t r = 0; r < rows; ++r) {
        const core::Lane &lane = s.lanes[r];
        const core::TrackRow &row = *s.rows->rows[r];
        const double top = ruler + std::round((lane.y - s.scroll + 1) * k), bottom = ruler + std::round((lane.y - s.scroll + lane.h - 1) * k);
        if (bottom <= ruler || top >= height) continue;
        const bool sound = row.track->type == int(core::TrackType::Audio), shown = sound ? !row.track->muted : row.track->visible;
        // Водяной знак: полоска во весь ролик
        if (row.track->type == int(core::TrackType::Mark)) {
            const double x = std::max(flick(0), -64.), end = std::min(flick(s.rows->end), width + 64.);
            if (end <= x) continue;
            Quad q{};
            q.rect[0] = float(x); q.rect[1] = float(top); q.rect[2] = float(end - x); q.rect[3] = float(bottom - top);
            const double alpha = (shown ? 1. : .4) * (row.track->locked ? .7 : 1.);
            put(q.a, kMarkFill, 1, alpha);
            put(q.b, kMarkFill, .886, alpha);
            q.stripe = float(row.track->locked ? 8 * k : 0);
            q.radius = float(std::min({4 * k, (end - x) / 2, (bottom - top) / 2}));
            m_quads.push_back(q);
            notes.push_back({&row.note, float(std::max(flick(0), 0.)), float(top), float(end), float(bottom - top), float(alpha)});
            continue;
        }
        double last = -1e18;                           // докуда уже закрашено: клипы мельче точки не повторяются
        for (std::size_t i = row.from(from); i < row.bars.size(); ++i) {
            const core::Bar &b = row.bars[i];
            const double x = flick(b.start);
            if (x >= width) break;
            double end = std::max(flick(b.end), x + 1);
            if (end <= last) continue;
            last = end;
            if (end - x > 4 * k) end -= std::max(1., std::round(k));      // между соседями видна щель
            Paint c = paintOf(b.look);
            if (b.tint >= 0) c = {UINT(core::personFill(b.tint)), UINT(core::personEdge(b.tint))};
            const bool lost = b.media && s.lost && s.lost->contains(b.media->id);
            double alpha = (shown && !b.off ? 1. : .4) * (row.track->locked ? .7 : 1.), light = b.id == s.hover ? 1.2 : 1;
            if (s.fades) if (const auto z = s.fades->find(b.id); z != s.fades->end()) {
                const double age = std::max(0., at - z->second.since);
                if (z->second.flash) light *= 1 + .6 * std::max(0., 1 - age / TimelineScene::kFlash);
                else alpha *= std::min(1., age / TimelineScene::kAppear);
            }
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
            const std::string *badge = nullptr;
            if (s.apart) if (const auto z = s.apart->find(b.id); z != s.apart->end()) badge = &z->second;
            const bool ghost = s.ghosts && s.ghosts->contains(b.id), chosen = s.picked && s.picked->contains(b.id);
            if (ghost || chosen || badge) outlines.push_back({q.rect[0], q.rect[1], q.rect[2], q.rect[3], std::max(q.radius, 0.f), ghost, chosen, badge});
            if (ghost) continue;
            // Выключенный звук — серый, а не бледный: он на своей дорожке
            const bool mute = b.off && sound;
            if (mute) { put(q.a, 0x2a2a2a, light, row.track->locked ? .7 : 1); put(q.b, 0x2a2a2a, light * .886, row.track->locked ? .7 : 1); }
            m_quads.push_back(q);
            if (s.strips && b.media && !lost && bottom - top >= 8 * k) {
                const float ink = float(mute ? (shown ? 1. : .4) * (row.track->locked ? .7 : 1.) : alpha);
                if (b.look == core::Look::Compound) {}         // у составного ни волны, ни миниатюр: видно, что это не файл
                else if (sound) waves(*s.strips, b, q.rect, x, end, dots, mute ? 0x6a6a6a : c.ink, ink, q.radius, width);
                else if (b.look == core::Look::Video || b.look == core::Look::Image) pictures(t, *s.strips, b, q.rect, x, end, dots, float(alpha), q.radius, width);
            }
            if (sound && !lost && b.kind == core::Kind::Clip && bottom - top >= core::kLineHeight * k && end - x > 3 * k)
                levels.push_back({static_cast<const core::Clip *>(b.what.get()), {x, top, end - x, bottom - top}, float(mute ? .5 * alpha : alpha), b.id == s.hover && !row.track->locked, crossWith(row, b, false), crossWith(row, b, true), crossHush(row, b, false), crossHush(row, b, true)});
            if (b.look != core::Look::Voice && b.look != core::Look::Music && b.look != core::Look::Record && end - std::max(x, 0.) > 22 * k && bottom - top >= 14 * k)
                labels.push_back({&b, float(x), float(top), float(end - x), float(bottom - top), float(alpha), row.track->locked, lost});
            else if ((lost || b.off || groupOf(b)) && end - std::max(x, 0.) > 22 * k && bottom - top >= 14 * k) {
                // У звука имя видно, только когда он выключен; оно и значок сцепки — у самого низа, чтобы линия громкости их не перечёркивала
                const bool low = !lost && bottom - top >= core::kLineHeight * k;
                const double h = low ? 17 * k : bottom - top;
                labels.push_back({&b, float(x), float(bottom - h), float(end - x), float(h), float(mute ? 1 : alpha), row.track->locked && !low, lost, true, !lost && !b.off});
            }
        }
    }
    // Удалённые тают на прежнем месте
    if (s.gone) for (const TimelineScene::Gone &z : *s.gone) {
        const double left = 1 - (at - z.since) / TimelineScene::kAppear;
        if (left <= 0 || z.row < 0 || z.row >= int(s.lanes.size())) continue;
        const core::Lane &lane = s.lanes[std::size_t(z.row)];
        const double top = ruler + std::round((lane.y - s.scroll + 1) * k), bottom = ruler + std::round((lane.y - s.scroll + lane.h - 1) * k), x = std::max(flick(z.bar.start), -64.), end = std::min(flick(z.bar.end), width + 64.);
        if (end <= x || bottom <= ruler || top >= height) continue;
        Quad q{};
        q.rect[0] = float(x); q.rect[1] = float(top); q.rect[2] = float(end - x); q.rect[3] = float(bottom - top);
        put(q.a, z.bar.tint >= 0 ? UINT(core::personFill(z.bar.tint)) : paintOf(z.bar.look).fill, 1.3, std::min(1., left));
        q.radius = float(std::min({4 * k, (end - x) / 2, (bottom - top) / 2}));
        m_quads.push_back(q);
    }
    if (s.strips) s.strips->end();
    flush(t, target, width, height, ruler);

    ID2D1DeviceContext *d = t.d2d;
    d->SetTarget(bitmap);
    d->BeginDraw();
    const auto color = [&](UINT rgb, float a = 1) { t.brush->SetColor(D2D1::ColorF(rgb, a)); };
    const auto fill = [&](double x, double y, double w, double h, UINT rgb, float a = 1) {
        color(rgb, a);
        d->FillRectangle(D2D1::RectF(float(x), float(y), float(x + w), float(y + h)), t.brush);
    };
    // Красный клип записи: столбики 2 точки через 3
    if (const auto &z = s.take; z.row >= 0 && z.row < int(s.lanes.size())) {
        const core::Lane &lane = s.lanes[std::size_t(z.row)];
        const double top = ruler + std::round((lane.y - s.scroll + 1) * k), bottom = ruler + std::round((lane.y - s.scroll + lane.h - 1) * k), x = dot(z.from), end = dot(s.place(at));
        if (end > x && bottom > ruler && top < height && end > 0 && x < width) {
            d->PushAxisAlignedClip(D2D1::RectF(float(std::max(x, 0.)), float(std::max(top, double(ruler))), float(std::min(end, double(width))), float(bottom)), D2D1_ANTIALIAS_MODE_ALIASED);
            color(0xb8373b);
            d->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(float(x), float(top), float(end + 8 * k), float(bottom)), float(4 * k), float(4 * k)), t.brush);
            const double pitch = 3 * k, mid = (top + bottom) / 2, high = (bottom - top) / 2 - 3 * k, perBar = pitch / dots / z.step;
            if (z.peaks && high > 0)
                for (std::int64_t i = std::int64_t(std::max(0., -x / pitch)); x + double(i) * pitch < std::min(end, double(width)); ++i) {
                    const std::size_t a = std::size_t(double(i) * perBar), b = std::min(z.peaks->size(), std::max(a + 1, std::size_t(double(i + 1) * perBar)));
                    if (a >= z.peaks->size()) break;
                    const double loud = std::clamp(double(*std::max_element(z.peaks->begin() + std::ptrdiff_t(a), z.peaks->begin() + std::ptrdiff_t(b))), 0., 1.), h = std::max(1. * k, high * std::sqrt(loud));
                    fill(std::round(x + double(i) * pitch), mid - h, std::max(1., std::round(2 * k)), h * 2, 0xffd3d4);
                }
            d->PopAxisAlignedClip();
        }
    }
    // Хвост эха: следующий кусок стоит поверх места, след просвечивает
    for (const TimelineScene::Echo &e : s.echoes) {
        if (e.row < 0 || e.row >= int(s.lanes.size())) continue;
        const core::Lane &lane = s.lanes[std::size_t(e.row)];
        const double top = ruler + std::round((lane.y - s.scroll + 1) * k), bottom = ruler + std::round((lane.y - s.scroll + lane.h - 1) * k), x = dot(e.from), end = dot(e.from + e.lasts), h = bottom - top;
        if (end - x < 2 * k || end < 0 || x > width || bottom <= ruler || top >= height) continue;
        const UINT ink = paintOf(e.look).ink;
        Com<ID2D1LinearGradientBrush> &fog = m_echo[ink];
        if (!fog) {
            const D2D1_GRADIENT_STOP stops[]{{0, D2D1::ColorF(ink, .5f)}, {1, D2D1::ColorF(ink, 0)}};
            Com<ID2D1GradientStopCollection> all;
            if (FAILED(d->CreateGradientStopCollection(stops, 2, all.GetAddressOf())) || FAILED(d->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({0, 0}, {1, 0}), all.Get(), fog.GetAddressOf()))) continue;
        }
        Com<ID2D1PathGeometry> g;
        Com<ID2D1GeometrySink> sink;
        if (FAILED(t.shapes->CreatePathGeometry(g.GetAddressOf())) || FAILED(g->Open(sink.GetAddressOf()))) continue;
        const auto at_ = [&](double u, double w) { return D2D1::Point2F(float(x + u * (end - x)), float(top + w * h)); };
        sink->BeginFigure(at_(0, .18), D2D1_FIGURE_BEGIN_FILLED);
        sink->AddBezier({at_(.3, .34), at_(.6, .44), at_(1, .49)});
        sink->AddLine(at_(1, .51));
        sink->AddBezier({at_(.6, .56), at_(.3, .66), at_(0, .82)});
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        if (FAILED(sink->Close())) continue;
        fog->SetStartPoint({float(x), 0});
        fog->SetEndPoint({float(end), 0});
        d->PushAxisAlignedClip(D2D1::RectF(0, float(std::max(top, double(ruler))), float(width), float(bottom)), D2D1_ANTIALIAS_MODE_ALIASED);
        d->FillGeometry(g.Get(), fog.Get());
        d->PopAxisAlignedClip();
    }
    // Поверх волны: переходы и отрезок для эффекта
    for (const Level &l : levels) {
        const core::ClipBox &b = l.box;
        const double left = std::max(b.x, 0.), right = std::min(b.x + b.w, double(width)), length = double(l.clip->length);
        d->PushAxisAlignedClip(D2D1::RectF(float(left), float(std::max(b.y, double(ruler))), float(right), float(b.y + b.h)), D2D1_ANTIALIAS_MODE_ALIASED);
        const core::Fades f = core::fadesOf(*l.clip);
        for (const bool out : {false, true}) {
            const double w = double(out ? f.out : f.in) / length * b.w, edge = out ? b.x + b.w : b.x, to = out ? edge - w : edge + w;
            if (!core::fadeSeen(*l.clip, out) || w < 1.5 || std::max(edge, to) < left || std::min(edge, to) > right) continue;
            // Переход: блок с кривой своей формы, над кривой темнее
            constexpr int n = 24;
            std::vector<D2D1_POINT_2F> bow;
            for (int i = 0; i <= n; ++i) {
                const double x = edge + (to - edge) * i / n;
                bow.push_back(D2D1::Point2F(float(x), float(b.y + b.h * (1 - core::fadePart(*l.clip, l.clip->start + std::int64_t((x - b.x) / b.w * length))))));
            }
            Com<ID2D1PathGeometry> g;
            Com<ID2D1GeometrySink> sink;
            if (FAILED(t.shapes->CreatePathGeometry(g.GetAddressOf())) || FAILED(g->Open(sink.GetAddressOf()))) continue;
            sink->BeginFigure(bow[0], D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLines(bow.data() + 1, n);
            sink->AddLine(D2D1::Point2F(float(to), float(b.y)));
            sink->AddLine(D2D1::Point2F(float(edge), float(b.y)));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            if (FAILED(sink->Close())) continue;
            color(0x000000, .45f);
            d->FillGeometry(g.Get(), t.brush);
            const double one = std::max(1., std::round(k)), a = std::min(edge, to), z = std::max(edge, to);
            color(0xe8dcc0, .75f * l.alpha);
            d->DrawRectangle(D2D1::RectF(float(a + one / 2), float(b.y + one / 2), float(z - one / 2), float(b.y + b.h - one / 2)), t.brush, float(one));
            if (l.hover) fill(to - k, b.y, 2 * k, b.h, 0xffffff);        // за этот край его тянут
            color(0xe3bd55, l.alpha);
            for (int i = 0; i < n; ++i) d->DrawLine(bow[std::size_t(i)], bow[std::size_t(i) + 1], t.brush, float(1.5 * k));
        }
        // Перекрёстное затухание: блок на двух кусках, в нём две встречные кривые
        for (const bool out : {false, true}) if (const std::int64_t all = out ? l.after : l.before) {
            const double half = double(all) / 2 / length * b.w, edge = out ? b.x + b.w : b.x, a = out ? edge - half : edge, z = out ? edge : edge + half, one = std::max(1., std::round(k));
            if (half < 1.5 || z < left || a > right) continue;
            fill(a, b.y, z - a, b.h, 0x000000, .3f);
            fill(a, b.y, z - a, one, 0xe8dcc0, .75f * l.alpha);
            fill(a, b.y + b.h - one, z - a, one, 0xe8dcc0, .75f * l.alpha);
            const double side = out ? a : z - one;
            fill(l.hover ? side - (one > 1 ? 0 : .5) * k : side, b.y, l.hover ? 2 * k : one, b.h, l.hover ? 0xffffff : 0xe8dcc0, l.hover ? 1.f : .75f * l.alpha);
            color(0xe3bd55, l.alpha);
            constexpr int n = 24;
            for (const bool down : {false, true}) {
                D2D1_POINT_2F was{};
                for (int i = 0; i <= n; ++i) {
                    const double x = a + (z - a) * i / n, part = (out ? x - a : x - a + half) / (2 * half);
                    const D2D1_POINT_2F now = D2D1::Point2F(float(x), float(b.y + b.h * (1 - core::fadeGain((out ? l.hushOut : l.hushIn) ? (down ? 1 - 2 * part : 2 * part - 1) : down ? 1 - part : part, core::Fade::Smooth))));
                    if (i) d->DrawLine(was, now, t.brush, float(1.5 * k));
                    was = now;
                }
            }
        }
        if (l.clip->id == s.segment.clip && s.segment.clip) {
            const double a = dot(s.segment.from), z = std::max(dot(s.segment.to), a + 1), one = std::max(1., std::round(k));
            fill(a, b.y, z - a, b.h, 0x6fb7ff, .3f);
            fill(a, b.y, one, b.h, 0x6fb7ff);
            fill(z - one, b.y, one, b.h, 0x6fb7ff);
        }
        d->PopAxisAlignedClip();
    }
    // Где звучит и чей голос — плашкой слева сверху
    if (t.fonts && s.placed) for (const Level &l : levels) {
        const auto z = s.placed->find(l.clip->id);
        if (z == s.placed->end() || l.box.h < 22 * k) continue;
        const Text &w = text(t, z->second, 11 * k, false);
        double seen = std::max(l.box.x, 0.), x = std::round(seen + (l.box.x >= 0 ? 18 : 6) * k);
        // Слева блок перехода — подпись за ним
        for (const TimelineScene::Join &j : s.joins) if (j.place && j.to > j.from && std::abs(flick(l.clip->start) - dot(j.edge)) < 2 && dot(j.to) > 0) x = std::max(x, std::round(dot(j.to) + 7 * k));
        const double right = l.box.x + l.box.w - 2 * k, y = l.box.y + 4 * k;
        if (right - x < 16 * k) continue;
        d->PushAxisAlignedClip(D2D1::RectF(float(seen), float(std::max(l.box.y, double(ruler))), float(right), float(l.box.y + l.box.h)), D2D1_ANTIALIAS_MODE_ALIASED);
        color(0x141011, .82f);
        d->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(float(x), float(y), float(std::min(x + w.width + 12 * k, right)), float(y + 16 * k)), float(3 * k), float(3 * k)), t.brush);
        color(0xf0dcdc, l.alpha);
        d->DrawTextLayout(D2D1::Point2F(float(x + 6 * k), float(std::round(y + (16 * k - w.height) / 2))), w.layout.Get(), t.brush);
        d->PopAxisAlignedClip();
    }
    if (t.fonts) for (const Note &n : notes) {
        if (n.what->empty() || n.h < 11 * k) continue;
        const Text &z = text(t, shortened(*n.what), 11 * k, false);
        d->PushAxisAlignedClip(D2D1::RectF(n.x, std::max(n.y, float(ruler)), float(std::max(n.x, n.right - 4 * float(k))), n.y + n.h), D2D1_ANTIALIAS_MODE_ALIASED);
        color(0xffffff, n.alpha);
        d->DrawTextLayout(D2D1::Point2F(float(std::round(n.x + 7 * k)), std::round(n.y + (n.h - z.height) / 2)), z.layout.Get(), t.brush);
        d->PopAxisAlignedClip();
    }
    if (t.fonts) for (const Label &l : labels) {
        const double size = (l.bar->look == core::Look::Subs ? 12 : 11.5) * k;
        // Имя остаётся на виду, когда начало клипа ушло за край
        const double seen = std::max(0.f, l.x);
        const bool plate = s.strips && !l.lost && (l.bar->look == core::Look::Video || l.bar->look == core::Look::Image);
        double x = seen + (plate ? 10 : 7) * k + (l.bar->look == core::Look::Subs && l.x >= 0 ? 3 * k : 0);
        const double right = l.x + l.w - 4 * k;
        if (right - x < 6 * k) continue;
        d->PushAxisAlignedClip(D2D1::RectF(float(seen), std::max(l.y, float(ruler)), float(right), l.y + l.h), D2D1_ANTIALIAS_MODE_ALIASED);
        const bool led = s.led && s.led->contains(l.bar->id) && !l.quiet;
        const auto say = [&](const std::string &what, bool bold, UINT rgb) {
            const Text &z = text(t, what, size, bold);
            color(rgb, l.alpha);
            d->DrawTextLayout(D2D1::Point2F(float(std::round(x)), std::round(l.y + (l.h - z.height) / 2)), z.layout.Get(), t.brush);
            x += z.width;
        };
        if (plate) {                                   // под именем — тёмная подложка: на кадрах его иначе не прочесть
            double w = (l.locked ? 16 * k : 0) + (groupOf(*l.bar) ? 16 * k : 0) + (led ? 16 * k : 0);
            const Text &z = text(t, shortened(core::barName(*l.bar)), size, false);
            w += z.width;
            if (const std::string speed = core::barSpeed(*l.bar); !speed.empty()) w += 4 * k + text(t, speed, size, true).width;
            const double h = std::min(z.height + 4 * k, l.h - 2 * k), y = l.y + (l.h - h) / 2;
            color(0x1b2530, .82f * l.alpha);
            d->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(float(x - 6 * k), float(std::round(y)), float(std::min(x + w + 6 * k, right + 2 * k)), float(std::round(y + h))), float(3 * k), float(3 * k)), t.brush);
        }
        const bool chained = bool(groupOf(*l.bar));
        const auto icon = [&](const auto &draw) {
            const float side = float(12 * k / 16), y = std::round(l.y + (l.h - float(12 * k)) / 2);
            d->SetTransform(D2D1::Matrix3x2F::Scale(side, side) * D2D1::Matrix3x2F::Translation(float(std::round(x)), y));
            color(0xffffff, l.alpha);
            draw();
            d->SetTransform(D2D1::Matrix3x2F::Identity());
            x += 16 * k;
        };
        if (l.locked) icon([&] {
            d->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(3.5f, 7, 12.5f, 13.5f), 1.5f, 1.5f), t.brush, 1.5f);
            d->DrawGeometry(m_lock.Get(), t.brush, 1.5f, m_round.Get());
        });
        if (l.bar->look == core::Look::Compound && !l.quiet) icon([&] { d->DrawGeometry(m_layers.Get(), t.brush, 1.5f, m_round.Get()); });
        if (chained) icon([&] { d->DrawGeometry(m_chain.Get(), t.brush, 1.5f, m_round.Get()); });
        if (led) icon([&] {
            d->DrawEllipse(D2D1::Ellipse({8, 8}, 4, 4), t.brush, 1.5f);
            for (const auto &[a, b] : {std::pair(D2D1_POINT_2F{8, 1.5f}, D2D1_POINT_2F{8, 6}), {{8, 10}, {8, 14.5f}}, {{1.5f, 8}, {6, 8}}, {{10, 8}, {14.5f, 8}}}) d->DrawLine(a, b, t.brush, 1.5f, m_round.Get());
        });
        const double was = x;
        if (!l.quiet) say(shortened(core::barName(*l.bar, s.ways)) + (l.lost ? s.lostText : std::string()), false, l.low && !l.lost ? 0xa6a6a6 : 0xffffff);
        if (l.low && !l.lost && !l.quiet) fill(was, std::round(l.y + l.h / 2.), x - was, std::max(1., std::round(k)), 0xa6a6a6);
        if (const std::string speed = core::barSpeed(*l.bar); !speed.empty() && !l.lost) { x += 4 * k; say(speed, true, 0xa9c8ff); }
        d->PopAxisAlignedClip();
    }

    d->PushAxisAlignedClip(D2D1::RectF(0, float(ruler), float(width), float(height)), D2D1_ANTIALIAS_MODE_ALIASED);
    const auto gem = [&](double x, double y, double r, UINT rgb, bool edge = true) {
        const auto one = [&](double side, UINT c) {
            d->SetTransform(D2D1::Matrix3x2F::Rotation(45) * D2D1::Matrix3x2F::Translation(float(x), float(y)));
            color(c);
            const float q = float(side * .7071);
            d->FillRectangle(D2D1::RectF(-q, -q, q, q), t.brush);
            d->SetTransform(D2D1::Matrix3x2F::Identity());
        };
        if (edge) one(r + 1.2 * k, 0x1b1b1b);              // тёмный край: видно и на светлой миниатюре
        one(r, rgb);
    };
    const auto laneTop = [&](int row) { return ruler + std::round((s.lanes[std::size_t(row)].y - s.scroll) * k); };
    // Переходы: слева светлый кадр уходит в тёмный
    const auto joins = [&](bool place) { for (const TimelineScene::Join &j : s.joins) {
        if (j.row < 0 || j.row >= int(s.lanes.size())) continue;
        if (j.place != place) continue;
        if (j.place) {                                     // место: блок с двумя кривыми, резко — ромбик
            const double middle = dot(j.edge), x0 = dot(j.from), x1 = dot(j.to), top = laneTop(j.row) + k, bottom = top + (s.lanes[std::size_t(j.row)].h - 2) * k;
            if (x1 < -12 * k || x0 > width + 12 * k || bottom <= ruler || top >= height) continue;
            if (j.to <= j.from) {
                gem(middle, (top + bottom) / 2, 5 * k, j.picked ? 0x4d94ff : 0xb9c4d2);
                continue;
            }
            const double wide = std::max(x1 - x0, 3 * k), left = middle - wide / 2;
            const D2D1_RECT_F r = D2D1::RectF(float(left), float(top), float(left + wide), float(bottom));
            color(0x4b484e);
            d->FillRoundedRectangle(D2D1::RoundedRect(r, float(std::min(4 * k, wide / 2)), float(4 * k)), t.brush);
            if (wide >= 12 * k) for (const bool in : {false, true}) {
                Com<ID2D1PathGeometry> g;
                Com<ID2D1GeometrySink> sink;
                if (FAILED(t.shapes->CreatePathGeometry(g.GetAddressOf())) || FAILED(g->Open(sink.GetAddressOf()))) continue;
                const auto at_ = [&](double u, double w) { return D2D1::Point2F(float(left + u / 30 * wide), float(top + (in ? 58 - w : w) / 58 * (bottom - top))); };
                sink->BeginFigure(at_(2, 8), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddBezier({at_(16, 8), at_(14, 50), at_(28, 50)});
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                if (FAILED(sink->Close())) continue;
                color(in ? 0x8fbcff : 0xffffff);
                d->DrawGeometry(g.Get(), t.brush, float(1.6 * k), m_round.Get());
            }
            color(j.picked ? 0x4d94ff : 0xb9c4d2);
            const float in = float((j.picked ? 0 : .5) * k);
            d->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(r.left + in, r.top + in, r.right - in, r.bottom - in), float(std::min(4 * k, wide / 2)), float(4 * k)), t.brush, float((j.picked ? 2 : 1) * k));
            continue;
        }
        const double middle = dot(j.edge), x0 = std::min(dot(j.from), middle - 12 * k), x1 = std::max(dot(j.to), middle + 12 * k), top = laneTop(j.row) + k, bottom = top + (s.lanes[std::size_t(j.row)].h - 2) * k;
        if (x1 < 0 || x0 > width || bottom <= ruler || top >= height) continue;
        const D2D1_RECT_F r = D2D1::RectF(float(x0), float(top), float(x1), float(bottom));
        // Кадры под блоком видны: он только притемняет, черта — сколько уже нового
        color(0x101820, .45f);
        d->FillRoundedRectangle(D2D1::RoundedRect(r, float(4 * k), float(4 * k)), t.brush);
        color(0xffffff, .8f);
        d->DrawLine(D2D1::Point2F(r.left + float(3 * k), r.bottom - float(3 * k)), D2D1::Point2F(r.right - float(3 * k), r.top + float(3 * k)), t.brush, float(1.5 * k));
        const auto hatch = [&](double a, double b) {       // здесь кадр стоит
            a = std::max(a, x0); b = std::min(b, x1);
            if (b - a < 2 * k) return;
            d->PushAxisAlignedClip(D2D1::RectF(float(a), r.top, float(b), r.bottom), D2D1_ANTIALIAS_MODE_ALIASED);
            color(0x1b1b1b, .75f);
            const double h = bottom - top;
            for (double x = a - h; x < b; x += 5 * k) d->DrawLine(D2D1::Point2F(float(x), r.bottom), D2D1::Point2F(float(x + h), r.top), t.brush, float(1.2 * k));
            d->PopAxisAlignedClip();
        };
        if (j.stillLeft > 0) hatch(dot(j.to - j.stillLeft), dot(j.to));
        if (j.stillRight > 0) hatch(dot(j.from), dot(j.from + j.stillRight));
        {   // рамка внутри края
            const float in = float((j.picked ? 1 : .5) * k);
            color(j.picked ? 0x4d94ff : 0xdfe7f0);
            d->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(r.left + in, r.top + in, r.right - in, r.bottom - in), float(4 * k), float(4 * k)), t.brush, float((j.picked ? 2 : 1) * k));
        }
        // Значок и имя; тесно — один значок. Начало ушло за край окна — имя остаётся на виду
        const double seen = std::max(x0, 0.), room = std::min(x1, double(width)) - seen, high = std::min(18 * k, bottom - top - 6 * k);
        if (high < 12 * k || room < 22 * k) continue;
        const Text *name = t.fonts && !j.name.empty() ? &text(t, j.name, 11.5 * k, false) : nullptr;
        if (name && room < name->width + 38 * k) name = nullptr;
        const double wide = 19 * k + (name ? name->width + 7 * k : 0), left = name ? seen + 5 * k : seen + (room - wide) / 2, up = std::round(top + (bottom - top < 30 * k ? (bottom - top - high) / 2 : 5 * k));
        color(0x1b1b1b, .85f);
        d->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(float(left), float(up), float(left + wide), float(up + high)), float(4 * k), float(4 * k)), t.brush);
        color(0xffffff);
        const double ix = left + 4.5 * k, iy = up + high / 2 - 4 * k;
        d->DrawRectangle(D2D1::RectF(float(ix), float(iy), float(ix + 10 * k), float(iy + 8 * k)), t.brush, float(1.2 * k));
        d->DrawLine(D2D1::Point2F(float(ix), float(iy + 8 * k)), D2D1::Point2F(float(ix + 10 * k), float(iy)), t.brush, float(1.2 * k));
        if (name) d->DrawTextLayout(D2D1::Point2F(float(std::round(left + 19 * k)), float(std::round(up + (high - name->height) / 2))), name->layout.Get(), t.brush);
    } };
    joins(false);
    // «Стереть», «Хорошо»: внизу маски — что уже посчитано
    if (s.rows && s.paints && !s.paints->empty()) for (std::size_t i = 0; i < s.rows->rows.size() && i < s.lanes.size(); ++i) {
        const core::TrackRow &row = *s.rows->rows[i];
        const double top = laneTop(int(i)), bottom = top + (s.lanes[i].h - 1) * k, high = std::max(2., std::round(3 * k));
        if (s.lanes[i].h < 14 || bottom <= ruler || top > height) continue;
        for (std::size_t n = row.from(std::int64_t(std::max(0., v.start) * double(core::kFlicks))); n < row.bars.size() && flick(row.bars[n].start) < width; ++n) {
            if (row.bars[n].kind != core::Kind::Mask) continue;
            const auto own = s.paints->find(row.bars[n].id);
            if (own == s.paints->end()) continue;
            const double left = flick(row.bars[n].start), right = flick(row.bars[n].end);
            d->PushAxisAlignedClip(D2D1::RectF(float(std::max(left, 0.)), float(std::max(bottom - high, double(ruler))), float(std::min(right, double(width))), float(bottom)), D2D1_ANTIALIAS_MODE_ALIASED);
            for (const TimelineScene::Stripe &x : own->second) {
                const double a = std::max(dot(x.from), left), b = std::min(dot(x.to), right);
                if (b <= 0 || a >= width || b <= a) continue;
                // Углы у клипа круглые: полоска — его нижний край
                color(x.ready ? 0xa99ad8 : 0x5a5a62);
                d->PushAxisAlignedClip(D2D1::RectF(float(a), float(bottom - high), float(b), float(bottom)), D2D1_ANTIALIAS_MODE_ALIASED);
                d->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(float(left), float(top + k), float(right), float(bottom)), float(4 * k), float(4 * k)), t.brush);
                d->PopAxisAlignedClip();
            }
            d->PopAxisAlignedClip();
        }
    }
    // Ромбики ключей; стоят на каждом кадре — сливаются в полосу
    if (s.rows) for (std::size_t i = 0; i < s.rows->rows.size() && i < s.lanes.size(); ++i) {
        const core::TrackRow &row = *s.rows->rows[i];
        const double top = laneTop(int(i)), y = top + (s.lanes[i].h - 8) * k;
        if (s.lanes[i].h < 14 || y < ruler - 8 * k || top > height) continue;
        for (std::size_t n = row.from(std::int64_t(std::max(0., v.start) * double(core::kFlicks))); n < row.bars.size() && flick(row.bars[n].start) < width; ++n) {
            const core::Bar &b = row.bars[n];
            if (b.kind != core::Kind::Clip && b.kind != core::Kind::Cue && b.kind != core::Kind::Mask) continue;
            const core::Keys &keys = b.kind == core::Kind::Cue ? static_cast<const core::Cue &>(*b.what).keys : b.kind == core::Kind::Mask ? static_cast<const core::Mask &>(*b.what).keys : static_cast<const core::Clip &>(*b.what).keys;
            const bool follows = s.live.clip == b.id && !s.live.at.empty();
            if (keys.empty() && !follows) continue;
            std::vector<std::int64_t> all = keys.frames();
            if (follows) { std::vector<std::int64_t> both; std::set_union(all.begin(), all.end(), s.live.at.begin(), s.live.at.end(), std::back_inserter(both)); all = std::move(both); }
            double begin = -1e9, last = -1e9;
            const auto close = [&] { if (last - begin > 1) fill(begin, y - 1.5 * k, last - begin, 3 * k, 0xffffff); };
            for (const std::int64_t at_ : all) {
                const double x = flick(b.start + at_);
                if (x < -8 * k || at_ > b.end - b.start || at_ < 0) continue;
                if (x > width + 8 * k) break;
                if (x - last > 7 * k) { close(); begin = x; gem(x, y, 4.5 * k, 0xffffff); }
                last = x;
            }
            close();
            if (s.key.clip == b.id && s.key.at >= 0) gem(flick(b.start + s.key.at), y, 6.5 * k, 0xffd15c);
        }
    }
    if (s.plusRow >= 0 && s.plusRow < int(s.lanes.size())) {
        const float x = float(dot(s.plus)), y = float(laneTop(s.plusRow) + s.lanes[std::size_t(s.plusRow)].h * k / 2), r = float(9 * k), a = float(4 * k);
        color(s.plusHot ? 0x4d94ff : 0x2b6fe8);
        d->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x, y), r, r), t.brush);
        color(0xffffff);
        d->DrawLine(D2D1::Point2F(x - a, y), D2D1::Point2F(x + a, y), t.brush, float(1.6 * k));
        d->DrawLine(D2D1::Point2F(x, y - a), D2D1::Point2F(x, y + a), t.brush, float(1.6 * k));
    }
    if (const auto &z = s.curve; z.row >= 0 && z.row < int(s.lanes.size())) {
        const double top = laneTop(z.row) + s.lanes[std::size_t(z.row)].h * k, high = (z.height - 2 * z.pad) * k;
        const auto yAt = [&](float part) { return top + z.pad * k + (1 - part) * high; };
        fill(0, top, width, z.height * k, 0x1b1b1b);
        for (const auto &l : z.lines) {
            if (l.points.empty()) continue;
            color(l.color);
            double x = -4, y = yAt(l.points.front().second);
            const auto to = [&](double nx, double ny) { if (nx > -4 && x < width + 4) d->DrawLine(D2D1::Point2F(float(x), float(y)), D2D1::Point2F(float(nx), float(ny)), t.brush, float(2 * k)); x = nx; y = ny; };
            for (const auto &q : l.points) to((q.first - v.start) * dots, yAt(q.second));
            to(width + 4., y);
        }
        for (const auto &q : z.dots) gem((q.at - v.start) * dots, yAt(q.y), (q.picked ? 6 : 4.5) * k, q.picked ? 0xffd15c : 0xffffff);
    }
    d->PopAxisAlignedClip();

    // Выделенные — белая рамка внутри края; место оригинала при копии — пунктир; разошлись со звуком — пометка справа
    d->PushAxisAlignedClip(D2D1::RectF(0, float(ruler), float(width), float(height)), D2D1_ANTIALIAS_MODE_ALIASED);
    for (const Outline &o : outlines) {
        const float line = float(1.5 * k);
        const auto box = D2D1::RoundedRect(D2D1::RectF(o.x + line / 2, o.y + line / 2, o.x + o.w - line / 2, o.y + o.h - line / 2), std::max(0.f, o.radius - line / 2), std::max(0.f, o.radius - line / 2));
        if (o.badge && t.fonts && !o.ghost) {
            const Text &z = text(t, *o.badge, 11.5 * k, false);
            const float h = float(18 * k), w = z.width + float(14 * k), right = std::min(o.x + o.w, float(width)) - float(6 * k), y = std::round(o.y + (o.h - h) / 2);
            if (right - w > std::max(o.x, 0.f) + 20 * k && o.h > 14 * k) {
                color(0x6b2a2a);
                d->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(right - w, y, right, y + h), h / 2, h / 2), t.brush);
                color(0xffc9c9);
                d->DrawTextLayout(D2D1::Point2F(std::round(right - w + float(7 * k)), std::round(y + (h - z.height) / 2)), z.layout.Get(), t.brush);
            }
        }
        if (o.ghost) { color(0x7f9cc4); d->DrawRoundedRectangle(box, t.brush, line, m_dash.Get()); }
        else if (o.chosen) { color(0xffffff); d->DrawRoundedRectangle(box, t.brush, line); }
    }
    joins(true);                                           // блок перехода места — поверх рамки выделения
    if (s.insert >= 0) fill(0, std::round(ruler + (s.insert - s.scroll) * k - 1 * k), width, std::max(2., std::round(2 * k)), 0x4d94ff);
    if (s.frame.w > 0 || s.frame.h > 0) {
        fill(s.frame.x * k, s.frame.y * k, s.frame.w * k, s.frame.h * k, 0x4d94ff, .15f);
        color(0x4d94ff);
        d->DrawRectangle(D2D1::RectF(float(std::round(s.frame.x * k) + .5), float(std::round(s.frame.y * k) + .5), float(std::round((s.frame.x + s.frame.w) * k) - .5), float(std::round((s.frame.y + s.frame.h) * k) - .5)), t.brush, std::max(1.f, float(k)));
    }
    d->PopAxisAlignedClip();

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
    // Отрезок для рендера: вне его линейка темнее, внизу голубая полоса, по краям скобки
    if (s.rangeTo > s.rangeFrom && s.rangeFrom >= 0) {
        const double a = dot(s.rangeFrom), b = dot(s.rangeTo), l = std::clamp(a, 0., double(width)), r = std::clamp(b, 0., double(width)), thick = std::round(4 * k), two = std::max(1., std::round(2 * k)), side = std::round(8 * k), top = std::round(6 * k);
        if (l > 0) fill(0, 0, l, ruler, 0x000000, .35f);
        if (r < width) fill(r, 0, width - r, ruler, 0x000000, .35f);
        if (r > l) { fill(l, ruler - thick, r - l, thick, 0x4d94ff); fill(l, ruler, r - l, height - ruler, 0x4d94ff, .05f); }
        fill(a, top, two, ruler - top, 0x4d94ff);
        fill(a, top, side, two, 0x4d94ff);
        fill(b - two, top, two, ruler - top, 0x4d94ff);
        fill(b - side, top, side, two, 0x4d94ff);
    }
    for (const TimelineScene::Mark &m : s.marks) {
        const double x = dot(m.at);
        if (x < -10 * k || x > width + 10 * k) continue;
        const float z = float(13 * k / 16);
        d->SetTransform(D2D1::Matrix3x2F::Scale(z, z) * D2D1::Matrix3x2F::Translation(float(std::round(x) - 6.5 * k), float(std::round(5 * k))));
        color(0xffd15c);
        if (m.picked) d->FillGeometry(m_flag.Get(), t.brush);
        d->DrawGeometry(m_flag.Get(), t.brush, 1.5f, m_round.Get());
        d->SetTransform(D2D1::Matrix3x2F::Identity());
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
    // Под мышью — такая же линия, но тоньше и бледнее; настоящий курсор поверх неё
    if (s.mouse >= 0 && s.mouse * k < width) fill(std::round(s.mouse * k), ruler * .5, std::max(1., std::round(k)), height - ruler * .5, 0xff5a5a, .8f);
    line(s.clock && !s.line ? s.place(at) : s.cursor, s.bright && !(s.clock && s.line) ? 0xff8080 : 0xff5a5a);
    if (s.clock && s.line) line(s.place(at), 0xf2f2f2);
    // Наконечник на линейке: за него удобно взяться
    if (const double x = dot(s.clock && !s.line ? s.place(at) : s.cursor), wide = std::max(1., std::round((s.bright ? 2.5 : 1.5) * k)); x > -8 * k && x < width + 8 * k) {
        const float z = float(k * (s.bright ? 1.1 : 1));
        d->SetTransform(D2D1::Matrix3x2F::Scale(z, z) * D2D1::Matrix3x2F::Translation(float(x - (s.bright ? std::round(.5 * k) : 0) + wide / 2), float(ruler - 15 * z)));
        color(s.bright ? 0xff8080 : 0xff5a5a);
        d->FillGeometry(m_head.Get(), t.brush);
        d->SetTransform(D2D1::Matrix3x2F::Identity());
    }
    if (s.cut >= 0) if (const double x = dot(s.cut); x > -2 && x < width) fill(x, ruler, std::max(1., std::round(k)), height - ruler, 0xffffff, .85f);
    if (s.caught >= 0) if (const double x = dot(s.caught); x > -2 && x < width) fill(x, 0, std::max(1., std::round(1.5 * k)), height, 0xffd15c);
    if (!s.tip.text.empty() && t.fonts) {
        const Text &z = text(t, s.tip.text, 12 * k, false);
        const double w = z.width + 16 * k, h = z.height + 8 * k;
        const double x = std::clamp(s.tip.x * k + 14 * k, 0., std::max(0., width - w)), y = std::clamp(s.tip.y * k - h - 8 * k, 0., std::max(0., height - h));
        color(0x2d2d2d);
        d->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(float(std::round(x)), float(std::round(y)), float(std::round(x + w)), float(std::round(y + h))), float(5 * k), float(5 * k)), t.brush);
        color(0xececec);
        d->DrawTextLayout(D2D1::Point2F(float(std::round(x + 8 * k)), float(std::round(y + 4 * k))), z.layout.Get(), t.brush);
    }
    const HRESULT hr = d->EndDraw();
    d->SetTarget(nullptr);
    check("EndDraw", hr);
}

}  // namespace engine
