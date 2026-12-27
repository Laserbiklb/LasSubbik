// «Где звучит» и «Чей голос»: правила, звук каждого места, стык, хвосты, высота голоса, правки на ходу, скорость.
#include "transport.h"
#include "meter.h"
#include "scene.h"
#include "scenefind.h"
#include "sound.h"
#include "history.h"
#include "files.h"
#include "montage.h"
#include "speed.h"
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
namespace fs = std::filesystem;
using namespace sound;
using core::kFlicks;
static constexpr double kPi = 3.14159265358979323846;

static fs::path dir;
static void wav(const char *name, const std::vector<float> &s, int channels = 2) {
    const std::uint32_t bytes = std::uint32_t(s.size() * 4);
    std::string o;
    const auto put = [&](auto v) { o.append(reinterpret_cast<const char *>(&v), sizeof v); };
    o += "RIFF"; put(std::uint32_t(36 + bytes)); o += "WAVEfmt ";
    put(std::uint32_t(16)); put(std::uint16_t(3)); put(std::uint16_t(channels)); put(std::uint32_t(kRate)); put(std::uint32_t(kRate * channels * 4)); put(std::uint16_t(channels * 4)); put(std::uint16_t(32));
    o += "data"; put(bytes);
    o.append(reinterpret_cast<const char *>(s.data()), bytes);
    core::writeFile(dir / name, o);
}
static std::vector<float> tone(double seconds, double hz, double left, double right) {
    std::vector<float> s;
    for (int i = 0; i < int(seconds * kRate); ++i) { const double v = std::sin(2 * kPi * hz * i / kRate); s.push_back(float(v * left)); s.push_back(float(v * right)); }
    return s;
}

static core::Track track(core::Project &p, int n) { core::Track t; t.id = {1, std::uint64_t(n)}; t.type = 1; t.order = n; p.put(t); return t; }
static core::Clip clip(core::Project &p, int n, const char *file, double start, double length) {
    core::Media m; m.id = {2, std::uint64_t(n)}; m.type = 1; m.path = core::toUtf8(dir / file); p.put(m);
    core::Clip c; c.id = {3, std::uint64_t(n)}; c.track = {1, std::uint64_t(n)}; c.media = m.id;
    c.start = std::int64_t(start * kRate) * kSample; c.length = std::int64_t(length * kRate) * kSample;
    p.put(c);
    return c;
}


