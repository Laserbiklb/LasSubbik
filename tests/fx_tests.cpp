// Эффекты звука: каждый сверяется с формулами плана, цепочки — место звука, возврат назад, правка на ходу; «Громкость −14».
#include "fit.h"
#include "files.h"
#include "meter.h"
#include "transport.h"
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
namespace fs = std::filesystem;
using namespace sound;
using core::kFlicks, core::SoundFx;
using Wave = std::vector<float>;
static constexpr double kPi = 3.14159265358979323846;
static fs::path dir;

static bool close(double a, double b, double e = 1e-5) { return std::abs(a - b) <= e; }
static double db(double v) { return 20 * std::log10(v); }
static double differ(const Wave &a, const Wave &b, std::size_t from = 0) { double r = a.size() == b.size() ? 0 : 1e9; for (std::size_t i = from; i < std::min(a.size(), b.size()); ++i) r = std::max(r, double(std::abs(a[i] - b[i]))); return r; }
static Wave tone(double seconds, double hz, double left, double right) {
    Wave s;
    for (int i = 0; i < int(seconds * kRate); ++i) { const double v = std::sin(2 * kPi * hz * i / kRate); s.push_back(float(v * left)); s.push_back(float(v * right)); }
    return s;
}
static Wave noise(double seconds, double power, unsigned seed = 1) {
    std::mt19937 g(seed);
    std::normal_distribution<float> d(0, float(power));
    Wave s(std::size_t(seconds * kRate) * 2);
    for (float &x : s) x = d(g);
    return s;
}
static Wave live(double seconds) {                             // громкие и тихие места, низ и верх
    Wave s = noise(seconds, .05, 3);
    for (std::size_t i = 0; i < s.size(); ++i) { const double t = double(i / 2) / kRate; s[i] += float((.05 + .6 * std::pow(std::sin(t * 2.3), 4)) * std::sin(t * (i & 1 ? 1300 : 900) + 3 * std::sin(t * 5))); }
    return s;
}
static core::SoundEffect fx(SoundFx t, std::initializer_list<std::pair<int, double>> v = {}) { core::SoundEffect e = core::usualSound(t); e.id = 1; for (const auto &[i, x] : v) core::setSound(e, i, x); return e; }
static Wave through(const core::SoundEffect &e, Wave s, int block = 480) {
    const auto u = makeUnit(e.type);
    u->set(e);
    for (std::size_t i = 0; i < s.size(); i += std::size_t(block) * 2) u->process(s.data() + i, int(std::min<std::size_t>(std::size_t(block), (s.size() - i) / 2)));
    return s;
}
static double power(const Wave &s, double from, double to, int c = 0) { double r = 0; int n = 0; for (int i = int(from * kRate); i < int(to * kRate); ++i, ++n) r += double(s[std::size_t(i) * 2 + c]) * s[std::size_t(i) * 2 + c]; return std::sqrt(r / n); }
static double response(const core::SoundEffect &e, double hz) { return db(power(through(e, tone(1.5, hz, .1, .1)), .5, 1.5) / (.1 / std::sqrt(2.))); }

static void equalizer() {
    using namespace core::fx;
    const Wave s = live(1);
    CHECK(differ(through(fx(SoundFx::Equalizer), s), s) == 0);                     // новый ничего не меняет
    auto e = fx(SoundFx::Equalizer, {{CutOn, 1}});
    CHECK(close(response(e, 80), -3.01, .03) && close(response(e, 40), -12.3, .1) && close(response(e, 1000), 0, .01));
    CHECK(close(response(e, 20) - response(e, 40), -11.8, .3));                    // 12 дБ на октаву
    e = fx(SoundFx::Equalizer, {{LowDb, 9}});
    CHECK(close(response(e, 120), 4.5, .03) && close(response(e, 20), 9, .1) && close(response(e, 3000), 0, .03));
    e = fx(SoundFx::Equalizer, {{HighDb, -8}});
    CHECK(close(response(e, 8000), -4, .03) && close(response(e, 22000), -8, .1) && close(response(e, 200), 0, .03));
    e = fx(SoundFx::Equalizer, {{Mid1Db, 6}, {Mid1Wide, 2}});
    CHECK(close(response(e, 500), 6, .02) && close(response(e, 250), 3, .05) && close(response(e, 1000), 3, .05));    // ширина — между точками половины подъёма
    e = fx(SoundFx::Equalizer, {{Mid2Db, -24}, {Mid2Hz, 16000}, {Mid2Wide, .1}});
    std::printf("  узкая полоса 16 кГц: %.2f дБ, рядом %.2f дБ\n", response(e, 16000), response(e, 8000));
    CHECK(close(response(e, 16000), -24, .1) && close(response(e, 8000), 0, .4));      // у глубокой полосы пологие края
    // График в окне — то же, что слышно
    e = fx(SoundFx::Equalizer, {{CutOn, 1}, {LowDb, 5}, {Mid1Db, -7}, {Mid2Db, 9}, {HighDb, 4}});
    for (const double hz : {30., 80., 200., 500., 1500., 3000., 9000., 15000.}) CHECK(close(equalizerDb(e, hz), response(e, hz), .05));
    CHECK(equalizerDb(fx(SoundFx::Equalizer), 1000) == 0);
    { auto c = fx(SoundFx::Compressor, {{Threshold, -20}, {Ratio, 4}, {Knee, 6}}); CHECK(close(compressedDb(c, -40), -40, 1e-9) && close(compressedDb(c, 0), -15, 1e-9) && close(compressedDb(c, -20), -20 - .75 * 9 / 12, 1e-9) && close(compressedDb(c, -17), -19.25, 1e-9)); }
    // Все крайние значения — звук не разваливается
    for (const double edge : {0., 1.}) {
        e = fx(SoundFx::Equalizer);
        const auto &r = core::soundFxKind(SoundFx::Equalizer).settings;
        for (int i = 0; i < 12; ++i) core::setSound(e, i, edge > 0 ? r[std::size_t(i)].max : r[std::size_t(i)].min);
        double most = 0;
        for (const float x : through(e, s)) most = std::isfinite(x) ? std::max(most, double(std::abs(x))) : 1e9;
        CHECK(most < 1e5);
    }
}

