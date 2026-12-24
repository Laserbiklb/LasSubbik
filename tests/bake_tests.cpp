// Готовый звук после разовых эффектов: файлы, досчёт в фоне, просмотр и готовое видео, пропавшие файлы, уборка.
#include "files.h"
#include "fit.h"
#include "transport.h"
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <random>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
namespace fs = std::filesystem;
using namespace sound;
using core::kFlicks, core::SoundEdit;
using Wave = std::vector<float>;
static fs::path dir;

static double differ(const Wave &a, const Wave &b) { double r = a.size() == b.size() ? 0 : 1e9; for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i) r = std::max(r, double(std::abs(a[i] - b[i]))); return r; }
static Wave speech(double seconds, unsigned seed) {
    std::mt19937 g(seed);
    std::normal_distribution<float> d(0, .003f);
    Wave w(std::size_t(seconds * kRate) * 2);
    for (std::size_t i = 0; i < w.size() / 2; ++i) {
        const double t = double(i) / kRate, loud = std::pow(std::max(0., std::sin(t * 1.7)), 3) * .5;
        w[i * 2] = d(g) + float(loud * std::sin(t * 1400));
        w[i * 2 + 1] = d(g) + float(loud * std::sin(t * 1900) * .7);
    }
    return w;
}
static fs::path wav(const std::string &name, const Wave &w) { const fs::path p = dir / name; WavWriter f; f.create(p, kRate, 2); f.add(w.data(), std::int64_t(w.size() / 2)); f.close(); return p; }
static core::Media sourceOf(core::Project &p, int n, const fs::path &file, double seconds) { core::Media m; m.id = {2, std::uint64_t(n)}; m.type = 1; m.path = core::toUtf8(file); m.duration = std::int64_t(seconds * kFlicks); p.put(m); return m; }
static core::Clip clip(core::Project &p, int n, const core::Media &m, double start, double in, double length) {
    core::Track t; t.id = {1, 1}; t.type = 1; if (!p.get<core::Track>(t.id)) p.put(t);
    core::Clip c; c.id = {3, std::uint64_t(n)}; c.track = t.id; c.media = m.id; c.start = std::int64_t(start * kFlicks); c.in = std::int64_t(in * kFlicks); c.length = std::int64_t(length * kFlicks);
    p.put(c);
    return c;
}
static Wave mixed(const core::Project &p, double from, double seconds, bool film, std::shared_ptr<const EditStore> store = {}) {
    Mixer m(film);
    m.edits = std::move(store);
    m.setProject(p);
    Wave s(std::size_t(seconds * kRate) * 2);
    for (std::size_t i = 0; i < s.size(); i += 960) m.mix(std::int64_t(from * kRate) + std::int64_t(i / 2), s.data() + i, int(std::min<std::size_t>(480, (s.size() - i) / 2)));
    return s;
}
template <class F> static bool until(F f, int ms = 8000) { for (int i = 0; i < ms / 5; ++i) { if (f()) return true; Sleep(5); } return f(); }
static int files(const fs::path &d) { int n = 0; std::error_code ec; for (fs::directory_iterator it(d, ec), end; !ec && it != end; ++it) ++n; return n; }

static void wavs() {
    const Wave w = speech(3, 1);
    const fs::path p = wav("one.wav", w);
    const auto f = WavFile::open(p);
    Wave r(w.size());
    CHECK(f && f->frames() == kRate * 3 && f->channels() == 2 && f->rate() == kRate && f->read(0, r.data(), f->frames()) && r == w && !f->read(1, r.data(), f->frames()));
    media::Sound s;                                            // и FFmpeg читает его так же
    CHECK(s.open(p) == media::Fail::None && s.read(0, r.data(), kRate * 3) && r == w);
    WavWriter again;
    CHECK(again.create(p, kRate, 2) != core::Error::None);     // занятое имя не затирается
    // Оборванная запись: длина в начале файла старая, а звук уже есть
    WavWriter half;
    half.create(dir / "half.wav", 44100, 1);
    half.add(w.data(), 1000);
    half.header();
    half.add(w.data(), 500);
    const auto h = WavFile::open(dir / "half.wav");
    CHECK(h && h->frames() == 1500 && h->channels() == 1 && h->rate() == 44100);
    half.close();
    fs::remove(dir / "half.wav");
    CHECK(WavFile::open(dir / "нет.wav") == nullptr);
    std::ofstream(dir / "bad.wav") << std::string(500, 'x');
    CHECK(WavFile::open(dir / "bad.wav") == nullptr);
}

