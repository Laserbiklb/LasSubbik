// «Улучшить голос»: что находится в записи, что с ней делают варианты, громкость, вдохи, файл проекта.
#include "better.h"
#include "mixer.h"
#include "meter.h"
#include "files.h"
#include "montage.h"
#include "sequence.h"
#include "sound.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <windows.h>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace sound;
static constexpr double kTau = 6.28318530717958647693;
static std::uint32_t seed = 1;
static double noise() { seed = seed * 1664525u + 1013904223u; return double(seed) / 2147483648. - 1; }

// Речь: слова с тоном и паузы по 0,6 с. С hiss в каждом слове есть «с»
static std::vector<float> speech(double seconds, double hz, double loud, double hiss = 0) {
    std::vector<float> s;
    double phase = 0, was = 0;
    for (int i = 0; i < int(seconds * kRate); ++i) {
        const double t = double(i) / kRate, f = hz * (1 + .08 * std::sin(kTau * .7 * t)), part = std::fmod(t, 2.);
        phase += f / kRate;
        double v = 0;
        if (part < 1.4) {
            const double k = std::fmod(part, .35), e = k < .24 ? std::pow(std::sin(kTau / 2 * k / .24), .6) * std::min({1., k / .012, (.24 - k) / .012}) : 0;
            if (k < .24) for (int h = 1; h * f < 7000; ++h) { const double x = h * f; v += std::sin(kTau * phase * h) * (1 / (1 + std::pow((x - 500) / 350, 2)) + .5 / (1 + std::pow((x - 1500) / 350, 2)) + .2 / (1 + std::pow((x - 2800) / 500, 2)) + .02); }
            v *= e * .22;
            if (k >= .24) { const double n = noise(); v += hiss * (n - was) * .5 * std::sin(kTau / 2 * (k - .24) / .11); was = n; }
        }
        s.push_back(float(v * loud)); s.push_back(s.back());
    }
    return s;
}
static core::BetterFound listen(const std::vector<float> &s, std::vector<float> *sample = nullptr) {
    VoiceCheck c;
    for (std::size_t at = 0; at < s.size() / 2; at += 700) c.add(s.data() + at * 2, int(std::min<std::size_t>(700, s.size() / 2 - at)));
    if (sample) *sample = c.sample();
    return c.result();
}
static void say(const char *name, const core::BetterFound &f) {
    std::printf("  %-12s речь %d, шум %5.1f, гул %2.0f, эхо %.2f, перегруз %d, щелчки %d, «с» %5.1f, вдохи %5.1f (%d), %5.1f LUFS, тон %3.0f, манера %d; яркость", name, f.speech, f.noise, f.hum, f.echo, f.clipped, f.clicks, f.hiss, f.breath, f.inhales ? int(f.inhales->size()) : 0, f.lufs, f.pitch, int(f.manner));
    for (const double t : f.tone) std::printf(" %+.0f", t);
    std::printf("\n");
}
static std::vector<float> through(const core::BetterUse &u, const std::vector<float> &s) {
    const auto unit = makeBetter();
    unit->set(betterEffect(std::make_shared<const core::BetterUse>(u)));
    std::vector<float> x = s;
    x.resize(x.size() + std::size_t(unit->delay()) * 2);
    for (std::size_t at = 0; at < x.size() / 2; at += 480) unit->pass(std::int64_t(at), x.data() + at * 2, int(std::min<std::size_t>(480, x.size() / 2 - at)), nullptr);
    return {x.begin() + unit->delay() * 2, x.end()};
}
static double loud(const std::vector<float> &s) { Loudness l; l.add(s.data(), int(s.size() / 2)); return l.whole().value_or(-99); }
static double level(const std::vector<float> &s, double from, double to) { double e = 1e-12; for (auto i = std::size_t(from * kRate) * 2; i < std::size_t(to * kRate) * 2; ++i) e += double(s[i]) * s[i]; return 10 * std::log10(e / ((to - from) * kRate * 2)); }

