#include "picture.h"
extern "C" {
#include <libavutil/frame.h>
#include <libavutil/mastering_display_metadata.h>
#include <libavutil/pixdesc.h>
}
#include <algorithm>
#include <cmath>

namespace media {
using Microsoft::WRL::ComPtr;

bool Pictures::planes(const Frame &frame, engine::Source &s) {
    if (!picture(frame, s)) return false;
    if (!frame.mask) return true;
    engine::Source m;                          // цвет в копии уже умножен на прозрачность
    if (!picture(*frame.mask, m)) return false;
    s.plane[3] = m.plane[0];
    s.alpha = s.premultiplied = true;
    s.alphaUnit = 1;
    s.hold = std::make_shared<std::pair<std::shared_ptr<const void>, std::shared_ptr<const void>>>(s.hold, m.hold);
    return true;
}

bool Pictures::picture(const Frame &frame, engine::Source &s) {
    const AVFrame *f = frame.av();
    s.width = f->width;
    s.height = f->height;
    if (frame.onGpu()) {
        auto *t = reinterpret_cast<ID3D11Texture2D *>(f->data[0]);
        const UINT slice = UINT(reinterpret_cast<std::intptr_t>(f->data[1]));
        D3D11_TEXTURE2D_DESC d;
        t->GetDesc(&d);
        const bool deep = d.Format != DXGI_FORMAT_NV12;
        if (deep && d.Format != DXGI_FORMAT_P010 && d.Format != DXGI_FORMAT_P016) return false;
        for (int i = 0; i < 2; ++i) {
            const DXGI_FORMAT as = i ? (deep ? DXGI_FORMAT_R16G16_UNORM : DXGI_FORMAT_R8G8_UNORM) : (deep ? DXGI_FORMAT_R16_UNORM : DXGI_FORMAT_R8_UNORM);
            const CD3D11_SHADER_RESOURCE_VIEW_DESC v(D3D11_SRV_DIMENSION_TEXTURE2DARRAY, as, 0, 1, slice, 1);
            if (FAILED(m_device->CreateShaderResourceView(t, &v, s.plane[size_t(i)].ReleaseAndGetAddressOf()))) return false;
        }
        s.semi = true;
        s.subX = s.subY = 2;
        s.bits = !deep ? 8 : d.Format == DXGI_FORMAT_P010 ? 10 : 16;
        // У P010 значащие биты сверху
        s.unit = deep ? 65535. / (std::pow(2, 16) - std::pow(2, 16 - s.bits)) : 1;
        s.hold = std::make_shared<Frame>(frame);
        return true;
    }
    const auto format = AVPixelFormat(f->format);
    const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(format);
    if (!d || d->flags & (AV_PIX_FMT_FLAG_HWACCEL | AV_PIX_FMT_FLAG_FLOAT | AV_PIX_FMT_FLAG_BAYER)) return false;
    const bool palette = d->flags & AV_PIX_FMT_FLAG_PAL, rgb = palette || d->flags & AV_PIX_FMT_FLAG_RGB;
    const bool gray = !palette && d->nb_components < 3;
    s.alpha = palette || d->flags & AV_PIX_FMT_FLAG_ALPHA;
    const int alphaAt = gray ? 1 : 3;
    s.bits = palette ? 8 : d->comp[0].depth;
    if (gray) s.matrix = engine::YuvMatrix::Rgb;   // серое — одинаковые R, G и B
    s.subX = rgb || gray ? 1 : 1 << d->log2_chroma_w;
    s.subY = rgb || gray ? 1 : 1 << d->log2_chroma_h;

    std::shared_ptr<Set> set;
    for (const auto &x : m_sets) if (x.use_count() == 1) { set = x; break; }
    if (!set) m_sets.push_back(set = std::make_shared<Set>());
    std::vector<std::uint16_t> line;
    for (int c = 0; c < (s.alpha ? 4 : gray ? 1 : 3); ++c) {
        const int at = c == 3 ? alphaAt : c;
        const bool chroma = (c == 1 || c == 2);
        const int w = chroma ? (f->width + s.subX - 1) / s.subX : f->width, h = chroma ? (f->height + s.subY - 1) / s.subY : f->height;
        const AVComponentDescriptor &k = d->comp[palette ? 0 : at];
        const int depth = palette ? 8 : k.depth;
        // Обычное видео: каждая составляющая лежит отдельно — грузим как есть
        const bool plain = !palette && !(d->flags & (AV_PIX_FMT_FLAG_BE | AV_PIX_FMT_FLAG_BITSTREAM)) && k.offset == 0 && k.shift == 0 && k.step == (depth > 8 ? 2 : 1);
        const bool wide = depth > 8;
        auto &tex = set->texture[size_t(c)];
        const DXGI_FORMAT as = wide ? DXGI_FORMAT_R16_UNORM : DXGI_FORMAT_R8_UNORM;
        if (const std::array<int, 3> shape{w, h, int(as)}; set->shape[size_t(c)] != shape || !tex) {
            const D3D11_TEXTURE2D_DESC td{UINT(w), UINT(h), 1, 1, as, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE};
            const CD3D11_SHADER_RESOURCE_VIEW_DESC v(D3D11_SRV_DIMENSION_TEXTURE2DARRAY, as, 0, 1, 0, 1);
            if (FAILED(m_device->CreateTexture2D(&td, nullptr, tex.ReleaseAndGetAddressOf())) ||
                FAILED(m_device->CreateShaderResourceView(tex.Get(), &v, set->view[size_t(c)].ReleaseAndGetAddressOf()))) return false;
            set->shape[size_t(c)] = shape;
        }
        const std::uint8_t *data = f->data[k.plane];
        int pitch = f->linesize[k.plane];
        std::vector<std::uint8_t> flat;
        if (!plain || pitch < 0) {                 // картинки и редкие форматы: раскладываем по составляющим
            const int bytes = wide ? 2 : 1;
            flat.resize(size_t(w) * h * bytes);
            line.resize(size_t(w) + 16);
            for (int y = 0; y < h; ++y) {
                av_read_image_line2(line.data(), const_cast<const std::uint8_t **>(f->data), f->linesize, d, 0, y, at, w, palette, 2);
                std::uint8_t *to = flat.data() + size_t(y) * w * bytes;
                if (wide) memcpy(to, line.data(), size_t(w) * 2);
                else for (int x = 0; x < w; ++x) to[x] = std::uint8_t(line[size_t(x)]);
            }
            data = flat.data();
            pitch = w * bytes;
        }
        m_context->UpdateSubresource(tex.Get(), 0, nullptr, data, UINT(pitch), 0);
        s.plane[size_t(c)] = set->view[size_t(c)];
        const double unit = (wide ? 65535. : 255.) / (std::pow(2, depth) - 1);
        if (c == 3) s.alphaUnit = unit; else if (c == 0) s.unit = unit;
    }
    if (gray) s.plane[1] = s.plane[2] = s.plane[0];
    s.hold = set;
    return true;
}

engine::Source Pictures::make(const Frame &frame, const Info &info, const Frame &before, const Frame &after) {
    engine::Source s;
    if (!frame) return s;
    s.matrix = info.color.matrix == Matrix::Rgb ? engine::YuvMatrix::Rgb : info.color.matrix == Matrix::Bt601 ? engine::YuvMatrix::Bt601
             : info.color.matrix == Matrix::Bt709 ? engine::YuvMatrix::Bt709 : engine::YuvMatrix::Bt2020;
    s.light = info.color.curve == Curve::Pq ? engine::Light::Pq : info.color.curve == Curve::Hlg ? engine::Light::Hlg : engine::Light::Sdr;
    s.wide = info.color.wide;
    s.full = info.color.full;
    s.turn = info.turn;
    s.mirror = info.mirror;
    s.showWidth = info.showWidth;
    s.showHeight = info.showHeight;
    if (!planes(frame, s)) return {};
    const AVFrame *f = frame.av();
    switch (f->chroma_location) {
    case AVCHROMA_LOC_CENTER: s.siteX = .5; s.siteY = .5; break;
    case AVCHROMA_LOC_TOPLEFT: s.siteX = 0; s.siteY = 0; break;
    case AVCHROMA_LOC_TOP: s.siteX = .5; s.siteY = 0; break;
    default: s.siteX = info.still || info.codec == "mjpeg" ? .5 : 0; s.siteY = .5;
    }
    if (s.light == engine::Light::Pq) {
        const AVFrameSideData *c = av_frame_get_side_data(f, AV_FRAME_DATA_CONTENT_LIGHT_LEVEL), *m = av_frame_get_side_data(f, AV_FRAME_DATA_MASTERING_DISPLAY_METADATA);
        const auto *light = c ? reinterpret_cast<const AVContentLightMetadata *>(c->data) : nullptr;
        const auto *screen = m ? reinterpret_cast<const AVMasteringDisplayMetadata *>(m->data) : nullptr;
        if (light && light->MaxCLL) s.nits = light->MaxCLL;
        else if (screen && screen->has_luminance && screen->max_luminance.den) s.nits = av_q2d(screen->max_luminance);
    }
    if (f->flags & AV_FRAME_FLAG_INTERLACED && !info.still && f->height > 4) {
        s.interlaced = true;
        s.topFirst = f->flags & AV_FRAME_FLAG_TOP_FIELD_FIRST;
        const auto beside = [&](const Frame &n) -> std::shared_ptr<const engine::Source> {
            if (!n || n.av()->width != f->width || n.av()->height != f->height || n.onGpu() != frame.onGpu() || (!n.onGpu() && n.av()->format != f->format)) return {};
            auto x = std::make_shared<engine::Source>();
            return planes(n, *x) ? x : nullptr;
        };
        s.before = beside(before);
        s.after = beside(after);
    }
    return s;
}

}  // namespace media
