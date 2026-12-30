#include "fadefx.h"
#include "frameindex.h"
#include "level.h"
#include <algorithm>
#include <cmath>

namespace sound {
using core::Fade;
namespace {
constexpr std::int64_t kRate = 48000, kSample = core::kFlicks / kRate, kRun = 3 * kRate;
constexpr int kEcho = int(kRate * 28 / 100);   // отзвук через 0,28 с
constexpr double kPi = 3.14159265358979323846;
struct Zone { std::int64_t in, out, length; Fade rise, fall; };        // отсчёты куска
Zone zoneOf(const core::Clip &c) {
    const core::Fades f = core::fadesOf(c);
    return {f.in / kSample, f.out / kSample, core::scaled(c.start + c.length, 1, kSample) - core::scaled(c.start, 1, kSample), c.fadeInShape, c.fadeOutShape};
}
bool own(Fade f, bool out) { return f == Fade::Muffled || f == Fade::Tape || (out && f == Fade::Echo); }
}  // namespace

bool FadeFx::needed(const core::Clip &c) {
    const Zone z = zoneOf(c);
    return (z.in > kRate / 50 && own(z.rise, false)) || (z.out > kRate / 50 && own(z.fall, true));
}

void FadeFx::pull(const core::Clip &c, const Read &read, std::int64_t at, float *out, int count) {
    const Zone z = zoneOf(c);
    const std::int64_t rise = own(z.rise, false) ? z.in : 0, fall = own(z.fall, true) ? z.length - z.out : z.length;
    if (at >= rise && at + count <= fall) { m_next = -1; return read(at, out, count); }        // здесь перехода нет
    if (at != m_next) {
        m_next = at;
        m_warm = false;
        m_echo.assign(std::size_t(kEcho) * 2, 0.f);
        m_echoAt = -1;
        m_tape.clear();
        std::int64_t from = std::max(at - kRun, at >= fall ? fall : at < rise ? std::int64_t(0) : at);
        std::vector<float> skip(480 * 2);
        for (; from < at; from += 480) step(c, read, from, skip.data(), int(std::min<std::int64_t>(480, at - from)));
    }
    // По границам переходов: внутри куска счёта состояние одно
    for (std::int64_t t = at; t < at + count;) {
        std::int64_t to = at + count;
        for (const std::int64_t edge : {rise, fall}) if (t < edge && edge < to) to = edge;
        to = std::min(to, t + 480);
        step(c, read, t, out + (t - at) * 2, int(to - t));
        t = to;
    }
    m_next = at + count;
}

void FadeFx::step(const core::Clip &c, const Read &read, std::int64_t at, float *out, int count) {
    const Zone z = zoneOf(c);
    const bool rising = at < z.in && own(z.rise, false), falling = !rising && at >= z.length - z.out && own(z.fall, true);
    const Fade kind = rising ? z.rise : falling ? z.fall : Fade::Smooth;
    const std::int64_t first = z.length - z.out;
    if (kind == Fade::Tape) {
        // Скорость идёт от обычной к нулю и обратно по прямой: место — по параболе
        const double span = double(rising ? z.in : z.out);
        const auto place = [&](std::int64_t t) { if (rising) return span / 2 + double(t) * double(t) / (2 * span); const double u = double(t - first); return double(first) + u - u * u / (2 * span); };
        const std::int64_t a = std::int64_t(std::floor(place(at))) - 1, b = std::int64_t(std::floor(place(at + count - 1))) + 3;
        std::int64_t have = m_tapeAt + std::int64_t(m_tape.size() / 2);
        if (m_tape.empty() || a < m_tapeAt || a > have) { m_tape.clear(); m_tapeAt = have = a; }
        if (b > have) { const std::size_t was = m_tape.size(); m_tape.resize(was + std::size_t(b - have) * 2); read(have, m_tape.data() + was, int(b - have)); }
        for (int i = 0; i < count; ++i) {
            const double p = place(at + i), base = std::floor(p), f = p - base;
            const float *s = m_tape.data() + (std::int64_t(base) - m_tapeAt - 1) * 2;
            for (int n = 0; n < 2; ++n) {
                const double y0 = s[n], y1 = s[2 + n], y2 = s[4 + n], y3 = s[6 + n];
                out[i * 2 + n] = float(y1 + .5 * f * (y2 - y0 + f * (2 * y0 - 5 * y1 + 4 * y2 - y3 + f * (3 * (y1 - y2) + y3 - y0))));
            }
        }
        const std::int64_t old = a - 8 - m_tapeAt;
        if (old > 4800) { m_tape.erase(m_tape.begin(), m_tape.begin() + std::ptrdiff_t(old) * 2); m_tapeAt += old; }
        return;
    }
    read(at, out, count);
    if (kind == Fade::Muffled) {
        const double span = double(rising ? z.in : z.out);
        for (int i = 0; i < count; ++i) {
            const double t = std::clamp(rising ? double(at + i) / span : double(z.length - at - i) / span, 0., 1.);
            const double hz = 180 * std::pow(20000. / 180, t), g = std::tan(kPi * std::min(hz, 20000.) / double(kRate)), k = std::sqrt(2.), d = 1 / (1 + g * (g + k));
            const float mix = float(std::clamp((t - .97) / .03, 0., 1.));          // на краю с обычным звуком фильтра уже нет
            for (int n = 0; n < 2; ++n) {
                double x = out[i * 2 + n];
                const float dry = float(x);
                if (!m_warm) for (int s = 0; s < 2; ++s) { m_low[n][s * 2] = 0; m_low[n][s * 2 + 1] = x; }
                for (int s = 0; s < 2; ++s) {
                    double *v = m_low[n] + s * 2;
                    const double v3 = x - v[1], v1 = d * (v[0] + g * v3), v2 = v[1] + g * v1;
                    v[0] = 2 * v1 - v[0];
                    v[1] = 2 * v2 - v[1];
                    x = v2;
                }
                out[i * 2 + n] = float(x) * (1 - mix) + dry * mix;
            }
            m_warm = true;
        }
    } else if (kind == Fade::Echo) {
        for (int i = 0; i < count; ++i) {
            const double t = std::clamp(double(z.length - at - i) / double(z.out), 0., 1.), dry = t * t, wet = 1 - t * t * t;
            const std::size_t w = std::size_t((at + i - first) % kEcho) * 2;
            for (int n = 0; n < 2; ++n) {
                const float back = m_echo[w + std::size_t(n)], x = out[i * 2 + n] * float(dry);
                m_echo[w + std::size_t(n)] = out[i * 2 + n] * float(std::max(0., 1.4 * t - .4)) * .6f + back * .62f;
                out[i * 2 + n] = x + back * float(.75 * std::min(1., wet * 1.5));
            }
        }
    }
}

}  // namespace sound