// Голос: слоги с тоном hz и частотами речи, между фразами — тишина
static std::vector<float> speech(double seconds, double hz) {
    std::vector<float> s;
    double phase = 0;
    for (int i = 0; i < int(seconds * kRate); ++i) {
        const double t = double(i) / kRate, f = hz * (1 + .06 * std::sin(2 * kPi * .6 * t));
        phase += f / kRate;
        double v = 0;
        for (int k = 1; k * f < 7000; ++k) { const double x = k * f; v += std::sin(2 * kPi * phase * k) * (1 / (1 + std::pow((x - 550) / 350, 2)) + .4 / (1 + std::pow((x - 1500) / 300, 2)) + .15 / (1 + std::pow((x - 2700) / 400, 2)) + .01); }
        const double part = std::fmod(t, 1.5), syllable = part > 1.2 ? 0 : std::pow(std::sin(kPi * std::fmod(part, .3) / .3), .7);
        s.push_back(float(v * syllable * .06)); s.push_back(s.back());
    }
    return s;
}
static double power(const std::vector<float> &s, std::size_t a, std::size_t b) { double r = 1e-20; for (std::size_t i = a * 2; i < std::min(b * 2, s.size()); ++i) r += double(s[i]) * s[i]; return 10 * std::log10(r / double(std::max<std::size_t>(1, (b - a) * 2))); }
static double loud(const std::vector<float> &s) { Loudness l; l.add(s.data(), int(s.size() / 2)); return l.whole().value_or(-99); }
static double band(const std::vector<float> &s, double from, double to) {       // доля мощности между частотами, дБ
    double in = 1e-20, all = 1e-20;
    for (std::size_t at = 0; at + kFrame * 2 <= s.size(); at += kFrame * 2) {
        std::vector<Complex> x(kFrame);
        for (std::size_t i = 0; i < kFrame; ++i) x[i] = {s[at + i * 2] * float(.5 - .5 * std::cos(2 * kPi * double(i) / kFrame)), 0};
        fourier(x.data(), false);
        for (int k = 1; k < kFrame / 2; ++k) { const double e = double(x[std::size_t(k)].re) * x[std::size_t(k)].re + double(x[std::size_t(k)].im) * x[std::size_t(k)].im, f = k * 48000. / kFrame; all += e; if (f >= from && f < to) in += e; }
    }
    return 10 * std::log10(in / all);
}
static double differ(const std::vector<float> &a, const std::vector<float> &b, std::size_t shift = 0) {     // разница к первому, дБ
    double d = 1e-20, s = 1e-20;
    for (std::size_t i = 0; i < b.size() && i + shift * 2 < a.size(); ++i) { const double x = a[i + shift * 2], y = b[i]; d += (x - y) * (x - y); s += x * x; }
    return 10 * std::log10(d / s);
}
static double pitchOf(const std::vector<float> &s, std::size_t at) {            // основной тон по повторению волны, Гц
    double best = -1; int lag = 0;
    for (int k = 60; k < 800; ++k) { double r = 0, e = 1e-9; for (std::size_t i = 0; i < 4800; ++i) { const double a = s[(at + i) * 2], b = s[(at + i + std::size_t(k)) * 2]; r += a * b; e += (a * a + b * b) / 2; } if (r / e > best + .02) { best = r / e; lag = k; } }
    return 48000. / lag;
}
static std::vector<float> run(const core::Project &p, std::int64_t from, int n, int step = kBlock, double *ms = nullptr) {
    NoDust calm;
    Mixer m(true);
    m.setProject(p);
    std::vector<float> s(std::size_t(n) * 2);
    const auto t = std::chrono::steady_clock::now();
    for (int at = 0; at < n; at += step) m.mix(from + at, s.data() + at * 2, std::min(step, n - at));
    if (ms) *ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
    return s;
}

static void rules() {
    using namespace core;
    Project p;
    Track t = track(p, 1);
    Clip a = clip(p, 1, "r.wav", 0, 4), b = clip(p, 2, "r.wav", 4, 2);
    b.track = t.id; p.put(b);
    CHECK(placeOf(a, t).kind == Place::Plain && voiceOf(a, t).kind == Whose::Own && placeJoints(p, t.id).empty());
    t.place.kind = Place::Church; t.voice.kind = Whose::Robot;
    CHECK(placeOf(a, t).kind == Place::Church && voiceOf(a, t).kind == Whose::Robot);
    a.place.kind = Place::Radio; a.voice.kind = Whose::Own;
    CHECK(placeOf(a, t).kind == Place::Radio && voiceOf(a, t).kind == Whose::Own && !alters(voiceOf(a, t)));
    a.place.kind = Place::Plain;
    CHECK(placeOf(a, t).kind == Place::Plain);
    // Место внутри голоса — пока не выбрано своё
    t.place = {};
    a.place = {}; a.voice.kind = Whose::Demon;
    CHECK(placeOf(a, t).kind == Place::Room);
    a.place.kind = Place::Plain;
    CHECK(placeOf(a, t).kind == Place::Plain);
    a.place = {Place::Wall, 0, 15, 30, nullptr};
    CHECK(placeOf(a, t).kind == Place::Plain);
    // «Сила» и свои числа
    VoiceUse v{Whose::Monster, 50, true, false, {}};
    CHECK(tuneOf(v).pitch == -3.5 && !tuneOf(v).keep);
    v = {Whose::Double, 0, true, false, {}};
    CHECK(!alters(v));
    v = {Whose::Own, 100, true, true, {3, true, 0, 0, 0, 0}};
    CHECK(alters(v) && tuneOf(v).pitch == 3);
    // Стык: начальная длина, предел — половина короткого, шаг 0,1 с
    a.voice = {}; a.place.kind = Place::Wall; b.place.kind = Place::Corridor; p.put(a); p.put(b);
    auto j = placeJoints(p, t.id);
    CHECK(j.size() == 1 && j[0].left == a.id && j[0].at == 4 * kFlicks && j[0].length == kFlicks * 3 / 10 && j[0].most == kFlicks);
    CHECK(placeJoints(withJoint(p, a.id, kFlicks * 74 / 100), t.id)[0].length == kFlicks * 7 / 10);
    CHECK(placeJoints(withJoint(p, a.id, 9 * kFlicks), t.id)[0].length == kFlicks && placeJoints(withJoint(p, a.id, -5), t.id)[0].length == 0);
    Project q = p; { Clip c = b; c.start += kSample; q.put(c); }
    CHECK(placeJoints(q, t.id).empty());
    // Файл проекта: всё возвращается, обычное не пишется
    Clip c = a; c.place = {Place::Phone, 70, 40, 30, nullptr}; c.voice = {Whose::Demon, 80, true, true, {-6.5, true, 5, 40, 10, 12}}; c.placeJoint = kFlicks;
    Json out{Json::Object()}; { Fields f(out); c.fields(f); }
    Clip d; { Fields f(static_cast<const Json &>(out)); d.fields(f); }
    CHECK(d.place == c.place && d.voice == c.voice && d.placeJoint == c.placeJoint);
    Json plain{Json::Object()}; { Clip e; Fields f(plain); e.fields(f); }
    CHECK(plain["place"].isNull() && plain["voice"].isNull());
    // Разрез: место у обеих половин, стыка между ними нет
    Project r; Track rt = track(r, 1); Clip whole = clip(r, 1, "r.wav", 0, 4); whole.place.kind = Place::Hall; r.put(whole);
    cutPiece(r, whole.id, 2 * kFlicks);
    int halls = 0; r.each<Clip>([&](const Clip &x) { halls += x.place.kind == Place::Hall; });
    CHECK(halls == 2 && placeJoints(r, rt.id).empty());
}