static void compressor() {
    using namespace core::fx;
    // Ровный звук: уровень по кривой. 1 на 24 кГц через отсчёт — постоянная сила
    const auto flat = [](double level, double seconds) { Wave s; for (int i = 0; i < int(seconds * kRate); ++i) { const float v = float((i & 1 ? -1 : 1) * std::pow(10, level / 20)); s.push_back(v); s.push_back(v / 2); } return s; };
    const auto out = [&](const core::SoundEffect &e, double level) { const Wave s = through(e, flat(level, 2)); return db(std::abs(s[s.size() - 2])); };
    auto e = fx(SoundFx::Compressor);                          // −18, 3, колено 3
    CHECK(close(out(e, -30), -30, .01) && close(out(e, -6), -18 + 12 / 3., .01) && close(out(e, -18), -18 - (2 / 3.) * 1.5 * 1.5 / 6, .01) && close(out(e, 0), -12, .01));
    e = fx(SoundFx::Compressor, {{Knee, 0}, {Ratio, 20}, {Lift, 5}});
    CHECK(close(out(e, -18), -13, .01) && close(out(e, 0), -18 + 18 / 20. + 5, .01) && close(out(e, -40), -35, .01));
    // Атака и восстановление: за постоянную времени — 63 % пути
    e = fx(SoundFx::Compressor, {{Knee, 0}, {Attack, 100}, {Release, 500}});
    Wave s = flat(0, 2);
    const Wave quiet = flat(-40, 2);
    s.insert(s.end(), quiet.begin(), quiet.end());
    const Wave r = through(e, s);
    const auto squeezed = [&](double t) { const std::size_t i = std::size_t(t * kRate) * 2; return db(std::abs(s[i])) - db(std::abs(r[i])); };
    CHECK(close(squeezed(.1), 12 * (1 - std::exp(-1.)), .02) && close(squeezed(1.99), 12, .01) && close(squeezed(2.5), 12 * std::exp(-1.), .02));
    CHECK(close(r[1], r[0] / 2, 1e-6));                        // усиление общее на оба канала
    // Полная тишина не ломает расчёт
    Wave zero(96000);
    zero.insert(zero.end(), s.begin(), s.end());
    const Wave z = through(e, zero);
    CHECK(std::all_of(z.begin(), z.end(), [](float x) { return std::isfinite(x); }) && differ(Wave(z.begin() + 96000, z.end()), r) < 1e-6);
    const auto u = makeUnit(SoundFx::Compressor);
    u->set(e);
    u->process(s.data(), 48000);
    CHECK(close(u->squeeze(), 12, .05) && u->squeeze() == 0);
}

static void deess() {
    const Wave s = live(1);
    // Порог 0: ничего не ослабляется, сила на всех частотах прежняя
    auto e = fx(SoundFx::Deess, {{core::fx::EssThreshold, 0}});
    for (const double hz : {200., 3000., 6500., 9000., 15000.}) CHECK(close(response(e, hz), 0, .02));
    e = fx(SoundFx::Deess);
    CHECK(close(response(e, 200), 0, .02));                    // −20 дБ тона — но не в верхней полосе
    const Wave loud = through(e, tone(1, 13000, .5, .5));
    CHECK(close(db(power(loud, .5, 1) / power(tone(1, 13000, .5, .5), .5, 1)), -8, .4));                       // глубже 8 не идёт
    const auto soft = fx(SoundFx::Deess, {{core::fx::EssThreshold, -12}, {core::fx::EssDepth, 24}});
    const double got = db(power(through(soft, tone(1, 13000, .5, .5)), .5, 1) / power(tone(1, 13000, .5, .5), .5, 1));
    CHECK(got < -2.5 && got > -4.6);                           // пик −6: 0,75 × 6 = 4,5, сглаживание чуть меньше
    CHECK(through(e, s).size() == s.size());
}