static void baking() {
    const Wave w = speech(60, 2);
    core::Project p;
    const core::Media m = sourceOf(p, 1, wav("long.wav", w), 60);
    core::Clip c = clip(p, 1, m, 0, 20, 10);
    const auto store = std::make_shared<EditStore>();
    const fs::path folder = dir / "данные" / "audio" / "edits";
    int made = 0, changes = 0;
    store->setFolder(folder, [&] { ++made; });
    store->onChange = [&] { ++changes; };
    // Нормализация половины клипа
    core::EditStep e = core::newEdit(c, SoundEdit::Normalize, core::Span{25 * kRate, 30 * kRate});
    CHECK(!e.whole && !e.atStart && e.atEnd);
    core::EditLevels l;
    CHECK(editLevels(m, c, e, l) && l.peak() > .3 && l.peak() < .6);
    double shown = 0;
    EditMade r = makeEdit(m, c, e, *store, {}, [&](double v) { CHECK(v >= shown - 1e-9 && v <= 1 + 1e-9); shown = v; });
    CHECK(r.result == EditMade::Result::Done && shown > .99 && made == 1 && files(folder) == 1 && std::abs(r.step.gain * l.centered() - core::gainOf(-1)) < 1e-6);
    auto k = core::withEdit(c, c, r.step);
    CHECK(k.has_value());
    p.put(*k);
    CHECK(store->state(*k, m) == EditStore::State::Ready);
    // Просмотр из готового файла и готовое видео со счётом на месте — одно и то же
    const Wave seen = mixed(p, 0, 10, false, store), film = mixed(p, 0, 10, true);
    CHECK(differ(seen, film) == 0);
    double peak = 0;
    for (std::size_t i = std::size_t(kRate) * 11; i < seen.size(); ++i) peak = std::max(peak, double(std::abs(seen[i])));
    CHECK(std::abs(core::decibels(peak) + 1) < 1e-3);
    const Wave plain(w.begin() + std::ptrdiff_t(kRate) * 40, w.begin() + std::ptrdiff_t(kRate) * 50);
    CHECK(differ(Wave(seen.begin(), seen.begin() + kRate * 10), plain) == 0);
    // Второй шаг поверх первого, клип задом наперёд и быстрее
    k->reversed = true;
    k->speedNum = 2;
    k->length /= 2;
    k->out = k->in + 10 * kFlicks;
    r = makeEdit(m, *k, core::newEdit(*k, SoundEdit::FadeIn), *store);
    k = core::withEdit(*k, *k, r.step);
    p.put(*k);
    const Wave back = mixed(p, 0, 5, false, store);
    CHECK(differ(back, mixed(p, 0, 5, true)) == 0 && std::abs(back[0]) < .001);
    double begin = 0, end = 0;
    for (std::size_t i = 0; i < 9600; ++i) begin = std::max(begin, double(std::abs(back[i]))), end = std::max(end, double(std::abs(back[back.size() - 1 - i])));
    CHECK(end > begin * 3);                                    // появление — по ходу клипа, хотя файл идёт назад
    // Вытянули край далеко за готовое: пока считается, слышен исходный звук, потом то же, что в готовом видео
    c = *k;
    c.reversed = false;
    c.speedNum = 1;
    c.out = 0;
    c.in = 0;
    c.length = 55 * kFlicks;
    p.put(c);
    CHECK(store->state(c, m) != EditStore::State::Ready);
    Mixer live;
    live.edits = store;
    live.setProject(p);
    Wave first(960);
    live.mix(0, first.data(), 480);
    CHECK(std::equal(first.begin(), first.end(), w.begin()));
    changes = 0;
    store->want(p);
    CHECK(until([&] { return store->state(c, m) == EditStore::State::Ready; }) && until([&] { return changes > 0; }));
    live.setProject(p);
    Wave now(std::size_t(kRate) * 55 * 2);
    for (std::size_t i = 0; i < now.size(); i += 960) live.mix(std::int64_t(i / 2), now.data() + i, 480);
    CHECK(differ(now, mixed(p, 0, 55, true)) == 0);
    // Разрезали — файл один на обе половины
    core::Clip right = c;
    right.id = {3, 9};
    right.start = right.in = 30 * kFlicks;
    right.length = 25 * kFlicks;
    c.length = 30 * kFlicks;
    p.put(c); p.put(right);
    const int count = files(folder);
    store->want(p);
    Sleep(100);
    CHECK(files(folder) == count && store->state(right, m) == EditStore::State::Ready && differ(mixed(p, 0, 55, false, store), now) == 0);

    // Файлы стёрли — досчитываются сами; программу закрыли и открыли — находятся
    const auto second = std::make_shared<EditStore>();
    second->setFolder(folder, {});
    second->want(p);
    CHECK(until([&] { return second->state(c, m) == EditStore::State::Ready; }) && files(folder) == count);
    for (const auto &x : fs::directory_iterator(folder)) fs::remove(x.path());
    const auto third = std::make_shared<EditStore>();
    third->setFolder(folder, {});
    third->want(p);
    CHECK(until([&] { return third->state(c, m) == EditStore::State::Ready && third->state(right, m) == EditStore::State::Ready; }) && differ(mixed(p, 0, 55, false, third), now) == 0);
    // Уборка: остаётся нужное проекту и истории
    third->want({});
    third->sweep({core::editsKey(m, c.edits)});
    CHECK(files(folder) == 1);
    third->sweep({});
    CHECK(files(folder) == 0);
}

