#include "better.h"
#include "dense.h"
#include "meter.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace sound {
namespace {
constexpr int kStep = 480, kSlow = 12;                         // 10 мс; во сколько раз прорежен звук для высоты голоса и гула
constexpr double kFew = double(kSounds) / kSlow;               // 4 кГц
constexpr std::size_t kQuiet = 96;                             // сколько тихих мест помнится для шума
double db(double power) { return 10 * std::log10(power + 1e-14); }
double part(std::vector<float> v, double q) {
    if (v.empty()) return -140;
    const auto i = std::ptrdiff_t(std::clamp(q, 0., 1.) * double(v.size() - 1));
    std::nth_element(v.begin(), v.begin() + i, v.end());
    return v[std::size_t(i)];
}
const std::vector<float> &window() {
    static const std::vector<float> w = [] { std::vector<float> r(kFrame); for (int i = 0; i < kFrame; ++i) r[std::size_t(i)] = float(std::sin(kHalfTurn * i / kFrame)); return r; }();      // как у шумодава
    return w;
}
}  // namespace

// ---------------------------------------------------------------- послушать

struct VoiceCheck::Impl {
    std::int64_t from = 0, count = 0;                          // место начала; сколько пришло
    struct Frame { float all, low, body, middle, high; std::array<float, 8> tone; };       // дБ; кадр n — вокруг отсчёта n·480 + 1024
    std::vector<Frame> frames;
    std::vector<float> in;                                     // ещё не разобранное, стерео
    std::vector<float> few;                                    // 4 кГц, моно
    Cut few_;
    int skip = 0;
    std::vector<float> keep;                                   // для sample(): весь звук, но не больше пяти минут
    Loudness loud;
    // Тихие места: самые тихие кадры с их частотами
    struct Still { float level; std::vector<float> l, r; };
    std::vector<Still> stills;
    // Перегруз и щелчки
    struct Side { double top = 0, a = 0, b = 0, mean = 1e-4; int run = 0; std::vector<std::pair<float, std::int64_t>> flats; } side[2];
    std::int64_t clickAt = -100000, doubt = -1;                // doubt — похоже на щелчок, но может быть и началом слова
    double doubtTop = 0, doubtNext = 0;
    std::vector<std::int64_t> clicks;

    void time(const float *s, int n) {
        for (int i = 0; i < n; ++i) {
            const std::int64_t at = count + i;
            for (int c = 0; c < 2; ++c) {
                Side &q = side[c];
                const double x = s[i * 2 + c], jump = std::abs(x - 2 * q.a + q.b);
                // Срезанная верхушка: подряд почти одинаковые громкие отсчёты
                if (std::abs(x) > .25 && std::abs(x - q.a) < .0015 * std::abs(x)) { if (++q.run == 3) q.flats.push_back({float(std::abs(x)), at}); } else q.run = 0;
                q.top = std::max(q.top, std::abs(x));
                // Щелчок: излом, какого рядом нет ни до, ни после
                if (doubt >= 0) {
                    // Первая миллисекунда — сам щелчок. Повторился через 3–15 мс — это не щелчок, а начался голос
                    if (at - doubt > 48) doubtNext = std::max(doubtNext, jump);
                    if (at - doubt >= 720) { if (doubtNext < doubtTop / 4) { clicks.push_back(doubt); clickAt = doubt; } doubt = -1; }
                } else if (jump > .004 && jump > 16 * q.mean && at - clickAt > 1920 && at > 480) { doubt = at; doubtTop = jump; doubtNext = 0; }
                q.mean += (jump > q.mean ? .02 : .002) * (jump - q.mean);
                q.b = q.a;
                q.a = x;
            }
            const double y = few_.step(0, (s[i * 2] + s[i * 2 + 1]) / 2);
            if (++skip == kSlow) { skip = 0; few.push_back(float(y)); }
        }
        count += n;
    }
    void frame(const float *s) {
        const auto &w = window();
        std::vector<Complex> x(kFrame);
        for (std::size_t i = 0; i < kFrame; ++i) x[i] = {s[i * 2] * w[i], s[i * 2 + 1] * w[i]};
        fourier(x.data(), false);
        Frame f{};
        double all = 0, low = 0, body = 0, middle = 0, high = 0;
        std::array<double, 8> tone{};
        std::vector<float> l(kFrame / 2 + 1), r(kFrame / 2 + 1);
        for (int k = 0; k <= kFrame / 2; ++k) {
            const Complex a = x[std::size_t(k)], b = x[std::size_t((kFrame - k) % kFrame)];
            const float lr = (a.re + b.re) / 2, li = (a.im - b.im) / 2, rr = (a.im + b.im) / 2, ri = (b.re - a.re) / 2;
            l[std::size_t(k)] = std::hypot(lr, li);
            r[std::size_t(k)] = std::hypot(rr, ri);
            const double p = (double(lr + rr) * (lr + rr) + double(li + ri) * (li + ri)) / 4, hz = k * kSounds / kFrame;
            all += p;
            if (hz < 82) low += p; else if (hz < 420) body += p; else if (hz < 4200) middle += p; else if (hz < 11000) high += p;
            for (std::size_t t = 0; t < tone.size(); ++t) if (hz >= core::kSceneBands[t] * .7071 && hz < core::kSceneBands[t] * 1.4142) tone[t] += p;
        }
        constexpr double k = 1. / (kFrame * double(kFrame) / 4);     // чтобы синус в полную силу был 0 дБ с небольшим
        f = {float(db(all * k)), float(db(low * k)), float(db(body * k)), float(db(middle * k)), float(db(high * k)), {}};
        for (std::size_t t = 0; t < tone.size(); ++t) f.tone[t] = float(tone[t] * k);
        frames.push_back(f);
        // Полная тишина — не шум: её вставила программа записи
        if (f.all < -100 || frames.size() % 2) return;
        const auto louder = [](const Still &a, const Still &b) { return a.level < b.level; };
        if (stills.size() < kQuiet) { stills.push_back({f.all, std::move(l), std::move(r)}); std::push_heap(stills.begin(), stills.end(), louder); }
        else if (f.all < stills.front().level) { std::pop_heap(stills.begin(), stills.end(), louder); stills.back() = {f.all, std::move(l), std::move(r)}; std::push_heap(stills.begin(), stills.end(), louder); }
    }
};

