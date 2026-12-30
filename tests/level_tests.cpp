// Громкость клипа: децибелы, линия с точками, вход и выход, баланс, «только эта», хранение.
#include "sequence.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#ifdef _WIN32
#include <windows.h>
#endif

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace core;
static constexpr std::int64_t kSample = kFlicks / 48000;
static constexpr double kNone = -std::numeric_limits<double>::infinity();
static bool close(double a, double b, double e = 1e-6) { return std::abs(a - b) <= e; }

static Clip clip(double seconds) { Clip c; c.id = {3, 1}; c.track = {1, 1}; c.media = {2, 1}; c.length = std::int64_t(seconds * 48000) * kSample; return c; }
static std::vector<float> gains(const Clip &c, int block = 480) {
    const int n = int(c.length / kSample);
    std::vector<float> s(std::size_t(n) * 2, 1.f), r;
    const ClipLevel l(c);
    for (int i = 0; i < n; i += block) l.apply(i, s.data() + i * 2, std::min(block, n - i));
    bool both = true;
    for (int i = 0; i < n; ++i) { both &= s[std::size_t(i) * 2] == s[std::size_t(i) * 2 + 1]; r.push_back(s[std::size_t(i) * 2]); }
    CHECK(both);
    return r;
}

static void decibel() {
    CHECK(sliderDb(.75) > -.01 && close(sliderDb(.75), 12 + 96 * std::log10(.75)) && close(sliderDb(1), 12) && sliderDb(0) == kNone && sliderDb(.06) == kNone);
    for (double db = -99.5; db <= 12; db += .5) CHECK(close(sliderDb(sliderPlace(db)), db, 1e-9) && close(decibels(gainOf(db)), db, 1e-9));
    CHECK(gainOf(kNone) == 0 && gainOf(-100.1) == 0 && gainOf(-100) > 0 && decibels(0) == kNone && decibels(1e-6) == kNone && decibels(1) == 0 && sliderPlace(kNone) == 0);
    CHECK(raised(kNone, 50) == kNone && raised(-90, -20) == kNone && raised(5, 20) == 12 && raised(-3, 1) == -2);
}

static void fades() {
    CHECK(fadeGain(.5, Fade::Even) == .5 && close(fadeGain(.5, Fade::Smooth), std::sqrt(.5)) && fadeGain(.5, Fade::Fast) == .75 && fadeGain(.5, Fade::Slow) == .25);
    for (const Fade f : {Fade::Smooth, Fade::Even, Fade::Fast, Fade::Slow, Fade::Soft, Fade::Muffled, Fade::Echo, Fade::Tape}) CHECK(close(fadeGain(0, f), 0) && close(fadeGain(1, f), 1) && close(fadeGain(7, f), 1));
    Clip c = clip(1);
    newFades(c);
    CHECK(c.fadeIn == kFlicks / 100 && c.fadeOut == kFlicks / 100);
    const auto g = gains(c);
    CHECK(g[0] < .01f && g[479] > .999f && g[480] == 1 && g[47519] == 1 && g[47520] > .999f && g[47999] < .01f);
    bool mirror = true;                                    // вход и выход — зеркало друг друга
    for (std::size_t i = 0; i < 480; ++i) mirror &= g[i] == g[47999 - i];
    CHECK(mirror && close(g[239], std::sin(239.5 / 480 * 3.14159265358979 / 2), 1e-6));
    // Не помещаются — оба короче в одной доле; хранится прежнее, пока не подрезали насовсем
    c.fadeIn = 3 * kFlicks; c.fadeOut = kFlicks;
    Fades f = fadesOf(c);
    CHECK(close(double(f.in), .75 * kFlicks, 2) && f.in + f.out == c.length && c.fadeIn == 3 * kFlicks);
    c.length = 4 * kFlicks;
    f = fadesOf(c);
    CHECK(f.in == 3 * kFlicks && f.out == kFlicks);
    c.length = kFlicks;
    fitFades(c);
    CHECK(c.fadeIn + c.fadeOut == kFlicks);
    c.fadeIn = c.fadeOut = INT64_MAX;
    f = fadesOf(c);
    CHECK(f.in >= 0 && f.out >= 0 && f.in + f.out == c.length);
    c.fadeIn = -5; c.fadeOut = 0;
    CHECK(fadesOf(c).in == 0);
    Clip tiny = clip(.01);                                 // короче 20 мс — по половине
    newFades(tiny);
    CHECK(tiny.fadeIn == tiny.length / 2 && tiny.fadeOut == tiny.length / 2);
    tiny = clip(1);
    tiny.fadeIn = kFlicks / 2;                             // разрез: 10 мс только у места разреза
    newFades(tiny, false, true);
    CHECK(tiny.fadeIn == kFlicks / 2 && tiny.fadeOut == kFlicks / 100);
    tiny.length = 0;
    fitFades(tiny);
    CHECK(tiny.fadeIn == 0 && tiny.fadeOut == 0);
}