static void nothing() {
    core::Project p;
    Wave w = speech(8, 3);
    const core::Media m = sourceOf(p, 1, wav("clean.wav", w), 8);
    const core::Clip c = clip(p, 1, m, 0, 0, 8);
    EditStore store;
    store.setFolder(dir / "e2", {});
    using R = EditMade::Result;
    CHECK(makeEdit(m, c, core::newEdit(c, SoundEdit::Clicks), store).result == R::Nothing && files(dir / "e2") == 0);
    w[200001] = 1;
    core::Project q;
    const core::Media bad = sourceOf(q, 1, wav("click.wav", w), 8);
    CHECK(makeEdit(bad, c, core::newEdit(c, SoundEdit::Clicks), store).result == R::Done);
    const core::Media still = sourceOf(q, 2, wav("zero.wav", Wave(kRate * 4)), 2);
    const core::Clip z = clip(q, 2, still, 0, 0, 2);
    CHECK(makeEdit(still, z, core::newEdit(z, SoundEdit::Normalize), store).result == R::Silent);
    core::Media lost = still;
    lost.path = core::toUtf8(dir / "нет такого.wav");
    CHECK(makeEdit(lost, z, core::newEdit(z, SoundEdit::Gate), store).result == R::NoSource);
    // Остановили посреди счёта — ни файла, ни обрывка
    const core::Media big = sourceOf(q, 3, wav("big.wav", speech(120, 4)), 120);
    const core::Clip b = clip(q, 3, big, 0, 0, 120);
    const int before = files(dir / "e2");
    std::stop_source stop;
    CHECK(makeEdit(big, b, core::newEdit(b, SoundEdit::Gate), store, stop.get_token(), [&](double v) { if (v > .4) stop.request_stop(); }).result == R::Stopped && files(dir / "e2") == before);
    const auto t0 = std::chrono::steady_clock::now();
    CHECK(makeEdit(big, b, core::newEdit(b, SoundEdit::Clipping, core::Span{100000, 5000000}), store).result == R::Done);
    std::printf("  «Починить перегруз» на двух минутах: %.0f мс\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
}

// Исходный файл пропал: пока готового хватает, клип звучит; за его краем — тишина и ни одной ошибки
static void missing() {
    core::Project p;
    const Wave w = speech(40, 5);
    const core::Media m = sourceOf(p, 1, wav("gone.wav", w), 40);
    core::Clip c = clip(p, 1, m, 0, 15, 5);
    const auto store = std::make_shared<EditStore>();
    store->setFolder(dir / "e3", {});
    const EditMade r = makeEdit(m, c, core::newEdit(c, SoundEdit::Amplify), *store);
    c = *core::withEdit(c, c, r.step);
    p.put(c);
    fs::remove(dir / "gone.wav");
    int bad = 0;
    Mixer mix;
    mix.edits = store;
    mix.onBad = [&](const core::Id &) { ++bad; };
    mix.setProject(p);
    Wave s(960);
    mix.mix(kRate, s.data(), 480);
    CHECK(bad == 0 && std::equal(s.begin(), s.end(), w.begin() + std::ptrdiff_t(kRate) * 32));
    c.in = 0;
    c.length = 40 * kFlicks;
    p.put(c);
    store->want(p);
    CHECK(until([&] { return store->state(c, m) == EditStore::State::Lost; }));
    mix.setProject(p);
    mix.mix(kRate, s.data(), 480);
    CHECK(std::all_of(s.begin(), s.end(), [](float x) { return x == 0; }));
    mix.mix(16 * kRate, s.data(), 480);
    CHECK(std::equal(s.begin(), s.end(), w.begin() + std::ptrdiff_t(kRate) * 32));
}

// Правки во время воспроизведения: ни провалов, ни щелчков; проект переехал — файлы отпущены
static void playing() {
    core::Project p;
    Wave tone(std::size_t(kRate) * 60);
    for (std::size_t i = 0; i < tone.size(); ++i) tone[i] = float(.2 * std::sin(double(i / 2) * .02));
    const core::Media m = sourceOf(p, 1, wav("tone.wav", tone), 30);
    core::Clip c = clip(p, 1, m, 0, 0, 30);
    struct Tape : Output {
        Fill fill; std::jthread t; std::atomic<std::int64_t> at{0}; Wave all;
        void start(Fill f) override { fill = std::move(f); at = 0; t = std::jthread([this](std::stop_token s) { while (!s.stop_requested()) { float b[960]; fill(b, 480); all.insert(all.end(), b, b + 960); at += 480; Sleep(10); } }); }
        void stop() override { t = {}; }
        double position() const override { return double(at); }
        std::string text() const override { return "лента"; }
    };
    auto out = std::make_unique<Tape>();
    Tape &tape = *out;
    const auto store = std::make_shared<EditStore>();
    store->setFolder(dir / "e4", {});
    Wave heard;
    std::size_t played = 0;                        // сколько прозвучало до «стоп»: за ним может идти тишина
    {
        Transport t(std::move(out));
        t.mixer().edits = store;
        t.setProject(p);
        t.play(0);
        // Ждём по проигранному, а не по часам: медленная машина за то же время играет меньше
        const auto play = [&](int ms) { const std::int64_t to = tape.at.load() + ms * 48; CHECK(until([&] { return tape.at.load() >= to; })); };
        play(300);
        core::Clip k = c;
        for (int i = 0; i < 6; ++i) {
            core::EditStep e = core::newEdit(k, SoundEdit::Amplify);
            e.v[0] = i % 2 ? 6 : -6;
            k = *core::withEdit(k, k, makeEdit(m, k, e, *store).step);
            p.put(k);
            t.setProject(p);
            play(120);
        }
        store->setFolder(dir / "e5", {});          // «Сохранить» увезло папку проекта
        t.setProject(p);
        play(150);
        std::error_code ec;
        fs::remove_all(dir / "e4", ec);
        CHECK(!fs::exists(dir / "e4"));
        store->want(p);
        CHECK(until([&] { return store->state(k, m) == EditStore::State::Ready; }));
        t.setProject(p);
        play(200);
        CHECK(t.gaps() == 0);
        played = std::size_t(tape.at.load()) * 2;
        t.stop();
        heard = tape.all;
    }
    double jump = 0;
    std::size_t where = 0;
    for (std::size_t i = 4000; i + 2 < played; ++i) if (const double d = std::abs(heard[i + 2] - heard[i]); d > jump) { jump = d; where = i; }
    std::printf("  правки на ходу: самый большой скачок %.4f на %.0f мс, до «стоп» %.0f мс, всего %.0f мс\n", jump, double(where) / 96, double(played) / 96, double(heard.size()) / 96);
    CHECK(heard.size() >= played && played > 48000 && jump < .012);
}

int main() {
    SetConsoleOutputCP(CP_UTF8);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    dir = fs::temp_directory_path() / ("lassubbik-bake-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    for (const auto &[name, f] : {std::pair{"файлы", wavs}, {"счёт", baking}, {"нечего менять", nothing}, {"пропажа", missing}, {"на ходу", playing}}) { std::printf("%s\n", name); f(); }
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("Готовый звук разовых эффектов: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