VoiceCheck::VoiceCheck(std::int64_t from) : d(std::make_unique<Impl>()) { d->from = from; d->few_.set(1700, false, 8); }
VoiceCheck::~VoiceCheck() = default;

void VoiceCheck::add(const float *s, int n) {
    d->time(s, n);
    d->loud.add(s, n);
    if (d->keep.size() < std::size_t(300 * kSounds) * 2) d->keep.insert(d->keep.end(), s, s + n * 2);
    d->in.insert(d->in.end(), s, s + n * 2);
    std::size_t at = 0;
    for (; d->in.size() - at >= kFrame * 2; at += kStep * 2) d->frame(d->in.data() + at);
    d->in.erase(d->in.begin(), d->in.begin() + std::ptrdiff_t(at));
}

core::BetterFound VoiceCheck::result() const {
    core::BetterFound r;
    const auto &f = d->frames;
    if (f.size() < 100) return r;
    std::vector<float> voice, all;
    for (const auto &x : f) { voice.push_back(std::max(x.body, x.middle)); if (x.all > -100) all.push_back(x.all); }
    if (all.size() < 50) return r;
    const double top = part(voice, .92), floor = part(all, .05);
    std::vector<char> talk(f.size());
    std::size_t talks = 0;
    double speech = 0;
    for (std::size_t i = 0; i < f.size(); ++i) if (voice[i] > top - 18 && voice[i] > floor + 4) { talk[i] = 1; ++talks; speech += std::pow(10, f[i].all / 10); }
    // Разговор — это слова и паузы. Ровный звук — гул или музыка, а не речь
    if (top < -65 || talks < 40 || top - floor < 6) return r;
    r.speech = true;
    speech = db(speech / double(talks));
    const auto near_ = [&](std::size_t i, std::size_t reach) { for (std::size_t k = i > reach ? i - reach : 0; k <= std::min(f.size() - 1, i + reach); ++k) if (talk[k]) return true; return false; };

    // Паузы — подальше от слов: рядом с ними ещё звучит эхо
    std::vector<float> pause;
    // Полная тишина между словами — значит, фона нет: так бывает у синтезатора и после шумоподавителя
    for (std::size_t i = 0; i < f.size(); ++i) if (!talk[i] && !near_(i, 12)) pause.push_back(std::max(f[i].all, -100.f));
    if (pause.size() < 15) for (std::size_t i = 0; i < f.size(); ++i) if (!talk[i]) pause.push_back(std::max(f[i].all, -100.f));
    const double still = pause.empty() ? floor : part(pause, .4);
    r.noise = std::clamp(still - speech, -90., 0.);
    if (!d->stills.empty()) {
        auto p = std::make_shared<core::NoiseProfile>();
        double level = 0;
        for (std::size_t c = 0; c < 2; ++c) (*p)[c].assign(core::kNoiseBands, 0);
        for (const auto &q : d->stills) {
            level += std::pow(10, q.level / 10) / double(d->stills.size());
            for (std::size_t k = 0; k < core::kNoiseBands; ++k) { (*p)[0][k] += q.l[k] / float(d->stills.size()); (*p)[1][k] += q.r[k] / float(d->stills.size()); }
        }
        // Запомнены самые тихие кадры, а обычный шум чуть громче
        const float up = float(std::pow(10, std::clamp(still - db(level), 0., 8.) / 20));
        for (auto &c : *p) for (float &v : c) v *= up;
        r.profile = std::move(p);
    }

    // Яркость и громкость — только по словам
    std::array<double, 8> tone{};
    std::vector<float> hiss, usual;
    for (std::size_t i = 0; i < f.size(); ++i) {
        // «С» и «ш»: низа и середины почти нет, поэтому словом кадр сам по себе не считается
        const bool sharp = f[i].high > f[i].middle + 3 && f[i].high > f[i].body && f[i].high > still + 10 && near_(i, 8);
        if (sharp) hiss.push_back(f[i].high);
        if (!talk[i]) continue;
        for (std::size_t t = 0; t < tone.size(); ++t) tone[t] += f[i].tone[t];
        if (!sharp) usual.push_back(std::max(f[i].body, f[i].middle));
    }
    double middle = 0;
    for (std::size_t t = 0; t < tone.size(); ++t) { r.tone[t] = db(tone[t] / double(talks)); if (t > 0 && t < 6) middle += r.tone[t] / 5; }
    for (double &v : r.tone) v = std::max(v - middle, -60.);
    r.lufs = d->loud.whole().value_or(-70);
    if (hiss.size() >= 6 && !usual.empty()) r.hiss = std::clamp(part(hiss, .8) - part(usual, .5), -60., 60.);

    // Высота голоса: по повторению волны; в шёпоте повторов нет
    std::vector<float> pitch;
    int tried = 0;
    for (std::size_t i = 0; i < f.size(); i += 6) {
        if (!talk[i]) continue;
        const std::size_t at = i * kStep / kSlow;
        constexpr int kWide = 200;
        if (at + kWide + 70 >= d->few.size()) break;
        ++tried;
        const float *x = d->few.data() + at;
        double best = 0;
        int lag = 0;
        for (int k = 9; k < 66; ++k) {
            double a = 0, b = 1e-9, c = 1e-9;
            for (int j = 0; j < kWide; ++j) { a += double(x[j]) * x[j + k]; b += double(x[j]) * x[j]; c += double(x[j + k]) * x[j + k]; }
            if (const double v = a / std::sqrt(b * c); v > best + .02) { best = v; lag = k; }
        }
        if (best > .6 && lag > 9) pitch.push_back(float(kFew / lag));
    }
    if (pitch.size() >= 5) r.pitch = part(pitch, .5);
    if (tried >= 15 && double(pitch.size()) < .12 * tried) r.manner = core::Manner::Whisper;

    // Гул сети: ровные ноты 50 или 60 Гц и их кратные в самых тихих местах; низкий гул — просто сильный низ
    {
        constexpr std::size_t kLong = 2000, kHopLong = 1000;     // полсекунды
        std::vector<std::pair<double, std::size_t>> places;
        for (std::size_t at = 0; at + kLong <= d->few.size(); at += kHopLong) { double e = 0; for (std::size_t j = 0; j < kLong; ++j) e += double(d->few[at + j]) * d->few[at + j]; if (e > 1e-9) places.push_back({e, at}); }
        std::sort(places.begin(), places.end());
        if (places.size() > 10) places.resize(10);
        const auto at_ = [&](double hz) {
            double e = 0;
            for (const auto &[power, at] : places) {
                double re = 0, im = 0;
                for (std::size_t j = 0; j < kLong; ++j) { const double w = .5 - .5 * std::cos(2 * kHalfTurn * double(j) / kLong), a = 2 * kHalfTurn * hz * double(j) / kFew; re += d->few[at + j] * w * std::cos(a); im += d->few[at + j] * w * std::sin(a); }
                e += (re * re + im * im) / (double(kLong) * kLong / 16) / 2;
            }
            return db(e / double(std::max<std::size_t>(1, places.size())));
        };
        double best = 0;
        for (const double base : {50., 60.}) {
            double score = 0;
            int notes = 0;
            for (int k = 1; k <= 5; ++k) {
                const double here = at_(base * k), side = std::max({at_(base * k - 7), at_(base * k + 7), at_(base * k - 11), at_(base * k + 11)});
                if (here > side + 10 && here > speech - 58) { ++notes; score += here - side; }
            }
            if (notes >= 2 && score > best) { best = score; r.hum = base; }
        }
        std::vector<float> low;
        for (std::size_t i = 0; i < f.size(); ++i) if (!talk[i] && f[i].all > -100) low.push_back(f[i].low);
        if (!r.hum && low.size() > 20 && part(low, .5) > speech - 32) r.hum = 1;
    }

    // Эхо: быстрее комнаты звук не стихнет никогда. Смотрим самые быстрые спады после громких мест
    {
        const auto drop = [&](std::size_t lag) { std::vector<float> v; for (std::size_t i = 0; i + lag < f.size(); ++i) if (voice[i] > top - 6) v.push_back(voice[i + lag] - voice[i]); return part(v, .1); };
        const double a = drop(12), b = drop(30), low = std::max(still - speech, -45.) + 6;
        if (b > low && a - b > 1) r.echo = std::clamp(std::min(60 * .18 / (a - b), 60 * .3 / std::max(1., -b - 3)), 0., 10.);
        else if (a > low && b <= low) r.echo = std::clamp(60 * .12 / std::max(1., -a), 0., .34);
    }

    // Перегруз: полка у самого верха, и таких мест несколько
    for (const auto &s : d->side) {
        int n = 0;
        std::int64_t last = -100000;
        for (const auto &[level, at] : s.flats) if (level > .93 * s.top && at - last > 480) { ++n; last = at; }
        r.clipped = std::max(r.clipped, n >= 3 ? n : 0);
    }
    r.clicks = int(d->clicks.size());

    // Вдох: шипящий звук без тона, стоит отдельно от слов, от 0,12 до 0,9 с
    auto inhales = std::make_shared<std::vector<core::Inhale>>();
    std::vector<float> levels;
    for (std::size_t i = 0; i < f.size();) {
        const auto breath = [&](std::size_t k) { return f[k].all > still + 7 && f[k].all < speech - 3 && f[k].middle > f[k].body + 2 && f[k].middle > f[k].low + 3 && f[k].middle > f[k].high - 6; };
        if (!breath(i)) { ++i; continue; }
        std::size_t e = i;
        while (e < f.size() && breath(e)) ++e;
        const bool before = i < 4 || f[i - 4].all < f[i].all + 3, after = true;
        if (e - i >= 12 && e - i <= 90 && before && after) {
            double sum = 0, peak = -140;
            for (std::size_t k = i; k < e; ++k) { sum += std::pow(10, f[k].all / 10); peak = std::max(peak, double(f[k].all)); }
            const double level = db(sum / double(e - i));
            if (peak < speech + 1) {
                levels.push_back(float(level));
                inhales->push_back({{d->from + std::int64_t(i) * kStep + kFrame / 2 - 480, d->from + std::int64_t(e) * kStep + kFrame / 2 + 240}, std::round(level - still)});
            }
        }
        i = e + 1;
    }
    if (levels.size() >= 2) { r.breath = std::clamp(part(levels, .5) - speech, -90., 0.); r.inhales = std::move(inhales); }
    const auto tidy = [](double &v) { v = std::round(v * 10) / 10; };
    for (double *v : {&r.noise, &r.hiss, &r.breath, &r.lufs, &r.pitch}) tidy(*v);
    r.echo = std::round(r.echo * 20) / 20;
    for (double &v : r.tone) tidy(v);
    return r;
}