static void limiter() {
    // Сверка с формулой в лоб
    Wave s = live(.6);
    for (std::size_t i = 9000; i < 9100; ++i) s[i] *= 6;
    for (std::size_t i = 30000; i < 34000; ++i) s[i] *= 3;
    const auto e = fx(SoundFx::Limiter, {{core::fx::Ceiling, -3}, {core::fx::LimitRelease, 20}});
    const Wave r = through(e, s, 333);
    const int n = int(s.size() / 2), look = 240;
    const double top = std::pow(10, -3 / 20.), a = std::exp(-1 / (.02 * 48000));
    std::vector<double> held;                                  // e[−240…]
    double last = 1, worst = 0, most = 0;
    for (int i = -look; i < n - look; ++i) {
        double peak = 0;
        for (int k = std::max(0, i); k <= i + look; ++k) peak = std::max({peak, double(std::abs(s[std::size_t(k) * 2])), double(std::abs(s[std::size_t(k) * 2 + 1]))});
        last = std::min(peak > top ? top / peak : 1., 1 - (1 - last) * a);
        held.push_back(last);
        if (i < 0) continue;
        double sum = 0;
        for (int k = i; k <= i + look; ++k) sum += held[std::size_t(k)];           // held[k] — это e[k − 240]
        for (int c = 0; c < 2; ++c) {
            worst = std::max(worst, std::abs(s[std::size_t(i) * 2 + c] * sum / 241 - r[std::size_t(i + look) * 2 + c]));
            most = std::max(most, double(std::abs(r[std::size_t(i + look) * 2 + c])));
        }
    }
    CHECK(worst < 1e-5 && most <= top + 1e-6 && most > top * .95);
    const Wave quiet = tone(.5, 300, .3, .3), q = through(fx(SoundFx::Limiter), quiet);
    CHECK(differ(Wave(quiet.begin(), quiet.end() - look * 2), Wave(q.begin() + look * 2, q.end())) < 1e-7);    // тише потолка — только задержка
    // Долгий громкий шум: ни один отсчёт не выше
    double over = 0;
    for (const float x : through(fx(SoundFx::Limiter, {{0, 0}, {1, 1}}), noise(10, 2))) over = std::max(over, double(std::abs(x)));
    CHECK(over <= 1 && over > .99);
}

static void denoise() {
    // Преобразование Фурье — против счёта в лоб
    std::vector<Complex> x(kFrame), was;
    std::mt19937 g(2);
    for (auto &c : x) c = {float(int(g() % 2000) - 1000) / 1000, float(int(g() % 2000) - 1000) / 1000};
    was = x;
    fourier(x.data(), false);
    double worst = 0;
    for (const int k : {0, 1, 77, 1024, 2047}) {
        double re = 0, im = 0;
        for (int i = 0; i < kFrame; ++i) { const double w = -2 * kPi * double(std::int64_t(i) * k % kFrame) / kFrame; re += was[std::size_t(i)].re * std::cos(w) - was[std::size_t(i)].im * std::sin(w); im += was[std::size_t(i)].re * std::sin(w) + was[std::size_t(i)].im * std::cos(w); }
        worst = std::max({worst, std::abs(re - x[std::size_t(k)].re), std::abs(im - x[std::size_t(k)].im)});
    }
    fourier(x.data(), true);
    for (std::size_t i = 0; i < kFrame; ++i) worst = std::max(worst, std::abs(double(x[i].re) / kFrame - was[i].re));
    CHECK(worst < 1e-2);

    const Wave hiss = noise(4, .02, 9);
    NoiseEar ear;
    for (std::size_t i = 0; i < 2 * kRate * 2; i += 2 * 700) ear.add(hiss.data() + i, int(std::min<std::size_t>(700, (2 * kRate * 2 - i) / 2)));
    CHECK(ear.frames() == (2 * kRate - kFrame) / kHop + 1);
    auto e = fx(SoundFx::Denoise);
    e.noise = ear.profile();
    CHECK(e.noise && (*e.noise)[0].size() == core::kNoiseBands);
    CHECK(!NoiseEar().profile());
    // Сила 0 — звук прежний, позже на 2048
    const Wave s = live(2);
    const auto late = [](const Wave &a, const Wave &b, int by) { return differ(Wave(a.begin(), a.end() - by * 2), Wave(b.begin() + by * 2, b.end())); };
    auto none = e;
    none.v[0] = 0;
    CHECK(late(s, through(none, s), kFrame) < 1e-5);
    // Чистый шум стихает, тон посреди шума остаётся
    Wave mix = noise(4, .02, 11);
    const double before = power(mix, 1, 3);
    const Wave clean = through(e, mix);
    const Wave t = tone(4, 1000, .3, .15);
    for (std::size_t i = 0; i < mix.size(); ++i) mix[i] += t[i];
    const Wave kept = through(e, mix);
    std::printf("  шумодав: шум тише на %.1f дБ, тон %.2f дБ и %.2f дБ\n", -db(power(clean, 1, 3) / before), db(power(kept, 1, 3) / power(mix, 1, 3)), db(power(kept, 1, 3, 1) / power(mix, 1, 3, 1)));
    CHECK(db(power(clean, 1, 3) / before) < -9 && close(db(power(kept, 1, 3) / power(t, 1, 3)), 0, .5));
    e.v[0] = 100; e.v[1] = 100;
    CHECK(db(power(through(e, noise(4, .02, 11)), 1, 3) / before) < -12);
    CHECK(differ(through(e, s, 480), through(e, s, 77)) == 0);
}