// Где искать сцену и что при этом слушать
static void finding() {
    using namespace core;
    Project p;
    track(p, 1); track(p, 2);
    Track v; v.id = {1, 9}; v.type = 0; p.put(v);
    Clip dub = clip(p, 1, "dub.wav", 4, 3), film = clip(p, 2, "film.mp4", 0, 20), far_ = clip(p, 3, "far.mp4", 30, 5), pic = film;
    CHECK(!sceneAt(p, {dub.id}, 0));                                   // видео нет
    pic.id = {3, 9}; pic.track = v.id; film.link = pic.link = {7, 1}; p.put(pic); p.put(film);
    far_.track = film.track; far_.link = {7, 2}; pic.id = {3, 10}; pic.link = {7, 2}; pic.start = far_.start; pic.length = far_.length; p.put(pic); p.put(far_);
    const auto a = sceneAt(p, {dub.id}, 5 * kFlicks), b = sceneAt(p, {dub.id}, 0), c = sceneAt(p, {dub.id}, 33 * kFlicks);
    CHECK(a && a->clip == film.id && a->name == "film.mp4" && a->from == kFlicks && a->to == 9 * kFlicks);
    CHECK(b && b->from == 0 && b->to == 8 * kFlicks && c && c->clip == far_.id && c->from == 30 * kFlicks && c->to == 35 * kFlicks);
    SceneSound s; s.name = "film.mp4"; s.from = 2 * kFlicks; s.to = 5 * kFlicks;
    CHECK(sceneOf(p, s) && sceneOf(p, s)->clip == film.id);
    s.name = "other.mp4";
    CHECK(!sceneOf(p, s));
    // Сцена слушается как есть, даже если её выключили и поменяли голос; озвучка — без места
    film.off = true; film.voice.kind = Whose::Robot; film.place.kind = Place::Church; p.put(film);
    { Track t = *p.get<Track>(film.track); t.muted = true; p.put(t); }
    dub.place.kind = Place::Hall; dub.voice.kind = Whose::Child; p.put(dub);
    const Project h = hearScene(p, film.id), o = hearOwn(p, dub.id), y = hearOnly(p, {dub.id});
    int n = 0; h.each<Clip>([&](const Clip &) { ++n; });
    CHECK(n == 1 && !h.get<Clip>(film.id)->off && h.get<Clip>(film.id)->voice.kind == Whose::Auto && h.get<Clip>(film.id)->place.kind == Place::Auto && !h.get<Track>(film.track)->muted);
    CHECK(o.get<Clip>(dub.id)->voice.kind == Whose::Child && placeOf(*o.get<Clip>(dub.id), *o.get<Track>(dub.track)).kind == Place::Plain && !o.get<Clip>(film.id));
    CHECK(y.get<Track>(film.track)->muted && !y.get<Track>(dub.track)->muted && y.get<Clip>(pic.id));
    // В файле проекта — все числа
    SceneSound z{.65, .18, 8500, {6, -2, 0, -3, 3, 2, 6, 0}, -4.5, "film.mp4", 5, 9};
    Clip k = dub; k.place = {Place::Scene, 80, 15, 30, std::make_shared<const SceneSound>(z)};
    Json out{Json::Object()}; { Fields f(out); k.fields(f); }
    Clip d; { Fields f(static_cast<const Json &>(out)); d.fields(f); }
    CHECK(d.place == k.place && placeTail(d.place) == .65);
    PlaceUse broken{Place::Scene, 100, 15, 30, nullptr}; tidy(broken);
    CHECK(broken.kind == Place::Plain);
}