std::vector<float> VoiceCheck::sample() const {
    constexpr std::size_t kLong = 1200;                        // 12 с в кадрах
    const auto &f = d->frames;
    const std::size_t have = std::min(f.size(), d->keep.size() / 2 / kStep);
    if (have <= kLong) return d->keep;
    std::vector<float> all;
    for (std::size_t i = 0; i < have; ++i) all.push_back(std::max(f[i].body, f[i].middle));
    const double top = part(all, .92);
    int now = 0, best = -1;
    std::size_t at = 0;
    for (std::size_t i = 0; i < have; ++i) {
        now += all[i] > top - 18;
        if (i >= kLong) now -= all[i - kLong] > top - 18;
        if (i + 1 >= kLong && now > best) { best = now; at = i + 1 - kLong; }
    }
    const auto a = d->keep.begin() + std::ptrdiff_t(at * kStep * 2);
    return {a, a + std::ptrdiff_t(std::min<std::size_t>(kLong * kStep * 2, std::size_t(d->keep.end() - a)))};
}

// ---------------------------------------------------------------- звук

namespace {
class BetterUnit final : public Unit {
public:
    BetterUnit() : m_noise(makeUnit(core::SoundFx::Denoise)), m_ess(makeUnit(core::SoundFx::Deess)), m_limit(makeUnit(core::SoundFx::Limiter)) { m_limit->set(core::usualSound(core::SoundFx::Limiter)); }
    BetterUnit(const BetterUnit &o) : m_u(o.m_u), m_noise(o.m_noise->clone()), m_ess(o.m_ess->clone()), m_limit(o.m_limit->clone()), m_use(o.m_use), m_cut(o.m_cut), m_cutHz(o.m_cutHz), m_most(o.m_most), m_calm(o.m_calm), m_soft(o.m_soft), m_dense(o.m_dense), m_boost(o.m_boost), m_breath(o.m_breath) {
        std::copy(std::begin(o.m_hum), std::end(o.m_hum), m_hum);
        std::copy(std::begin(o.m_tone), std::end(o.m_tone), m_tone);
    }
    std::unique_ptr<Unit> clone() const override { return std::make_unique<BetterUnit>(*this); }
    int delay() const override { return kFrame + 240; }
    void set(const core::SoundEffect &e) override {
        if (m_u == e.better) return;
        m_u = e.better;
        const core::BetterUse &u = *m_u;
        core::SoundEffect n = core::usualSound(core::SoundFx::Denoise);
        n.v[core::fx::Strength] = u.fix.noise && !u.cleaned ? u.clean : 0;
        n.noise = u.found.profile;
        m_noise->set(n);
        // Свист — выше обычной речи на столько-то: это и убавляется
        core::SoundEffect s = core::usualSound(core::SoundFx::Deess);
        s.v[core::fx::EssThreshold] = std::clamp(u.found.lufs - 4, -60., 0.);
        // Разборчивость поднимает и «с»: сколько прибавил сам характер, столько же с них и снимается
        const auto tone = core::styleTone(u);
        const double sharp = std::max(0., tone[6]);
        s.v[core::fx::EssDepth] = std::min(20., (u.fix.hiss ? std::clamp(u.found.hiss, 4., 14.) * u.ess / 100. : 0) + sharp);
        m_soft = u.fix.hiss || sharp > 0;
        m_ess->set(s);
        const core::StyleShape shape = core::styleShape(u.style);
        m_cutHz = std::max(shape.cut * std::min(1., u.strength / 70.), u.fix.hum ? 75. : 0.);
        if (m_cutHz >= 20) m_cut.set(m_cutHz, true, 4);
        if (u.fix.hum && u.found.hum > 1) for (int i = 0; i < kNotes; ++i) m_hum[i].bell(u.found.hum * (i + 1), -30, .12 / (i + 1));
        for (std::size_t i = 0; i < tone.size(); ++i) {
            m_use[i] = tone[i] != 0;
            if (i == 0 || i + 1 == tone.size()) m_tone[i].shelf(core::kSceneBands[i] * (i ? .8 : 1.3), tone[i], i != 0); else m_tone[i].bell(core::kSceneBands[i], tone[i], 1.3);
        }
        m_most = core::styleDensity(u);
        m_calm = shape.slow;
    }
    void process(float *s, int n) override { run(INT64_MIN, s, n); }
    void pass(std::int64_t at, float *s, int n, const float *) override { run(at, s, n); }

private:
    static constexpr int kNotes = 6;
    void run(std::int64_t at, float *s, int n) {
        if (!m_u) { m_noise->process(s, n); m_limit->process(s, n); return; }
        const core::BetterUse &u = *m_u;
        if (u.fix.hum && u.found.hum > 1) for (int i = 0; i < n * 2; ++i) { double x = s[i]; for (Band &b : m_hum) x = b.step(i & 1, x); s[i] = float(x); }
        if (m_cutHz >= 20) for (int i = 0; i < n * 2; ++i) s[i] = float(m_cut.step(i & 1, s[i]));
        // Вдохи — до шумодава: на их месте остаётся тихий фон этой же записи, а не мёртвая тишина
        if (at != INT64_MIN && u.fix.breath && u.fix.how != core::Breath::Keep && u.found.inhales) {
            const auto &all = *u.found.inhales;
            auto k = std::partition_point(all.begin(), all.end(), [&](const core::Inhale &x) { return x.at.to <= at; });
            for (int i = 0; i < n; ++i) {
                while (k != all.end() && k->at.to <= at + i) ++k;
                const bool in = k != all.end() && at + i >= k->at.from;
                const double down = !in ? 0 : u.fix.how == core::Breath::Cut ? k->db : std::min(10., k->db);
                m_breath += (down - m_breath) * .0012;          // плавно, около 20 мс
                if (m_breath > .01) { const float g = float(std::pow(10., -m_breath / 20)); s[i * 2] *= g; s[i * 2 + 1] *= g; }
            }
        }
        m_noise->process(s, n);
        for (std::size_t b = 0; b < 8; ++b) if (m_use[b]) for (int i = 0; i < n * 2; ++i) s[i] = float(m_tone[b].step(i & 1, s[i]));
        if (m_soft) m_ess->process(s, n);
        m_dense.step(s, n, m_most, m_calm, true);
        const double want = std::pow(10., u.gain / 20);
        for (int i = 0; i < n; ++i) { m_boost += (want - m_boost) * .002; s[i * 2] *= float(m_boost); s[i * 2 + 1] *= float(m_boost); }
        m_limit->process(s, n);
    }
    core::BetterPtr m_u;
    std::unique_ptr<Unit> m_noise, m_ess, m_limit;
    Band m_hum[kNotes], m_tone[8];
    std::array<bool, 8> m_use{};
    Cut m_cut;
    double m_cutHz = 0, m_most = 0;
    bool m_calm = false, m_soft = false;
    Dense m_dense;
    double m_boost = 1, m_breath = 0;
};
}  // namespace

