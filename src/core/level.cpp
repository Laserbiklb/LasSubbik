#include "level.h"
#include "frameindex.h"
#include "sequence.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace core {
namespace {
constexpr std::int64_t kSample = kFlicks / 48000;
constexpr double kNone = -std::numeric_limits<double>::infinity(), kPi = 3.14159265358979323846;
std::int64_t samples(std::int64_t t) { return scaled(t, 1, kSample); }
}  // namespace

double decibels(double gain) { const double v = gain > 0 ? 20 * std::log10(gain) : kNone; return v < kFaintest - 1e-9 ? kNone : v; }
double gainOf(double db) { return db < kFaintest - 1e-9 ? 0 : std::pow(10., db / 20); }
double sliderDb(double place) { const double v = place > 0 ? 12 + 96 * std::log10(std::min(place, 1.)) : kNone; return v < kFaintest ? kNone : v; }
double sliderPlace(double db) { return db < kFaintest ? 0 : std::clamp(std::pow(10., (db - 12) / 96), 0., 1.); }

double fadeGain(double t, Fade shape) {
    t = std::clamp(t, 0., 1.);
    switch (shape) {
    case Fade::Smooth: return std::sin(t * kPi / 2);
    case Fade::Fast: return 1 - (1 - t) * (1 - t);
    case Fade::Slow: return t * t;
    case Fade::Soft: return t * t * (3 - 2 * t);
    case Fade::Muffled: return std::sin(t * kPi / 2);
    case Fade::Echo: return std::sin(std::min(1., t * 1.6) * kPi / 2);         // само слово стихает раньше отзвука: src/sound/fadefx.cpp
    case Fade::Tape: return std::sin(std::min(1., t * 4) * kPi / 2);           // громкость уходит только под самый конец
    case Fade::Even: break;
    }
    return t;
}
Fades fadesOf(const Clip &c) {
    Fades f{std::max<std::int64_t>(c.fadeIn, 0), std::max<std::int64_t>(c.fadeOut, 0)};
    const std::int64_t length = std::max<std::int64_t>(c.length, 0);
    if (f.in > length - f.out) {                   // сумма двух огромных чисел не помещается в 64 бита
        const double part = double(length) / (double(f.in) + double(f.out));
        f.in = std::min(length, std::int64_t(double(f.in) * part));
        f.out = length - f.in;
    }
    return f;
}
void fitFades(Clip &c) { const Fades f = fadesOf(c); c.fadeIn = f.in; c.fadeOut = f.out; }
void newFades(Clip &c, bool in, bool out) {
    const std::int64_t n = std::min(kFlicks / 100, c.length / 2);
    if (in) c.fadeIn = n;
    if (out) c.fadeOut = n;
    fitFades(c);
}

ClipLevel::ClipLevel(const Clip &c) {
    m_volume = c.volume > 0 ? c.volume : 0;
    m_rate = double(c.speedNum) / double(c.speedDen);
    m_step = c.reversed ? -m_rate : m_rate;
    m_place = c.reversed ? double(pieceEnd(c)) / double(kSample) - 1 : double(c.in) / double(kSample);
    const double volume = decibels(m_volume);
    const auto part = [&](const LevelPoint &a, const LevelPoint &b) {
        const double da = volume + a.db, db = volume + b.db;
        return Part{double(a.at), double(b.at), da, db, gainOf(da), gainOf(db), a.ease, std::min(240 * m_rate, double(b.at - a.at))};
    };
    for (std::size_t i = 0; i + 1 < c.levels.size(); ++i) m_parts.push_back(part(c.levels[i], c.levels[i + 1]));
    if (c.levels.empty()) m_first = m_last = m_volume;
    else { m_first = gainOf(volume + c.levels.front().db); m_last = gainOf(volume + c.levels.back().db); }
    if (m_volume == 0) m_first = m_last = 0, m_parts.clear();
    const Fades f = fadesOf(c);
    m_length = samples(c.start + c.length) - samples(c.start);
    m_in = double(f.in) / double(kSample);
    m_out = double(f.out) / double(kSample);
    m_inShape = c.fadeInShape;
    m_outShape = c.fadeOutShape;
}