static void storage() {
    core::SoundChain c;
    const int a = core::addSound(c, SoundFx::Equalizer), b = core::addSound(c, SoundFx::Denoise), d = core::addSound(c, SoundFx::Limiter);
    CHECK(a == 1 && b == 2 && d == 3);
    auto n = std::make_shared<core::NoiseProfile>();
    for (auto &side : *n) for (int i = 0; i < core::kNoiseBands; ++i) side.push_back(float(i) * .37f + float(&side == &(*n)[1]));
    core::soundOf(c, b)->noise = n;
    core::soundOf(c, a)->on = false;
    core::setSound(*core::soundOf(c, a), core::fx::LowDb, 99);
    CHECK(core::soundOf(c, a)->v[core::fx::LowDb] == 24);
    const int copy = core::copySound(c, b);
    CHECK(copy == 4 && c.size() == 4 && c[2].id == 4 && c[2].noise == n);
    CHECK(core::moveSound(c, 4, 0) && c[0].id == 4 && !core::moveSound(c, 4, -3) && core::moveSound(c, 4, 99) && c[3].id == 4 && !core::moveSound(c, 77, 0));
    core::soundOf(c, 3)->fitted = true;
    core::Json j;
    CHECK(core::Json::parse(core::chainJson(c).dump(), j) && core::parseChain(j) == c);
    core::dropSound(c, 4);
    CHECK(c.size() == 3 && !core::soundOf(c, 4));
    CHECK(core::Json::parse(R"([{"id":1,"type":"gain","gain":500},{"id":1,"type":"gain"},{"id":0,"type":"gain"},{"id":5,"type":"нет"},{"id":7,"type":"denoise","noise":"AAAA"},{"id":8,"type":"denoise","noise":"*"},3])", j));
    const auto r = core::parseChain(j);
    CHECK(r.size() == 3 && r[0].v[0] == 24 && !r[1].noise && !r[2].noise);
    // Хранится у клипа, дорожки и выхода
    core::Project p;
    core::Track t; t.id = {1, 1}; p.put(t);
    core::Clip k; k.id = {3, 1}; p.put(k);
    for (const core::Id id : {t.id, k.id, core::ProjectSettings::kId}) {
        p = core::withChain(p, id, c);
        CHECK(core::chainOf(p, id) == c);
        const auto o = p.table(id == t.id ? core::Kind::Track : id == k.id ? core::Kind::Clip : core::Kind::Settings).find(id);
        core::Project q;
        q.putObject(core::readObject(o->kind(), o->json()));
        CHECK(core::chainOf(q, id) == c);
    }
    CHECK(core::chainOf(p, {9, 9}).empty());
    // Наборы
    using core::SoundSet;
    auto e = fx(SoundFx::Compressor);
    CHECK(core::setOf(e) == SoundSet::Usual && core::useSet(e, SoundSet::Voice) && e.v[0] == -20 && e.v[4] == 3 && core::setOf(e) == SoundSet::Voice && !core::useSet(e, SoundSet::Quiet));
    core::setSound(e, 0, -21);
    CHECK(!core::setOf(e));
    e = fx(SoundFx::Gain);
    CHECK(core::useSet(e, SoundSet::Quiet) && e.v[0] == -10 && !core::useSet(e, SoundSet::Voice));
    e = fx(SoundFx::Equalizer);
    CHECK(core::useSet(e, SoundSet::Voice) && e.v[core::fx::CutOn] == 1 && e.v[core::fx::Mid2Db] == 3 && core::useSet(e, SoundSet::Quiet) && e.v[core::fx::CutOn] == 0 && e.v[core::fx::Mid1Hz] == 2000);
}

static core::SoundChain many(std::initializer_list<SoundFx> t) {
    core::SoundChain c;
    for (const SoundFx x : t) {
        const int id = core::addSound(c, x);
        core::SoundEffect &e = *core::soundOf(c, id);
        if (x != SoundFx::Denoise) core::useSet(e, x == SoundFx::Gain ? core::SoundSet::Quiet : core::SoundSet::Voice);
        else { NoiseEar ear; const Wave n = noise(1, .03); ear.add(n.data(), int(n.size() / 2)); e.noise = ear.profile(); }
    }
    return c;
}

