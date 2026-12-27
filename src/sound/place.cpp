#include "place.h"
#include "meter.h"
#include "soundfx.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>

namespace sound {
namespace {
using core::Place;
constexpr int kBlockSize = kFrame / 2, kLook = 240, kPart = 480;
constexpr std::int64_t kKept = 57600, kSettle = 96000, kLimitRunUp = 4800;
std::int64_t down(std::int64_t a, std::int64_t b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

struct Echo { double at, db; };                                // мс; тише прямого голоса
struct Recipe {
    double low = 0, high = 0;                                  // срезы, Гц; 0 — нет
    int lowOrder = 4, highOrder = 4;
    double density = 0, drive = 0;                             // плотность, дБ; хрип 0…1
    double bellHz = 0, bellDb = 0, bellWide = 1, topHz = 0, topDb = 0, bottomDb = 0;
    double room = 0, pre = 0, bright = 9000, wet = 0;          // затухание, с; пауза до хвоста, мс; верх хвоста, Гц; доля отражений по мощности
    std::vector<Echo> echo;
    double dull = 0;                                           // повторы глуше, Гц; 0 — нет
    double farther = 0;                                        // дБ
    std::array<double, 8> tone{};                              // полосы, дБ
    core::VoiceTune voice;
};
Recipe recipe(Place p) {
    Recipe r;
    switch (p) {
    case Place::Radio: r.low = 200; r.high = 5000; r.density = 6; r.drive = .12; break;
    case Place::Walkie: r.low = 400; r.high = 3000; r.lowOrder = r.highOrder = 8; r.density = 12; r.drive = .45; break;
    case Place::Phone: r.low = 300; r.high = 3400; r.lowOrder = r.highOrder = 8; r.density = 4; r.drive = .12; break;
    case Place::Megaphone: r.low = 350; r.high = 4000; r.density = 8; r.drive = .35; r.bellHz = 1600; r.bellDb = 4; r.wet = .16; r.echo = {{120, 0}, {240, -12}}; r.dull = 2500; break;
    case Place::Wall: r.high = 500; r.room = .35; r.bright = 1500; r.wet = .25; break;
    case Place::Next: r.high = 1800; r.room = .35; r.bright = 3000; r.wet = .3; break;
    case Place::Water: r.high = 600; r.highOrder = 8; r.bellHz = 350; r.bellDb = 4; r.voice.sway = 55; break;
    case Place::Helmet: r.bellHz = 1000; r.bellDb = 6; r.high = 6000; r.highOrder = 2; r.low = 150; r.lowOrder = 2; r.wet = .42; r.echo = {{3.1, 0}, {4.7, -1.5}, {6.1, -3}, {7.9, -4.5}}; break;
    case Place::Room: r.room = .3; r.pre = 3; r.bright = 9000; r.wet = .28; r.echo = {{5.3, -4}, {8.9, -5}, {13.7, -7}, {19.1, -9}}; break;
    case Place::Corridor: r.room = .8; r.pre = 12; r.bright = 6000; r.wet = .38; r.echo = {{25, -3}, {50, -6}, {75, -9}, {100, -12}, {125, -15}}; r.dull = 5000; break;
    case Place::Hall: r.room = 1.8; r.pre = 25; r.bright = 8000; r.wet = .33; r.echo = {{17, -8}, {29, -9}, {41, -11}}; break;
    case Place::Church: r.room = 4; r.pre = 35; r.bright = 5000; r.wet = .42; break;
    case Place::Cave: r.room = 3; r.pre = 20; r.bright = 5000; r.wet = .45; r.echo = {{250, -4}, {500, -10}, {750, -16}}; r.dull = 2500; break;
    case Place::Mind: r.bottomDb = 2; r.room = 1.2; r.pre = 15; r.bright = 10000; r.wet = .25; break;
    case Place::Past: r.topHz = 5000; r.topDb = -9; r.room = 2.5; r.pre = 20; r.bright = 4000; r.wet = .4; break;
    case Place::Far: r.low = 300; r.wet = .22; r.echo = {{350, 0}, {700, -9}}; r.dull = 2000; r.room = .9; r.pre = 120; r.bright = 3000; r.farther = -12; break;
    case Place::God: r.voice = {-4, true, 0, 80, 0, 0}; r.room = 4; r.pre = 30; r.bright = 6000; r.wet = .38; break;
    default: break;
    }
    return r;
}
// «Как в сцене» — свои числа, и разных в проекте может быть много: рецепт и отклик помнятся по числам
std::string keyOf(const core::PlaceUse &p) {
    if (p.kind != Place::Scene || !p.scene) return std::to_string(int(p.kind));
    std::string k = "scene " + std::to_string(std::lround(p.scene->room * 100)) + " " + std::to_string(std::lround(p.scene->wet * 100)) + " " + std::to_string(std::lround(p.scene->bright)) + " " + std::to_string(std::lround(p.scene->gain * 10));
    for (const double t : p.scene->tone) k += " " + std::to_string(std::lround(t * 10));
    return k;
}
const Recipe &recipeOf(const core::PlaceUse &p) {
    static const std::vector<Recipe> all = [] { std::vector<Recipe> r; for (int i = 0; i < core::kPlaceKinds; ++i) r.push_back(recipe(Place(i))); return r; }();
    if (p.kind != Place::Scene || !p.scene) return all[std::size_t(p.kind)];
    static std::mutex lock;
    static std::map<std::string, Recipe> scenes;
    std::lock_guard g(lock);
    const auto [i, fresh] = scenes.try_emplace(keyOf(p));
    if (fresh) {
        Recipe &r = i->second;
        r.room = p.scene->room;
        r.wet = p.scene->wet;
        r.bright = p.scene->bright;
        r.pre = std::min(25., 4 + r.room * 12);
        r.tone = p.scene->tone;
        r.farther = p.scene->gain;
        if (r.wet <= 0) r.room = 0;
    }
    return i->second;
}

// Одинаковые на любом компьютере случайные числа
std::uint64_t mix(std::uint64_t x) { x += 0x9e3779b97f4a7c15u; x = (x ^ x >> 30) * 0xbf58476d1ce4e5b9u; x = (x ^ x >> 27) * 0x94d049bb133111ebu; return x ^ x >> 31; }
double chance(std::uint64_t x) { return double(mix(x) >> 11) / 9007199254740992.; }
float noise(std::uint64_t x) { return float(chance(x) + chance(x ^ 0x5555555555555555u) - 1); }      // −1…1, чаще у нуля

// Отклик помещения: хвост — затухающий шум, у каждого уха свой, верх затухает раньше; повторы — поверх
struct Space { std::vector<std::vector<Complex>> parts; std::int64_t length = 0; };
std::vector<float> response(const Recipe &r, std::uint64_t seed) {
    double last = r.pre / 1000 + r.room;
    for (const Echo &e : r.echo) last = std::max(last, e.at / 1000 + .02);
    const auto n = std::size_t(last * kSounds) + 1;
    std::vector<float> h(n * 2);
    // Мощность меряется на частотах речи: у глухого хвоста вся она там, у звонкого — нет
    const auto heard = [](const std::vector<double> &x) {
        Band low, top;
        low.pass(150, true, .5);
        top.pass(900, false, .5);
        double s = 0;
        for (const double v : x) { const double y = top.step(0, low.step(0, v)); s += y * y; }
        return s;
    };
    const double whole = heard([] { std::vector<double> d(4800); d[0] = 1; return d; }());
    const auto even = [&](std::vector<double> &x, double power) { if (const double s = heard(x); s > 0) for (double &v : x) v *= std::sqrt(power * whole / s); };
    for (std::size_t ear = 0; ear < 2; ++ear) {
        std::vector<double> tail(n), taps(n);
        if (r.room > 0) {
            Band rumble;
            rumble.pass(120, true);
            double a = 0, b = 0;
            const auto pre = std::size_t(r.pre / 1000 * kSounds);
            for (std::size_t i = pre; i < n; ++i) {
                const double t = double(i - pre) / kSounds, x = t / r.room;
                const double k = 1 - std::exp(-2 * kHalfTurn * std::max(500., r.bright * std::pow(10., -x * 1.1)) / kSounds);
                a += k * (noise(i * 4 + ear + (seed << 40)) - a);
                b += k * (a - b);
                // Срез шума убавляет и громкость: возмещаем, иначе хвост кончится раньше
                const double level = std::exp(-6.9078 * x) * (1 - std::exp(-t / .004)) * std::min(1., (1 - x) * 20) / std::sqrt(k);
                tail[i] = rumble.step(0, b) * std::max(0., level);
            }
        }
        for (std::size_t j = 0; j < r.echo.size(); ++j) {
            const Echo &e = r.echo[j];
            const double g = std::pow(10, e.db / 20) * (r.echo.size() > 2 && j % 2 ? -1 : 1);
            // Справа чуть позже: повтор слышен вокруг, а не в одной точке
            const auto at = std::size_t(e.at / 1000 * kSounds * (ear ? 1.04 : 1));
            if (r.dull > 0) {
                const double k = 1 - std::exp(-2 * kHalfTurn * r.dull / std::sqrt(double(j + 1)) / kSounds);
                double a = 0, b = 0;
                for (std::size_t i = at; i < std::min(n, at + 900); ++i) { a += k * ((i == at) - a); b += k * (a - b); taps[i] += g * b / std::sqrt(k / 4); }
            } else if (at < n) taps[at] += g;
        }
        const bool both = r.room > 0 && !r.echo.empty();
        even(tail, both ? .6 : 1);
        even(taps, both ? .4 : 1);
        for (std::size_t i = 0; i < n; ++i) h[i * 2 + ear] = float(tail[i] + taps[i]);
    }
    return h;
}
const Space &space(const core::PlaceUse &p) {
    static std::mutex lock;
    static std::map<std::string, Space> all;
    const Recipe &r = recipeOf(p);
    std::string key = std::to_string(int(p.kind));
    if (p.kind == Place::Scene) key += " " + std::to_string(std::lround(r.room * 100)) + " " + std::to_string(std::lround(r.bright));
    std::lock_guard g(lock);
    Space &s = all[key];
    if (s.length || r.wet <= 0) return s;
    const std::vector<float> h = response(r, std::uint64_t(p.kind));
    s.length = std::int64_t(h.size() / 2);
    for (std::size_t from = 0; from < h.size() / 2; from += kBlockSize) {
        std::vector<Complex> x(kFrame);
        for (std::size_t i = 0; i < kBlockSize && from + i < h.size() / 2; ++i) x[i] = {h[(from + i) * 2] / kFrame, h[(from + i) * 2 + 1] / kFrame};
        fourier(x.data(), false);
        s.parts.push_back(std::move(x));
    }
    return s;
}

struct Shares { float dry = 1, wet = 0; };
Shares shares(const core::PlaceUse &p) {
    const Recipe &r = recipeOf(p);
    if (r.wet <= 0) return {};
    double w = r.wet;
    if (core::hasAway(p.kind)) w = p.away <= 30 ? w * (.35 + .65 * p.away / 30.) : w + (.93 - w) * (p.away - 30) / 70.;
    const double a = std::asin(std::sqrt(w)) * p.strength / 100.;
    return {float(std::cos(a)), float(std::sin(a))};
}
bool toned(const core::PlaceUse &p) { const Recipe &r = recipeOf(p); return p.kind == Place::Scene || r.low || r.high || r.density || r.drive || r.bellHz || r.topHz || r.bottomDb; }
}  // namespace

double Stay::share(std::int64_t t) const {
    double v = 1;
    if (in) v = std::min(v, std::clamp((double(t - from()) + .5) / double(in), 0., 1.)); else if (t < start) v = 0;
    if (out) v = std::min(v, std::clamp((double(to() - t) - .5) / double(out), 0., 1.)); else if (t >= end) v = 0;
    return v * v * (3 - 2 * v);
}
std::int64_t echoLength(const core::PlaceUse &p) { return p.strength > 0 ? space(p).length : 0; }

std::vector<float> reflections(const core::SceneSound &s, const std::vector<float> &stereo) {
    core::PlaceUse p{Place::Scene, 100, 15, 30, std::make_shared<const core::SceneSound>(s)};
    const Space &h = space(p);
    const std::size_t n = stereo.size() / 2;
    std::vector<float> out(stereo.size());
    std::vector<std::vector<Complex>> blocks;
    for (std::size_t from = 0; from < n; from += kBlockSize) {
        std::vector<Complex> x(kFrame), y(kFrame);
        for (std::size_t i = 0; i < kFrame; ++i) if (from + i >= kBlockSize && from + i - kBlockSize < n) x[i].re = (stereo[(from + i - kBlockSize) * 2] + stereo[(from + i - kBlockSize) * 2 + 1]) / 2;
        fourier(x.data(), false);
        blocks.push_back(std::move(x));
        for (std::size_t j = 0; j < h.parts.size() && j < blocks.size(); ++j) {
            const Complex *a = blocks[blocks.size() - 1 - j].data(), *b = h.parts[j].data();
            for (std::size_t i = 0; i < kFrame; ++i) { y[i].re += a[i].re * b[i].re - a[i].im * b[i].im; y[i].im += a[i].re * b[i].im + a[i].im * b[i].re; }
        }
        fourier(y.data(), true);
        for (std::size_t i = 0; i < kBlockSize && from + i < n; ++i) { out[(from + i) * 2] = y[i + kBlockSize].re; out[(from + i) * 2 + 1] = y[i + kBlockSize].im; }
    }
    return out;
}

void PlaceSound::Tone::step(const core::PlaceUse &p, std::int64_t begin, std::int64_t length, float *s, int n) {
    const Recipe &r = recipeOf(p);
    if (!toned(p)) return;
    const double k = p.strength / 100.;
    // «Сила» ведёт срезы от краёв слышимого к их месту
    if (r.low) for (Cut *c : {&low, &lowEnd}) c->set(20 * std::pow(r.low / 20, k), true, r.lowOrder);
    if (r.high) for (Cut *c : {&high, &highEnd}) c->set(20000 * std::pow(r.high / 20000, k), false, r.highOrder);
    if (r.bellHz) bell.bell(r.bellHz, r.bellDb * k, r.bellWide);
    if (r.topHz) shelf.shelf(r.topHz, r.topDb * k, true);
    if (r.bottomDb) shelf.shelf(180, r.bottomDb * k, false);
    const bool bands = p.kind == Place::Scene;
    if (bands) for (std::size_t i = 0; i < tone.size(); ++i) {
        // Крайние — полки: ниже и выше тоже слышно
        if (i == 0 || i + 1 == tone.size()) tone[i].shelf(core::kSceneBands[i] * (i ? .75 : 1.4), r.tone[i] * k, i != 0); else tone[i].bell(core::kSceneBands[i], r.tone[i] * k, 1.2);
    }
    for (int i = 0; i < n * 2; ++i) {
        double x = s[i];
        const int c = i & 1;
        if (r.low) x = low.step(c, x);
        if (r.high) x = high.step(c, x);
        if (r.bellHz) x = bell.step(c, x);
        if (r.topHz || r.bottomDb) x = shelf.step(c, x);
        if (bands) for (Band &b : tone) x = b.step(c, x);
        s[i] = float(x);
    }
    if (r.density > 0) {
        // Плотность: быстрый уровень подтягивается к среднему за последнее время, поэтому тихая и громкая запись сжимаются одинаково
        const double up = 1 - std::exp(-1 / (.004 * kSounds)), down_ = 1 - std::exp(-1 / (.09 * kSounds)), mean = 1 - std::exp(-1 / (.7 * kSounds));
        const double most = r.density * k, bend = most / (most + 6);
        for (int i = 0; i < n; ++i) {
            const double x = (double(s[i * 2]) * s[i * 2] + double(s[i * 2 + 1]) * s[i * 2 + 1]) / 2;
            fast += (x > fast ? up : down_) * (x - fast);
            slow += mean * (x - slow);
            const double over = 10 * std::log10((fast + 1e-10) / (slow + 1e-10));
            const float g = float(std::pow(10., std::clamp(-over * bend, -most, most / 3) / 20));
            s[i * 2] *= g;
            s[i * 2 + 1] *= g;
        }
    }
    grit.step(s, n, r.drive * k);
    if (!core::hasNoise(p.kind)) return;
    const double loud = p.noise / 100. * k;
    for (int i = 0; i < n; ++i) {
        const std::int64_t t = begin + i;
        const auto u = std::uint64_t(t);
        double x = 0;
        if (loud > 0 && t >= 0 && t < length) {
            x = noise(u) * .055;                               // шипение
            if (t % 960 == 0 && chance(u ^ 0x77) < .16) { click = .1 + .5 * chance(u ^ 0x99); clickAt = 0; clickHz = 900 + 1800 * chance(u ^ 0xbb); }     // треск
            // Рация: нажали и отпустили кнопку
            const std::int64_t left = length - t;
            if (p.kind == Place::Walkie && (t < 2880 || left < 6720)) x += noise(u ^ 0x1234) * (t < 2880 ? .35 : .5) * std::min(1., double(std::min(t, left)) / 96);
            if (p.kind == Place::Walkie && (t == 0 || left == 6720)) { click = 1.1; clickAt = 0; clickHz = 1300; }
        }
        if (click > 1e-3) { x += click * std::sin(2 * kHalfTurn * clickHz * clickAt / kSounds); click *= .985; ++clickAt; }
        x *= loud;
        for (int c = 0; c < 2; ++c) {
            double y = s[i * 2 + c] + x;
            if (r.low) y = lowEnd.step(c, y);
            if (r.high) y = highEnd.step(c, y);
            s[i * 2 + c] = float(y);
        }
    }
}

// Срезанный голос тише: возмещение меряется один раз на звуке с частотами речи
double placeGain(const core::PlaceUse &p) {
    const Recipe &r = recipeOf(p);
    if (!toned(p)) return 1;
    static std::mutex lock;
    static std::map<std::string, double> all;
    std::lock_guard g(lock);
    double &v = all[keyOf(p) + " / " + std::to_string(p.strength)];
    if (v > 0) return v;
    PlaceSound::Tone tone;
    Loudness before, after;
    Band low, slope;
    low.pass(120, true);
    slope.pass(600, false, .5);
    std::vector<float> s(kPart * 2);
    core::PlaceUse quiet = p;
    quiet.noise = 0;
    for (std::int64_t t = 0; t < 72000; t += kPart) {
        for (int i = 0; i < kPart; ++i) {
            const double syllable = .55 + .45 * std::sin(2 * kHalfTurn * 4 * double(t + i) / kSounds), n = noise(std::uint64_t(t + i) + 999);
            s[std::size_t(i) * 2] = s[std::size_t(i) * 2 + 1] = float((slope.step(0, low.step(0, n)) + .06 * n) * syllable * .5);
        }
        if (t >= 24000) before.add(s.data(), kPart);
        tone.step(quiet, t, 1 << 30, s.data(), kPart);
        if (t >= 24000) after.add(s.data(), kPart);
    }
    const double db = before.whole().value_or(0) - after.whole().value_or(0);
    return v = std::pow(10., (std::clamp(db, -12., 12.) + r.farther * p.strength / 100.) / 20);
}

void PlaceSound::colour(const Stay &s, const Read &read, std::int64_t upto) {
    const Recipe &r = recipeOf(s.place);
    const float all = float(placeGain(s.place));
    VoiceLook look;
    look.tune = r.voice;
    look.tune.pitch *= s.place.strength / 100.;
    look.tune.sway = int(std::lround(look.tune.sway * s.place.strength / 100.));
    look.tune.with = r.voice.pitch != 0 ? r.voice.with : 0;
    const bool other = !(look.tune == core::VoiceTune());
    std::vector<float> gain(kPart), spare(kPart);
    for (std::int64_t at = m_doneAt + std::int64_t(m_done.size() / 2); at < upto; at += kPart) {
        const std::size_t was = m_done.size();
        m_done.resize(was + kPart * 2);
        float *o = m_done.data() + was;
        if (at + kPart <= s.from() || at >= s.to()) continue;          // тишина
        m_shots.push_back({at, m_tone});
        if (m_shots.size() > std::size_t(kKept / kPart) + 40) m_shots.pop_front();
        if (other) {
            m_voicer.play([&](std::int64_t t, float *to, int n) {
                spare.resize(std::max(spare.size(), std::size_t(n)));
                read(t, to, spare.data(), n);
            }, look, at, o, kPart);
            std::vector<float> skip(kPart * 2);
            read(at, skip.data(), gain.data(), kPart);
        } else read(at, o, gain.data(), kPart);
        m_tone.step(s.place, at - s.start, s.end - s.start, o, kPart);
        for (int i = 0; i < kPart; ++i) {
            const float g = gain[std::size_t(i)] * all * float(s.share(at + i));
            o[i * 2] *= g;
            o[i * 2 + 1] *= g;
        }
    }
}

const std::vector<float> &PlaceSound::wet(const Stay &s, const Read &read, std::int64_t block) {
    for (const Wet &w : m_wet) if (w.block == block) return w.s;
    const Space &h = space(s.place);
    colour(s, read, (block + 1) * kBlockSize);
    if (m_blocks.empty()) m_first = block - std::int64_t(h.parts.size());
    while (m_first + std::int64_t(m_blocks.size()) <= block) {
        const std::int64_t from = (m_first + std::int64_t(m_blocks.size()) - 1) * kBlockSize;      // прежняя половина и новая
        std::vector<Complex> x(kFrame);
        bool any = false;
        for (std::int64_t i = std::max<std::int64_t>(0, m_doneAt - from); i < kFrame; ++i) {
            const auto j = std::size_t(from + i - m_doneAt) * 2;
            if (j + 1 >= m_done.size()) break;
            x[std::size_t(i)].re = (m_done[j] + m_done[j + 1]) / 2;
            any = any || x[std::size_t(i)].re != 0;
        }
        if (any) { fourier(x.data(), false); m_blocks.push_back(std::make_shared<const std::vector<Complex>>(std::move(x))); }
        else m_blocks.push_back(nullptr);
    }
    std::vector<Complex> y(kFrame);
    bool any = false;
    for (std::size_t i = 0; i < h.parts.size(); ++i) {
        const std::int64_t k = block - std::int64_t(i) - m_first;
        if (k < 0) break;
        const Spectrum &x = m_blocks[std::size_t(k)];
        if (!x) continue;
        any = true;
        const Complex *a = x->data(), *b = h.parts[i].data();
        for (std::size_t j = 0; j < kFrame; ++j) { y[j].re += a[j].re * b[j].re - a[j].im * b[j].im; y[j].im += a[j].re * b[j].im + a[j].im * b[j].re; }
    }
    Wet w{block, std::vector<float>(kBlockSize * 2)};
    if (any) {
        fourier(y.data(), true);
        for (std::size_t i = 0; i < kBlockSize; ++i) { w.s[i * 2] = y[i + kBlockSize].re; w.s[i * 2 + 1] = y[i + kBlockSize].im; }
    }
    m_wet.push_back(std::move(w));
    if (m_wet.size() > std::size_t(kKept / kBlockSize) + 4) m_wet.pop_front();
    while (m_blocks.size() > h.parts.size() + std::size_t(kKept / kBlockSize) + 4) { m_blocks.pop_front(); ++m_first; }
    return m_wet.back().s;
}

void PlaceSound::plain(const Stay &s, const Read &read, std::int64_t at, float *out, int n) {
    const Shares k = shares(s.place);
    colour(s, read, at + n);
    for (int i = 0; i < n * 2; ++i) out[i] = m_done[std::size_t((at - m_doneAt) * 2 + i)] * k.dry;
    if (k.wet <= 0) return;
    for (std::int64_t t = at; t < at + n;) {
        const std::int64_t block = down(t, kBlockSize), to = std::min(at + n, (block + 1) * kBlockSize);
        const std::vector<float> &w = wet(s, read, block);
        for (; t < to; ++t) for (int c = 0; c < 2; ++c) out[(t - at) * 2 + c] += k.wet * w[std::size_t(t - block * kBlockSize) * 2 + std::size_t(c)];
    }
}

void PlaceSound::add(const Stay &s, const Read &read, std::int64_t at, float *out, int count) {
    const std::int64_t end = m_doneAt + std::int64_t(m_done.size() / 2);
    if (m_ready && (s.place.kind != m_stay.place.kind || (s.place.scene && !(*s.place.scene == *m_stay.place.scene)))) m_ready = false;
    if (m_ready && (at < m_next ? at - kLimitRunUp < m_doneAt || m_limits.empty() || at < m_limits.front().first : at > m_next + kSounds)) m_ready = false;
    if (m_ready && (m_changed || !(s == m_stay)) && at < end) {
        // Правка на ходу: сыгранное остаётся, дальше считается заново
        const std::int64_t from = at - (at - m_doneAt) % kPart;
        while (!m_shots.empty() && m_shots.back().at > from) m_shots.pop_back();
        if (!m_shots.empty() && m_shots.back().at == from) { m_tone = m_shots.back().tone; m_shots.pop_back(); }
        m_done.resize(std::size_t(from - m_doneAt) * 2);
        const std::int64_t block = down(from, kBlockSize);
        while (!m_blocks.empty() && m_first + std::int64_t(m_blocks.size()) > block) m_blocks.pop_back();
        std::erase_if(m_wet, [&](const Wet &w) { return w.block >= block; });
    }
    m_changed = false;
    m_stay = s;
    if (!m_ready) {
        const std::int64_t need = kLimitRunUp + kBlockSize * 2 + space(s.place).length;
        // Хвосту нужно всё, что его создало; плотности и хрипу — разгон
        const std::int64_t from = std::max(at - need - (toned(s.place) ? kSettle : 0), s.from() - kPart);
        m_doneAt = down(from, kPart) * kPart;
        m_done.clear();
        m_shots.clear();
        m_blocks.clear();
        m_wet.clear();
        m_limits.clear();
        m_tone = {};
        m_voicer.forget();
        m_limit = makeUnit(core::SoundFx::Limiter);
        m_next = at - kLimitRunUp;
        m_ready = true;
    } else if (at < m_next) {
        while (m_limits.back().first > at) m_limits.pop_back();
        m_next = m_limits.back().first;
        m_limit = m_limits.back().second->clone();
    }
    core::SoundEffect roof = core::usualSound(core::SoundFx::Limiter);     // −1 дБ
    m_limit->set(roof);
    float part[kPart * 2];
    while (m_next < at + count) {
        const int n = int(std::min<std::int64_t>(kPart, m_next < at ? at - m_next : at + count - m_next));
        m_limits.emplace_back(m_next, m_limit->clone());
        while (m_limits.front().first < m_next - kSounds) m_limits.pop_front();
        // Ограничитель смотрит вперёд: на вход — то, что будет чуть позже
        std::fill_n(part, n * 2, 0.f);
        const std::int64_t t = m_next + kLook, skip = std::clamp<std::int64_t>(m_doneAt - t, 0, n);
        if (skip < n) plain(s, read, t + skip, part + skip * 2, int(n - skip));
        m_limit->process(part, n);
        if (m_next >= at) for (int i = 0; i < n * 2; ++i) out[(m_next - at) * 2 + i] += part[i];
        m_next += n;
    }
    // Старое: хвосту оно уже отдано
    if (const std::int64_t old = down(m_next - kKept - m_doneAt, kPart) * kPart; old > kSounds) {
        m_done.erase(m_done.begin(), m_done.begin() + std::ptrdiff_t(old) * 2);
        m_doneAt += old;
    }
}

}  // namespace sound