static void line() {
    Clip c = clip(2);
    c.volume = gainOf(-6);
    CHECK(close(gains(c)[100], gainOf(-6)));
    c.levels = {{24000, 0}, {48000, -12}, {72000, 6}};
    auto g = gains(c);
    CHECK(close(g[0], gainOf(-6)) && close(g[24000], gainOf(-6)) && close(g[36000], gainOf(-12)) && close(g[48000], gainOf(-18)) && close(g[60000], gainOf(-9)) && close(g[72000], 1) && close(g[95999], 1));
    for (const int block : {1, 333, 48000}) { const auto o = gains(c, block); CHECK(o == g); }     // от размера кусков не зависит
    // Формы
    for (const Ease e : {Ease::Smooth, Ease::In, Ease::Out}) {
        c.levels[0].ease = e;
        CHECK(close(gains(c)[30000], gainOf(-6 - 12 * easing(.25, e)), 1e-6));
    }
    // Скачком — за последние 5 мс
    c.levels[0].ease = Ease::Hold;
    g = gains(c);
    CHECK(close(g[47759], gainOf(-6)) && close(g[47760], gainOf(-6)) && close(g[47880], (gainOf(-6) + gainOf(-18)) / 2) && close(g[48000], gainOf(-18)));
    double step = 0;
    for (std::size_t i = 47000; i < 48000; ++i) step = std::max(step, double(std::abs(g[i + 1] - g[i])));
    CHECK(step < .002);
    c.levels = {{100, 0, Ease::Hold}, {200, kNone}};       // отрезок короче 5 мс — за всю длину
    g = gains(c);
    CHECK(close(g[150], gainOf(-6) / 2, 1e-6) && g[200] == 0 && g[50000] == 0);
    // Точка на −∞ — по амплитуде
    c.levels = {{0, 0}, {48000, kNone}, {96000, 0}};
    g = gains(c);
    CHECK(close(g[24000], gainOf(-6) / 2, 1e-6) && g[48000] == 0 && close(g[72000], gainOf(-6) / 2, 1e-6));
    c.levels[1].db = -95;                                  // сумма ниже −100 — тоже тишина
    CHECK(gains(c)[48000] == 0);
    c.volume = 0;                                          // клип молчит при любой линии
    c.levels = {{0, 50}, {10, 90}};
    g = gains(c);
    CHECK(g[0] == 0 && g[5] == 0 && g[90000] == 0);
    c.volume = gainOf(6);                                  // выше +12 усиление не обрезается
    c.levels = {{0, 12}};
    CHECK(close(gains(c)[7], gainOf(18), 1e-5));

    // Точка держится за место в звуке: подрезка, скорость, назад
    c = clip(1);
    c.levels = {{48000, 0}, {96000, -20}};
    c.in = kFlicks;                                        // точки 1 и 2 с файла; клип с 1-й
    CHECK(close(gains(c)[24000], gainOf(-10)));
    c.in = kFlicks * 3 / 2;                                // левая точка за краем: уровень считается и по ней
    CHECK(close(gains(c)[0], gainOf(-10)) && close(gains(c)[24000], gainOf(-20)));
    c.in = kFlicks; c.speedNum = 1; c.speedDen = 2; c.length = 2 * kFlicks;
    CHECK(close(gains(c)[48000], gainOf(-10)));
    c.reversed = true;
    CHECK(close(gains(c)[0], gainOf(-20), 1e-4) && close(gains(c)[48000], gainOf(-10), 1e-4) && close(gains(c)[95999], 1, 1e-4));
    c.reversed = false; c.speedNum = 3; c.speedDen = 1; c.length = kFlicks / 3;
    c.levels[0].ease = Ease::Hold;                         // 5 мс — таймлайна, а не файла
    CHECK(close(gains(c)[15759], 1) && close(gains(c)[15880], (1 + .1) / 2, 1e-3));

    // Разрез: обе половины со всеми точками звучат как целый
    Clip whole = clip(2), left = whole, right = whole;
    whole.levels = left.levels = right.levels = {{10000, 3, Ease::Smooth}, {90000, -30, Ease::Out}, {95000, 0}};
    left.length = kFlicks;
    right.start = right.in = kFlicks;
    right.length = kFlicks;
    const auto w = gains(whole), a = gains(left), b = gains(right);
    double worst = 0;
    for (std::size_t i = 0; i < 48000; ++i) worst = std::max({worst, double(std::abs(w[i] - a[i])), double(std::abs(w[48000 + i] - b[i]))});
    CHECK(worst < 1e-6);
}

