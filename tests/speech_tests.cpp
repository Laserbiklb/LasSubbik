// Поиск речи: настоящий помощник на голосе Windows (в файл, без звука), кэш, правки, сбои помощника, приглушение в сведении.
#include "files.h"
#include "fit.h"
#include "soundpick.h"
#include "speech.h"
#include <windows.h>
#include <sapi.h>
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
using Wave = std::vector<float>;
static fs::path dir;

template <class F> static bool until(F f, int ms = 30000) { for (int i = 0; i < ms / 5; ++i) { if (f()) return true; Sleep(5); } return f(); }
static double seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// Голос, установленный в Windows, говорит в память; пусто — голосов нет
static Wave say(const wchar_t *text) {
    Wave r;
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ISpVoice *voice = nullptr;
    ISpStream *stream = nullptr;
    IStream *memory = nullptr;
    WAVEFORMATEX f{WAVE_FORMAT_PCM, 1, 48000, 96000, 2, 16, 0};
    if (SUCCEEDED(CoCreateInstance(CLSID_SpVoice, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&voice))) && SUCCEEDED(CoCreateInstance(CLSID_SpStream, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&stream)))
        && SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, &memory)) && SUCCEEDED(stream->SetBaseStream(memory, SPDFID_WaveFormatEx, &f)) && SUCCEEDED(voice->SetOutput(stream, TRUE)) && SUCCEEDED(voice->Speak(text, SPF_DEFAULT, nullptr))) {
        STATSTG s{};
        memory->Stat(&s, STATFLAG_NONAME);
        std::vector<short> v(std::size_t(s.cbSize.QuadPart / 2));
        memory->Seek({}, STREAM_SEEK_SET, nullptr);
        ULONG got = 0;
        memory->Read(v.data(), ULONG(v.size() * 2), &got);
        for (const short x : v) { r.push_back(x / 32768.f); r.push_back(x / 32768.f); }
    }
    if (memory) memory->Release();
    if (stream) stream->Release();
    if (voice) voice->Release();
    // Тишина по краям — долой
    const auto loud = [](float x) { return std::abs(x) > .01f; };
    const auto a = std::find_if(r.begin(), r.end(), loud);
    if (a == r.end()) return {};
    r.erase(r.begin(), a - (a - r.begin()) % 2);
    r.resize(std::size_t(r.size() - std::size_t(std::find_if(r.rbegin(), r.rend(), loud) - r.rbegin())) / 2 * 2);
    return r;
}
static void put(Wave &to, double at, const Wave &w, float k = 1) { for (std::size_t i = 0; i < w.size() && std::size_t(at * kRate) * 2 + i < to.size(); ++i) to[std::size_t(at * kRate) * 2 + i] += w[i] * k; }
static fs::path wav(const std::string &name, const Wave &w) { const fs::path p = dir / name; WavWriter f; f.create(p, kRate, 2); f.add(w.data(), std::int64_t(w.size() / 2)); f.close(); return p; }
static core::Media sourceOf(core::Project &p, int n, const fs::path &file, double length) { core::Media m; m.id = {1, std::uint64_t(n)}; m.type = 1; m.path = core::toUtf8(file); m.duration = std::int64_t(length * kFlicks); p.put(m); return m; }
static core::Track track(core::Project &p, int n) { core::Track t; t.id = {2, std::uint64_t(n)}; t.type = 1; t.order = -n; p.put(t); return t; }
static core::Clip clip(core::Project &p, int n, int on, const core::Media &m, double start, double in, double length) { core::Clip c; c.id = {3, std::uint64_t(n)}; c.track = {2, std::uint64_t(on)}; c.media = m.id; c.start = std::int64_t(start * kFlicks); c.in = std::int64_t(in * kFlicks); c.length = std::int64_t(length * kFlicks); c.content = core::SoundKind::Mix; p.put(c); return c; }
static core::VoiceOf from(const SpeechStore &s) { return [&s](const core::Media &m, const core::Clip &c) { return s.find(m, c); }; }