static void chains() {
    const Wave s = live(6);
    const int all = int(s.size() / 2);
    const Chain::Read read = [&](std::int64_t at, float *o, int n) { for (int i = 0; i < n; ++i, ++at) for (int c = 0; c < 2; ++c) o[i * 2 + c] = at >= 0 && at < all ? s[std::size_t(at) * 2 + c] : 0; };
    auto fx6 = many({SoundFx::Limiter, SoundFx::Equalizer, SoundFx::Denoise, SoundFx::Compressor, SoundFx::Deess, SoundFx::Gain});
    CHECK(Chain::delay(fx6) == 240 + 2048);
    const auto take = [&](Chain &c, const core::SoundChain &f, std::int64_t at, int n, bool remember = true) { Wave o(std::size_t(n) * 2); c.pull(f, read, at, o.data(), n, 0, remember); return o; };
    // Все выключены — звук прежний до последнего знака и на своём месте
    auto off = fx6;
    for (auto &e : off) e.on = false;
    { Chain c; Wave o; for (int at = 0; at < all; at += 480) { const Wave x = take(c, off, at, 480); o.insert(o.end(), x.begin(), x.end()); } CHECK(differ(o, s) == 0); }
    { Chain c; const Wave x = take(c, off, 100000, 5000); CHECK(differ(x, Wave(s.begin() + 200000, s.begin() + 210000)) == 0); }
    // Подряд, любыми кусками, с возвратами — одно и то же
    Wave whole;
    { Chain c; for (int at = 0; at < all; at += 480) { const Wave x = take(c, fx6, at, 480, false); whole.insert(whole.end(), x.begin(), x.end()); } }
    std::mt19937 g(4);
    {
        Chain c;
        double worst = 0;
        int at = 0, back = 0;
        while (at < all - 2000) {
            const int n = 1 + int(g() % 1500);
            const Wave x = take(c, fx6, at, n);
            for (std::size_t i = 0; i < x.size(); ++i) worst = std::max(worst, double(std::abs(x[i] - whole[std::size_t(at) * 2 + i])));
            at += n;
            if (back < 40 && g() % 4 == 0) { at = std::max(0, at - int(g() % 30000)); ++back; }
        }
        CHECK(worst < 1e-6 && back > 10);
    }
    // С середины: через секунду звучит как в целом ролике
    { Chain c; const int at = 100000; const Wave x = take(c, fx6, at, 100000); const double d = differ(x, Wave(whole.begin() + at * 2, whole.begin() + (at + 100000) * 2), 96000); std::printf("  пуск с середины: через секунду отличие %.5f\n", d); CHECK(d < 1e-3); }
    // Правка настройки: место то же, эффект с отметки прежнего состояния. Перестановка — собирается заново без провала
    {
        Chain c;
        for (int at = 0; at < 96000; at += 480) take(c, off, at, 480);
        auto one = off;
        one[1].on = true;
        CHECK(core::soundFxKind(one[1].type).name == std::string("equalizer"));
        take(c, one, 90000, 480);
        CHECK(differ(take(c, off, 90480, 480), Wave(s.begin() + 180960, s.begin() + 181920)) == 0);
        core::moveSound(off, 1, 5);
        CHECK(differ(take(c, off, 90960, 480), Wave(s.begin() + 181920, s.begin() + 182880)) == 0);
        core::dropSound(off, 3);
        CHECK(differ(take(c, off, 91440, 480), Wave(s.begin() + 182880, s.begin() + 183840)) == 0);
    }
    const auto t = std::chrono::steady_clock::now();
    Chain c;
    for (int at = 0; at < all; at += 480) take(c, fx6, at, 480);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count() / 6;
    std::printf("  шесть эффектов: 1 с звука — %.1f мс\n", ms);
    CHECK(ms < 200);
}

static void wav(const char *name, const Wave &s) {
    const std::uint32_t bytes = std::uint32_t(s.size() * 4);
    std::string o;
    const auto put = [&](auto v) { o.append(reinterpret_cast<const char *>(&v), sizeof v); };
    o += "RIFF"; put(std::uint32_t(36 + bytes)); o += "WAVEfmt ";
    put(std::uint32_t(16)); put(std::uint16_t(3)); put(std::uint16_t(2)); put(std::uint32_t(kRate)); put(std::uint32_t(kRate * 8)); put(std::uint16_t(8)); put(std::uint16_t(32));
    o += "data"; put(bytes);
    o.append(reinterpret_cast<const char *>(s.data()), bytes);
    core::writeFile(dir / name, o);
}
static core::Track track(core::Project &p, int n) { core::Track t; t.id = {1, std::uint64_t(n)}; t.type = 1; t.order = n; p.put(t); return t; }
static core::Clip clip(core::Project &p, int n, const char *file, double start, double length, int on = 0) {
    core::Media m; m.id = {2, std::uint64_t(n)}; m.type = 1; m.path = core::toUtf8(dir / file); p.put(m);
    core::Clip c; c.id = {3, std::uint64_t(n)}; c.track = {1, std::uint64_t(on ? on : n)}; c.media = m.id;
    c.start = std::int64_t(start * kRate) * kSample; c.length = std::int64_t(length * kRate) * kSample;
    p.put(c);
    return c;
}
static Wave mixed(const core::Project &p, double seconds, bool film = false, double from = 0) {
    Mixer m(film);
    m.setProject(p);
    const int n = int(seconds * kRate) / 480 * 480;
    Wave s(std::size_t(n) * 2);
    std::vector<TrackPeak> peaks;
    for (int i = 0; i < n; i += 480) { peaks.clear(); m.mix(std::int64_t(from * kRate) + i, s.data() + i * 2, 480, film ? nullptr : &peaks); }
    return s;
}