static void places() {
    using namespace core;
    wav("r.wav", speech(6, 130));
    Project p; Track t = track(p, 1); Clip c = clip(p, 1, "r.wav", 0, 4.5); c.in = 0; p.put(c);
    const int n = 9 * kRate;
    const auto was = run(p, 0, n);
    const double base = loud(was);
    { Project q = p; Track u = t; u.voice.kind = Whose::Own; u.place.kind = Place::Plain; q.put(u); CHECK(run(q, 0, n) == was); }
    double worst = 0;
    for (int i = int(Place::Radio); i < int(Place::Scene); ++i) {
        const Place k = Place(i);
        Project q = p; Clip d = c; d.place.kind = k; q.put(d);
        double ms = 0, jump = 0;
        const auto s = run(q, 0, n, kBlock, &ms);
        worst = std::max(worst, ms);
        const std::vector<float> body(s.begin(), s.begin() + 9 * kRate);
        const double l = loud(body) - base, same = differ(s, run(q, 0, n, 317)), late = differ(s, run(q, 3 * kRate, 3 * kRate, kBlock, &jump), std::size_t(3 * kRate));
        float peak = 0; for (const float x : s) peak = std::max(peak, std::abs(x));
        std::printf("  %-10s громкость %+5.1f, куски %6.1f, с середины %6.1f дБ, пик %.2f, %3.0f мс на 9 с\n", placeName(k), l, same, late, peak, ms);
        CHECK(same < -80);
        CHECK(late < (k == Place::Water || k == Place::God ? -6 : hasNoise(k) || k == Place::Megaphone ? -25 : -60));
        CHECK(k == Place::Far ? l > -16 && l < -9 : std::abs(l) < 3.5);
        CHECK(peak <= .8914f);
        const std::size_t end = std::size_t(4.5 * kRate);
        const double tail = placeTail(d.place);
        if (tail >= .8) CHECK(power(s, end, end + 4800) > -60 && power(s, end + std::size_t((tail + .3) * kRate), std::size_t(n)) < -70);
        if (!tail) CHECK(power(s, end + 4800, std::size_t(n)) < -90);
        // Громкость клипа: тише вдвое — тише вдвое всё, и хвост; помехи тоже
        Clip e = d; e.volume = .25; q.put(e);
        auto low = run(q, 0, 5 * kRate); for (float &x : low) x *= 4;
        CHECK(differ(std::vector<float>(s.begin(), s.begin() + 10 * kRate), low) < -20);
    }
    std::printf("  самое тяжёлое место: %.1f %% одного ядра\n", worst / 90);
    const auto at = [&](Place k, int strength = 100, int away = 30, int noisy = 0) { Project q = p; Clip d = c; d.place = {k, strength, noisy, away}; q.put(d); return run(q, 0, n); };
    CHECK(band(at(Place::Phone), 0, 250) < -25 && band(at(Place::Phone), 4500, 24000) < -35);
    CHECK(band(at(Place::Wall), 1200, 24000) < -20 && band(at(Place::Next), 1200, 24000) > band(at(Place::Wall), 1200, 24000) + 6);
    CHECK(differ(was, at(Place::Phone, 0)) < -100 && differ(was, at(Place::Phone, 20)) < differ(was, at(Place::Phone, 100)));
    // «Далеко»: больше отражений — громче хвост
    CHECK(power(at(Place::Church, 100, 100), 220000, 240000) > power(at(Place::Church, 100, 0), 220000, 240000) + 6);
    // Помехи: одинаковы каждый раз, 0 — чисто, в паузе слышны; у рации щелчок в конце
    CHECK(at(Place::Radio, 100, 30, 60) == at(Place::Radio, 100, 30, 60));
    CHECK(power(at(Place::Radio, 100, 30, 60), 59000, 71000) > power(at(Place::Radio), 59000, 71000) + 15);
    CHECK(power(at(Place::Walkie, 100, 30, 60), 210000, 215000) > power(at(Place::Radio, 100, 30, 60), 210000, 215000) + 6);
    // Место дорожки — у клипа без своего
    { Project q = p; Track u = t; u.place.kind = Place::Hall; q.put(u); auto x = at(Place::Hall); CHECK(run(q, 0, n) == x); }
}

