// Воспроизведение без звука в колонках: вывод подменён, каждый отданный отсчёт сверяется с тем, что стоит на таймлайне.
// Настоящее устройство проверяется тишиной: только ход часов.
#include "frameindex.h"
#include "transport.h"
#include "files.h"
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

static int failed = 0, total = 0;
#define CHECK(x) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
namespace fs = std::filesystem;
using namespace sound;
using core::kFlicks;

static fs::path dir;
static double signal(int file, std::int64_t i) {       // у каждого файла и отсчёта — своё значение
    const double t = double(i) / kRate;
    return .3 * std::sin(t * (500 + file * 130) + 40 * t * t);
}
static std::string wav(int file, int seconds) {
    const std::uint32_t n = std::uint32_t(seconds * kRate), bytes = n * 8;
    std::string s;
    const auto put = [&](auto v) { s.append(reinterpret_cast<const char *>(&v), sizeof v); };
    s += "RIFF"; put(std::uint32_t(36 + bytes)); s += "WAVEfmt ";
    put(std::uint32_t(16)); put(std::uint16_t(3)); put(std::uint16_t(2)); put(std::uint32_t(kRate)); put(std::uint32_t(kRate * 8)); put(std::uint16_t(8)); put(std::uint16_t(32));
    s += "data"; put(bytes);
    for (std::uint32_t i = 0; i < n; ++i) { put(float(signal(file, i))); put(float(-signal(file, i))); }
    const fs::path p = dir / ("f" + std::to_string(file) + ".wav");
    core::writeFile(p, s);
    return core::toUtf8(p);
}

// Вывод под рукой теста: сам берёт отсчёты и сам двигает часы
struct Hand : Output {
    Fill fill;
    bool on = false;
    double heard = 0;
    std::vector<float> all;
    int starts = 0;
    std::mutex m;
    void start(Fill f) override { std::lock_guard g(m); fill = std::move(f); all.clear(); heard = 0; on = true; ++starts; }
    void stop() override { std::lock_guard g(m); on = false; }
    double position() const override { return heard; }
    std::string text() const override { return "проверка"; }
    bool pull(int n) {
        std::lock_guard g(m);
        if (!on) return false;
        const std::size_t at = all.size();
        all.resize(at + std::size_t(n) * 2);
        fill(all.data() + at, n);
        return true;
    }
    float left(std::int64_t i) const { return all[std::size_t(i) * 2]; }
};

template <class F> static bool until(F f, int ms = 10000) {
    for (const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms); std::chrono::steady_clock::now() < end; Sleep(1)) if (f()) return true;
    return false;
}

static core::Project timeline() {                      // f0 с 0 до 10 с; f1 с 5,0001 с от своей 2-й секунды, тише вдвое
    core::Project p;
    const auto track = [&](int n) { core::Track t; t.id = {1, std::uint64_t(n)}; t.type = 1; t.order = n; p.put(t); };
    const auto clip = [&](int n, double start, double length, double in, double v) {
        core::Media m;
        m.id = {2, std::uint64_t(n)};
        m.type = 1;
        m.path = wav(n, 12);
        p.put(m);
        core::Clip c;
        c.id = {3, std::uint64_t(n)};
        c.track = {1, std::uint64_t(n)};
        c.media = m.id;
        c.start = std::int64_t(std::llround(start * kRate)) * kSample;
        c.length = std::int64_t(std::llround(length * kRate)) * kSample;
        c.in = std::int64_t(std::llround(in * kRate)) * kSample;
        c.volume = v;
        p.put(c);
    };
    track(0); track(1);
    clip(0, 0, 10, 0, 1);
    clip(1, 5.0001, 3, 2, .5);
    return p;
}
static double expect(std::int64_t i) {
    double v = i < 10 * kRate && i >= 0 ? signal(0, i) : 0;
    const std::int64_t at = std::llround(5.0001 * kRate);
    if (i >= at && i < at + 3 * kRate) v += .5 * signal(1, i - at + 2 * kRate);
    return v;
}