static void mixing() {
    const Wave s = live(6);
    wav("live.wav", s);
    wav("tone.wav", tone(6, 700, .5, .5));
    // Задержки выровнены на всех трёх уровнях: выключенные эффекты не сдвигают ни клип, ни дорожку
    core::Project p;
    track(p, 1); track(p, 2);
    clip(p, 1, "live.wav", .5, 5);
    clip(p, 2, "tone.wav", 0, 6);
    const Wave plain = mixed(p, 6);
    auto off = many({SoundFx::Denoise, SoundFx::Limiter, SoundFx::Denoise});
    for (auto &e : off) e.on = false;
    core::Project q = p;
    for (const core::Id id : {core::Id{3, 1}, core::Id{1, 1}, core::ProjectSettings::kId}) {
        q = core::withChain(q, id, off);
        CHECK(differ(mixed(q, 6), plain) < 1e-6 && differ(mixed(q, 6, true), plain) < 1e-6);
        CHECK(differ(mixed(q, 2, false, 2), Wave(plain.begin() + 4 * kRate, plain.begin() + 8 * kRate)) < 1e-6);
    }
    // Просмотр и готовое видео считают одинаково
    const auto fx6 = many({SoundFx::Equalizer, SoundFx::Denoise, SoundFx::Compressor, SoundFx::Limiter});
    q = p;
    for (const core::Id id : {core::Id{3, 1}, core::Id{1, 2}, core::ProjectSettings::kId}) q = core::withChain(q, id, fx6);
    CHECK(differ(mixed(q, 6), mixed(q, 6, true)) < 1e-6);
    // Порядок: эффекты клипа — до громкости, дорожки — до её громкости, выхода — до громкости выхода
    core::SoundChain roof = many({SoundFx::Limiter});
    core::setSound(roof[0], 0, -12);
    for (const int where : {0, 1, 2}) {
        core::Project o;
        core::Track t = track(o, 1);
        core::Clip c = clip(o, 1, "tone.wav", 0, 6);
        core::ProjectSettings z = *o.settings();
        const core::Id owner = where == 0 ? c.id : where == 1 ? t.id : z.id;
        o = core::withChain(o, owner, roof);
        if (where == 0) { c = *o.get<core::Clip>(c.id); c.volume = 2; o.put(c); }
        else if (where == 1) { t = *o.get<core::Track>(t.id); t.volume = 2; o.put(t); }
        else { z = *o.settings(); z.volume = 2; o.put(z); }
        double most = 0;
        for (const float x : mixed(o, 3)) most = std::max(most, double(std::abs(x)));
        CHECK(close(most, 2 * std::pow(10, -12 / 20.), 2e-3));
    }
    // Эффекты клипа обрываются на его конце, дальше тишина
    q = core::withChain(p, {3, 1}, fx6);
    q.erase<core::Clip>({3, 2});
    const Wave cut = mixed(q, 6);
    double tail = 0, head = 0;
    for (std::size_t i = std::size_t(5.5 * kRate) * 2; i < cut.size(); ++i) tail = std::max(tail, double(std::abs(cut[i])));
    for (std::size_t i = 0; i < kRate; ++i) head = std::max(head, double(std::abs(cut[i])));
    CHECK(tail == 0 && head == 0);
    // Разрез растянутого клипа с эффектом: шва в растяжении нет
    core::Project one = p;
    one.erase<core::Clip>({3, 1});
    core::Clip c = *one.get<core::Clip>({3, 2});
    c.speedNum = 4; c.speedDen = 5; c.out = 4 * kFlicks; c.length = 5 * kFlicks;
    core::addSound(c.sounds, SoundFx::Limiter);
    one.put(c);
    core::Project two = one;
    core::Clip l = c, r = c;
    r.id = {3, 9};
    l.length = r.start = 2 * kFlicks;
    r.length = 3 * kFlicks;
    l.out = r.in = core::insideFile(c, r.start);
    two.put(l); two.put(r);
    const Wave a = mixed(one, 5), b = mixed(two, 5);
    double seam = 0;
    for (std::size_t i = 0; i < a.size(); ++i) if (std::abs(double(i) / 2 - 2 * kRate) > 960) seam = std::max(seam, double(std::abs(a[i] - b[i])));
    CHECK(seam < 1e-4);
    // Сжатие компрессора видно вместе с хозяином
    Mixer m;
    q = core::withChain(p, {1, 2}, many({SoundFx::Compressor}));
    m.setProject(q);
    Wave x(960);
    for (int i = 0; i < 100; ++i) m.mix(i * 480, x.data(), 480);
    const auto w = m.squeezes();
    CHECK(w.size() == 1 && w[0].owner == core::Id{1, 2} && w[0].id == 1 && w[0].db > 5 && w[0].db < 12);
}

