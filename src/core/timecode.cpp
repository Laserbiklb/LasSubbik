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

std::string fileTime(double seconds) {
    std::string s = formatTime(seconds);
    std::replace_if(s.begin(), s.end(), [](char c) { return c == ':' || c == '.'; }, '-');
    return s;
}

std::string formatMark(double seconds, double step) { return text(std::llround(seconds * 1000), step < 1); }

std::optional<TimeInput> parseTime(std::string_view in) {
    std::string s;
    for (std::size_t i = 0; i < in.size(); ++i) {
        const auto rest = in.substr(i);
        if (in[i] == ' ' || in[i] == '\t') continue;
        if (rest.starts_with("\u00a0")) ++i;                              // неразрывный пробел
        else if (rest.starts_with("−") || rest.starts_with("–")) { s += '-'; i += 2; }
        else if (rest.starts_with("к") || rest.starts_with("К")) { s += 'k'; ++i; }
        else if (in[i] == 'K') s += 'k';
        else s += in[i] == ',' ? '.' : in[i];
    }
    TimeInput r;
    if (!s.empty() && (s[0] == '+' || s[0] == '-')) { r.relative = s[0] == '+' ? 1 : -1; s.erase(0, 1); }
    const bool frame = !s.empty() && s.back() == 'k';
    if (frame) s.pop_back();
    if (s.empty() || s.size() > 24) return {};
    double total = 0, part = 0, unit = 0;
    int parts = 1, digits = 0;
    for (const char c : s) {
        if (c >= '0' && c <= '9') {
            ++digits;
            if (unit > 0) { part += (c - '0') * unit; unit /= 10; } else part = part * 10 + (c - '0');
        } else if (c == ':') {
            if (!digits || unit > 0 || frame || ++parts > 3) return {};
            total = (total + part) * 60;
            part = digits = 0;
        } else if (c == '.') {
            if (unit > 0 || frame) return {};
            unit = .1;
        } else return {};
    }
    if (!digits || (parts > 1 && part >= 60)) return {};
    if (frame) r.frame = (long long)part;
    else r.seconds = total + part;
    if (total + part > 1e7) return {};
    return r;
}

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
