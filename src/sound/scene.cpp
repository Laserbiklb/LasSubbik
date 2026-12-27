#include "scene.h"
#include "band.h"
#include "meter.h"
#include "place.h"
#include "units.h"
#include <algorithm>
#include <cmath>
#include <future>

namespace sound {
namespace {
constexpr int kStep = 480;                                     // 10 мс
double part(std::vector<double> v, double q) {                 // значение, ниже которого доля q
    if (v.empty()) return 0;
    const auto i = std::ptrdiff_t(std::clamp(q, 0., 1.) * double(v.size() - 1));
    std::nth_element(v.begin(), v.begin() + i, v.end());
    return v[std::size_t(i)];
}
// Речь без низа и шипящих: по ней видно, как затихает звук
std::vector<float> middle(const std::vector<float> &s) {
    Cut low, high;
    low.set(300, true, 4);
    high.set(4000, false, 4);
    std::vector<float> r(s.size() / 2);
    for (std::size_t i = 0; i < r.size(); ++i) r[i] = float(high.step(0, low.step(0, (s[i * 2] + s[i * 2 + 1]) / 2)));
    return r;
}
// Общая мощность двух звуков каждые 10 мс; с самим собой — просто мощность
std::vector<double> powers(const std::vector<float> &a, const std::vector<float> &b) {
    std::vector<double> r;
    for (std::size_t at = 0; at + kStep <= std::min(a.size(), b.size()); at += kStep) { double e = 0; for (std::size_t i = at; i < at + kStep; ++i) e += double(a[i]) * b[i] / kStep; r.push_back(e); }
    return r;
}
std::vector<double> levels(const std::vector<float> &s) {      // дБ
    const std::vector<float> m = middle(s);
    std::vector<double> r = powers(m, m);
    for (double &v : r) v = 10 * std::log10(v + 1e-12);
    return r;
}

// Как звук затихает: насколько он тише через 40…600 мс после громкого места — у самых быстрых спадов, у обычных и у медленных
constexpr std::array<double, 4> kParts{.05, .15, .3, .5};
constexpr int kLags = 15;
struct Fall { std::array<std::array<double, kLags>, kParts.size()> drop{}; double floor = -60; };
Fall fallOf(const std::vector<double> &e) {
    Fall r;
    const double top = part(e, .9);
    r.floor = part(e, .02) - top;
    for (int i = 0; i < kLags; ++i) {
        const std::size_t lag = std::size_t(i + 1) * 4;
        std::vector<double> drops;
        for (std::size_t f = 0; f + lag < e.size(); ++f) if (e[f] > top - 8) drops.push_back(e[f + lag] - e[f]);
        for (std::size_t p = 0; p < kParts.size(); ++p) r.drop[p][std::size_t(i)] = part(drops, kParts[p]);
    }
    return r;
}
double apart(const Fall &a, const Fall &b) {
    const double floor = std::max({a.floor, b.floor, -40.}) + 3;           // ниже — фон, а не комната
    double d = 0;
    for (std::size_t p = 0; p < kParts.size(); ++p) for (std::size_t i = 0; i < kLags; ++i) d += std::abs(std::max(a.drop[p][i], floor) - std::max(b.drop[p][i], floor));
    return d / double(kParts.size() * kLags);
}
}  // namespace

core::VoiceHeard hearVoice(const std::vector<float> &s) {
    core::VoiceHeard r;
    const std::vector<double> e = levels(s);
    if (e.size() < 50) return r;
    const double top = part(e, .9);
    std::size_t loud = 0;
    for (const double v : e) loud += v > top - 15;
    if (top < -65 || loud < 40) return r;
    r.speech = true;
    // Яркость — только по словам: в паузах фон, а не голос
    std::array<double, 8> power{};
    std::vector<Complex> x(kFrame);
    for (std::size_t f = 0; f < e.size(); f += 2) {
        const std::size_t at = f * kStep;
        if (e[f] < top - 12 || (at + kFrame) * 2 > s.size()) continue;
        for (std::size_t i = 0; i < kFrame; ++i) x[i] = {float((s[(at + i) * 2] + s[(at + i) * 2 + 1]) / 2 * (.5 - .5 * std::cos(2 * kHalfTurn * double(i) / kFrame))), 0};
        fourier(x.data(), false);
        for (int k = 1; k < kFrame / 2; ++k) {
            const double hz = k * kSounds / kFrame;
            for (std::size_t b = 0; b < power.size(); ++b) if (hz >= core::kSceneBands[b] * .7071 && hz < core::kSceneBands[b] * 1.4142) power[b] += double(x[std::size_t(k)].re) * x[std::size_t(k)].re + double(x[std::size_t(k)].im) * x[std::size_t(k)].im;
        }
    }
    double middle = 0;
    for (std::size_t b = 0; b < power.size(); ++b) { r.tone[b] = 10 * std::log10(power[b] + 1e-12); if (b > 0 && b < 6) middle += r.tone[b] / 5; }
    for (double &v : r.tone) v = std::max(v - middle, -60.);
    Loudness l;
    l.add(s.data(), int(s.size() / 2));
    r.lufs = l.whole().value_or(-70);
    return r;
}

SceneEar::SceneEar(std::vector<float> own, std::stop_token stop) : m_own(std::move(own)), m_heard(hearVoice(m_own)) {
    if (!m_heard.speech) return;
    const std::vector<float> dry = middle(m_own);
    m_mine = powers(dry, dry);
    std::vector<std::future<Try>> all;
    for (const double room : {.2, .3, .45, .65, .9, 1.25, 1.75, 2.4, 3.3, 4.5}) all.push_back(std::async(std::launch::async, [&, room]() -> Try {
        if (stop.stop_requested()) return {room, {}, {}};
        core::SceneSound z;
        z.room = room;
        z.wet = .5;
        z.bright = std::clamp(9000 - 1000 * room, 4500., 9000.);
        const std::vector<float> tail = middle(reflections(z, m_own));
        return {room, powers(tail, tail), powers(dry, tail)};
    }));
    for (auto &f : all) m_tries.push_back(f.get());
}

core::RoomHeard SceneEar::room(const std::vector<float> &scene) const {
    const Fall want = fallOf(levels(scene));
    std::vector<double> e(m_mine.size());
    const auto far_ = [&](const std::vector<double> &echo, const std::vector<double> &both, double w) {
        // Доли отражений — без нового счёта звука: мощность смеси складывается из трёх
        for (std::size_t i = 0; i < e.size(); ++i) e[i] = 10 * std::log10(std::max(0., m_mine[i] * (1 - w) + (w > 0 ? echo[i] * w + 2 * both[i] * std::sqrt(w * (1 - w)) : 0)) + 1e-12);
        return apart(want, fallOf(e));
    };
    core::RoomHeard best;
    double least = far_({}, {}, 0) - .5;                       // без эха — если с ним заметно лучше не стало
    for (const Try &t : m_tries) if (!t.echo.empty()) for (const double w : {.04, .08, .12, .18, .25, .33, .42, .52, .65, .8}) {
        // Совсем маленькая комната похожа на просто другого человека: её — только наверняка
        if (const double d = far_(t.echo, t.both, w) + (t.room < .3 ? .4 : 0); d < least) { least = d; best = {t.room, w}; }
    }
    return best;
}

double voiceOver(const std::vector<float> &voice, const std::vector<float> &all) {
    std::vector<float> rest(std::min(voice.size(), all.size()));
    for (std::size_t i = 0; i < rest.size(); ++i) rest[i] = all[i] - voice[i];
    Loudness a, b;
    a.add(voice.data(), int(rest.size() / 2));
    b.add(rest.data(), int(rest.size() / 2));
    return a.whole().value_or(-70) - b.whole().value_or(-70);
}

SceneMatch SceneEar::match(const std::vector<float> &scene, std::stop_token stop) const {
    SceneMatch r;
    const core::VoiceHeard there = hearVoice(scene);
    const std::vector<float> &own = m_own;
    r.scene = there.speech;
    r.own = m_heard.speech;
    if (!r.scene || !r.own) return r;
    r.louder = there.lufs - m_heard.lufs;
    r.sound = core::sceneFor(there, m_heard, room(scene));
    if (stop.stop_requested()) return r;
    // Громкость — по самой озвучке, уже с новой яркостью и эхом
    r.sound.gain = 0;
    const std::int64_t n = std::int64_t(own.size() / 2);
    PlaceSound place;
    const Stay stay{{core::Place::Scene, 100, 15, 30, std::make_shared<const core::SceneSound>(r.sound)}, 0, n, 0, 0};
    std::vector<float> out(own.size());
    for (std::int64_t at = 0; at < n; at += kStep) place.add(stay, [&](std::int64_t t, float *to, float *gain, int count) {
        for (int i = 0; i < count; ++i) { const bool in = t + i >= 0 && t + i < n; gain[i] = 1; for (int c = 0; c < 2; ++c) to[i * 2 + c] = in ? own[std::size_t(t + i) * 2 + std::size_t(c)] : 0; }
    }, at, out.data() + at * 2, int(std::min<std::int64_t>(kStep, n - at)));
    Loudness l;
    l.add(out.data(), int(n));
    if (const auto now = l.whole()) r.sound.gain = std::round(std::clamp(there.lufs - *now, -24., 12.) * 2) / 2;
    return r;
}

}  // namespace sound
