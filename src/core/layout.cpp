#include "layout.h"
#include <algorithm>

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

}  // namespace core