static void joints() {
    using namespace core;
    wav("t.wav", tone(6, 220, .2, .2));
    Project p; Track t = track(p, 1); Clip a = clip(p, 1, "t.wav", 0, 6); a.place.kind = Place::Hall; p.put(a);
    const auto hall = run(p, 0, 5 * kRate);
    cutPiece(p, a.id, 3 * kFlicks);
    CHECK(differ(hall, run(p, 0, 5 * kRate)) < -60);                   // разрезали, не меняя, — звук прежний
    Id right; p.each<Clip>([&](const Clip &c) { if (c.start) right = c.id; });
    const auto step = [](const std::vector<float> &s, std::size_t from, std::size_t to) { double m = 0; for (std::size_t i = from + 1; i < to; ++i) m = std::max(m, double(std::abs(s[i * 2] - s[i * 2 - 2]))); return m; };
    const double usual = step(hall, 40000, 60000);
    Clip b = *p.get<Clip>(right); b.place.kind = Place::Plain; p.put(b);
    const auto soft = run(p, 0, 5 * kRate);
    CHECK(step(soft, 3 * kRate - 9600, 3 * kRate + 9600) < usual * 1.4);
    CHECK(differ(std::vector<float>(hall.begin(), hall.begin() + (3 * kRate - 7300) * 2), std::vector<float>(soft.begin(), soft.begin() + (3 * kRate - 7300) * 2)) < -60);
    // Голос не пропадает нигде
    double least = 0; for (std::size_t i = 3 * kRate - 9600; i < 3 * kRate + 9600; i += 480) least = std::min(least, power(soft, i, i + 480) - power(soft, 40000, 60000));
    std::printf("  стык: слабее всего %.1f дБ\n", least);
    CHECK(least > -4);
    // Резко: до разреза — только прежнее
    p = withJoint(p, a.id, 0);
    const auto hard = run(p, 0, 5 * kRate);
    CHECK(differ(std::vector<float>(hall.begin(), hall.begin() + (3 * kRate - 300) * 2), std::vector<float>(hard.begin(), hard.begin() + (3 * kRate - 300) * 2)) < -60);
    // Три места подряд, самые длинные переходы: доли вместе — единица
    Stay x{{}, 0, 48000, 0, 24000}, y{{}, 48000, 96000, 24000, 24000};
    double far_ = 0; for (std::int64_t i = 30000; i < 70000; ++i) far_ = std::max(far_, std::abs(x.share(i) + y.share(i) - 1));
    CHECK(far_ < 1e-9);
}