static void findings() {
    const auto clean = speech(20, 130, .4);
    const core::BetterFound c = listen(clean);
    say("чистая", c);
    CHECK(c.speech && core::noiseAmount(c) == core::Amount::None && !c.hum && !c.clipped && !core::breathy(c) && !core::hissing(c) && !core::clicking(c, 20) && std::abs(c.pitch - 130) < 14 && c.manner == core::Manner::Usual);
    CHECK(!listen(std::vector<float>(kRate * 20)).speech);
    { std::vector<float> t; for (int i = 0; i < kRate * 5; ++i) { t.push_back(float(.2 * std::sin(kTau * 300 * i / kRate))); t.push_back(t.back()); } CHECK(!listen(t).speech); }
    double last = -200;
    for (const auto &[amp, want] : {std::pair(.0027, core::Amount::Weak), {.0085, core::Amount::Clear}, {.026, core::Amount::Strong}}) {
        auto s = clean; for (std::size_t i = 0; i < s.size(); i += 2) { const float n = float(noise() * amp); s[i] += n; s[i + 1] += n; }
        const auto f = listen(s);
        say("шум", f);
        CHECK(core::noiseAmount(f) == want && f.noise > last && f.profile);
        last = f.noise;
    }
    for (const double base : {50., 60.}) {
        auto s = clean; for (std::size_t i = 0; i < s.size() / 2; ++i) for (int h = 1; h < 5; ++h) { const float n = float(.006 / h * std::sin(kTau * base * h * double(i) / kRate)); s[i * 2] += n; s[i * 2 + 1] += n; }
        const auto f = listen(s);
        say("гул", f);
        CHECK(f.hum == base);
        core::BetterUse u; u.found = f; u.fix.hum = true;
        CHECK(level(through(u, s), 9.5, 9.95) < level(s, 9.5, 9.95) - 12);
    }
    { auto s = clean; for (float &v : s) v = std::clamp(v * 10, -.7f, .7f); const auto f = listen(s); say("перегруз", f); CHECK(f.clipped > 10); }
    { const auto s = speech(20, 200, .4, 6); const auto f = listen(s); say("свист", f); CHECK(core::hissing(f)); }
    { auto s = clean; for (int k = 0; k < 15; ++k) { const auto at = std::size_t((k * 1.3 + .2) * kRate) * 2; for (int j = 0; j < 6; ++j) s[at + std::size_t(j) * 2] += float(j % 2 ? -.12 : .12); } const auto f = listen(s); say("щелчки", f); CHECK(core::clicking(f, 20)); }
    {   // Вдохи: в каждой паузе по 0,3 с
        auto s = clean; Band b, l; b.pass(700, true); l.pass(3500, false);
        for (double t = 1.55; t < 19; t += 2) for (int j = 0; j < int(.3 * kRate); ++j) { const auto at = (std::size_t(t * kRate) + std::size_t(j)) * 2; const float n = float(l.step(0, b.step(0, noise())) * .14 * std::sin(kTau / 2 * j / (.3 * kRate))); s[at] += n; s[at + 1] += n; }
        for (std::size_t i = 0; i < s.size(); i += 2) { const float n = float(noise() * .0004); s[i] += n; s[i + 1] += n; }
        const auto f = listen(s);
        say("вдохи", f);
        CHECK(core::breathy(f) && f.inhales->size() >= 7 && f.inhales->size() <= 11);
        core::BetterUse u; u.found = f; u.fix.breath = true;
        const double was = level(s, 5.6, 5.8), word = level(s, 4.3, 5.2);
        const auto soft = through(u, s);
        u.fix.how = core::Breath::Cut; const auto cut = through(u, s);
        u.fix.how = core::Breath::Keep; const auto keep = through(u, s);
        std::printf("  вдох: было %.1f, тише %.1f, убран %.1f; слово %.1f -> %.1f\n", was, level(soft, 5.6, 5.8), level(cut, 5.6, 5.8), word, level(cut, 4.3, 5.2));
        CHECK(std::abs(level(soft, 5.6, 5.8) - was + 10) < 2.5 && level(cut, 5.6, 5.8) < was - 15 && std::abs(level(keep, 5.6, 5.8) - was) < 1 && std::abs(level(cut, 4.3, 5.2) - word) < .7);
    }
}

