#include "layout.h"
#include <algorithm>
#include <cmath>

namespace core {

int sideWidth(int w) { return w > 1500 ? 360 : w < 1200 ? 240 : 300; }

LayoutOut layout(const LayoutIn &in) {
    LayoutOut o;
    const Arrangement &a = in.at;
    const int body = std::max(0, in.height - kTop - kHint);
    o.top = {0, 0, in.width, kTop};
    o.hint = {0, kTop + body, in.width, kHint};
    const int lc = a.left == 1, rc = a.right == 1;            // столбцы списка и настроек
    int w[2]{};
    for (int c = 0; c < 2; ++c) if ((in.left && lc == c) || (in.right && rc == c)) w[c] = a.wide[c] > 0 ? std::clamp(a.wide[c], kSideMin, kSideMost) : sideWidth(in.width);
    // Видео не сжимается совсем: окно уменьшили — уступают столбцы пошире обычного
    if (const int over = w[0] + w[1] + kMiddleMin - in.width; over > 0)
        for (int c = 0, left = over; c < 2 && left > 0; ++c) { const int give = std::min(left, std::max(0, w[c] - std::min(w[c], sideWidth(in.width)))); w[c] -= give; left -= give; }
    const int l = w[0], r = w[1], mid = std::max(0, in.width - l - r);

    int upper = body, y = kTop;  // высота ряда с видео и боковыми панелями и откуда он начинается
    if (in.timeline && in.preview) {
        const int want = in.timelineHeight > 0 ? body - in.timelineHeight : (mid * 9 + 8) / 16;
        upper = std::clamp(want, std::min(kPreviewMin, body), std::max(kPreviewMin, body - kTimelineMin));
        upper = std::min(upper, body);
        if (a.timelineTop) y = kTop + body - upper;
        o.timeline = {0, a.timelineTop ? kTop : kTop + upper, in.width, body - upper};
        o.splitter = {l, (a.timelineTop ? y : kTop + upper) - 2, mid, 5};
        o.preview = {l, y, mid, upper};
    } else if (in.timeline) {
        o.timeline = {l, kTop, mid, body};  // просмотра нет — таймлайн между панелями во всю высоту
    } else if (in.preview) {
        o.preview = {l, kTop, mid, body};
    } else {
        o.empty = {l, kTop, mid, body};
    }
    const int x[2]{0, in.width - r};
    for (int c = 0; c < 2; ++c) {
        if (!w[c]) continue;
        const Rect all{x[c], y, w[c], upper};
        o.side[c] = {c ? all.x : all.x + all.w - 4, y, 4, upper};
        const bool one = in.left && lc == c, two = in.right && rc == c;
        if (one && two) {
            const int low = std::min(kBlockMin, upper / 2), first = std::clamp(int(upper * a.share + .5), low, std::max(low, upper - low));
            const Rect up{all.x, y, all.w, first}, down{all.x, y + first, all.w, upper - first};
            o.left = a.leftBelow ? down : up;
            o.right = a.leftBelow ? up : down;
            o.stack = {all.x, y + first - 4, all.w, 4};
        } else if (one) o.left = all;
        else o.right = all;
    }
    return o;
}

std::optional<Docked> dockAt(LayoutIn in, DockPart what, int x, int y) {
    const auto in_ = [&](const Rect &r) { return r.w > 0 && x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; };
    (what == DockPart::List ? in.left : what == DockPart::Look ? in.right : in.timeline) = true;
    const int body = std::max(0, in.height - kTop - kHint);
    if (!in_({0, kTop, in.width, body + kHint})) return {};
    Arrangement &a = in.at;
    if (what == DockPart::Timeline) {
        if (!in.preview) return Docked{a, layout(in).timeline};
        // Верхняя и нижняя четверть окна
        if (y < kTop + body / 4) a.timelineTop = true;
        else if (y >= kTop + body * 3 / 4) a.timelineTop = false;
        else return {};
        return Docked{a, layout(in).timeline};
    }
    const bool list = what == DockPart::List;
    LayoutIn rest = in;                            // как стоит без него
    (list ? rest.left : rest.right) = false;
    const LayoutOut now = layout(rest);
    int &mine = list ? a.left : a.right;
    if (const Rect other = list ? now.right : now.left; in_(other)) {          // над соседом или под ним
        const bool above = y < other.y + other.h / 2;
        mine = list ? a.right : a.left;
        a.leftBelow = list ? !above : above;
    } else {
        const Rect &row = in.preview ? now.preview : in.timeline ? now.timeline : now.empty;
        if (y < row.y || y >= row.y + row.h) return {};
        const int edge = std::min(sideWidth(in.width), in.width / 4);
        const int column = x < edge ? 0 : x >= in.width - edge ? 1 : -1;
        if (column < 0) return {};
        mine = column;
    }
    const LayoutOut o = layout(in);
    return Docked{a, list ? o.left : o.right};
}

Rect fitFrame(int w, int h, int fw, int fh) {
    if (w <= 0 || h <= 0 || fw <= 0 || fh <= 0) return {};
    const double k = std::min(double(w) / fw, double(h) / fh);
    const int rw = std::clamp(int(fw * k + .5), 1, w), rh = std::clamp(int(fh * k + .5), 1, h);
    return {(w - rw) / 2, (h - rh) / 2, rw, rh};
}

Rect zoomedFrame(int w, int h, int fw, int fh, const Zoom &z) {
    const Rect f = fitFrame(w, h, fw, fh);
    if (z.k == 1) return f;
    const double zw = f.w * z.k, zh = f.h * z.k;
    return {int(std::lround(w / 2. - z.x * zw)), int(std::lround(h / 2. - z.y * zh)), int(std::lround(zw)), int(std::lround(zh))};
}

static bool whole(double k) { return !(k >= Zoom::kWhole) && !(k <= 1 / Zoom::kWhole && k > 0); }
Zoom boundZoom(int w, int h, int fw, int fh, Zoom z) {
    if (whole(z.k)) return {};
    if (z.k < 1) return {std::max(z.k, Zoom::kMin), .5, .5};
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
    if (!f.w || !f.h || whole(k)) return {};
    if (k < 1) return boundZoom(w, h, fw, fh, {k, .5, .5});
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