static void exact() {
    auto out = std::make_unique<Hand>();
    Hand &h = *out;
    Transport t(std::move(out));
    t.setProject(timeline());
    CHECK(!t.playing() && t.now() == 0);
    const std::int64_t from = 4 * kRate + 123;
    t.play(from * kSample);
    CHECK(t.playing() && t.now() == from * kSample);
    CHECK(until([&] { return h.on; }));
    // Порции разного размера: каждый отсчёт — тот, что стоит на таймлайне
    int n = 0;
    const int sizes[] = {480, 441, 1056, 7, 960, 333};
    while (n < 7 * kRate) {
        const int k = sizes[n % 6];
        Sleep(1);
        h.pull(k);
        n += k;
    }
    CHECK(t.gaps() == 0);
    double worst = 0;
    for (int i = 0; i < n; ++i) worst = std::max(worst, std::abs(h.left(i) - expect(from + i)));
    CHECK(worst < 1e-5);
    // Часы: слышно ровно то место, до которого дошла карта
    bool same = true;
    for (int back : {100, 5000, 12000}) { h.heard = n - back; same &= std::llabs(t.now() - (from + n - back) * kSample) <= kSample; }
    CHECK(same);
    t.stop();
    CHECK(!t.playing() && std::llabs(t.now() - (from + n - 12000) * kSample) <= kSample);
    CHECK(until([&] { return !h.on; }));

    // Переход на ходу: через короткий переход играет новое место
    t.play(0);
    CHECK(until([&] { return h.on; }));
    h.pull(1000);
    h.heard = 900;
    t.play(6 * kFlicks);
    CHECK(t.now() == 6 * kFlicks);
    Sleep(100);
    const std::size_t was = h.all.size() / 2;
    h.pull(2000);
    double jump = 0;
    for (std::size_t i = 240; i < 2000; ++i) jump = std::max(jump, std::abs(double(h.left(std::int64_t(was + i))) - expect(6 * kRate + std::int64_t(i))));
    CHECK(jump < 1e-5);
    h.heard = double(was + 1500);
    CHECK(std::llabs(t.now() - (6 * kRate + 1500) * kSample) <= kSample);
    CHECK(h.starts == 2);                              // устройство не перезапускалось

    // Правка на ходу: выключили дорожку — слышно не позже чем через 100 мс, без щелчка
    core::Project p = timeline();
    core::Track track = *p.get<core::Track>({1, 0});
    track.muted = true;
    p.put(track);
    Sleep(50);
    const std::size_t before = h.all.size() / 2;
    t.setProject(p);
    Sleep(100);
    for (int i = 0; i < 40; ++i) { h.pull(480); Sleep(2); }
    std::size_t changed = 0;
    double step = 0;
    for (std::size_t i = before; i < h.all.size() / 2; ++i) {
        const std::int64_t place = 6 * kRate + std::int64_t(i - was);
        const double now = h.left(std::int64_t(i));
        if (!changed && std::abs(now - expect(place)) > 1e-3) changed = i;
        if (i > before) step = std::max(step, std::abs(now - double(h.left(std::int64_t(i) - 1))));
        if (i > before + 4800) CHECK(std::abs(now - (expect(place) - signal(0, place))) < 1e-5);
    }
    CHECK(changed && changed - before < 4800 && step < .02);
    // Громкость просмотра меняется плавно
    t.setVolume(0);
    h.pull(480);
    h.pull(480);
    CHECK(h.left(std::int64_t(h.all.size() / 2 - 1)) == 0);
    t.setVolume(1);
    t.stop();
    CHECK(until([&] { return !h.on; }));

    // Отрывок при перемотке: 70 мс с мягкими краями, время не идёт
    t.setProject(timeline());
    t.scrub(kFlicks);
    CHECK(until([&] { return h.on; }));
    h.pull(480);
    h.pull(480 * 9);
    CHECK(!t.playing() && t.now() == kFlicks);
    double loud = 0, edge = std::abs(h.left(0)), tail = 0;
    for (int i = 0; i < 480 * 10; ++i) (i < 3360 ? loud : tail) = std::max(i < 3360 ? loud : tail, double(std::abs(h.left(i))));
    CHECK(loud > .1 && edge < 1e-3 && tail == 0);
    CHECK(until([&] { return !h.on; }));
    // Частые команды: последняя побеждает, ничего не зависает
    for (int i = 0; i < 200; ++i) { if (i % 3 == 2) t.stop(); else if (i % 3) t.scrub(i * kFlicks / 50); else t.play(i * kFlicks / 50); if (i % 20 == 0) Sleep(3); h.pull(100); }
    t.play(2 * kFlicks);
    Sleep(200);
    const std::size_t last = h.all.size() / 2;
    const bool pulled = h.pull(960);
    CHECK(pulled && std::abs(h.left(std::int64_t(last + 700)) - expect(2 * kRate + 700)) < 1e-5);
}