static void edits() {
    Clip c = clip(2);
    c.volume = gainOf(-6);
    CHECK(addPoint(c, 48000) == 0 && close(c.levels[0].db, 0, 1e-9) && addPoint(c, 48000) == 0 && c.levels.size() == 1);
    movePoint(c, 0, 48000, -26);
    CHECK(close(c.levels[0].db, -20, 1e-9));
    CHECK(addPoint(c, 24000) == 0 && addPoint(c, 90000) == 2 && close(c.levels[2].db, -20, 1e-9));
    movePoint(c, 2, 90000, 0);
    const auto before = gains(c);
    const int n = addPoint(c, 70000);                      // на линию: звук тот же
    CHECK(n == 2 && close(c.levels[2].db, -20 + 26 * 22. / 42, 1e-6));
    const auto after = gains(c);
    double worst = 0;
    for (std::size_t i = 0; i < before.size(); ++i) worst = std::max(worst, double(std::abs(before[i] - after[i])));
    CHECK(worst < 1e-5);
    movePoint(c, 2, 999999, 50);                           // не дальше соседней, не громче +12
    CHECK(c.levels[2].at == 89999 && close(c.levels[2].db, 18, 1e-9));
    movePoint(c, 2, -5, -150);
    CHECK(c.levels[2].at == 48001 && c.levels[2].db == kNone);
    movePoint(c, 0, -500, -6);
    CHECK(c.levels[0].at == 0);                            // край клипа
    movePoint(c, 3, 999999, 0);
    CHECK(c.levels[3].at == 96000);
    raisePoints(c, 1, 2, 4);                               // отрезок: −∞ остаётся
    CHECK(close(c.levels[1].db, -16, 1e-9) && c.levels[2].db == kNone);
    raiseClip(c, -4);
    CHECK(close(decibels(c.volume), -10, 1e-9) && close(c.levels[1].db, -16, 1e-9));
    raiseClip(c, 100);
    CHECK(close(decibels(c.volume), 12, 1e-9));
    raiseClip(c, -200);
    CHECK(c.volume == 0 && addPoint(c, 777) == -1);
    const Levels was = c.levels;
    movePoint(c, 0, 5, 0);
    raisePoints(c, 0, 3, 5);
    raiseClip(c, 50);
    CHECK(c.levels == was && c.volume == 0);
}