static void voices() {
    using namespace core;
    wav("v.wav", speech(5, 200));
    Project p; track(p, 1); Clip c = clip(p, 1, "v.wav", 0, 4.5);
    const int n = 5 * kRate;
    const auto was = run(p, 0, n);
    const auto with = [&](VoiceUse v, double *ms = nullptr) { Project q = p; Clip d = c; d.voice = v; d.place.kind = Place::Plain; q.put(d); return run(q, 0, n, kBlock, ms); };
    const std::size_t at = 96000 + 5000;
    const double tone0 = pitchOf(was, at);
    for (int i = int(Whose::Monster); i < kWhose; ++i) {
        const Whose k = Whose(i);
        double ms = 0;
        const auto s = with({k, 100, true, false, {}}, &ms);
        const double now = pitchOf(s, at), half = 12 * std::log2(now / tone0), l = loud(s) - loud(was);
        // Где слоги: огибающая не сдвинулась
        double best = -1e9; int shift = 0;
        for (int d = -40; d <= 40; ++d) { double r = 0; for (int f = 50; f < 430; ++f) { const auto e = [&](const std::vector<float> &z, int g) { return std::pow(10., power(z, std::size_t(g) * 480, std::size_t(g + 1) * 480) / 20); }; r += e(was, f) * e(s, f + d); } if (r > best) { best = r; shift = d; } }
        float peak = 0; for (const float x : s) peak = std::max(peak, std::abs(x));
        std::printf("  %-10s тон %5.1f Гц (%+.1f), громкость %+.1f, сдвиг %d мс, пик %.2f, %3.0f мс на 5 с\n", voiceName(k), now, half, l, shift * 10, peak, ms);
        CHECK(std::abs(l) < 3 && std::abs(shift) <= 2);
        const double want = voiceSet(k).pitch;
        if (k == Whose::Robot) CHECK(std::abs(now - 100) < 1.5);
        else if (k != Whose::Demon && k != Whose::Ghost && k != Whose::Double) CHECK(std::abs(half - want) < .6);
    }
    CHECK(with({Whose::Own, 100, true, false, {}}) == was && with({Whose::Monster, 0, true, false, {}}) == was);
    // Характер: горб речи около 550 Гц остаётся на месте или уезжает вместе с тоном
    const auto keep = with({Whose::Own, 100, true, true, {7, true, 0, 0, 0, 0}}), move = with({Whose::Own, 100, true, true, {7, false, 0, 0, 0, 0}});
    std::printf("  выше 700 Гц: было %.1f, с характером %.1f, без %.1f дБ\n", band(was, 700, 1200), band(keep, 700, 1200), band(move, 700, 1200));
    CHECK(band(move, 700, 1200) > band(keep, 700, 1200) + 2);
}