static void bad() {                                    // файла нет: тишина и одно сообщение, остальное играет
    auto out = std::make_unique<Hand>();
    Hand &h = *out;
    Transport t(std::move(out));
    std::atomic<int> told = 0;
    t.mixer().onBad = [&](const core::Id &) { ++told; };
    core::Project p = timeline();
    core::Media m = *p.get<core::Media>({2, 1});
    m.path = core::toUtf8(dir / "нет.wav");
    p.put(m);
    t.setProject(p);
    t.play(6 * kFlicks);
    CHECK(until([&] { return h.on; }));
    for (int i = 0; i < 100; ++i) { h.pull(480); Sleep(1); }
    double worst = 0;
    for (int i = 0; i < 48000; ++i) worst = std::max(worst, std::abs(h.left(i) - signal(0, 6 * kRate + i)));
    CHECK(worst < 1e-5 && told == 1);
}

static void clocks(std::unique_ptr<Output> out, const char *name) {
    std::atomic<std::int64_t> asked = 0;
    const auto quiet = [&](float *o, int n) { std::fill_n(o, n * 2, 0.f); asked += n; };
    const auto t0 = std::chrono::steady_clock::now();
    out->start(quiet);
    CHECK(until([&] { return out->position() > 0; }, 3000));
    const double first = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    Sleep(200);
    bool forward = true, ahead = true;
    double last = 0, rate = 0;
    // Назад часы не идут и звук не обгоняют никогда; ход меряется до трёх раз: занятый компьютер может замереть посреди замера
    for (int again = 0; again < 3 && std::abs(rate / kRate - 1) >= .01; ++again) {
        const double a = out->position();
        const auto ta = std::chrono::steady_clock::now();
        while (std::chrono::steady_clock::now() - ta < std::chrono::milliseconds(1500)) {
            const double p = out->position();
            forward &= p >= last;
            ahead &= p <= double(asked) + 1;
            last = p;
            Sleep(1);
        }
        rate = (out->position() - a) / std::chrono::duration<double>(std::chrono::steady_clock::now() - ta).count();
        if (std::abs(rate / kRate - 1) >= .01) std::printf("      ход часов %.4f, раз %d\n", rate / kRate, again + 1);
    }
    CHECK(forward);
    CHECK(ahead);
    CHECK(std::abs(rate / kRate - 1) < .01);
    out->stop();
    const double end = out->position();
    Sleep(50);
    CHECK(out->position() == end);
    double slow = 0;                                   // пуск после паузы
    for (int i = 0; i < 5; ++i) {
        const auto t = std::chrono::steady_clock::now();
        out->start(quiet);
        CHECK(out->position() < 4800);                 // снова с нуля
        CHECK(until([&] { return out->position() > 0; }, 3000));
        slow = std::max(slow, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count());
        Sleep(60);
        out->stop();
        Sleep(60);
    }
    out->start(quiet);
    out->stop();
    std::printf("  часы, %s (%s): пошли через %.0f мс, после паузы — через %.0f мс, ход %.4f\n", name, out->text().c_str(), first, slow, rate / kRate);
}

