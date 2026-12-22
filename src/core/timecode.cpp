#include "timecode.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace core {
namespace {
std::string text(long long ms, bool fraction) {
    const bool minus = ms < 0;
    if (minus) ms = -ms;
    const long long h = ms / 3600000, m = ms / 60000 % 60, s = ms / 1000 % 60;
    char b[48];
    int n = h ? std::snprintf(b, sizeof b, "%s%lld:%02lld:%02lld", minus ? "-" : "", h, m, s)
              : std::snprintf(b, sizeof b, "%s%02lld:%02lld", minus ? "-" : "", m, s);
    if (fraction) std::snprintf(b + n, sizeof b - size_t(n), ".%03lld", ms % 1000);
    return b;
}
}  // namespace

std::string formatTime(double seconds) { return text(std::llround(seconds * 1000), true); }

std::string formatMark(double seconds, double step) { return text(std::llround(seconds * 1000), step < 1); }

double markStep(double pxPerSecond, double minGap) {
    if (pxPerSecond <= 0) return 1;
    static constexpr double steps[] = {.001, .002, .005, .01, .02, .05, .1, .2, .5, 1,    2,    3,    6,
                                       10,   15,   30,   60,  120, 300, 600, 900, 1800, 3600, 7200, 18000, 36000};
    for (const double s : steps)
        if (s * pxPerSecond >= minGap) return s;
    double s = 86400;  // дальше — сутки, двое, четверо…
    while (s * pxPerSecond < minGap) s *= 2;
    return s;
}

std::vector<Mark> marks(double startSecond, double pxPerSecond, double width, double minGap) {
    std::vector<Mark> r;
    if (pxPerSecond <= 0 || width <= 0) return r;
    const double step = markStep(pxPerSecond, minGap);
    // Начинаем на деление раньше: его подпись может быть ещё видна
    for (long long i = std::max(0LL, (long long)std::floor(startSecond / step)); ; ++i) {
        const double x = (i * step - startSecond) * pxPerSecond;
        if (x >= width) return r;
        r.push_back({i * step, x});
    }
}
}  // namespace core
