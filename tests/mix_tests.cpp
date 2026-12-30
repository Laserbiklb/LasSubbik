// Сведение: дорожки, баланс, каналы, общий выход, правки на ходу, уровни; громкость LUFS сверяется с FFmpeg.
#include "cross.h"
#include "transport.h"
#include "fit.h"
#include "files.h"
#include "compound.h"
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
static bool close(double a, double b, double e = 1e-5) { return std::abs(a - b) <= e; }
static bool ffmpeg(const std::string &args, std::string *said = nullptr) {     // said — что программа написала
    const std::string line = "\"" LAS_FFMPEG_EXE "\" -hide_banner -nostats -y " + args;
    std::wstring w(line.begin(), line.end());
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    const HANDLE log = CreateFileW((dir / "log.txt").c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, 0, nullptr);
    STARTUPINFOW si{sizeof si};
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = si.hStdError = log;
    PROCESS_INFORMATION pi{};
    DWORD code = 1;
    if (CreateProcessW(nullptr, w.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, dir.c_str(), &si, &pi)) {
        if (WaitForSingleObject(pi.hProcess, 60000) == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code); else TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
    CloseHandle(log);
    if (said) core::readFile(dir / "log.txt", *said);
    return code == 0;
}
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
static std::vector<float> mixed(const core::Project &p, int n, std::vector<TrackPeak> *peaks = nullptr, bool film = false) {
    Mixer m(film);
    m.setProject(p);
    std::vector<float> s(std::size_t(n) * 2);
    m.mix(0, s.data(), n, peaks);
    return s;
}

// Баланс — эффект куска
static void lean(core::Clip &c, double v) { c.sounds.clear(); if (v) { core::addSound(c.sounds, core::SoundFx::Balance); c.sounds.back().v[0] = v; } }

// Два ровных звука: 0,5 слева и 0,25 справа; 0,125 и 0,125
static void tracks() {
    std::vector<float> a, b;
    for (int i = 0; i < 2 * kRate; ++i) { a.push_back(.5f); a.push_back(.25f); b.push_back(.125f); b.push_back(.125f); }
    wav("a.wav", a);
    wav("b.wav", b);
    core::Project p;
    core::Track one = track(p, 1), two = track(p, 2);
    core::Clip c = clip(p, 1, "a.wav", 0, 2);
    clip(p, 2, "b.wav", 0, 2);
    const auto is = [&](double l, double r, bool film = false) { const auto s = mixed(p, 1000, nullptr, film); const bool ok = close(s[1000], l) && close(s[1001], r); if (!ok) std::printf("      вышло %.4f %.4f, ждали %.4f %.4f\n", s[1000], s[1001], l, r); return ok; };
    CHECK(is(.625, .375));
    lean(c, 40); p.put(c);
    CHECK(is(.3 + .125, .375));
    lean(c, -100); p.put(c); one.volume = 2; p.put(one);
    CHECK(is(1.125, .125));                                    // громче 0 дБ внутри не обрезается
    std::vector<TrackPeak> peaks;
    two.muted = true; p.put(two);
    mixed(p, 1000, &peaks);
    CHECK(is(1, 0) && peaks.size() == 2 && close(peaks[0].left + peaks[1].left, 1.125) && close(peaks[0].right + peaks[1].right, .125));     // уровень выключенной виден
    two.muted = false; two.solo = true; p.put(two);
    CHECK(is(.125, .125) && is(1.125, .125, true));            // в ролик идут обе
    two.solo = false; p.put(two);
    core::ProjectSettings s = *p.settings();
    s.volume = .5; p.put(s);
    CHECK(is(.5625, .0625));
    s.volume = 1; p.put(s);
    lean(c, 0); p.put(c); one.volume = 1; two.muted = true; p.put(one); p.put(two);
    for (const auto &[ch, l, r] : {std::tuple{core::Channels::Left, .5, .5}, {core::Channels::Right, .25, .25}, {core::Channels::Mono, .375, .375}, {core::Channels::Center, .5, .25}, {core::Channels::Both, .5, .25}}) { c.channels = ch; p.put(c); CHECK(is(l, r)); }
    c.off = true; p.put(c);
    CHECK(is(0, 0));
}

// Перекрёстное затухание: громкость по мощности, без провала и щелчка
static void crossing() {
    std::vector<float> a, b;
    for (int i = 0; i < 2 * kRate; ++i) { a.push_back(.5f); a.push_back(.5f); b.push_back(.25f); b.push_back(.25f); }
    wav("левый.wav", a);
    wav("правый.wav", b);
    core::Project p;
    track(p, 1); track(p, 2);
    clip(p, 1, "левый.wav", 0, 1);
    core::Clip c = clip(p, 2, "правый.wav", .5, 1);
    c.track = {1, 1}; p.put(c);
    CHECK(core::crossOver(p, {3, 1}, {3, 2}));
    for (const bool film : {false, true}) {
        const auto s = mixed(p, 72000, nullptr, film);
        const auto at = [&](double t) { return double(s[std::size_t(t * kRate) * 2]); };
        const double half = std::sqrt(.5);
        CHECK(close(at(.3), .5, 1e-3) && close(at(.75), (.5 + .25) * half, 2e-3) && close(at(1.2), .25, 1e-3));
        CHECK(at(.6) > .5 && at(.9) > .25 && at(.9) < at(.75));
        double jump = 0;
        for (std::size_t i = std::size_t(.1 * kRate); i < std::size_t(1.4 * kRate); ++i) jump = std::max(jump, double(std::abs(s[i * 2] - s[i * 2 - 2])));
        CHECK(jump < .001);
    }
}

// Каналы 5.1 и вторая дорожка файла
static void files() {
    std::vector<float> s;                                      // FL FR FC LFE BL BR: у каждого своё число
    for (int i = 0; i < 2 * kRate; ++i) for (const float v : {.1f, .2f, .3f, .4f, .05f, .06f}) s.push_back(v);
    wav("six.wav", s, 6);
    CHECK(ffmpeg("-i six.wav -af \"pan=5.1|c0=c0|c1=c1|c2=c2|c3=c3|c4=c4|c5=c5\" -c:a pcm_f32le wide.wav"));
    CHECK(ffmpeg("-i a.wav -i b.wav -map 0:a -map 1:a -c:a pcm_f32le two.mkv"));
    core::Project p;
    track(p, 1);
    core::Clip c = clip(p, 1, "wide.wav", 0, 2);
    const auto at = [&] { const auto r = mixed(p, 4800); return std::pair<double, double>{r[8000], r[8001]}; };
    auto v = at();
    std::printf("  5.1 в стерео: %.4f %.4f\n", v.first, v.second);
    // Центр −3 дБ, задние −3 дБ, низкочастотный не идёт
    const double half = std::sqrt(.5);
    CHECK(close(v.first, .1 + half * .3 + half * .05, 1e-3) && close(v.second, .2 + half * .3 + half * .06, 1e-3));
    c.channels = core::Channels::Center; p.put(c);
    v = at();
    CHECK(close(v.first, .3, 1e-3) && close(v.second, .3, 1e-3));
    c = clip(p, 1, "two.mkv", 0, 2);
    v = at();
    CHECK(close(v.first, .5) && close(v.second, .25));
    c.stream = 2; p.put(c);
    v = at();
    CHECK(close(v.first, .125) && close(v.second, .125));
    c.stream = 9; p.put(c);                                    // такой нет — главная
    CHECK(close(at().first, .5));
    // Смена дорожки файла и каналов на ходу
    Mixer m;
    c.stream = 1; p.put(c);
    m.setProject(p);
    std::vector<float> x(960);
    m.mix(0, x.data(), 480);
    CHECK(close(x[900], .5));
    c.stream = 2; p.put(c);
    m.setProject(p);
    m.mix(480, x.data(), 480);
    CHECK(close(x[900], .125));
}

static std::optional<double> number(const std::string &text, const char *after) {
    const std::size_t from = text.rfind("Summary:");
    const std::size_t at = from == std::string::npos ? from : text.find(after, from);
    return at == std::string::npos ? std::optional<double>() : std::atof(text.c_str() + at + std::strlen(after));
}

static void loudness() {
    // Опорные из стандарта: 997 Гц, 0 дБ в одном канале — −3,01; оба по −23 дБ — −23
    const auto of = [](const std::vector<float> &s, bool truePeak = false) { Loudness l(truePeak); for (std::size_t i = 0; i < s.size(); i += 2 * 777) l.add(s.data() + i, int(std::min<std::size_t>(777, (s.size() - i) / 2))); return l; };
    CHECK(close(of(tone(5, 997, 1, 0)).whole().value_or(0), -3.01, .02));
    const Loudness flat = of(tone(5, 997, core::gainOf(-23), core::gainOf(-23)));
    CHECK(close(flat.whole().value_or(0), -23, .03) && close(flat.now().value_or(0), -23, .03));
    // Проверочный сигнал EBU 3341 № 3: −36 10 с, −23 60 с, −36 10 с → −23; № 4 с тишиной −72; № 5
    const auto steps = [&](std::vector<std::pair<double, double>> v) { std::vector<float> all; for (const auto &[db, sec] : v) { const auto t = tone(sec, 1000, std::pow(10, db / 20), std::pow(10, db / 20)); all.insert(all.end(), t.begin(), t.end()); } return of(all).whole().value_or(0); };
    CHECK(close(steps({{-36, 10}, {-23, 60}, {-36, 10}}), -23, .1));
    CHECK(close(steps({{-72, 10}, {-36, 10}, {-23, 60}, {-36, 10}, {-72, 10}}), -23, .1));
    CHECK(close(steps({{-26, 20}, {-20, 20.1}, {-26, 20}}), -23, .1));
    // Мало, тихо, тишина — числа нет
    CHECK(!of(tone(.39, 997, 1, 1)).now() && !of(tone(.39, 997, 1, 1)).whole() && of(tone(.41, 997, 1, 1)).now());
    CHECK(!of(tone(5, 997, 1e-4, 1e-4)).whole() && !of(std::vector<float>(480000)).whole() && !of(std::vector<float>(480000)).now());
    // «Сейчас» забывает то, что было раньше 3 секунд
    auto s = tone(5, 997, 1, 1);
    const auto quiet = tone(3, 997, .1, .1);
    s.insert(s.end(), quiet.begin(), quiet.end());
    CHECK(close(of(s).now().value_or(0), -20, .1));
    // Пик между отсчётами: четверть частоты со сдвигом 45° — отсчёты по 0,707, на деле 1
    std::vector<float> q;
    for (int i = 0; i < kRate; ++i) { const float v = float(std::sin(kPi / 2 * i + kPi / 4) * std::min(1., i / 4800.)); q.push_back(v); q.push_back(v); }
    const Loudness l = of(q, true);
    CHECK(close(l.peak(), std::sqrt(.5), 1e-3) && close(core::decibels(l.truePeak()), 0, .2));

    // Живой звук с тихими местами: сверка с FFmpeg
    std::mt19937 g(5);
    std::normal_distribution<float> noise(0, .2f);
    std::vector<float> live;
    double slow = 0;
    for (int i = 0; i < 40 * kRate; ++i) {
        const double t = double(i) / kRate, loud = t < 8 ? .05 : t < 20 ? .7 : t < 24 ? .001 : .3 * (1.2 + std::sin(t));
        slow += (double(noise(g)) - slow) * .2;
        live.push_back(float(loud * (slow * 2 + .2 * std::sin(t * 900))));
        live.push_back(float(loud * (slow + .3 * std::sin(t * 9000))));
    }
    wav("live.wav", live);
    std::string said;
    CHECK(ffmpeg("-i live.wav -af ebur128=peak=true -f null -", &said));
    const auto theirs = number(said, "I:"), peak = number(said, "Peak:");
    const auto t0 = std::chrono::steady_clock::now();
    const Loudness mine = of(live, true);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 40;
    std::printf("  живой звук: %.2f LUFS, пик %.2f дБ; FFmpeg — %.1f и %.1f; 1 с звука — %.2f мс\n", mine.whole().value_or(0), core::decibels(mine.truePeak()), theirs.value_or(0), peak.value_or(0), ms);
    CHECK(theirs && peak && close(mine.whole().value_or(0), *theirs, .1) && close(core::decibels(mine.truePeak()), *peak, .2));

    // «Измерить весь ролик»: проект целиком, отрезок, остановка; «только эта» не мешает
    core::Project p;
    track(p, 1);
    core::Track other = track(p, 2);
    other.solo = true; p.put(other);
    clip(p, 1, "live.wav", 0, 40);
    double last = 0;
    bool grows = true;
    const auto t1 = std::chrono::steady_clock::now();
    const Measured all = measure(p, 0, 40 * kFlicks, {}, [&](double v) { grows &= v > last; last = v; });
    std::printf("  весь ролик, 40 с: %.0f мс\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count());
    CHECK(all.lufs && close(*all.lufs, *mine.whole(), 1e-6) && all.truePeak == mine.truePeak() && grows && last == 1);
    const Measured part = measure(p, 21 * kFlicks, 23 * kFlicks);
    CHECK(part.lufs && *part.lufs < -50);
    std::stop_source stop;
    CHECK(measure(p, 0, 40 * kFlicks, stop.get_token(), [&](double v) { if (v > .1) stop.request_stop(); }).stopped);
    CHECK(!measure(core::Project(), 0, 5 * kFlicks).lufs && !measure(p, 0, 0).lufs);
}

struct Hand : Output {                                         // тест сам берёт отсчёты и двигает часы
    Fill fill;
    bool on = false;
    double heard = 0;
    std::vector<float> all;
    std::mutex m;
    void start(Fill f) override { std::lock_guard g(m); fill = std::move(f); all.clear(); heard = 0; on = true; }
    void stop() override { std::lock_guard g(m); on = false; }
    double position() const override { return heard; }
    std::string text() const override { return "проверка"; }
    void pull(int n) { std::lock_guard g(m); if (!on) return; const std::size_t at = all.size(); all.resize(at + std::size_t(n) * 2); fill(all.data() + at, n); heard = double(all.size() / 2); }
};
template <class F> static bool until(F f, int ms = 10000) {
    for (const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms); std::chrono::steady_clock::now() < end; Sleep(1)) if (f()) return true;
    return false;
}

static void live() {
    std::vector<float> flat;
    for (int i = 0; i < 20 * kRate; ++i) { flat.push_back(.5f); flat.push_back(.5f); }
    wav("flat.wav", flat);
    wav("tone.wav", tone(20, 440, .5, .5));
    auto out = std::make_unique<Hand>();
    Hand &h = *out;
    Transport t(std::move(out));
    core::Project p;
    core::Track tr = track(p, 1);
    clip(p, 1, "flat.wav", 0, 20);
    t.setProject(p);
    t.play(0);
    CHECK(until([&] { return h.on; }));
    // Одна правка: плавно за 10 мс, не позже 100 мс
    for (int i = 0; i < 20; ++i) { h.pull(480); Sleep(5); }
    tr.volume = .2; p.put(tr);
    t.setProject(p);
    Sleep(60);
    std::size_t was = h.all.size() / 2;
    for (int i = 0; i < 20; ++i) { h.pull(480); Sleep(5); }
    const auto left = [&](std::size_t i) { return double(h.all[i * 2]); };
    std::size_t first = 0, end = 0;
    double step = 0;
    for (std::size_t i = was; i < h.all.size() / 2; ++i) {
        if (!first && left(i) < .5 - 1e-6) first = i;
        if (!end && close(left(i), .1)) end = i;
        step = std::max(step, std::abs(left(i) - left(i - 1)));
    }
    std::printf("  правка слышна через %.0f мс, длится %.1f мс\n", double(first - was) / 48, double(end - first + 1) / 48);
    CHECK(first && first - was <= 4800 && end - first + 1 >= 470 && end - first + 1 <= 481 && step < .4 / 480 * 1.02);
    // Тяга ползунка: правка на каждый кадр, 60 раз в секунду, на разных скоростях просмотра — ни щелчка, ни провала
    for (const double rate : {1., 1.5}) {
        t.setRate(rate);
        for (int i = 0; i < 30; ++i) { h.pull(480); Sleep(3); }
        was = h.all.size() / 2;
        for (int i = 0; i < 120; ++i) {
            tr.volume = .6 + .4 * std::sin(i / 7.); p.put(tr);
            t.setProject(p);
            h.pull(i % 3 ? 800 : 960);
            Sleep(14);
        }
        step = 0;
        for (std::size_t i = was + 1; i < h.all.size() / 2; ++i) step = std::max(step, std::abs(left(i) - left(i - 1)));
        std::printf("  тяга на %.1fx: скачок до %.5f, провалов %d\n", rate, step, t.gaps());
        CHECK(step < (rate == 1 ? .003 : .02) && t.gaps() == 0);
    }
    t.stop();
    CHECK(until([&] { return !h.on; }));

    // Растянутый клип: правка громкости не сбивает растяжение — высота и волна те же, меняется только сила
    core::Project s;
    core::Track st = track(s, 1);
    core::Clip c = clip(s, 1, "tone.wav", 0, 20);
    c.speedNum = 4; c.speedDen = 5; c.out = 16 * kFlicks; s.put(c);
    Mixer plain, edited;
    plain.setProject(s);
    edited.setProject(s);
    double differ = 0;
    std::vector<float> x(960), y(960);
    for (int i = 0; i < 300; ++i) {
        plain.mix(i * 480, x.data(), 480);
        if (i % 3 == 2 && i > 20) {                            // как правка на ходу: возврат на 150 мс
            st.volume = .5 + (i % 5) * .1; s.put(st);
            edited.setProject(s);
            for (int k = 15; k; --k) edited.mix((i - k) * 480, y.data(), 480);
        }
        edited.mix(i * 480, y.data(), 480);
        for (std::size_t k = 0; k < 960; ++k) differ = std::max(differ, std::abs(double(x[k]) * st.volume - y[k]));
    }
    CHECK(differ < 1e-5);

    // Индикаторы: показывают слышное сейчас; громче 0 дБ видно, а на выход идёт обрезанное
    t.setRate(1);
    core::Project q;
    core::Track a = track(q, 1), b = track(q, 2);
    a.volume = 3; q.put(a);
    b.muted = true; q.put(b);
    clip(q, 1, "flat.wav", 1, 19);
    core::Clip side = clip(q, 2, "tone.wav", 0, 20);
    lean(side, 50); q.put(side);
    t.setProject(q);
    t.play(0);
    CHECK(until([&] { return h.on; }));
    const auto run = [&](int blocks) { for (int i = 0; i < blocks; ++i) { h.pull(480); Sleep(2); } };
    run(90);
    Heard l = t.levels();
    CHECK(l.left == 0 && l.right == 0 && !l.now && !l.whole && l.peak == 0);      // выключенная в общий выход не идёт
    CHECK(l.tracks.size() == 1 && l.tracks[0].track == b.id && close(l.tracks[0].left, .25, .001) && close(l.tracks[0].right, .5, .001));
    run(60);
    l = t.levels();
    CHECK(close(l.left, 1.5) && close(l.peak, 1.5) && l.tracks.size() == 2);
    CHECK(close(h.all[h.all.size() - 2], 1));
    CHECK(t.levels().left == 0);                               // спросили сразу ещё раз — нового звука не было
    a.volume = 0; b.muted = false; lean(side, 0); q.put(a); q.put(b); q.put(side);
    t.setProject(q);
    run(330);
    l = t.levels();
    CHECK(l.now && close(*l.now, -6.7, .5) && l.whole && l.peak == 1.5);       // 440 Гц по 0,5 в обоих ушах
    t.stop();
    CHECK(until([&] { return !h.on; }));
    const Heard still = t.levels();
    CHECK(still.now == l.now || (still.now && close(*still.now, *l.now, .05)));    // на паузе — последнее
    t.play(5 * kFlicks);
    CHECK(until([&] { return h.on; }));
    run(60);
    l = t.levels();
    CHECK(close(l.peak, .5, .001) && l.now);                   // пуск — счёт сначала
    t.play(9 * kFlicks);                                       // переход на ходу счёт не сбрасывает
    run(30);
    CHECK(t.levels().now && close(t.levels().peak, .5, .001));
}

static void needle() {
    Needle n;
    CHECK(n.level() == -60 && n.mark() == -60 && !n.over());
    n.step(1, .033, true);
    CHECK(n.level() == 0 && n.mark() == 0 && !n.over());
    for (int i = 0; i < 30; ++i) n.step(0, 1 / 30., true);
    CHECK(close(n.level(), -24) && n.mark() == 0);
    for (int i = 0; i < 30; ++i) n.step(0, 1 / 30., true);
    CHECK(close(n.level(), -48) && close(n.mark(), -12, .01)); // стоит 1,5 с, потом падает так же
    n.step(4, .033, true);
    CHECK(n.level() == 6 && n.over());
    for (int i = 0; i < 9; ++i) n.step(4, 1 / 30., false);     // пауза: гаснет за 0,3 с
    CHECK(close(n.level(), -60) && close(n.mark(), -60) && n.over());
    n.clear();
    CHECK(!n.over());
}

// Много дорожек: сведение с индикаторами успевает с большим запасом
static void speed() {
    core::Project p;
    for (int i = 1; i <= 24; ++i) {
        core::Track t = track(p, i);
        core::Clip c = clip(p, i, i % 2 ? "tone.wav" : "flat.wav", 0, 20);
        lean(c, i * 3);
        for (int k = 0; k < 40; ++k) c.levels.push_back({k * 24000, k % 2 ? -9. : 0.});
        p.put(c);
    }
    Mixer m;
    m.setProject(p);
    std::vector<float> s(960);
    std::vector<TrackPeak> peaks;
    m.mix(0, s.data(), 480, &peaks);
    const auto t = std::chrono::steady_clock::now();
    for (int i = 1; i <= 500; ++i) { peaks.clear(); m.mix(i * 480, s.data(), 480, &peaks); }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count() / 5;
    std::printf("  24 дорожки с точками: 1 с звука — %.0f мс\n", ms);
    CHECK(peaks.size() == 24 && ms < 250);
}

// Переходы, что меняют сам звук: с середины — как подряд, до перехода звук не тронут, к концу тихо
static void fades() {
    wav("fade.wav", tone(6, 1000, .3, .2));
    for (const core::Fade shape : {core::Fade::Soft, core::Fade::Muffled, core::Fade::Echo, core::Fade::Tape}) {
        core::Project p;
        track(p, 1);
        core::Clip c = clip(p, 1, "fade.wav", 0, 5);
        const int n = 5 * kRate;
        const auto was = mixed(p, n);
        c.fadeOut = 2 * kFlicks; c.fadeOutShape = shape;
        if (shape != core::Fade::Echo) { c.fadeIn = kFlicks; c.fadeInShape = shape; }
        p.put(c);
        const auto s = mixed(p, n);
        double same = 0, worst = 0;
        for (int i = kRate + 10; i < 3 * kRate - 10; ++i) same = std::max(same, double(std::abs(s[std::size_t(i) * 2] - was[std::size_t(i) * 2])));
        CHECK(same < 1e-4);
        for (int i = n - 200; i < n; ++i) worst = std::max(worst, double(std::abs(s[std::size_t(i) * 2])));
        CHECK(worst < .02);
        double jump = 0;                                       // ни щелчка на границах
        for (int i = 1; i < n; ++i) jump = std::max(jump, double(std::abs(s[std::size_t(i) * 2] - s[std::size_t(i - 1) * 2])));
        CHECK(jump < .3 * 2 * 3.1416 * 1000 / kRate * 2.2);
        for (const int from : {kRate / 2, 3 * kRate + kRate / 2, 4 * kRate + 777}) {
            Mixer m(false);
            m.setProject(p);
            std::vector<float> part(480 * 2);
            m.mix(from, part.data(), 480);
            double far_ = 0;
            for (std::size_t i = 0; i < part.size(); ++i) far_ = std::max(far_, double(std::abs(part[i] - s[std::size_t(from) * 2 + i])));
            CHECK(far_ < .002);
            if (far_ >= .002) std::printf("      вид %d, место %d: %.4f\n", int(shape), from, far_);
        }
    }
    // «Через тишину»: посередине тихо, оба куска на месте
    core::Project p;
    track(p, 1);
    core::Clip a = clip(p, 1, "fade.wav", 0, 2);
    core::Clip b = clip(p, 2, "fade.wav", 2, 2);
    b.track = a.track; p.put(b);
    CHECK(core::setCross(p, a.id, kFlicks, true) && core::crossOf(p, *p.get<core::Clip>(a.id))->hush);
    const auto s = mixed(p, 4 * kRate);
    double quiet = 0, loud = 0;
    for (int i = 2 * kRate - 100; i < 2 * kRate + 100; ++i) quiet = std::max(quiet, double(std::abs(s[std::size_t(i) * 2])));
    for (int i = kRate; i < kRate + 400; ++i) loud = std::max(loud, double(std::abs(s[std::size_t(i) * 2])));
    CHECK(quiet < .01 && loud > .29);
}

// Составной клип звучит так же, как то, из чего он свёрнут
static void compounds() {
    wav("one.wav", tone(4, 440, .3, .2));
    wav("two.wav", tone(4, 700, .1, .25));
    core::Project p;
    core::Track a = track(p, 1);
    a.volume = .5; p.put(a);
    core::Track b = track(p, 2);
    core::SoundEffect gain; { core::SoundChain x; core::addSound(x, core::SoundFx::Gain); gain = x[0]; }
    b.sounds = {gain}; p.put(b);
    core::Clip k = clip(p, 1, "one.wav", .5, 3);
    k.fadeIn = kFlicks / 4; k.volume = .8; lean(k, 40); p.put(k);
    clip(p, 2, "two.wav", 1, 2);
    core::Track subs; subs.id = {1, 9}; subs.type = 2; subs.order = -5; p.put(subs);
    core::Cue q; q.id = {5, 1}; q.track = subs.id; q.start = 0; q.end = kFlicks * 4; p.put(q);
    const int n = 4 * kRate;
    const auto apart = [&](const std::vector<float> &x, const std::vector<float> &y, int from = 0) { double d = 0; for (std::size_t i = std::size_t(from) * 2; i < x.size(); ++i) d = std::max(d, double(std::abs(x[i] - y[i]))); return d; };
    const std::vector<float> was = mixed(p, n);
    CHECK(apart(was, std::vector<float>(was.size())) > .1);
    // С надписью — на видеодорожке: звук прямо в общий выход
    const core::Compounded c = core::compound(p, {{3, 1}, {3, 2}, {5, 1}}, "Составной");
    CHECK(c.clip && c.project.get<core::Track>(c.project.get<core::Clip>(c.clip)->track)->type == 0);
    CHECK(apart(was, mixed(c.project, n)) < 1e-5 && apart(was, mixed(c.project, n, nullptr, true)) < 1e-5);
    // Составной в составном, только звук, разрезанный
    const core::Compounded two = core::compound(c.project, {c.clip}, "Составной");
    CHECK(apart(was, mixed(two.project, n)) < 1e-5);
    const core::Compounded sound = core::compound(p, {{3, 1}, {3, 2}}, "Составной");
    CHECK(sound.project.get<core::Track>(sound.project.get<core::Clip>(sound.clip)->track)->type == 1 && apart(was, mixed(sound.project, n)) < 1e-5);
    core::Project cut = sound.project;
    CHECK(core::cutPiece(cut, sound.clip, kFlicks * 2) == core::Cut::Done);
    // Разрез слышен не больше, чем у обычного клипа: те же короткие вход и выход у стыка
    core::Project plain;
    clip(plain, 1, "one.wav", .5, 3);
    track(plain, 1);
    const std::vector<float> whole = mixed(plain, n);
    CHECK(core::cutPiece(plain, {3, 1}, kFlicks * 2) == core::Cut::Done);
    const auto wide = [&](const std::vector<float> &x, const std::vector<float> &y) { int a_ = n, b_ = 0; for (int i = 0; i < n; ++i) if (std::abs(x[std::size_t(i) * 2] - y[std::size_t(i) * 2]) > 2e-3) { a_ = std::min(a_, i); b_ = std::max(b_, i); } return std::max(0, b_ - a_); };
    const int usual = wide(whole, mixed(plain, n)), ours = wide(was, mixed(cut, n));
    std::printf("  разрез: у обычного клипа %.1f мс, у составного %.1f мс\n", usual / 48., ours / 48.);
    CHECK(ours <= usual + 48);
    // Распаковали — то же самое
    CHECK(apart(was, mixed(core::unpack(c.project, c.clip).project, n)) < 1e-5);
    // Выключен — молчит; слушают другую дорожку — тоже, но в готовое видео идёт
    core::Project off = c.project;
    core::Clip z = *off.get<core::Clip>(c.clip);
    z.off = true; off.put(z);
    CHECK(apart(mixed(off, n), std::vector<float>(was.size())) == 0);
    off = c.project;
    core::Track solo = track(off, 7); solo.solo = true; off.put(solo);
    CHECK(apart(mixed(off, n), std::vector<float>(was.size())) == 0 && apart(was, mixed(off, n, nullptr, true)) < 1e-5);
    // Вдвое быстрее, как плёнка: то же, что ускорить готовый звук
    const core::Id one[]{c.clip};
    const core::Project fast = core::setPace(c.project, one, {{2, 1}, false, false}).project;
    const std::vector<float> quick = mixed(fast, n);
    double loud = 0, tail = 0;
    for (int i = kRate; i < 3 * kRate / 2; ++i) loud = std::max(loud, double(std::abs(quick[std::size_t(i) * 2])));
    for (int i = 2 * kRate + kRate / 10; i < n; ++i) tail = std::max(tail, double(std::abs(quick[std::size_t(i) * 2])));
    CHECK(loud > .05 && tail < 1e-6);
    // Правка внутри слышна сразу
    Mixer m;
    m.setProject(c.project);
    std::vector<float> s(std::size_t(n) * 2);
    m.mix(0, s.data(), n);
    core::Project in = *core::contentOf(c.project, c.project.get<core::Clip>(c.clip)->media);
    std::vector<core::Id> all;
    in.each<core::Clip>([&](const core::Clip &x) { all.push_back(x.id); });
    for (const core::Id &id : all) { core::Clip x = *in.get<core::Clip>(id); x.off = true; in.put(x); }
    m.setProject(core::viewOf(core::wholeOf(in)));
    m.mix(0, s.data(), n);
    CHECK(apart(s, std::vector<float>(s.size())) < 1e-6);
}

int main() {
    SetConsoleOutputCP(CP_UTF8);
    dir = fs::temp_directory_path() / ("lassubbik-mix-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    tracks();
    crossing();
    files();
    loudness();
    live();
    needle();
    speed();
    fades();
    compounds();
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("Сведение звука: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