// Скорость просмотра. Файл — короткие гудки 1000 Гц, середина каждого — в 0,25 с, 0,75 с, 1,25 с…
// Период в отсчётах; гудок — 0,4 периода
static core::Project beeps(int period = 24000, int seconds = 20) {
    const std::uint32_t n = std::uint32_t(seconds * kRate), bytes = n * 8;
    std::string s;
    const auto put = [&](auto v) { s.append(reinterpret_cast<const char *>(&v), sizeof v); };
    s += "RIFF"; put(std::uint32_t(36 + bytes)); s += "WAVEfmt ";
    put(std::uint32_t(16)); put(std::uint16_t(3)); put(std::uint16_t(2)); put(std::uint32_t(kRate)); put(std::uint32_t(kRate * 8)); put(std::uint16_t(8)); put(std::uint16_t(32));
    s += "data"; put(bytes);
    for (std::uint32_t i = 0; i < n; ++i) {
        const double x = (double(int(i) % period) - period / 2) / (period / 5);
        const float v = std::abs(x) < 1 ? float(.4 * std::pow(std::cos(x * 1.570796), 2) * std::sin(6.283185307 * 1000 * i / kRate)) : 0;
        put(v); put(v);
    }
    core::writeFile(dir / "beeps.wav", s);
    core::Project p;
    core::Track t; t.id = {1, 1}; t.type = 1; p.put(t);
    core::Media m; m.id = {2, 1}; m.type = 1; m.path = core::toUtf8(dir / "beeps.wav"); p.put(m);
    core::Clip c; c.id = {3, 1}; c.track = t.id; c.media = m.id; c.length = seconds * kFlicks; p.put(c);
    return p;
}

struct Beep { double at, hz; };                        // середина (по силе) и высота
static std::vector<Beep> heardBeeps(const std::vector<float> &all) {
    struct { const std::vector<float> &all; float left(std::int64_t i) const { return all[std::size_t(i) * 2]; } } h{all};
    std::vector<Beep> r;
    const std::int64_t n = std::int64_t(all.size() / 2);
    for (std::int64_t i = 0; i < n;) {
        if (std::abs(h.left(i)) < .08f) { ++i; continue; }
        double sum = 0, where = 0, first = -1, last = 0;
        int waves = 0;
        std::int64_t j = i, quiet = 0;             // 100 мс тишины — гудок кончился: на медленном затихании громкость качается
        for (; j < n && quiet < 4800; ++j) {
            const double v = h.left(j);
            quiet = std::abs(v) < .08 ? quiet + 1 : 0;
            sum += v * v; where += v * v * double(j);
        }
        // Высота — по 40 мс вокруг середины: на затихании волны теряются
        const std::int64_t mid = std::llround(where / sum);
        for (std::int64_t k = std::max<std::int64_t>(1, mid - 960); k < std::min(n, mid + 960); ++k) {
            const double v = h.left(k), was = h.left(k - 1);
            if (was < 0 && v >= 0) { last = double(k) - v / (v - was); if (first < 0) first = last; else ++waves; }
        }
        if (j < n) r.push_back({where / sum, waves * double(kRate) / (last - first)});
        i = j;
    }
    return r;
}

