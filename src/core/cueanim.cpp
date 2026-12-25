#include "cueanim.h"
#include <algorithm>
#include <cmath>

namespace core {
namespace {
constexpr double kPi = 3.14159265358979323846;
double noise(double n) { const double x = std::sin(n * 12.9898) * 43758.5453; return x - std::floor(x) - .5; }     // −0,5…0,5, одно и то же для n
double bounce(double t) {                          // падение с двумя отскоками
    if (t < 1 / 2.75) return 7.5625 * t * t;
    if (t < 2 / 2.75) { t -= 1.5 / 2.75; return 7.5625 * t * t + .75; }
    if (t < 2.5 / 2.75) { t -= 2.25 / 2.75; return 7.5625 * t * t + .9375; }
    t -= 2.625 / 2.75;
    return 7.5625 * t * t + .984375;
}
double cube(double x) { return x * x * x; }
// Вспышки при включении: короткие, с провалами, потом горит ровно
constexpr double kNeon[] = {0, 0, 1, .1, .1, 1, 1, .25, 1, 1, .55, 1, 1, 1, 1, 1};

void enter(Motion &m, Enter kind, double k) {       // k: 0 — ещё не видно, 1 — на месте
    const double rest = cube(1 - k), ease = 1 - rest, soon = std::min(k * 1.5, 1.);
    const auto spell = [&](Spell s) { m.spell = s; m.value = k; };
    switch (kind) {
    case Enter::Fade: m.alpha *= k; break;
    case Enter::ZoomIn: m.scale *= .6 + .4 * (1 + 2.2 * cube(k - 1) + 1.2 * (k - 1) * (k - 1)); m.alpha *= soon; break;
    case Enter::ZoomOut: m.scale *= 1 + .6 * rest; m.alpha *= soon; break;
    case Enter::Spring: m.scale *= std::max(.05, 1 - std::exp(-5 * k) * std::cos(k * kPi * 3.5)); m.alpha *= std::min(k * 4, 1.); break;
    case Enter::Up: m.dy += rest * 90; m.alpha *= soon; break;
    case Enter::Down: m.dy -= rest * 90; m.alpha *= soon; break;
    case Enter::Left: m.dx -= rest * 160; m.alpha *= soon; break;
    case Enter::Right: m.dx += rest * 160; m.alpha *= soon; break;
    case Enter::Spin: m.turn -= rest * 120; m.scale *= .5 + .5 * ease; m.alpha *= soon; break;
    case Enter::Blur: m.blur = std::max(m.blur, (1 - k) * 14); m.alpha *= std::min(k * 1.3, 1.); break;
    case Enter::Neon: m.alpha *= kNeon[std::min(15, int(k * 16))]; break;
    case Enter::Punch: m.scale *= 1 + .8 * std::pow(1 - k, 4); m.alpha *= std::min(k * 5, 1.); break;
    case Enter::Wipe: case Enter::WipeLeft: case Enter::WipeUp: case Enter::WipeDown: case Enter::WipeMiddle: m.open = std::min(m.open, k * k * (3 - 2 * k)); m.from = kind; break;
    case Enter::Scatter: spell(Spell::Scatter); m.alpha *= std::min(k * 2.5, 1.); break;
    case Enter::Type: spell(Spell::Type); break;
    case Enter::Letters: spell(Spell::Rise); break;
    case Enter::Words: spell(Spell::Words); break;
    case Enter::Cursor: spell(Spell::Cursor); break;
    case Enter::Drop: spell(Spell::Drop); break;
    case Enter::Fall: spell(Spell::Fall); break;
    case Enter::Lift: spell(Spell::Lift); break;
    case Enter::Shuffle: spell(Spell::Shuffle); break;
    default: break;
    }
}

void around(Motion &m, const CueStyle &s, double phase) {      // phase — сколько кругов прошло
    const double wave = std::sin(2 * kPi * phase);
    const auto spell = [&](Spell x, double v) { if (m.spell == Spell::None) { m.spell = x; m.value = v; } };      // появление и исчезание букв важнее
    switch (Around(s.loop)) {
    case Around::Pulse: m.scale *= 1 + .07 * wave; break;
    case Around::Shake: { const double step = std::floor(phase * 14); m.dx += noise(step) * 10; m.dy += noise(step + .5) * 10; break; }
    case Around::Swing: m.turn += 5 * wave; break;
    case Around::Bounce: m.dy -= std::abs(std::sin(kPi * phase)) * 22; break;
    case Around::Spin: m.turn += 360 * std::fmod(phase * .5, 1); break;
    case Around::Float: m.dy += 9 * std::sin(kPi * phase); break;
    case Around::Blink: m.alpha *= .3 + .7 * (.5 + .5 * std::cos(2 * kPi * phase)); break;
    case Around::Glow: m.glow = (s.glow ? s.glowPower : 80) * (.35 + .65 * (.5 + .5 * wave)); break;
    case Around::Neon: {                           // барахлящая вывеска: изредка коротко подмигивает
        const double slot = std::floor(phase * 6), inside = phase * 6 - slot;
        constexpr double flash[] = {.15, 1, .35, 1};
        if (noise(slot * 1.7) > .15 && inside < .44) m.alpha *= flash[std::min(3, int(inside / .11))];
        break;
    }
    case Around::Wave: spell(Spell::Wave, std::fmod(phase, 1)); break;
    case Around::Jitter: spell(Spell::Jitter, std::floor(phase * 12)); break;
    case Around::Rainbow: spell(Spell::Rainbow, std::fmod(phase * .5, 1)); break;
    case Around::Colors: spell(Spell::Colors, std::floor(phase * 4)); break;
    default: break;
    }
}
bool known(int kind, AnimPart part) { const auto &all = animKinds(part); return kind && std::find(all.begin(), all.end(), kind) != all.end(); }

std::string bright(double hue, double pale) {      // яркий цвет с этим тоном 0…1
    std::string r = "#";
    for (const double by : {5., 3., 1.}) {
        const double k = std::fmod(by + hue * 6, 6), v = 1 - pale * std::max(0., std::min({k, 4 - k, 1.}));
        const int n = int(std::lround(v * 255));
        for (const int d : {n / 16, n % 16}) r += "0123456789abcdef"[d];
    }
    return r;
}
}  // namespace

const std::vector<int> &animKinds(AnimPart part) {
    using M = Enter;
    using A = Around;
    static const auto of = [](auto... x) { return std::vector<int>{int(x)...}; };
    static const std::vector<int> in = of(M::None, M::Fade, M::Up, M::Down, M::Left, M::Right, M::ZoomIn, M::ZoomOut, M::Spring, M::Spin, M::Blur, M::Type, M::Letters, M::Words, M::Cursor, M::Drop, M::Scatter,
                                          M::Neon, M::Punch, M::Wipe, M::Shuffle, M::WipeLeft, M::WipeUp, M::WipeDown, M::WipeMiddle);
    static const std::vector<int> out = of(M::None, M::Fade, M::Up, M::Down, M::Left, M::Right, M::ZoomIn, M::ZoomOut, M::Spring, M::Spin, M::Blur, M::Type, M::Letters, M::Words, M::Cursor, M::Fall, M::Lift, M::Scatter,
                                           M::Neon, M::Punch, M::Wipe, M::Shuffle, M::WipeLeft, M::WipeUp, M::WipeDown, M::WipeMiddle);
    static const std::vector<int> loop = of(A::None, A::Pulse, A::Shake, A::Swing, A::Bounce, A::Spin, A::Float, A::Wave, A::Jitter, A::Blink, A::Glow, A::Rainbow, A::Neon, A::Colors);
    return part == AnimPart::In ? in : part == AnimPart::Out ? out : loop;
}
int &animOf(CueStyle &s, AnimPart part) { return part == AnimPart::In ? s.in : part == AnimPart::Out ? s.out : s.loop; }
bool animated(const CueStyle &s) { return known(s.in, AnimPart::In) || known(s.out, AnimPart::Out) || known(s.loop, AnimPart::Loop); }

Timing timingOf(const CueStyle &s, double length) {
    const double most = std::max(40., length / 2);
    return {std::clamp(s.inMs, 40., most), std::clamp(s.outMs, 40., most), length};
}

Motion motionAt(const CueStyle &s, const Timing &t, double at, int parts) {
    Motion m;
    if (parts & kIn && known(s.in, AnimPart::In)) if (const double k = std::clamp((at + 20) / t.in, 0., 1.); k < 1) enter(m, Enter(s.in), k);      // на 20 мс раньше: первый кадр не пустой
    if (parts & kOut && known(s.out, AnimPart::Out)) if (const double k = std::clamp((t.length - at) / t.out, 0., 1.); k < 1) enter(m, Enter(s.out), k);
    if (parts & kLoop && known(s.loop, AnimPart::Loop)) around(m, s, std::max(0., at) * std::max(10., s.loopSpeed) / 100 / 1000);
    return m;
}

// ---------------------------------------------------------------- буквы

LetterMoves::LetterMoves(Spell spell, double value, int letters, int words) : m_spell(spell), m_value(value), m_letters(letters), m_words(words) {
    if (spell != Spell::Shuffle) return;
    std::vector<int> ranked(std::size_t(std::max(0, letters)));
    for (int i = 0; i < letters; ++i) ranked[std::size_t(i)] = i;
    std::stable_sort(ranked.begin(), ranked.end(), [](int a, int b) { return noise(a * 6.13 + .7) < noise(b * 6.13 + .7); });
    m_order.resize(ranked.size());
    for (int i = 0; i < letters; ++i) m_order[std::size_t(ranked[std::size_t(i)])] = i;
}

LetterMove LetterMoves::at(int i, int word) const {
    LetterMove r;
    const double v = m_value;
    const auto hide = [&] { r = {}; r.seen = false; return r; };
    const int shown = int(std::ceil(v * m_letters - 1e-6));
    const auto turn = [&](double all, double by, double j) { return std::clamp((v * (all + by) - j) / by, 0., 1.); };         // буквы по очереди, внахлёст
    switch (m_spell) {
    case Spell::Type: case Spell::Cursor:
        if (i >= shown) return hide();
        r.cursor = m_spell == Spell::Cursor && i == shown - 1;
        break;
    case Spell::Shuffle:
        if (i >= 0 && i < m_letters && m_order[std::size_t(i)] >= shown) return hide();
        break;
    case Spell::Rise: case Spell::Words: {
        const double k = m_spell == Spell::Rise ? turn(m_letters, 3, i) : std::clamp(v * (m_words + .5) - word, 0., 1.), rest = cube(1 - k);
        if (k <= 0) return hide();
        r.dy = rest * .5;
        r.size = 1 - .6 * rest;
        break;
    }
    case Spell::Drop: {
        const double k = turn(m_letters, 4, i);
        if (k <= 0) return hide();
        r.dy = -(1 - bounce(k)) * 1.2;
        break;
    }
    case Spell::Fall: case Spell::Lift: {          // уходят, начиная с первой
        const double k = turn(m_letters, 4, m_letters - 1 - i), by = (1 - k) * (1 - k) * 2.2;
        if (k <= 0) return hide();
        if (m_spell == Spell::Fall) { r.dy = by; r.turn = noise(i * 4.3) * 40 * (1 - k); }
        else { r.dy = -by; r.size = .5 + .5 * k; }
        break;
    }
    case Spell::Scatter: {
        const double rest = cube(1 - std::clamp((v - .3 * (noise(i * 9.7) + .5)) / .7, 0., 1.));
        r.dx = rest * noise(i * 3.1) * 4.4;
        r.dy = rest * noise(i * 7.7) * 2.8;
        r.turn = rest * noise(i * 2.3) * 220;
        r.size = 1 - .4 * rest;
        break;
    }
    case Spell::Wave: r.dy = -.16 * std::sin(2 * kPi * (v - i * .09)); break;
    case Spell::Jitter: r.dx = noise(i * 7.1 + v) * .09; r.dy = noise(i * 3.7 + v + .3) * .09; r.turn = noise(i * 5.3 + v + .6) * 9; break;
    case Spell::Rainbow: r.tint = bright(std::fmod(v + i * .07, 1), .85); break;
    case Spell::Colors: r.tint = bright(std::fmod(noise(i * 2.9 + v * 7.3) + .5, 1), .8); break;
    default: break;
    }
    return r;
}

}  // namespace core