static void styles() {
    using namespace core;
    std::vector<float> part;
    auto s = speech(16, 130, .3);
    for (std::size_t i = 0; i < s.size(); i += 2) { const float n = float(noise() * .0012); s[i] += n; s[i + 1] += n; }
    BetterFound f = listen(s, &part);
    CHECK(part.size() / 2 >= 11 * kRate);
    // «Чистый голос» без исправлений ничего не меняет
    { BetterUse u; u.found = f; settleGain(u, part); const auto y = through(u, s); double d = 1e-20, e = 1e-20; for (std::size_t i = 9600; i < s.size(); ++i) { d += std::pow(y[i] - s[i], 2); e += s[i] * s[i]; } std::printf("  без исправлений: разница %.1f дБ\n", 10 * std::log10(d / e)); CHECK(10 * std::log10(d / e) < -30); }
    for (int k = 0; k < kStyles; ++k) for (const Manner m : {Manner::Usual, Manner::Whisper, Manner::Shout}) {
        if (m != Manner::Usual && Style(k) != Style::Dub) continue;
        BetterUse u; u.found = f; u.style = Style(k); u.manner = m; u.fix = usualFix(f, u.style, 16);
        const auto t = std::chrono::steady_clock::now();
        settleGain(u, part);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
        const auto y = through(u, s);
        float peak = 0; for (const float v : y) peak = std::max(peak, std::abs(v));
        const auto tone = styleTone(u);
        std::printf("  %-10s манера %d: %.1f LUFS (нужно %.0f), пик %.2f, паузы относительно речи %.1f -> %.1f, усиление %+.1f; %.0f мс; полосы", styleName(u.style), int(m), loud(y), loudGoal(u.style, m), peak, f.noise, listen(y).noise, u.gain, ms);
        for (const double v : tone) std::printf(" %+.1f", v);
        std::printf("\n");
        // Ниже цели можно, если выше мешает ограничитель: иначе поднимались бы одни паузы
        const double off = loud(y) - loudGoal(u.style, m);
        CHECK(off < 1 && off > (m == Manner::Shout ? -5 : -2.5) && peak <= .8914f);
        if (u.fix.noise) CHECK(listen(y).noise < f.noise - 5);
        CHECK(listen(y).noise < f.noise + (m == Manner::Shout ? 16 : 13));
        for (const double v : tone) CHECK(std::abs(v) <= 12 && (u.style != Style::Clean || v == 0));
    }
    // Копия на ходу звучит так же: стиль в ней не теряется, даже если его ставят ещё раз
    {
        BetterUse u; u.found = f; u.style = Style::Trailer; u.fix = usualFix(f, u.style, 16);
        const auto e = betterEffect(std::make_shared<const BetterUse>(u));
        const auto a = makeBetter();
        a->set(e);
        std::vector<float> head(s.begin(), s.begin() + kRate * 2);
        a->process(head.data(), int(head.size() / 2));
        const auto b = a->clone();
        b->set(e);
        std::vector<float> x(s.begin() + kRate * 2, s.begin() + kRate * 6), y = x;
        a->process(x.data(), int(x.size() / 2));
        b->process(y.data(), int(y.size() / 2));
        CHECK(x == y);
    }
    // Варианты слышно друг от друга: при обычной «Силе» хоть одна полоса отличается не меньше чем на 2,5 дБ
    for (int i = 1; i < kStyles; ++i) for (int k = i + 1; k < kStyles; ++k) {
        BetterUse x, y; x.found = y.found = f; x.style = Style(i); y.style = Style(k);
        const auto p = styleTone(x), q = styleTone(y);
        double most = 0;
        for (std::size_t n = 0; n < p.size(); ++n) most = std::max(most, std::abs(p[n] - q[n]));
        CHECK(most >= 2.5);
    }
    // Снята «Голос тихий» — громкость прежняя; «Сила» 0 — характера нет
    { BetterUse u; u.found = f; u.style = Style::Announcer; settleGain(u, part); CHECK(std::abs(loud(through(u, s)) - f.lufs) < 1); u.strength = 0; for (const double v : styleTone(u)) CHECK(v == 0); CHECK(styleDensity(u) == 0); }
    // Что отмечено: у «Дубляжа» слабый шум не трогают, вдохи остаются
    { BetterFound w = f; w.noise = -36; w.breath = -10; w.inhales = std::make_shared<const std::vector<Inhale>>(std::vector<Inhale>{{{0, 5}, 3}}); CHECK(usualFix(w, Style::Clean, 16).noise && !usualFix(w, Style::Dub, 16).noise && usualFix(w, Style::Dub, 16).how == Breath::Keep && usualFix(w, Style::Clean, 16).how == Breath::Softer); }
}

static void project() {
    using namespace core;
    BetterUse u;
    u.style = Style::Podcast; u.own = "Мой"; u.strength = 120; u.clean = 55; u.gain = 3.5; u.manner = Manner::Shout; u.byHand = true;
    u.fix.noise = u.fix.breath = true; u.fix.how = Breath::Cut;
    u.found = listen(speech(8, 180, .5));
    u.found.inhales = std::make_shared<const std::vector<Inhale>>(std::vector<Inhale>{{{48000, 60000}, 12}, {{100000, 110000}, 9}});
    const BetterPtr back = parseBetter(betterJson(u));
    CHECK(back && *back == u);
    CHECK(!parseBetter(Json()) && !parseBetter(Json(Json::Object{{"style", "будущий"}})));
    Clip c; c.length = 4 * kFlicks; c.in = kFlicks / 2; c.better = std::make_shared<const BetterUse>(u);
    const auto on = betterOnClip(c);
    CHECK(on->found.inhales->size() == 2 && on->found.inhales->front().at == Span{24000, 36000});
    c.speedNum = 2; c.out = c.in + 4 * kFlicks; c.length = 2 * kFlicks; c.reversed = true;
    const auto fast = betterOnClip(c);
    CHECK(fast->found.inhales->size() == 2 && fast->found.inhales->front().at == Span{(216000 - 110000) / 2, (216000 - 100000) / 2});
    EditStep mine, theirs; theirs.better = true; c.edits = {mine, theirs};
    dropBetter(c);
    CHECK(!c.better && c.edits.size() == 1);
    // Комната «Рассказчика» уступает любому выбранному месту
    Track t; Clip k; BetterUse n; n.style = Style::Narrator; k.better = std::make_shared<const BetterUse>(n);
    CHECK(placeOf(k, t).kind == Place::Room);
    k.place.kind = Place::Plain;
    CHECK(placeOf(k, t).kind == Place::Plain);
    k.place = {}; t.place.kind = Place::Church;
    CHECK(placeOf(k, t).kind == Place::Church);
}