static void speeds() {
    const core::Project p = beeps();
    for (const double rate : {.25, .5, .75, 1.25, 1.5, 2.}) {
        auto out = std::make_unique<Hand>();
        Hand &h = *out;
        Transport t(std::move(out));
        t.setProject(p);
        t.setRate(rate);
        const auto t0 = std::chrono::steady_clock::now();
        t.play(2 * kFlicks);
        CHECK(until([&] { return h.on; }));
        const double first = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        CHECK(t.now() == 2 * kFlicks);
        const int seconds = rate < 1 ? 10 : 6;
        for (int n = 0; n < seconds * kRate; n += 480) { h.pull(480); Sleep(1); }
        CHECK(t.gaps() == 0);
        const auto all = heardBeeps(h.all);
        double off = 0, hz = 0, clock = 0;
        CHECK(int(all.size()) >= int(seconds * rate * 2) - 1);
        for (std::size_t i = 0; i < all.size(); ++i) {
            const double want = (.25 + .5 * double(i)) / rate * kRate;       // с 2-й секунды первая середина — через 0,25 с таймлайна
            off = std::max(off, std::abs(all[i].at - want) / 48);
            hz = std::max(hz, std::abs(all[i].hz - 1000));
        }
        // Часы: пока гудок звучит, now() стоит на его середине в файле (карта хранит последние места)
        for (int back : {100, 3000}) {
            h.heard = double(h.all.size() / 2) - back;
            clock = std::max(clock, std::abs(double(t.now()) / double(kFlicks) - (2 + h.heard / kRate * rate)));
        }
        std::printf("  %.2fx: гудков %zu, место до %.1f мс, высота до %.1f Гц, часы до %.3f мс, пуск %.0f мс\n", rate, all.size(), off, hz, clock * 1000, first);
        CHECK(off < 15 && hz < 10 && clock < .0001);
    }
    // Цена растяжения: 10 с звука, куски по 10 мс, как в воспроизведении
    {
        Stretch s;
        std::vector<float> in(48000, .1f);
        for (std::size_t i = 0; i < in.size(); ++i) in[i] = float(.3 * std::sin(double(i) * .07) + .2 * std::sin(double(i) * .31));
        float o[kBlock * 2];
        const int n = s.seekLength(2);
        const auto ms = [] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
        const double a = ms();
        s.seek(in.data(), n);
        const double b = ms();
        double most = 0;
        for (int i = 0; i < 1000; ++i) { const double c = ms(); s.process(in.data(), kBlock * 2, o, kBlock); most = std::max(most, ms() - c); }
        const double spent = ms() - b;
        std::printf("  растяжение: встать на место %.1f мс, 10 с звука за %.0f мс, кусок до %.1f мс\n", b - a, spent, most);
        CHECK(spent < 2000);
    }
    // Скорость меняют на ходу: без разрыва, место не прыгает, устройство то же; 1x — снова отсчёт в отсчёт
    auto out = std::make_unique<Hand>();
    Hand &h = *out;
    Transport t(std::move(out));
    t.setProject(timeline());
    t.play(0);
    CHECK(until([&] { return h.on; }));
    std::int64_t was = 0;
    double jump = 0;
    const double order[] = {1, 2, .5, 1.25, .25, 1};
    for (int i = 0; i < 6 * 60; ++i) {
        if (i % 60 == 0) t.setRate(order[i / 60]);
        h.pull(480);
        h.heard = double(h.all.size() / 2);
        const std::int64_t now = t.now();
        const double step = double(now - was) / double(kFlicks) * 1000;       // за 10 мс — от 2,5 до 20 мс таймлайна
        jump = std::max(jump, std::max(2.4 - step, step - 20.1));
        was = now;
        Sleep(2);
    }
    CHECK(jump <= 0 && t.gaps() == 0 && h.starts == 1);
    const std::int64_t place = std::llround(double(t.now()) / double(kSample)), n = std::int64_t(h.all.size() / 2);
    double exactly = 0;
    for (int i = 1; i < 9600; ++i) exactly = std::max(exactly, std::abs(double(h.left(n - i)) - expect(place - i)));
    CHECK(exactly < 1e-5);
    // Правка при скорости 2x слышна и ничего не рвёт; отрывок при перемотке — в обычной скорости
    t.setRate(2);
    for (int i = 0; i < 30; ++i) { h.pull(480); Sleep(2); }
    t.setProject({});
    for (int i = 0; i < 60; ++i) { h.pull(480); Sleep(2); }
    CHECK(t.gaps() == 0 && std::abs(h.left(std::int64_t(h.all.size() / 2 - 1))) < 1e-3);
    t.setProject(timeline());
    t.stop();
    CHECK(until([&] { return !h.on; }));
    t.scrub(kFlicks);
    CHECK(until([&] { return h.on; }));
    h.pull(960);
    CHECK(std::abs(h.left(700) - expect(kRate + 700)) < 1e-5);
    t.setProject(timeline());                          // правка посреди отрывка: он доигрывает
    t.setRate(1.5);
    Sleep(150);
    CHECK(h.on);
    h.pull(960);
    CHECK(std::abs(h.left(1500) - expect(kRate + 1500)) < 1e-5);
}