static void project() {
    Project p;
    const auto track = [&](int n, bool muted, bool solo) { Track t; t.id = {1, std::uint64_t(n)}; t.type = 1; t.order = n; t.muted = muted; t.solo = solo; p.put(t); return t; };
    const auto heard = [&](bool film = false) { const Audible a(p, film); int r = 0; for (int n = 1; n <= 3; ++n) r = r * 10 + a(*p.get<Track>({1, std::uint64_t(n)})); return r; };
    track(1, false, false); track(2, true, false); track(3, false, false);
    CHECK(heard() == 101);
    track(1, false, true);
    CHECK(heard() == 100 && heard(true) == 101);
    track(2, true, true);                                  // «без звука» сильнее
    CHECK(heard() == 100);
    track(3, false, true);
    CHECK(heard() == 101);
    float l, r;
    balanceGains(0, l, r); CHECK(l == 1 && r == 1);
    balanceGains(30, l, r); CHECK(close(l, .7) && r == 1);
    balanceGains(-100, l, r); CHECK(l == 1 && r == 0);

    // Хранение: запись и чтение без потерь; у старого проекта — обычные значения
    Clip c = clip(2);
    c.volume = gainOf(-3.5);
    c.levels = {{-7, kNone, Ease::Hold}, {5, -3.3}, {1'000'000'000'000, 1 / 3., Ease::Out}};
    c.fadeIn = 12345; c.fadeOut = 678; c.fadeInShape = Fade::Slow; c.fadeOutShape = Fade::Even;
    c.channels = Channels::Mono; c.stream = 2; c.off = true;
    Json j;
    CHECK(Json::parse(c.json().dump(), j));
    const auto o = std::static_pointer_cast<const Clip>(readObject(Kind::Clip, j));
    CHECK(o->levels == c.levels && o->volume == c.volume && o->fadeIn == 12345 && o->fadeOut == 678 && o->fadeInShape == Fade::Slow && o->fadeOutShape == Fade::Even && o->channels == Channels::Mono && o->stream == 2 && o->off);
    CHECK(std::round(decibels(o->volume) * 10) == -35);
    Track t = track(1, false, true);
    t.balance = -30; t.volume = 2;
    const auto t2 = std::static_pointer_cast<const Track>(readObject(Kind::Track, t.json()));
    CHECK(t2->solo && t2->balance == -30 && t2->volume == 2);
    ProjectSettings s;
    s.volume = .5;
    CHECK(std::static_pointer_cast<const ProjectSettings>(readObject(Kind::Settings, s.json()))->volume == .5);
    CHECK(Json::parse(R"({"id":"00000000000000030000000000000001","length":5,"levels":[[9,1,77],[3,2],[9,4],[1],"x"],"fadeInShape":99,"channels":-4})", j));
    const auto old = std::static_pointer_cast<const Clip>(readObject(Kind::Clip, j));
    CHECK(old && old->volume == 1 && old->fadeIn == 0 && !old->off && old->levels.size() == 2 && old->levels[0].at == 3 && old->levels[1].db == 1 && old->fadeInShape == Fade::Tape && old->channels == Channels::Both);

    // Выключенный клип не слышен и на выключенной дорожке не показывается; дорожки без звука — только по просьбе
    Project q;
    Media m; m.id = {2, 1}; m.type = 1; q.put(m);
    t.id = {1, 1}; t.muted = true; q.put(t);
    c.off = false; q.put(c);
    CHECK(soundsIn(q, 0, kFlicks).empty() && soundsIn(q, 0, kFlicks, true).size() == 1);
    c.off = true; q.put(c);
    CHECK(soundsIn(q, 0, kFlicks, true).empty());

    // Новые клипы: 10 мс у звука, у картинки в кадре — ничего
    NewFile f;
    f.media.type = int(MediaType::Video); f.media.path = "a"; f.media.duration = 3 * kFlicks; f.fpsNum = 30; f.width = f.height = 100; f.sound = true;
    NewFile g;
    g.media.type = int(MediaType::Audio); g.media.path = "b"; g.media.duration = kFlicks / 100;
    const NewFile files[]{f, g};
    const Project added = addFiles({}, files, 0).project;
    int sounds = 0;
    added.each<Clip>([&](const Clip &x) {
        const bool audio = added.get<Track>(x.track)->type == int(TrackType::Audio);
        sounds += audio;
        CHECK(x.fadeIn == (audio ? std::min(kFlicks / 100, x.length / 2) : 0) && x.fadeOut == x.fadeIn);
    });
    CHECK(sounds == 2);
}

static void speed() {
    Clip c = clip(20);
    for (int i = 0; i < 200; ++i) c.levels.push_back({i * 4800, i % 2 ? -10. : 0., Ease(i % 5)});
    newFades(c);
    const auto t = std::chrono::steady_clock::now();
    const auto g = gains(c);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count() / 20;
    std::printf("  линия с точками: 1 с звука — %.2f мс\n", ms);
    CHECK(g.size() == 960000);
#ifdef NDEBUG
    CHECK(ms < 10);
#endif
}

int main() {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
    decibel();
    fades();
    line();
    edits();
    project();
    speed();
    std::printf("Громкость клипа: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
