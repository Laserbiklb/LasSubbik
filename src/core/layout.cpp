#include "layout.h"
#include <algorithm>
#include <cmath>

namespace core {

int sideWidth(int w) { return w > 1500 ? 360 : w < 1200 ? 240 : 300; }

LayoutOut layout(const LayoutIn &in) {
    LayoutOut o;
    const int side = sideWidth(in.width), body = std::max(0, in.height - kTop - kHint);
    o.top = {0, 0, in.width, kTop};
    o.hint = {0, kTop + body, in.width, kHint};
    const int l = in.left ? side : 0, r = in.right ? side : 0;
    const int mid = std::max(0, in.width - l - r);

    int upper = body;  // высота ряда с видео и боковыми панелями
    if (in.timeline && in.preview) {
        const int want = in.timelineHeight > 0 ? body - in.timelineHeight : (mid * 9 + 8) / 16;
        upper = std::clamp(want, std::min(kPreviewMin, body), std::max(kPreviewMin, body - kTimelineMin));
        upper = std::min(upper, body);
        o.timeline = {0, kTop + upper, in.width, body - upper};
        o.splitter = {l, kTop + upper - 2, mid, 5};
        o.preview = {l, kTop, mid, upper};
    } else if (in.timeline) {
        o.timeline = {l, kTop, mid, body};  // просмотра нет — таймлайн между панелями во всю высоту
    } else if (in.preview) {
        o.preview = {l, kTop, mid, body};
    } else {
        o.empty = {l, kTop, mid, body};
    }
    if (in.left) o.left = {0, kTop, side, upper};
    if (in.right) o.right = {in.width - side, kTop, side, upper};
    return o;
}

Rect fitFrame(int w, int h, int fw, int fh) {
    if (w <= 0 || h <= 0 || fw <= 0 || fh <= 0) return {};
    const double k = std::min(double(w) / fw, double(h) / fh);
    const int rw = std::clamp(int(fw * k + .5), 1, w), rh = std::clamp(int(fh * k + .5), 1, h);
    return {(w - rw) / 2, (h - rh) / 2, rw, rh};
}

Rect zoomedFrame(int w, int h, int fw, int fh, const Zoom &z) {
    const Rect f = fitFrame(w, h, fw, fh);
    if (z.k <= 1) return f;
    const double zw = f.w * z.k, zh = f.h * z.k;
    return {int(std::lround(w / 2. - z.x * zw)), int(std::lround(h / 2. - z.y * zh)), int(std::lround(zw)), int(std::lround(zh))};
}

Zoom boundZoom(int w, int h, int fw, int fh, Zoom z) {
    if (!(z.k >= Zoom::kWhole)) return {};
    z.k = std::min(z.k, Zoom::kMax);
    const Rect f = fitFrame(w, h, fw, fh);
    if (!f.w || !f.h) return z;
    const auto bound = [](double v, double seen) { return seen >= 1 ? .5 : std::clamp(v, seen / 2, 1 - seen / 2); };
    z.x = bound(z.x, w / (f.w * z.k));
    z.y = bound(z.y, h / (f.h * z.k));
    return z;
}

Zoom zoomAt(int w, int h, int fw, int fh, const Zoom &z, double k, double px, double py) {
    const Rect f = fitFrame(w, h, fw, fh);
    if (!f.w || !f.h || !(k >= Zoom::kWhole)) return {};
    k = std::min(k, Zoom::kMax);
    // Точка кадра под мышью
    const double dx = px - w / 2., dy = py - h / 2.;
    const double cx = z.x + dx / (f.w * z.k), cy = z.y + dy / (f.h * z.k);
    return boundZoom(w, h, fw, fh, {k, cx - dx / (f.w * k), cy - dy / (f.h * k)});
}

Rect zoomMap(int w, int h, int fw, int fh, double scale) {
    if (fw <= 0 || fh <= 0) return {};
    double mw = 132, mh = mw * fh / fw;
    if (mh > 150) { mh = 150; mw = std::max(24., mh * fw / fh); }
    const int rw = int(std::lround(mw * scale)), rh = int(std::lround(std::max(24., mh) * scale)), gap = int(std::lround(14 * scale));
    return {w - rw - gap, h - rh - gap, rw, rh};
}

}  // namespace core