int main(int argc, char **argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc > 1) {                                            // вручную: настоящие записи
        for (int i = 1; i < argc; ++i) {
            media::Sound f;
            if (f.open(core::fromUtf8(argv[i])) != media::Fail::None) { std::printf("не открылось: %s\n", argv[i]); continue; }
            std::vector<float> s(30 * kRate * 2);
            f.read(0, s.data(), 30 * kRate);
            std::size_t n = s.size(); while (n > 2 && s[n - 1] == 0) --n;
            s.resize(n / 2 * 2);
            const auto t = std::chrono::steady_clock::now();
            const auto r = listen(s);
            say(std::filesystem::path(core::fromUtf8(argv[i])).stem().string().c_str(), r);
            std::vector<float> piece;
            const auto x = listen(s, &piece);
            if (x.speech) for (const core::Style k : {core::Style::Announcer, core::Style::Dub, core::Style::Podcast, core::Style::Narrator, core::Style::Trailer}) { core::BetterUse u; u.found = x; u.style = k; u.fix = core::usualFix(x, k, 30); settleGain(u, piece); const auto y = through(u, s); std::printf("    %-9s %.1f LUFS, паузы %.1f, усиление %+.1f\n", core::styleName(k), loud(y), listen(y).noise, u.gain); }
            std::printf("    %.0f мс на %.0f с\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count(), double(s.size()) / 96000);
        }
        return 0;
    }
    findings(); styles(); project();
    {   // Громкость, которую поставила программа, уступает улучшению и возвращается; своя остаётся
        core::Clip c;
        c.volume = c.fitted = 2;
        core::addSound(c.sounds, core::SoundFx::Denoise);
        const int g = core::addSound(c.sounds, core::SoundFx::Gain);
        core::soundOf(c.sounds, g)->fitted = true;
        const core::Clip was = c;
        core::BetterUse u;
        u.found.speech = true;
        u.fix.loud = true;
        core::putBetter(c, u);
        CHECK(c.volume == 1 && c.sounds.size() == 1 && c.better && c.better->volume == 2 && c.better->lift.size() == 1);
        CHECK(*core::parseBetter(core::betterJson(*c.better)) == *c.better);
        core::Clip mine = c;
        core::dropBetter(c);
        CHECK(!c.better && c.volume == 2 && c.sounds.size() == 2 && c.sounds.back().fitted && c.sounds.back().type == core::SoundFx::Gain && c.sounds.front() == was.sounds.front());
        mine.volume = .5;
        core::dropBetter(mine);
        CHECK(mine.volume == .5);
        c = was;
        u.fix.loud = false;
        core::putBetter(c, u);
        CHECK(c.volume == 2 && c.sounds == was.sounds);
        c = was;
        c.volume = .7;
        u.fix.loud = true;
        core::putBetter(c, u);
        CHECK(c.volume == .7);
        // Шаг чистки помнит каналы, убирается вместе с улучшением
        core::Clip k;
        k.channels = core::Channels::Left;
        const auto x = core::withEdit(k, k, core::cleanStep(k, "audio/separated/1.flac", {0, 48000}, 80));
        CHECK(x && x->edits.size() == 1 && x->edits[0].better);
        if (x) CHECK(core::withoutBetter(*x).edits.empty() && core::withoutBetter(*x).channels == core::Channels::Left);
    }
    {   // Крик — заметно выше и ярче соседей; по одному соседу не судим
        const auto f = [](double pitch, double top) { core::BetterFound x; x.speech = true; x.pitch = pitch; x.tone[5] = x.tone[6] = top; return x; };
        core::BetterFound a = f(120, 0), b = f(125, 1), c = f(200, 6), d = f(190, 0), w = f(300, 9);
        w.manner = core::Manner::Whisper;
        core::markShouts({&a, &b, &c, &d, &w});
        CHECK(a.manner == core::Manner::Usual && b.manner == core::Manner::Usual && c.manner == core::Manner::Shout && d.manner == core::Manner::Usual && w.manner == core::Manner::Whisper);
        core::BetterFound e = f(120, 0), g = f(300, 9);
        core::markShouts({&e, &g});
        CHECK(g.manner == core::Manner::Usual);
    }
    std::printf("Улучшить голос: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