// «Как в сцене»: голос в известной комнате — и озвучка должна зазвучать так же. real — настоящий голос, вручную
static void scenes(const char *real, const char *other = nullptr) {
    using namespace core;
    std::vector<float> dry = speech(6, 150);
    if (real) { media::Sound f; if (f.open(core::fromUtf8(real)) == media::Fail::None) { dry.resize(8 * kRate * 2); f.read(0, dry.data(), 8 * kRate); } }
    wav("s.wav", dry);
    Project p; track(p, 1); Clip c = clip(p, 1, "s.wav", 0, double(dry.size() / 2) / kRate);
    const int n = int(dry.size() / 2);
    const auto mine = run(p, 0, n);
    const VoiceHeard own = hearVoice(mine);
    CHECK(own.speech && !hearVoice(std::vector<float>(96000 * 2)).speech);
    const auto began = std::chrono::steady_clock::now();
    const SceneEar ear(mine);
    std::printf("  примерка комнат: %.0f мс\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count());
    // В сцене говорит другой человек и другое
    std::vector<float> theirs = real ? dry : speech(6, 220);
    if (other) { media::Sound f; if (f.open(core::fromUtf8(other)) == media::Fail::None) { theirs.resize(8 * kRate * 2); f.read(0, theirs.data(), 8 * kRate); } }
    wav("o.wav", theirs);
    Clip o = clip(p, 1, "o.wav", 0, double(theirs.size() / 2) / kRate);
    p.put(c);
    const int m = int(theirs.size() / 2);
    for (const Place k : {Place::Plain, Place::Room, Place::Corridor, Place::Hall, Place::Church, Place::Phone, Place::Wall, Place::Far}) {
        const auto place = [&](const Clip &x, const PlaceUse &u) { Clip d = x; d.place = u; Project q = p; Media f = *q.get<Media>(x.media); f.path = core::toUtf8(dir / (&x == &o ? "o.wav" : "s.wav")); q.put(f); q.put(d); return run(q, 0, &x == &o ? m : n); };
        const auto scene = place(o, {k, 100, 0, 30, nullptr});
        const VoiceHeard was = hearVoice(scene);
        const auto t = std::chrono::steady_clock::now();
        const SceneMatch got = ear.match(scene);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
        const SceneSound s = got.sound;
        CHECK(got.scene && got.own);
        const auto done = place(c, {Place::Scene, 100, 15, 30, std::make_shared<const SceneSound>(s)});
        const VoiceHeard now = hearVoice(done);
        double tone = 0; for (std::size_t b = 1; b < 7; ++b) tone = std::max(tone, s.tone[b] <= -18 || s.tone[b] >= 6 ? 0 : std::abs(now.tone[b] - was.tone[b]));
        std::printf("  %-10s добавлено эхо %.2f с, доля %.2f, громкость %+.1f дБ; вышло врозь: громкость %+.1f, полосы до %.1f дБ; %.0f мс\n", placeName(k), s.room, s.wet, s.gain, now.lufs - was.lufs, tone, ms);
        CHECK(std::abs(now.lufs - was.lufs) < 2.5 && tone < 6);
        if (k == Place::Plain || k == Place::Phone) CHECK(s.wet <= .08);
        if (k == Place::Room) CHECK(s.room <= .65);
        if (k == Place::Hall) CHECK(s.room >= 1.2 && s.room <= 2.5 && s.wet >= .18 && s.wet <= .52);
        if (k == Place::Church) CHECK(s.room >= 2.4 && s.wet >= .25);
        if (k == Place::Phone) CHECK(s.tone[0] <= -12);
    }
}

// Правка во время воспроизведения: без провалов и щелчков, дальше — уже новое
static void live() {
    using namespace core;
    Project p; Track t = track(p, 1); Clip c = clip(p, 1, "t.wav", 0, 6); c.place.kind = Place::Church; p.put(c);
    Mixer m;
    m.setProject(p);
    std::vector<float> s(5 * kRate * 2);
    double slow = 0;
    for (int at = 0; at < 5 * kRate; at += kBlock) {
        if (at > kRate && at % 4800 == 0) {                            // 10 правок в секунду
            Clip d = c; d.volume = at > 3 * kRate ? .5 : 1 - .5 * (at - kRate) / (2. * kRate); p.put(d);
            m.setProject(p);
        }
        const int back = at > kRate && at % 4800 == 0 ? 960 : 0;       // просмотр возвращается чуть назад
        const auto b = std::chrono::steady_clock::now();
        m.mix(at - back, s.data() + (at - back) * 2, kBlock + back);
        if (at > kRate) slow = std::max(slow, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - b).count());
    }
    std::printf("  правка на ходу: самый долгий кусок %.1f мс\n", slow);
    double step = 0, usual = 0;
    for (std::size_t i = 24001; i < 5 * kRate; ++i) { const double d = std::abs(s[i * 2] - s[i * 2 - 2]); (i < 48000 ? usual : step) = std::max(i < 48000 ? usual : step, d); }
    CHECK(step < usual * 1.5);
    CHECK(std::abs(power(s, 4 * kRate + 24000, 5 * kRate) - power(s, 30000, 48000) + 6) < 2.5);
    // Правка другой дорожки этой не касается
    Mixer x, y;
    x.setProject(p); y.setProject(p);
    std::vector<float> a(48000 * 2), b(48000 * 2);
    for (int at = 0; at < 48000; at += kBlock) { if (at == 24000) { Project q = p; track(q, 7); y.setProject(q); } x.mix(at, a.data() + at * 2, kBlock); y.mix(at, b.data() + at * 2, kBlock); }
    CHECK(a == b);
}

int main(int argc, char **argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    dir = fs::temp_directory_path() / ("las_place_" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    if (argc > 1) scenes(argv[1], argc > 2 ? argv[2] : nullptr); else { rules(); finding(); places(); joints(); voices(); live(); scenes(nullptr); }
    std::error_code e;
    fs::remove_all(dir, e);
    std::printf("Места и голоса: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