double ClipLevel::inside(const Part &p, double place) const {
    if (p.ease == Ease::Hold) {                    // не за один отсчёт: иначе щелчок
        const double at = place - (p.to - p.jump);
        return at <= 0 ? p.ga : p.ga + (p.gb - p.ga) * at / p.jump;
    }
    const double k = easing((place - p.from) / (p.to - p.from), p.ease);
    if (p.ga == 0 || p.gb == 0) return p.ga + (p.gb - p.ga) * k;
    return std::exp((p.a + (p.b - p.a) * k) * 0.11512925464970228);
}
double ClipLevel::line(double place) const {
    if (m_parts.empty() || place <= m_parts.front().from) return m_first;
    if (place >= m_parts.back().to) return m_last;
    return inside(*(std::upper_bound(m_parts.begin(), m_parts.end(), place, [](double x, const Part &p) { return x < p.from; }) - 1), place);
}

void ClipLevel::apply(std::int64_t from, float *s, int count) const {
    const Part *part = nullptr;
    for (int i = 0; i < count; ++i) {
        const std::int64_t u = from + i;
        double g = m_first;
        if (!m_parts.empty()) {
            const double place = m_place + double(u) * m_step;
            if (place <= m_parts.front().from) g = m_first;
            else if (place >= m_parts.back().to) g = m_last;
            else {
                if (!part || place < part->from || place >= part->to)
                    part = &*(std::upper_bound(m_parts.begin(), m_parts.end(), place, [](double x, const Part &p) { return x < p.from; }) - 1);
                g = inside(*part, place);
            }
        }
        const double in = double(u) + .5, out = double(m_length - u) - .5;
        if (in < m_in) g *= fadeGain(in / m_in, m_inShape);
        if (out < m_out) g *= fadeGain(out / m_out, m_outShape);
        s[i * 2] *= float(g);
        s[i * 2 + 1] *= float(g);
    }
}

double raised(double db, double by) { const double v = db + by; return v < kFaintest ? kNone : std::min(v, kLoudest); }
void raiseClip(Clip &c, double by) { c.volume = gainOf(raised(decibels(c.volume), by)); }
void raisePoints(Clip &c, int first, int last, double by) {
    const double volume = decibels(c.volume);
    if (!std::isfinite(volume)) return;            // клип молчит: добавки хранятся
    for (int i = std::max(first, 0); i <= last && i < int(c.levels.size()); ++i) c.levels[std::size_t(i)].db = raised(volume + c.levels[std::size_t(i)].db, by) - volume;
}
int addPoint(Clip &c, std::int64_t at) {
    const double volume = decibels(c.volume);
    if (!std::isfinite(volume)) return -1;
    const auto i = std::lower_bound(c.levels.begin(), c.levels.end(), at, [](const LevelPoint &p, std::int64_t t) { return p.at < t; });
    const int n = int(i - c.levels.begin());
    if (i != c.levels.end() && i->at == at) return n;
    // Форма — от отрезка, который точка делит: ровная и стоящая линия от новой точки не меняется
    c.levels.insert(i, {at, decibels(ClipLevel(c).line(double(at))) - volume, n ? c.levels[std::size_t(n - 1)].ease : Ease::Linear});
    return n;
}
void movePoint(Clip &c, int i, std::int64_t at, double db) {
    const double volume = decibels(c.volume);
    if (i < 0 || i >= int(c.levels.size()) || !std::isfinite(volume)) return;
    const std::size_t n = std::size_t(i);
    std::int64_t from = samples(c.in), to = samples(pieceEnd(c));
    if (n) from = std::max(from, c.levels[n - 1].at + 1);
    if (n + 1 < c.levels.size()) to = std::min(to, c.levels[n + 1].at - 1);
    if (from <= to) c.levels[n].at = std::clamp(at, from, to);
    c.levels[n].db = raised(db, 0) - volume;
}

void balanceGains(double balance, float &left, float &right) {
    const double b = std::clamp(balance, -100., 100.) / 100;
    left = float(b > 0 ? 1 - b : 1);
    right = float(b < 0 ? 1 + b : 1);
}

Audible::Audible(const Project &p, bool film) {
    if (!film) p.each<Track>([&](const Track &t) { m_solo |= t.solo && t.type == int(TrackType::Audio); });
}
bool Audible::operator()(const Track &t) const { return !t.muted && (!m_solo || t.solo); }

}  // namespace core