static void speaking() {
    const Wave voice = say(L"This is a test of the program. We are talking about music and sound.");
    if (voice.empty()) { std::printf("  голосов в Windows нет: проверка на речи пропущена\n"); return; }
    const double length = double(voice.size() / 2) / kRate;
    std::printf("  голос: %.1f с\n", length);
    // Тишина, речь, музыка без речи, тихая речь в шуме. Второй раз — на стыке кусков по 30 с
    Wave w(std::size_t(kRate) * 90 * 2);
    std::mt19937 g(1);
    std::normal_distribution<float> d(0, .002f);
    for (float &x : w) x = d(g);
    put(w, 5, voice);
    for (int i = 15 * kRate; i < 25 * kRate; ++i) for (int c = 0; c < 2; ++c) { const double t = double(i) / kRate; w[std::size_t(i) * 2 + std::size_t(c)] += float(.15 * (std::sin(t * 1382) + std::sin(t * 1741) + std::sin(t * 2073)) * std::exp(-std::fmod(t, .5) * 5)); }
    put(w, 29, voice);
    put(w, 60, voice, .1f);
    core::Project p;
    const core::Media m = sourceOf(p, 1, wav("речь.wav", w), 90), music = sourceOf(p, 2, wav("музыка.wav", Wave(std::size_t(kRate) * 90 * 2, .25f)), 90);
    track(p, 1);
    core::Track t = track(p, 2);
    core::Clip c = clip(p, 1, 1, m, 0, 0, 90);
    clip(p, 2, 2, music, 0, 0, 90);
    const fs::path cache = dir / "кэш";
    const auto edits = std::make_shared<EditStore>();
    const auto store = std::make_shared<SpeechStore>(edits);
    std::atomic<int> changes{0};
    store->onChange = [&] { ++changes; };
    store->setFolder(cache, [&] { fs::create_directories(cache); });
    store->want(p);
    Sleep(50);
    CHECK(!store->find(m, c) && changes == 0);                 // никто не тихнет — ничего и не ищем
    t.duck.under = {2, 1};
    p.put(t);
    const double t0 = seconds();
    store->want(p);
    CHECK(store->state(p, {2, 1}) == SpeechStore::State::Working);
    CHECK(until([&] { return store->state(p, {2, 1}) == SpeechStore::State::Ready; }));
    std::printf("  90 с звука: %.0f мс вместе с запуском помощника\n", (seconds() - t0) * 1000);
    const core::Spans s = core::spokenOn(p, {2, 1}, 50, 1000, from(*store));
    for (const auto &x : s) std::printf("    речь %.2f–%.2f\n", double(x.from) / kRate, double(x.to) / kRate);
    CHECK(s.size() == 3);
    if (s.size() == 3) for (int i = 0; i < 3; ++i) { const double at = i == 0 ? 5 : i == 1 ? 29 : 60; CHECK(std::abs(double(s[std::size_t(i)].from) / kRate - at) < .2 && std::abs(double(s[std::size_t(i)].to) / kRate - at - length) < .35); }

    // Сведение: музыка тише там, где говорят, и ровно настолько
    Mixer mix;
    mix.speech = store;
    core::Project only = p;                                    // голос слышать не нужно, но «только эта» приглушению не мешает
    core::Track solo = t; solo.solo = true; only.put(solo);
    mix.setProject(only);
    const auto level = [&](double at) { Wave b(960); mix.mix(std::int64_t(at * kRate), b.data(), 480); return core::decibels(b[400] / .25); };
    CHECK(std::abs(level(3)) < 1e-3 && std::abs(level(6) + 12) < 1e-3 && std::abs(level(20)) < 1e-3 && std::abs(level(30) + 12) < 1e-3 && std::abs(level(80)) < 1e-3);
    // Готовое видео и измерение — с тем же приглушением; без найденной речи измерение её дожидается
    const auto fresh = std::make_shared<SpeechStore>(edits);
    const Measured loud = measure(only, 5 * kFlicks, 7 * kFlicks, {}, {}, {edits, fresh}), plain = measure(only, 20 * kFlicks, 22 * kFlicks, {}, {}, {edits, fresh});
    CHECK(loud.truePeak > 0 && plain.truePeak > 0 && !loud.noSpeech);
    CHECK(fresh->state(p, {2, 1}) == SpeechStore::State::Ready);
    const auto a = fresh->find(m, c), b = store->find(m, c);
    CHECK(a && b && a->parts.size() == b->parts.size() && *a->parts[1] == *b->parts[1]);      // считается каждый раз одинаково

    // Подрезка, скорость, сдвиг, чуткость — поиска нет; другой канал — есть
    c.in = 10 * kFlicks; c.length = 40 * kFlicks; c.start = 3 * kFlicks;
    p.put(c);
    CHECK(store->state(p, {2, 1}) == SpeechStore::State::Ready);
    c.channels = core::Channels::Left;
    p.put(c);
    CHECK(store->state(p, {2, 1}) == SpeechStore::State::Working);
    store->want(p);
    CHECK(until([&] { return store->state(p, {2, 1}) == SpeechStore::State::Ready; }));
    // Закрыли и открыли: читается из кэша, помощник не нужен
    CHECK(until([&] { int n = 0; for (const auto &x : fs::directory_iterator(cache)) { if (x.path().extension() == L".tmp") return false; ++n; } return n == 2; }));     // .tmp — ещё дописывается
    SpeechStore::setHelper(dir / "нет.exe");
    SpeechStore again(edits);
    again.setFolder(cache, {});
    again.want(p);
    CHECK(until([&] { return again.state(p, {2, 1}) == SpeechStore::State::Ready; }, 3000));
    const auto read = again.find(m, c), kept = store->find(m, c);
    CHECK(read && kept && *read->parts[1] == *kept->parts[1]);
    SpeechStore::setHelper({});
    // Испорченный кэш не страшен
    for (const auto &x : fs::directory_iterator(cache)) core::writeFile(x.path(), "LASRECH1мусор");
    SpeechStore third(edits);
    third.setFolder(cache, {});
    third.want(p);
    CHECK(until([&] { return third.state(p, {2, 1}) == SpeechStore::State::Ready; }));
    // Разовый эффект меняет звук — ищется в нём
    core::Clip silent = c;
    core::EditStep e = core::newEdit(c, core::SoundEdit::Amplify);
    e.v[0] = -60;
    silent = *core::withEdit(c, c, e);
    silent = *core::withEdit(silent, silent, e);
    core::Project q = p;
    q.put(silent);
    CHECK(third.finish(q) == SpeechStore::Waited::Done && core::spokenOn(q, {2, 1}, 50, 400, from(third)).empty());
}

