// Запись озвучки. Карта и микрофон придуманные, время идёт быстрее настоящего; часы у них врут по-разному.
//   record_tests --real секунд — настоящая карта: неслышный шум −70 дБ играет, и та же карта записывает его с выхода
#include "files.h"
#include "log.h"
#include "recorder.h"
#include <windows.h>
#include <timeapi.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
namespace fs = std::filesystem;
using namespace sound;
using core::kFlicks;
static fs::path dir;
template <class F> static bool until(F f, int ms = 10000) { for (int i = 0; i < ms; ++i) { if (f()) return true; Sleep(1); } return f(); }

struct World {                                                 // общее время, секунды
    std::atomic<double> now{100};
    double outRate = 48000, inRate = 48000;                    // настоящие частоты карт
};
struct Card : Output {
    World &w;
    Fill fill;
    std::atomic<bool> on{false}, there{true};
    double since = 0, asked = 0;
    explicit Card(World &x) : w(x) {}
    void start(Fill f) override { fill = std::move(f); since = w.now + .03; asked = 0; on = true; }     // звук доходит до ушей через 30 мс
    void stop() override { on = false; }
    double positionAt(double t) const override { return std::min(asked, (t - since) * w.outRate); }
    double position() const override { return std::max(0., positionAt(w.now)); }
    bool alive() const override { return there; }
    std::string text() const override { return "придуманная"; }
    void pull() { while (on && asked < (w.now - since) * w.outRate + 1440) { float b[960]; fill(b, 480); asked += 480; } }
};
struct Mic : Input {
    World &w;
    int nominal, count;
    Take take;
    std::function<void(Trouble)> lost;
    std::atomic<bool> on{false};
    Trouble trouble = Trouble::None;
    Mic(World &x, int r = 48000, int c = 1) : w(x), nominal(r), count(c) {}
    Trouble start(const std::wstring &, Take t, std::function<void(Trouble)> l, std::string &why) override { if (trouble != Trouble::None) { why = "0x1"; return trouble; } take = std::move(t); lost = std::move(l); on = true; return trouble; }
    void stop() override { on = false; }
    int rate() const override { return nominal; }
    int channels() const override { return count; }
};
// Человек щёлкает точно по слышимым секундам ролика: в файле щелчки должны стоять на тех же местах
struct Stage_ {
    World w;
    Card *card;
    std::unique_ptr<Transport> t;
    Mic *mic;
    std::unique_ptr<Recorder> r;
    std::atomic<int> ready{-1}, ended{-1};
    std::string why;
    double sent = 0, micSince = 0;                             // отсчётов микрофона отдано
    double playing = 0;                                        // место пуска, отсчёты
    Stage_(double outPpm, double inPpm, int rate = 48000, int channels = 1) {
        w.outRate = 48000 * (1 + outPpm / 1e6);
        w.inRate = rate * (1 + inPpm / 1e6);
        auto c = std::make_unique<Card>(w);
        card = c.get();
        t = std::make_unique<Transport>(std::move(c));
        t->setProject({});
        auto m = std::make_unique<Mic>(w, rate, channels);
        mic = m.get();
        r = std::make_unique<Recorder>(*t, std::move(m));
        r->onReady = [this](Input::Trouble x, const std::string &s) { why = s; ready = int(x); };
        r->onEnd = [this](Recorder::End x) { ended = int(x); };
    }
    bool begin(const fs::path &file, double from, std::int64_t limit = INT64_MAX) {
        core::Json note{core::Json::Object()};
        note.set("track", "abc");
        r->open({file, note, {}, limit});
        if (!until([&] { return ready >= 0; }) || ready != 0) return false;
        micSince = w.now;
        playing = from;
        t->play(std::int64_t(from) * kSample);
        r->roll(std::int64_t(from));
        return until([&] { return card->on.load(); });
    }
    double heard(double time) const { return playing + (time - card->since) * w.outRate; }
    void run(double seconds, double skip = -1, double skipFor = 0) {
        const double end = w.now + seconds;
        std::vector<float> s;
        while (w.now < end) {
            w.now = w.now + .01;
            card->pull();
            const int n = mic->nominal / 100;
            while ((sent + n) / w.inRate + micSince < w.now) {
                const double at = micSince + sent / w.inRate;
                s.assign(std::size_t(n * mic->count), 0.f);
                for (int i = 0; i < n; ++i) {
                    const double x = heard(at + i / w.inRate) / 48000, off = std::abs(x - std::round(x)) * 48000;
                    if (at > card->since && off < 12) for (int c = 0; c < mic->count; ++c) s[std::size_t(i * mic->count + c)] = float(1 - off / 12);
                }
                std::int64_t missed = 0;
                if (skip >= 0 && heard(at) / 48000 > skip) { missed = std::int64_t(skipFor * mic->nominal); sent += double(missed); skip = -1; continue_ = missed; continue; }
                if (mic->on && mic->take) mic->take(s.data(), n, at, std::exchange(continue_, 0));
                sent += n;
            }
            if (++steps % 8 == 0) Sleep(1);                // сведению нужно успевать
        }
    }
    std::int64_t continue_ = 0;
    int steps = 0;
};
// Наибольшая ошибка места щелчков, мс; сколько их
static std::pair<double, int> clicks(const Recording &r) {
    const auto f = WavFile::open(r.file);
    if (!f) return {1e9, 0};
    std::vector<float> s(std::size_t(f->frames() * f->channels()));
    f->read(0, s.data(), f->frames());
    double worst = 0;
    int count = 0;
    const int ch = f->channels();
    for (std::int64_t i = 40; i + 40 < f->frames(); ++i) {
        const auto v = [&](std::int64_t k) { return s[std::size_t(k * ch)]; };
        if (v(i) < .5f || v(i) < v(i - 1) || v(i) <= v(i + 1)) continue;
        double sum = 0, at = 0;
        for (std::int64_t k = i - 30; k <= i + 30; ++k) { sum += std::max(0.f, v(k)); at += std::max(0.f, v(k)) * double(k); }
        const double place = double(r.at) + at / sum * 48000 / r.rate, second = std::round(place / 48000);
        worst = std::max(worst, std::abs(place - second * 48000) / 48);
        ++count;
        i += 30;
    }
    return {worst, count};
}

