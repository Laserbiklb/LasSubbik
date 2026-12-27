#include "voicer.h"
#include "band.h"
#include <algorithm>
#include <cmath>

namespace sound {
namespace {
constexpr int kReach = 640, kLag = 2400, kRunUp = 4800;        // на сколько вперёд и назад качается; запас назад; разгон
constexpr std::int64_t kKept = 48000;
const std::vector<float> &hann() {
    static const std::vector<float> w = [] { std::vector<float> r(kFrame); for (int i = 0; i < kFrame; ++i) r[std::size_t(i)] = float(.5 - .5 * std::cos(2 * kHalfTurn * i / kFrame)); return r; }();
    return w;
}
std::int64_t down(std::int64_t a, std::int64_t b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
int robotHop(double pitch) { return std::clamp(int(std::lround(480 / std::pow(2., pitch / 12))), 200, 1000); }      // 100 Гц
}  // namespace

VoiceLook lookOf(const core::VoiceUse &v) {
    VoiceLook r;
    r.tune = core::tuneOf(v);
    const double k = v.on ? v.strength / 100. : 0;
    if (v.kind == core::Whose::Monster) r.drive = .35 * k;
    if (v.kind == core::Whose::Robot) { r.drive = .3 * k; r.metal = .7 * k; }
    return r;
}

float Voicer::high(double t, int c) const {
    const double at = t - double(m_highAt);
    const auto i = std::int64_t(std::floor(at));
    const float f = float(at - double(i));
    const std::int64_t n = std::int64_t(m_high.size() / 2);
    const auto y = [&](std::int64_t k) { return k < 0 || k >= n ? 0.f : m_high[std::size_t(k) * 2 + std::size_t(c)]; };
    const float a = y(i - 1), b = y(i), d = y(i + 1), e = y(i + 2);
    if (f == 0) return b;
    return b + .5f * f * (d - a + f * (2 * a - 5 * b + 4 * d - e + f * (3 * (b - d) + e - a)));
}

void Voicer::start(const Read &, std::int64_t at) {
    m_stretch.reset();
    m_high.clear();
    m_done.clear();
    m_frames.clear();
    m_grit = {};
    m_was = m_now = 1e-9;
    m_doneAt = at - kRunUp - kLag;
    m_highAt = m_doneAt - kReach - 2;
    m_ready = true;
}

void Voicer::raise(const Read &read, std::int64_t upto) {
    std::int64_t end = m_highAt + std::int64_t(m_high.size() / 2);
    const double pitch = m_look.tune.pitch;
    const float flat = float(m_look.tune.flat) / 100;
    while (end < upto) {
        const int n = 480;
        const std::size_t was = m_high.size();
        m_high.resize(was + std::size_t(n) * 2);
        float *o = m_high.data() + was;
        if (pitch == 0 || flat >= 1) { m_stretch.reset(); if (flat < 1) read(end, o, n); else std::fill_n(o, n * 2, 0.f); }
        else {
            if (!m_stretch) {
                m_stretch = std::make_unique<Stretch>();
                m_stretch->pitch(pitch, m_look.tune.keep);
                const int lead = m_stretch->seekLength(1);
                m_in.resize(std::size_t(lead) * 2);
                read(end, m_in.data(), lead);
                m_stretch->seek(m_in.data(), lead);
                m_fed = end + lead;
            }
            m_in.resize(std::size_t(n) * 2);
            read(m_fed, m_in.data(), n);
            m_stretch->process(m_in.data(), n, o, n);
            m_fed += n;
            if (m_look.tune.keep) {                            // «Сохранять характер» меняет силу частот, а с ней и громкость
                read(end, m_in.data(), n);
                const double k = 1 - std::exp(-1 / (.4 * kSounds));
                for (int i = 0; i < n; ++i) {
                    const auto two = [&](const float *s) { return (double(s[i * 2]) * s[i * 2] + double(s[i * 2 + 1]) * s[i * 2 + 1]) / 2; };
                    m_was += k * (two(m_in.data()) - m_was);
                    m_now += k * (two(o) - m_now);
                    const float g = float(std::clamp(std::sqrt((m_was + 1e-9) / (m_now + 1e-9)), .5, 2.5));
                    o[i * 2] *= g;
                    o[i * 2 + 1] *= g;
                }
            }
        }
        if (flat > 0) {
            // Ровный голос и обычный не совпадают по волне: складываются по мощности
            const float keep = std::sqrt(1 - flat);
            for (int i = 0; i < n * 2; ++i) o[i] *= keep;
            robot(read, end, o, n, std::sqrt(flat));
        }
        end += n;
    }
}

// Одна нота: у каждого кусочка остаётся сила частот, а фаза убирается. Кусочки стоят через равный шаг — он и есть нота
void Voicer::robot(const Read &read, std::int64_t at, float *add, int n, float part) {
    const int hop = robotHop(m_look.tune.pitch);
    const auto &w = hann();
    if (!m_frames.empty() && m_frames.front().hop != hop) m_frames.clear();
    for (std::int64_t k = down(at - kFrame / 2, hop); k * hop - kFrame / 2 < at + n; ++k) {
        const std::int64_t from = k * hop - kFrame / 2;
        if (from + kFrame <= at) continue;
        auto f = std::find_if(m_frames.begin(), m_frames.end(), [&](const Frame &x) { return x.k == k; });
        if (f == m_frames.end()) {
            Frame made{k, hop, std::vector<float>(kFrame * 2)};
            std::vector<Complex> x(kFrame);
            read(from, made.s.data(), kFrame);
            for (std::size_t i = 0; i < kFrame; ++i) x[i] = {made.s[i * 2] * w[i], made.s[i * 2 + 1] * w[i]};
            fourier(x.data(), false);
            std::vector<Complex> y(kFrame);
            for (std::size_t i = 0; i < kFrame; ++i) {
                const Complex a = x[i], b = x[(kFrame - i) % kFrame];
                y[i] = {std::hypot(a.re + b.re, a.im - b.im) / 2, std::hypot(a.im + b.im, b.re - a.re) / 2};
            }
            fourier(y.data(), true);
            const float g = float(std::sqrt(hop / 768.)) / kFrame;
            for (std::size_t i = 0; i < kFrame; ++i) {
                const Complex &z = y[(i + kFrame / 2) % kFrame];
                made.s[i * 2] = z.re * w[i] * g;
                made.s[i * 2 + 1] = z.im * w[i] * g;
            }
            m_frames.push_back(std::move(made));
            if (m_frames.size() > 24) m_frames.pop_front();
            f = m_frames.end() - 1;
        }
        const std::int64_t a = std::max(at, from), b = std::min(at + n, from + kFrame);
        for (std::int64_t t = a; t < b; ++t) for (int c = 0; c < 2; ++c) add[(t - at) * 2 + c] += part * f->s[std::size_t(t - from) * 2 + std::size_t(c)];
    }
}

void Voicer::make(const Read &read, std::int64_t at, float *out, int n) {
    const core::VoiceTune &v = m_look.tune;
    const int lag = v.lag * 48;
    for (std::int64_t end = m_doneAt + std::int64_t(m_done.size() / 2); end < at + n;) {
        const int k = 480;
        raise(read, end + k + kReach + 4);
        const std::size_t was = m_done.size();
        m_done.resize(was + std::size_t(k) * 2);
        float *o = m_done.data() + was;
        const double deep = v.sway / 100. * 576;               // у 100 % высота ходит примерно на полутон в обе стороны
        for (int i = 0; i < k; ++i) {
            const auto one = [&](std::int64_t t, int c) {
                if (deep == 0) return m_high[std::size_t(t - m_highAt) * 2 + std::size_t(c)];
                const double s = double(t) / kSounds * 2 * kHalfTurn;
                return high(double(t) + deep * (.7 * std::sin(.73 * s) + .3 * std::sin(1.31 * s + 1)), c);
            };
            for (int c = 0; c < 2; ++c) {
                float y = one(end + i, c);
                if (m_look.metal > 0) { float g = float(m_look.metal), sum = 1; for (int r = 1; r < 3; ++r, g *= g) { y += g * one(end + i - 240 * r, c); sum += g * g; } y /= std::sqrt(sum); }
                o[i * 2 + c] = y;
            }
        }
        m_grit.step(o, k, m_look.drive);
        end += k;
    }
    if (v.with) { m_dry.resize(std::size_t(n) * 2); read(at, m_dry.data(), n); }
    const float with = float(v.with) / 100, all = 1 / std::sqrt(1 + with * with);
    for (int i = 0; i < n * 2; ++i) {
        const float y = m_done[std::size_t((at - lag - m_doneAt) * 2 + i)];
        out[i] = v.with ? (y + with * m_dry[std::size_t(i)]) * all : y;
    }
    // Старое больше не понадобится
    const auto cut = [](std::vector<float> &b, std::int64_t &from, std::int64_t to) { if (to - from > 9600) { b.erase(b.begin(), b.begin() + std::ptrdiff_t(to - from) * 2); from = to; } };
    cut(m_done, m_doneAt, at + n - kLag);
    cut(m_high, m_highAt, m_doneAt + std::int64_t(m_done.size() / 2) - kReach - 512);
}

void Voicer::play(const Read &read, const VoiceLook &v, std::int64_t at, float *out, int count) {
    if (!(v == m_look)) {
        if (m_stretch) m_stretch->pitch(v.tune.pitch, v.tune.keep);
        m_look = v;
    }
    std::int64_t end = m_madeAt + std::int64_t(m_made.size() / 2);
    if (!m_ready || m_made.empty() || at < m_madeAt || at > end) { m_made.clear(); m_madeAt = end = at; start(read, at); }
    if (const std::int64_t more = at + count - end; more > 0) {
        m_made.resize(m_made.size() + std::size_t(more) * 2);
        make(read, end, m_made.data() + (end - m_madeAt) * 2, int(more));
    }
    std::copy_n(m_made.data() + (at - m_madeAt) * 2, std::size_t(count) * 2, out);
    if (const std::int64_t old = m_madeAt + std::int64_t(m_made.size() / 2) - kKept; old > m_madeAt + kKept) {
        m_made.erase(m_made.begin(), m_made.begin() + std::ptrdiff_t(old - m_madeAt) * 2);
        m_madeAt = old;
    }
}

}  // namespace sound