// «Что в звуке»: файлы слушаются сами, без приглушения; приглушение и готовое видео этого не ждут
static void sorting() {
    const Wave voice = say(L"This is a test of the program. We are talking about music and sound. The microphone was too far away, so there was a lot of noise.");
    core::Project p;
    track(p, 1);
    Wave tune(std::size_t(kRate) * 40 * 2);
    for (std::size_t i = 0; i < tune.size(); ++i) tune[i] = float(.2 * std::sin(double(i / 2) / kRate * 2764) + .1 * std::sin(double(i / 2) / kRate * 4146));
    const core::Media music = sourceOf(p, 2, wav("мелодия.wav", tune), 40), lost = sourceOf(p, 3, dir / "пропал.wav", 40);
    const auto add = [&](int n, const core::Media &m) { core::Clip c = clip(p, n, 1, m, n * 50, 0, 40); c.content = core::SoundKind::Auto; p.put(c); return c; };
    const core::Clip b = add(2, music), c = add(3, lost);
    SpeechStore s;
    const auto of = [&](const core::Clip &x) { return core::contentOf(p, x, [&](const core::Media &m, int stream) { return s.share(m, stream); }); };
    CHECK(of(b) == core::SoundKind::Music && !s.share(music, 0));
    s.want(p);
    CHECK(until([&] { return s.share(music, 0).has_value(); }) && of(b) == core::SoundKind::Music && of(c) == core::SoundKind::Music);
    std::printf("  мелодия: речи %.0f %%\n", s.share(music, 0).value_or(-1) * 100);
    if (!voice.empty()) {
        const core::Media talk = sourceOf(p, 1, wav("рассказ.wav", voice), double(voice.size() / 2) / kRate);
        const core::Clip a = add(1, talk);
        s.want(p);
        CHECK(until([&] { return s.share(talk, 0).has_value(); }) && of(a) == core::SoundKind::Voice);
        std::printf("  рассказ: речи %.0f %%\n", s.share(talk, 0).value_or(-1) * 100);
    }
    CHECK(s.finish(p) == SpeechStore::Waited::Done);
    // Помощника нет — решает длина, и на каждую правку заново не запускается
    SpeechStore::setHelper(dir / "нет.exe");
    SpeechStore t;
    std::atomic<int> told{0};
    t.onChange = [&] { ++told; };
    t.want(p);
    CHECK(until([&] { return told > 0; }) && !t.share(music, 0));
    Sleep(100);
    const int was = told;
    for (int i = 0; i < 3; ++i) t.want(p);
    Sleep(200);
    CHECK(told <= was + 1);
    SpeechStore::setHelper({});
}