struct Hand : Output {
    Fill fill;
    bool on = false;
    double heard = 0;
    Wave all;
    std::mutex m;
    void start(Fill f) override { std::lock_guard g(m); fill = std::move(f); all.clear(); heard = 0; on = true; }
    void stop() override { std::lock_guard g(m); on = false; }
    double position() const override { return heard; }
    std::string text() const override { return "проверка"; }
    void pull(int n) { std::lock_guard g(m); if (!on) return; const std::size_t at = all.size(); all.resize(at + std::size_t(n) * 2); fill(all.data() + at, n); heard = double(all.size() / 2); }
};

// Правка на ходу: тон 100 Гц — любой щелчок виден как скачок
static void dragging() {
    wav("low.wav", tone(20, 100, .5, .5));
    core::Project p;
    track(p, 1);
    clip(p, 1, "low.wav", 0, 20);
    const core::Id owners[]{{3, 1}, {1, 1}, core::ProjectSettings::kId};
    for (const double rate : {1., 1.5}) {
        auto out = std::make_unique<Hand>();
        Hand &h = *out;
        Transport t(std::move(out));
        t.setProject(p);
        t.setRate(rate);
        t.play(0);
        for (int i = 0; i < 2000 && !h.on; ++i) Sleep(2);
        for (int i = 0; i < 20; ++i) { h.pull(480); Sleep(4); }
        const std::size_t was = h.all.size() / 2;
        double normal = 0, step = 0;
        for (std::size_t i = was / 2; i < was; ++i) normal = std::max(normal, std::abs(double(h.all[i * 2]) - h.all[i * 2 - 2]));
        for (int i = 0; i < 180; ++i) {                        // по 60 правок на каждом уровне: добавить, крутить, выключить, убрать
            const core::Id owner = owners[i / 60];
            core::SoundChain c;
            const int k = i % 60;
            if (k < 50) {
                c = many({SoundFx::Equalizer, SoundFx::Compressor});
                if (k > 10) { core::addSound(c, SoundFx::Limiter); core::addSound(c, SoundFx::Denoise); c.back().noise = many({SoundFx::Denoise})[0].noise; }
                c[0].v[core::fx::LowDb] = 6 * std::sin(k / 5.);
                c[1].v[core::fx::Threshold] = -20 - 10 * std::cos(k / 4.);
                if (k > 40) c[0].on = false;
            }
            t.setProject(core::withChain(p, owner, c));
            h.pull(k % 3 ? 800 : 960);
            Sleep(14);
        }
        for (std::size_t i = was + 1; i < h.all.size() / 2; ++i) step = std::max(step, std::abs(double(h.all[i * 2]) - h.all[i * 2 - 2]));
        std::printf("  эффекты на ходу, %.1fx: шаг волны до %.4f (без правок %.4f), провалов %d\n", rate, step, normal, t.gaps());
        CHECK(step < normal * 2.5 && t.gaps() == 0);
        const Heard l = t.levels();
        CHECK(!l.squeezes.empty() && l.squeezes[0].db > 0);
        t.stop();
    }
}