// Скорость клипа: место каждого гудка и высота; сведение считается подряд кусками, как при воспроизведении
static std::vector<float> mixed(const core::Project &p, double seconds, int block = kBlock, double *ms = nullptr, double *most = nullptr) {
    Mixer m;
    m.setProject(p);
    const int n = int(seconds * kRate) / block * block;
    std::vector<float> all(std::size_t(n) * 2);
    m.mix(0, all.data(), 1);                               // файл открыт
    const auto now = [] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
    const double t0 = now();
    for (int i = 0; i < n; i += block) { const double t = now(); m.mix(i, all.data() + i * 2, block); if (most) *most = std::max(*most, now() - t); }
    if (ms) *ms = now() - t0;
    return all;
}

static void clips() {
    for (const auto &[num, den] : {std::pair<int, int>{1, 10}, {1, 2}, {1, 1}, {3, 2}, {10, 1}})
        for (const bool back : {false, true})
            for (const bool keep : {true, false}) {
                const double rate = double(num) / den;
                if (rate == 1 && !back) continue;          // это обычный путь: проверен отсчёт в отсчёт
                const int period = int(24000 * std::max(1., rate)), seconds = int(std::ceil((rate < .2 ? 6 : rate < 1 ? 3 : 12) * std::max(1., rate))) + 2;
                core::Project p = beeps(period, seconds);
                core::Clip c = *p.get<core::Clip>({3, 1});
                c.start = kFlicks / 4;
                c.in = kFlicks;
                c.out = (seconds - 1) * kFlicks;
                c.speedNum = num; c.speedDen = den;
                c.reversed = back; c.keepPitch = keep;
                c.length = core::scaled(c.out - c.in, den, num);
                p.put(c);
                double ms = 0, most = 0;
                const double length = double(c.length) / double(kFlicks);
                const auto sound = mixed(p, length + .5, kBlock, &ms, &most);
                const auto all = heardBeeps(sound);
                double off = 0, hz = 0;
                std::size_t whole = 0;
                for (const Beep &b : all) {
                    const double t = b.at / kRate - .25, file = back ? seconds - 1 - t * rate : 1 + t * rate;    // место в файле
                    const double k = std::floor(file * kRate / period), mid = (k + .5) * period / kRate;
                    if (mid - .2 * period / kRate < 1.01 || mid + .2 * period / kRate > seconds - 1.01) continue;    // гудок обрезан краем
                    ++whole;
                    off = std::max(off, std::abs(file - mid) / rate * 1000);
                    hz = std::max(hz, std::abs(b.hz / (keep ? 1000 : 1000 * rate) - 1) * 100);
                }
                // Растянутый в 10 раз гудок дрожит по силе и распадается на части: меряем середину силы вокруг каждого ожидаемого места
                if (rate < .2 && keep) {
                    whole = 0;
                    off = 0;
                    double sum = 0, wide = 0;
                    for (int k = 2; (k + 1.) * period / kRate < seconds - 1; ++k) {
                        const double mid = (k + .5) * period / kRate, out = ((back ? seconds - 1 - mid : mid - 1) / rate + .25) * kRate, half = period / 2 / rate;
                        double e = 0, w = 0;
                        for (std::int64_t i = std::max<std::int64_t>(0, std::int64_t(out - half)); i < std::int64_t(out + half) && i < std::int64_t(sound.size() / 2); ++i) { const double v = sound[std::size_t(i) * 2]; e += v * v; w += v * v * (double(i) - out); }
                        sum += w / e / 48;
                        wide = std::max(wide, std::abs(w / e / 48));
                        ++whole;
                    }
                    off = std::abs(sum / double(whole));
                    std::printf("      гудков %zu: в среднем %.1f мс, отдельные до %.1f мс при длине гудка 2000 мс\n", whole, sum / double(whole), wide);
                }
                std::printf("  клип %.1fx%s, %s: гудков %zu, место до %.1f мс, высота до %.1f %%, 1 с звука — %.1f мс, кусок до %.1f мс\n",
                            rate, back ? " назад" : "", keep ? "голос прежний" : "как плёнка", whole, off, hz, ms / (length + .5), most);
                CHECK(whole >= (rate < 1 ? 4u : 20u) && off < 20 && hz < 2 && ms / (length + .5) < 200);
                if (!keep || rate == 1) CHECK(off < (rate < .2 ? 3 : 1) && hz < .5);
                // До начала и после конца клипа — тишина
                double quiet = 0;
                for (std::size_t i = 0; i < 11990; ++i) quiet = std::max(quiet, double(std::abs(sound[i * 2])));
                for (std::size_t i = std::size_t((length + .25) * kRate) + 2; i < sound.size() / 2; ++i) quiet = std::max(quiet, double(std::abs(sound[i * 2])));
                CHECK(quiet == 0);
            }
    // Назад без смены скорости — отсчёт в отсчёт; кусок любого размера
    core::Project p = timeline();
    p.erase<core::Clip>({3, 1});
    core::Clip c = *p.get<core::Clip>({3, 0});
    c.in = 2 * kFlicks;
    c.length = 8 * kFlicks;
    c.reversed = true;
    p.put(c);
    const auto back = mixed(p, 8, 333);
    double worst = 0;
    for (std::size_t i = 0; i < back.size() / 2; ++i) worst = std::max(worst, std::abs(back[i * 2] - signal(0, 10 * kRate - 1 - std::int64_t(i))));
    CHECK(worst < 1e-5);
    // Плёнка: точное значение между отсчётами; при ускорении то, что выше слышимого, срезано, а не свистит
    c.reversed = false;
    c.speedNum = 2; c.speedDen = 3;
    c.keepPitch = false;
    p.put(c);
    const auto tape = mixed(p, 6, 479);
    worst = 0;
    for (std::size_t i = 100; i < tape.size() / 2; ++i) { const double t = 2 + double(i) * 2 / 3 / kRate; worst = std::max(worst, std::abs(tape[i * 2] - .3 * std::sin(t * 500 + 40 * t * t))); }
    CHECK(worst < 1e-3);
    // Разрез: левая и правая половины звучат как целый клип — вперёд, назад и плёнкой; куски разного размера
    for (const bool reversed : {false, true})
        for (const bool keep : {true, false})
            for (const int block : {480, 333}) {
                c.speedNum = 3; c.speedDen = 2;
                c.reversed = reversed;
                c.keepPitch = keep;
                c.in = 2 * kFlicks;
                c.out = 11 * kFlicks;
                c.length = 6 * kFlicks;
                core::Project one = p, two = p;
                one.put(c);
                core::Clip l = c, r = c;
                r.id = {3, 7};
                l.length = 100 * kFlicks / 30;
                r.start = l.length;
                r.length = c.length - l.length;
                const std::int64_t cut = core::insideFile(c, r.start);
                (reversed ? l.in : l.out) = cut;
                (reversed ? r.out : r.in) = cut;
                two.put(l);
                two.put(r);
                const auto a = mixed(one, 6, block), b = mixed(two, 6, block);
                double differ = 0;
                for (std::size_t i = 0; i < a.size(); ++i) differ = std::max(differ, double(std::abs(a[i] - b[i])));
                CHECK(differ < 1e-4);
                if (differ >= 1e-4) std::printf("      разрез: %s, %s, кусок %d — отличие %.5f\n", reversed ? "назад" : "вперёд", keep ? "голос" : "плёнка", block, differ);
            }
}

int main(int argc, char **argv) {
    SetConsoleOutputCP(CP_UTF8);
    const int part = argc > 2 ? std::atoi(argv[2]) : -1;       // --part 0 — часы и ход, 1 — скорость просмотра, 2 — скорость клипа
    dir = fs::temp_directory_path() / ("lassubbik-transport-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    if (part <= 0) {
        std::thread a([] { clocks(silentOutput(), "без звука"); });
        a.join();
        clocks(deviceOutput(), "устройство");
        exact();
        bad();
    }
    if (part < 0 || part == 1) speeds();
    if (part < 0 || part == 2) clips();
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("Воспроизведение: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