std::unique_ptr<Unit> makeBetter() { return std::make_unique<BetterUnit>(); }
core::SoundEffect betterEffect(core::BetterPtr u) { core::SoundEffect e; e.id = 1; e.type = core::SoundFx::Better; e.better = std::move(u); return e; }

void settleGain(core::BetterUse &u, const std::vector<float> &sample) {
    if (sample.size() < std::size_t(kSounds) * 2) return;
    const double goal = core::loudGoal(u.style, u.manner), own = u.found.lufs, want = u.fix.loud ? own + (goal - own) * u.loudness / 100. : own;
    u.gain = 0;
    double before = 0, had = 0;                // громкость и усиление прошлого прохода
    // Второй проход — уже с ограничителем: он съедает часть громкости
    for (int pass = 0; pass < 3; ++pass) {
        const auto unit = makeBetter();
        unit->set(betterEffect(std::make_shared<const core::BetterUse>(u)));
        std::vector<float> s = sample;
        s.resize(s.size() + std::size_t(unit->delay()) * 2);
        for (std::size_t at = 0; at < s.size() / 2; at += kStep) unit->process(s.data() + at * 2, int(std::min<std::size_t>(kStep, s.size() / 2 - at)));
        Loudness l;
        l.add(s.data() + unit->delay() * 2, int(sample.size() / 2));
        const double now = l.whole().value_or(want), miss = want - now;
        // Ограничитель съел больше половины прибавки: дальше громче становились бы только паузы
        if (pass && u.gain > had && now - before < (u.gain - had) / 2) { u.gain = (u.gain + had) / 2; break; }
        before = now;
        had = u.gain;
        u.gain = std::clamp(u.gain + miss, -30., 36.);
        if (std::abs(miss) < .3) break;
    }
    u.gain = std::round(u.gain * 10) / 10;
}

}  // namespace sound