static void places() {
    struct Case { const char *name; double out, in; int rate, channels; double seconds; bool straight; };
    int n = 0;
    for (const Case &c : {Case{"часы ровные", 0, 0, 48000, 1, 8, false}, {"44,1 кГц, стерео", 20, -30, 44100, 2, 8, false}, {"5 минут, часы врут", -60, 90, 48000, 1, 300, true}, {"16 кГц, другая сторона", 150, -100, 16000, 1, 120, true}}) {
        Stage_ x(c.out, c.in, c.rate, c.channels);
        const fs::path file = dir / ("запись" + std::to_string(++n) + ".wav");
        CHECK(x.begin(file, 5.5 * 48000));
        CHECK(fs::exists(Recorder::notePath(file)));
        x.run(c.seconds);
        CHECK(until([&] { return x.r->frames() > c.seconds * c.rate * .95; }));
        const auto r = x.r->finish();
        CHECK(r.has_value());
        if (!r) continue;
        const auto [worst, count] = clicks(*r);
        std::printf("  %s: щелчков %d, ошибка до %.3f мс, часы разошлись на %.1f мс\n", c.name, count, worst, r->drift);
        CHECK(r->rate == c.rate && r->channels == c.channels && r->at >= std::int64_t(5.5 * 48000) && r->at < 5.5 * 48000 + 2400);
        CHECK(count >= int(c.seconds) - 2 && worst < (c.straight ? .2 : 1.) && r->straightened == c.straight && x.ended == -1);
    }
}

static void losses() {
    // Windows потеряла четверть секунды: дальше всё на своих местах
    Stage_ x(0, 0);
    CHECK(x.begin(dir / "потери.wav", 0));
    x.run(8, 3.4, .25);
    CHECK(until([&] { return x.r->frames() > 7 * 48000; }));
    auto r = x.r->finish();
    const auto [worst, count] = clicks(*r);
    std::printf("  потеря 0,25 с: щелчков %d, ошибка до %.3f мс\n", count, worst);
    CHECK(count >= 6 && worst < 1);
    // Дальше границы — ни отсчёта
    Stage_ y(0, 0);
    CHECK(y.begin(dir / "граница.wav", 48000, 3 * 48000));
    y.run(4);
    CHECK(until([&] { return y.ended == int(Recorder::End::Reached); }));
    r = y.r->finish();
    CHECK(r && r->at + r->frames <= 3 * 48000 && r->at + r->frames > 3 * 48000 - 100);
    // Слишком коротко — файла нет, записки нет
    Stage_ z(0, 0);
    CHECK(z.begin(dir / "короткая.wav", 0));
    z.run(.08);
    CHECK(!z.r->finish() && !fs::exists(dir / "короткая.wav") && !fs::exists(Recorder::notePath(dir / "короткая.wav")));
    // Микрофон выдернули; вывод пропал
    Stage_ a(0, 0);
    CHECK(a.begin(dir / "выдернули.wav", 0));
    a.run(1.5);
    a.mic->lost(Input::Trouble::Lost);
    CHECK(a.ended == int(Recorder::End::Lost));
    r = a.r->finish();
    CHECK(r && r->frames > 48000);
    Stage_ b(0, 0);
    CHECK(b.begin(dir / "вывод.wav", 0));
    b.run(1);
    b.card->there = false;
    CHECK(until([&] { return b.ended == int(Recorder::End::NoOutput); }));
    CHECK(b.r->finish().has_value());
    // Не началось
    Stage_ c(0, 0);
    c.mic->trouble = Input::Trouble::Denied;
    CHECK(!c.begin(dir / "нельзя.wav", 0) && c.ready == int(Input::Trouble::Denied) && !c.r->finish() && !fs::exists(dir / "нельзя.wav"));
    Stage_ d(0, 0);
    core::writeFile(dir / "занято.wav", "чужое");
    CHECK(!d.begin(dir / "занято.wav", 0) && d.why == "file" && !d.r->finish() && fs::file_size(dir / "занято.wav") == 10);
}