static void fitting() {
    // Запомнить шум: на отрезке таймлайна, перед этим эффектом
    Wave hiss = noise(6, .02, 5);
    wav("hiss.wav", hiss);
    core::Project p;
    track(p, 1);
    core::Clip c = clip(p, 1, "hiss.wav", 1, 5);
    core::addSound(c.sounds, SoundFx::Gain);
    c.sounds[0].v[0] = 6;
    const int id = core::addSound(c.sounds, SoundFx::Denoise);
    c.volume = .1;
    p.put(c);
    const auto n = learnNoise(p, c.id, id, 2 * kFlicks, 4 * kFlicks);
    NoiseEar ear;
    for (float &x : hiss) x *= float(std::pow(10, .3));
    ear.add(hiss.data() + 2 * kRate, 2 * kRate);
    double d = 1e9;
    if (n) { d = 0; for (std::size_t s = 0; s < 2; ++s) for (std::size_t k = 0; k < core::kNoiseBands; ++k) d = std::max(d, double(std::abs((*n)[s][k] - (*ear.profile())[s][k]))); }
    CHECK(d < 1e-3);
    CHECK(!learnNoise(p, c.id, id, 2 * kFlicks, 2 * kFlicks + kFlicks / 11) && !learnNoise(p, c.id, 99, 0, kFlicks));

    // −14: хватает громкости
    Wave soft = live(6);
    for (float &x : soft) x *= .5f;
    wav("soft.wav", soft);
    core::Project q;
    track(q, 1);
    c = clip(q, 1, "soft.wav", 0, 6);
    c.fadeIn = 2 * kFlicks;
    c.levels = {{0, -30}};
    q.put(c);
    const auto loud = [&](const core::Clip &k) { core::Project o = q; core::Clip x = k; x.levels.clear(); x.fadeIn = x.fadeOut = 0; o.put(x); return measure(o, k.start, k.start + k.length); };
    double last = -1;
    bool grows = true;
    Fitted f = fitClip(q, c.id, {}, [&](double v) { grows &= v >= last; last = v; });
    Measured m = loud(f.clip);
    std::printf("  −14: было %.2f, стало %.2f, эффекты %d, пик %.1f\n", loud(c).lufs.value_or(0), m.lufs.value_or(0), f.effects, core::decibels(m.truePeak));
    CHECK(f.result == Fitted::Result::Done && grows && last == 1 && f.clip.levels == c.levels && f.clip.fadeIn == c.fadeIn);
    CHECK(close(m.lufs.value_or(0), -14, .11));
    CHECK(f.effects ? f.clip.volume == 1 && f.clip.sounds.size() == 2 : f.clip.sounds.empty() && close(std::round(core::decibels(f.clip.volume) * 10), core::decibels(f.clip.volume) * 10, 1e-6));
    // Тихий звук с редкими ударами: нужны эффекты; прежняя пара заменяется, свои остаются
    for (const double ground : {.03, .004}) {                  // второй и с +24 дБ до −14 не дотянуть
    Wave spiky = noise(6, ground, 8);
    for (std::size_t i = 0; i < spiky.size(); i += 48000) for (std::size_t k = 0; k < 40; ++k) spiky[i + k] = k & 2 ? .8f : -.8f;
    wav("spiky.wav", spiky);
    c = clip(q, 1, "spiky.wav", 0, 6);
    core::addSound(c.sounds, SoundFx::Equalizer);
    q.put(c);
    for (int again = 0; again < 2; ++again) {
        f = fitClip(q, c.id);
        m = loud(f.clip);
        std::printf("  −14 с ударами: было %.2f, стало %.2f, усиление %.2f дБ\n", loud(c).lufs.value_or(0), m.lufs.value_or(0), f.clip.sounds.size() == 3 ? f.clip.sounds[1].v[0] : 0);
        CHECK(f.effects && f.clip.sounds.size() == 3 && f.clip.sounds[0].type == SoundFx::Equalizer && f.clip.sounds[1].fitted && f.clip.sounds[2].type == SoundFx::Limiter && f.clip.volume == 1);
        CHECK(close(f.lufs, m.lufs.value_or(0), .01) && (close(f.lufs, -14, .1) || f.clip.sounds[1].v[0] == 24));
        CHECK(ground < .01 ? f.clip.sounds[1].v[0] == 24 : close(f.lufs, -14, .1));
        q.put(f.clip);
    }
    }
    // Тишина, остановка
    wav("zero.wav", Wave(kRate * 2));
    c = clip(q, 1, "zero.wav", 0, 1);
    CHECK(fitClip(q, c.id).result == Fitted::Result::Silent && fitClip(q, {8, 8}).result == Fitted::Result::Silent);
    c = clip(q, 1, "spiky.wav", 0, 6);
    std::stop_source stop;
    f = fitClip(q, c.id, stop.get_token(), [&](double v) { if (v > .6) stop.request_stop(); });
    CHECK(f.result == Fitted::Result::Stopped && f.clip.json().dump() == c.json().dump());
}

// Тяжёлый случай: 12 дорожек, на каждой по шесть эффектов, и на выходе
static void speed() {
    core::Project p;
    const auto all = many({SoundFx::Equalizer, SoundFx::Denoise, SoundFx::Compressor, SoundFx::Deess, SoundFx::Gain, SoundFx::Limiter});
    for (int i = 1; i <= 12; ++i) { track(p, i); clip(p, i, "live.wav", 0, 6); p = core::withChain(p, {1, std::uint64_t(i)}, all); }
    p = core::withChain(p, core::ProjectSettings::kId, all);
    Mixer m;
    m.setProject(p);
    Wave s(960);
    std::vector<TrackPeak> peaks;
    const auto now = [] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
    const double t0 = now();
    m.mix(0, s.data(), 480, &peaks);
    const double t1 = now();
    for (int i = 1; i <= 300; ++i) { peaks.clear(); m.mix(i * 480, s.data(), 480, &peaks); }
    std::printf("  12 дорожек по шесть эффектов: пуск %.0f мс, 1 с звука — %.0f мс\n", t1 - t0, (now() - t1) / 3);
    CHECK((now() - t1) / 3 < 700);
}

int main() {
    SetConsoleOutputCP(CP_UTF8);
    dir = fs::temp_directory_path() / ("lassubbik-fx-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    const NoDust clean;
    equalizer(); compressor(); deess(); limiter(); denoise(); storage(); chains(); mixing(); dragging(); fitting(); speed();
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("Эффекты звука: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