static void trouble() {
    core::Project p;
    const core::Media m = sourceOf(p, 1, wav("шум.wav", Wave(std::size_t(kRate) * 600 * 2, .01f)), 600);
    track(p, 1);
    core::Track t = track(p, 2);
    t.duck.under = {2, 1};
    p.put(t);
    clip(p, 1, 1, m, 0, 0, 600);
    // Помощника нет, помощник падает, помощник не тот
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    for (const fs::path &bad : {dir / "нет.exe", fs::path(self)}) {
        SpeechStore::setHelper(bad);
        SpeechStore s;
        std::atomic<int> told{0};
        s.onChange = [&] { ++told; };
        s.want(p);
        CHECK(until([&] { return s.state(p, {2, 1}) == SpeechStore::State::Lost && told > 0; }));
        CHECK(s.finish(p) == SpeechStore::Waited::Failed);
        CHECK(measure(p, 0, kFlicks, {}, {}, {{}, std::shared_ptr<SpeechStore>(&s, [](auto *) {})}).noSpeech);
    }
    SpeechStore::setHelper({});
    // Остановить можно сразу; закрытие посреди поиска не ждёт
    double t0 = seconds();
    {
        SpeechStore s;
        std::stop_source stop;
        double most = 0;
        CHECK(s.finish(p, stop.get_token(), [&](double v) { most = std::max(most, v); if (v > .1) stop.request_stop(); }) == SpeechStore::Waited::Stopped && most > 0 && most < 1);
        t0 = seconds();
    }
    CHECK(seconds() - t0 < 1.5);
    // Файла нет — речи в нём нет, его не ждут
    core::Media lost = m;
    lost.path = "Z:/нет.wav";
    p.put(lost);
    SpeechStore s;
    CHECK(s.finish(p) == SpeechStore::Waited::Done);
    // Полчаса звука — скорость
    core::Project q;
    const core::Media half = sourceOf(q, 1, dir / "шум.wav", 600);
    track(q, 1); q.put(t);
    clip(q, 1, 1, half, 0, 0, 600);
    t0 = seconds();
    CHECK(s.finish(q) == SpeechStore::Waited::Done);
    std::printf("  10 минут звука: %.1f с\n", seconds() - t0);
    CHECK(seconds() - t0 < 60);
}

int main(int argc, char **argv) {
    if (argc > 1 && !std::strcmp(argv[1], "--speech")) TerminateProcess(GetCurrentProcess(), 3);       // «помощник, который падает»
    SetConsoleOutputCP(CP_UTF8);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    dir = fs::temp_directory_path() / ("lassubbik-speech-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    speaking(); sorting(); trouble();
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("Поиск речи: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