// Программа упала посреди записи
static void rescuing() {
    Stage_ x(-60, 90);
    const fs::path file = dir / "сбой.wav", copy = dir / "после сбоя.wav";
    CHECK(x.begin(file, 48000));
    for (int i = 0; i < 24; ++i) { x.run(10); Sleep(100); }
    CHECK(until([&] { std::string s; core::Json j; core::readFile(Recorder::notePath(file), s); return core::Json::parse(s, j) && j["between"].toInt() > 150 * 48000; }));
    fs::copy_file(file, copy);
    fs::copy_file(Recorder::notePath(file), Recorder::notePath(copy));
    core::Json note;
    const auto r = Recorder::rescue(copy, note);
    CHECK(r && note["track"].toString() == "abc" && r->frames > 150 * 48000 && r->straightened);
    if (r) { const auto [worst, count] = clicks(*r); std::printf("  после сбоя: щелчков %d, ошибка до %.3f мс\n", count, worst); CHECK(count > 150 && worst < .5); }
    x.r->finish();
    CHECK(!Recorder::rescue(dir / "нет.wav", note));
}

// Настоящая карта. Шум тише порога слышимости, но в числах с плавающей запятой он точен
static int real(double seconds) {
    dir = fs::temp_directory_path() / ("lassubbik-record-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    std::mt19937 g(7);
    std::normal_distribution<float> d(0, 3e-4f);
    const std::int64_t length = std::int64_t((seconds + 5) * 48000);
    std::vector<float> s(std::size_t(length) * 2);
    for (std::size_t i = 0; i < s.size(); i += 2) s[i] = s[i + 1] = d(g);
    { WavWriter f; f.create(dir / "noise.wav", 48000, 2); f.add(s.data(), length); f.close(); }
    core::Project p;
    core::Media m; m.id = {1, 1}; m.type = 1; m.path = core::toUtf8(dir / "noise.wav"); m.duration = length * kSample; p.put(m);
    core::Track t; t.id = {1, 2}; t.type = 1; p.put(t);
    core::Clip c; c.id = {1, 3}; c.track = t.id; c.media = m.id; c.length = m.duration; p.put(c);
    Transport tr(deviceOutput());
    tr.setProject(p);
    CHECK(until([&] { return tr.output().alive(); }));
    Recorder r(tr, deviceInput(true));
    std::atomic<int> ready{-1}, ended{-1};
    r.onReady = [&](Input::Trouble x, const std::string &w) { if (x != Input::Trouble::None) std::printf("  %d %s\n", int(x), w.c_str()); ready = int(x); };
    r.onEnd = [&](Recorder::End x) { ended = int(x); };
    r.open({dir / "запись.wav", {}, {}, INT64_MAX});
    CHECK(until([&] { return ready >= 0; }) && ready == 0);
    tr.play(kFlicks);
    r.roll(48000);
    const auto t0 = std::chrono::steady_clock::now();
    while (std::chrono::steady_clock::now() - t0 < std::chrono::duration<double>(seconds)) Sleep(50);
    const auto x = r.finish();
    tr.stop();
    CHECK(x.has_value() && ended == -1);
    if (x) {
        const auto f = WavFile::open(x->file);
        std::printf("  записано %.1f с, %d Гц, часы разошлись на %.2f мс, провалов вывода %d\n", double(x->frames) / x->rate, x->rate, x->drift, tr.gaps());
        // Сдвиг записи против ролика: в начале, в середине и в конце
        double lowest = 1e9, highest = -1e9;
        for (const double part : {.02, .5, .97}) {
            constexpr int n = 96000, reach = 2400;
            const std::int64_t at = std::int64_t(part * double(x->frames - n));
            std::vector<float> a(std::size_t(n * x->channels));
            f->read(at, a.data(), n);
            double best = 0; int shift = 0;
            for (int k = -reach; k <= reach; ++k) {
                double sum = 0;
                for (int i = 0; i < n; ++i) { const std::int64_t j = std::int64_t(double(x->at) + double(at + i) * 48000 / x->rate) + k; if (j >= 0 && j < length) sum += double(a[std::size_t(i * x->channels)]) * s[std::size_t(j) * 2]; }
                if (std::abs(sum) > best) { best = std::abs(sum); shift = k; }
            }
            std::printf("  на %.0f%%: сдвиг %.2f мс\n", part * 100, shift / 48.);
            lowest = std::min(lowest, shift / 48.);
            highest = std::max(highest, shift / 48.);
        }
        // Постоянный сдвиг — особенность петли: она отмечает время не так, как микрофон. Важно, что он не растёт
        CHECK(highest - lowest < 5 && std::abs(highest) < 45);
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("Запись с настоящей карты: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}

int main(int argc, char **argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc > 2) return real(std::atof(argv[2]));
    dir = fs::temp_directory_path() / ("lassubbik-record-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    timeBeginPeriod(1);
    places(); losses(); rescuing();
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("Запись: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
