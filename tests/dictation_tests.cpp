// Ход распознавания: отрывки, порядок, остановка, сбои, хранение готового — на подставных нейросетях.
// С настоящими: dictation_tests [--card] <папка Qwen3-ASR> <папка ForcedAligner> <файл>
#include "dictation.h"
#include "wav.h"
#include <windows.h>
#include <shellapi.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
namespace fs = std::filesystem;
using namespace neuro;
using core::kFlicks;
static fs::path dir;
static std::int64_t sec(double s) { return std::int64_t(std::llround(s * 1000)) * (kFlicks / 1000); }

static bool pour(HANDLE h, void *data, std::size_t size, bool write) {
    for (char *p = static_cast<char *>(data); size;) {
        DWORD n = 0;
        if (!(write ? WriteFile(h, p, DWORD(size), &n, nullptr) : ReadFile(h, p, DWORD(size), &n, nullptr)) || !n) return false;
        p += n;
        size -= n;
    }
    return true;
}
// Поиск речи: громко — значит говорят
static int loud(HANDLE in, HANDLE out) {
    for (std::int32_t n; pour(in, &n, sizeof n, false);) {
        std::vector<float> x(std::size_t(n) * 512), r(static_cast<std::size_t>(n));
        if (!pour(in, x.data(), x.size() * sizeof(float), false)) break;
        for (std::size_t i = 0; i < r.size(); ++i) { double s = 0; for (std::size_t k = 0; k < 512; ++k) s += double(x[i * 512 + k]) * x[i * 512 + k]; r[i] = s / 512 > .001 ? 1.f : 0.f; }
        if (!pour(out, r.data(), r.size() * sizeof(float), true)) break;
    }
    return 0;
}
// Счёт: одна видеокарта с 4 ГБ, больше ничего не умеет
static int cards(HANDLE in, HANDLE out) {
    for (;;) {
        struct { Order order; std::uint32_t none; std::uint64_t size; } head;
        if (!pour(in, &head, sizeof head, false)) return 0;
        std::vector<char> body(std::size_t(head.size));
        if (!pour(in, body.data(), body.size(), false)) return 0;
        Writer w;
        if (head.order == Order::Cards) { w.num(std::uint32_t(1)); w.text("Отдельная"); w.num(std::uint32_t(0x10DE)); w.num(std::uint64_t(4096) << 20); w.num(std::int32_t(0)); }
        struct { Answer answer; std::uint32_t none; std::uint64_t size; } back{Answer::Ok, 0, w.data.size()};
        if (!pour(out, &back, sizeof back, true) || !pour(out, w.data.data(), w.data.size(), true)) return 0;
    }
}

// Гудок там, где «говорят»
static core::Media file(const char *name, double length, std::initializer_list<std::pair<double, double>> speech) {
    std::vector<float> x(std::size_t(length * 48000) * 2);
    for (const auto &[a, b] : speech) for (std::size_t i = std::size_t(a * 48000); i < std::size_t(b * 48000); ++i) x[i * 2] = x[i * 2 + 1] = float(.3 * std::sin(double(i) * .05));
    sound::WavWriter w;
    CHECK(w.create(dir / core::fromUtf8(name), 48000, 2) == core::Error::None);
    w.add(x.data(), std::int64_t(x.size() / 2));
    w.close();
    core::Media m;
    m.id = core::Id::make();
    m.path = core::toUtf8(dir / core::fromUtf8(name));
    m.duration = sec(length);
    m.print = name;
    return m;
}
static core::HeardClip clip(const core::Media &m, double at, double in, double length, int speed = 1) {
    core::HeardClip h;
    h.media = m;
    h.clip.start = sec(at);
    h.clip.in = sec(in);
    h.clip.length = sec(length);
    h.clip.speedNum = speed;
    h.from = h.clip.start;
    h.to = h.from + h.clip.length;
    return h;
}

struct Fake {
    int texts = 0, times = 0;
    std::vector<std::pair<char, int>> order;       // что считалось и сколько секунд звука было
    std::function<void(Room &, char)> before;
    Ears ears(bool together = false) {
        Ears e;
        e.name = "подставная";
        e.text = [this](Room &r, const std::vector<float> &s, const Ears::Progress &p) {
            if (before) before(r, 't');
            ++texts;
            order.push_back({'t', int(s.size() / 16000)});
            p(.5);
            return std::string("Hello, world.");
        };
        e.times = [this](Room &r, const std::vector<float> &s, const std::vector<std::string> &w) {
            if (before) before(r, 'w');
            ++times;
            order.push_back({'w', int(s.size() / 16000)});
            CHECK(w == std::vector<std::string>{"Hello,", "world."});
            return std::vector<hear::Times>{{250, 750}, {1000, 1010}};
        };
        e.together = [together](const Room &) { return together; };
        return e;
    }
};
static bool about(std::int64_t t, double s) { return std::abs(double(t) / double(kFlicks) - s) < .04; }     // шаг поиска речи — 32 мс

static void order() {
    // Две реплики рядом — один отрывок, третья через 45 секунд — свой
    const core::Media m = file("речь.wav", 100, {{5, 10}, {12, 15}, {60, 65}}), quiet = file("тихо.wav", 20, {});
    Bench bench;
    {
        Fake f;
        std::vector<Hearing> seen;
        const Heard h = dictate(bench, f.ears(), {clip(m, 1000, 0, 100)}, {}, {}, [&](const Hearing &x) { seen.push_back(x); });
        CHECK(h.trouble.empty() && h.speech && h.gpu && !h.cpu && !h.stopped && !h.fellBack && h.done == h.all && h.all == sec(100));
        CHECK(f.order == std::vector<std::pair<char, int>>{{'t', 10}, {'t', 5}, {'w', 10}, {'w', 5}});      // сначала весь текст: вместе модели не помещаются
        CHECK(h.words.size() == 1 && h.words[0].size() == 4);
        if (h.words[0].size() == 4) {
            CHECK(about(h.words[0][0].from, 1005) && about(h.words[0][0].to, 1005.5) && h.words[0][0].text == "Hello,");
            CHECK(h.words[0][1].to - h.words[0][1].from == sec(.06) && about(h.words[0][2].from, 1060));      // слово не короче 60 мс
        }
        bool grows = true;
        for (std::size_t i = 1; i < seen.size(); ++i) grows = grows && seen[i].part >= seen[i - 1].part - 1e-9;
        CHECK(grows && seen.back().part < 1 && seen.back().doing == Hearing::Times && seen.back().of == 2);
        CHECK(std::any_of(seen.begin(), seen.end(), [](const Hearing &x) { return x.doing == Hearing::Text && x.now == 2 && x.of == 2; }));
    }
    {   // Сильная видеокарта: каждый отрывок — до конца
        Fake f;
        dictate(bench, f.ears(true), {clip(m, 0, 0, 100)}, {}, {});
        CHECK(f.order == std::vector<std::pair<char, int>>{{'t', 10}, {'w', 10}, {'t', 5}, {'w', 5}});
    }
    {   // Часть клипа вдвое быстрее; без речи; пропавший файл рядом с целым
        Fake f;
        core::HeardClip fast = clip(m, 10, 50, 20, 2);
        const Heard h = dictate(bench, f.ears(), {fast}, {}, {});
        CHECK(h.words[0].size() == 2 && about(h.words[0][0].from, 15) && about(h.words[0][0].to, 15.25));
        const Heard none = dictate(bench, f.ears(), {clip(quiet, 0, 0, 20)}, {}, {});
        CHECK(!none.speech && none.trouble.empty() && none.done == none.all && none.words[0].empty() && f.texts == 1);
        core::Media lost = quiet;
        lost.path = core::toUtf8(dir / L"нет.wav");
        const Heard half = dictate(bench, f.ears(), {clip(lost, 0, 0, 20), clip(m, 20, 50, 20)}, {}, {});
        CHECK(half.trouble.empty() && half.words[0].empty() && half.words[1].size() == 2 && half.done == sec(20));
        CHECK(!dictate(bench, f.ears(), {clip(lost, 0, 0, 20)}, {}, {}).trouble.empty());
        CHECK(!dictate(bench, f.ears(), {clip(m, 0, 60, .2)}, {}, {}).speech);
    }
}

static void keeping() {
    const core::Media m = file("запас.wav", 100, {{5, 10}, {40, 45}, {80, 85}});
    const fs::path a = dir / "данные", b = dir / "переехали";
    fs::path now = a;
    int made = 0;
    const Keep keep{[&] { return now; }, [&] { ++made; }};
    Bench bench;
    Fake f;
    std::stop_source stop;
    f.before = [&](Room &, char c) { if (c == 'w' && f.times == 1) { stop.request_stop(); throw Stopped(); } };
    const std::vector<core::HeardClip> all{clip(m, 0, 0, 100)};
    const Heard h = dictate(bench, f.ears(), all, keep, stop.get_token());
    CHECK(h.stopped && h.trouble.empty() && f.texts == 3 && f.times == 1 && h.words[0].size() == 2 && h.done > sec(5) && h.done < sec(6) && made > 0);
    // Папку перенесли; текст остался, досчитывается только время
    fs::rename(a, b);
    now = b;
    f.before = {};
    const Heard again = dictate(bench, f.ears(), all, keep, {});
    CHECK(f.texts == 3 && f.times == 3 && again.words[0].size() == 6 && again.done == again.all && !fs::exists(a));
    // Всё готово: нейросети не зовутся, даже когда их нет
    Fake none;
    none.before = [](Room &, char) { throw Trouble(Trouble::Failed, "не должны звать"); };
    const Heard ready = dictate(bench, none.ears(), all, keep, {});
    CHECK(ready.trouble.empty() && ready.words[0].size() == 6 && !ready.gpu && !ready.cpu);
    CHECK(ready.words[0][3].from == again.words[0][3].from && ready.words[0][3].text == "world.");
    // Другая модель или испорченный файл — распознаётся снова
    Ears other = f.ears();
    other.name = "другая";
    dictate(bench, other, all, keep, {});
    CHECK(f.texts == 6);
    for (const auto &e : fs::directory_iterator(b / "speech")) core::writeFile(e.path(), "{\"pieces\": [{\"from\": 1");
    CHECK(dictate(bench, f.ears(), all, keep, {}).words[0].size() == 6 && f.texts == 9);
}

static void trouble() {
    const core::Media m = file("сбой.wav", 60, {{5, 10}, {40, 45}});
    const std::vector<core::HeardClip> all{clip(m, 0, 0, 60)};
    Bench bench;
    {   // Видеокарте не хватило памяти на втором отрывке: первый не пересчитывается
        Fake f;
        f.before = [&](Room &r, char) { if (r.card() >= 0 && f.texts == 1) throw Trouble(Trouble::Memory, "мало"); };
        const Heard h = dictate(bench, f.ears(), all, {}, {});
        CHECK(h.trouble.empty() && h.fellBack && h.gpu && h.cpu && f.texts == 2 && h.words[0].size() == 4);
    }
    {   // Ошибка посреди работы: готовое отдаётся
        Fake f;
        f.before = [&](Room &, char c) { if (c == 'w' && f.times == 1) throw std::runtime_error("сломалась"); };
        const Heard h = dictate(bench, f.ears(), all, {}, {});
        CHECK(!h.trouble.empty() && !h.stopped && h.words[0].size() == 2 && h.done < h.all);
    }
    sound::SpeechStore::setHelper(dir / "нет.exe");
    Fake f;
    const Heard h = dictate(bench, f.ears(), all, {}, {});
    CHECK(!h.trouble.empty() && !f.texts);
}

static int real(const std::vector<fs::path> &a, bool card) {
    Bench bench;
    bench.setCpuOnly(!card);
    core::Media m;
    m.path = core::toUtf8(a.at(2));
    m.duration = sec(a.size() > 3 ? std::stod(a[3].string()) : 3600);
    if (a[2].extension() == ".wav") { const double all = double(fs::file_size(a[2])) / 2 / 16000; m.duration = std::min(m.duration, sec(all)); }
    const auto t = std::chrono::steady_clock::now();
    const core::HeardClip c = clip(m, 0, 0, double(m.duration) / double(kFlicks));
    const Heard h = dictate(bench, realEars(a[0], a[1]), {c}, {}, {});
    const auto cues = core::cuesFrom(h.words[0], c.from, c.to);
    for (const auto &x : cues) std::printf("%7.2f %7.2f  %s\n", double(x.from) / double(kFlicks), double(x.to) / double(kFlicks), x.text.c_str());
    std::printf("Реплик %zu, слов %zu, %.1f с звука за %.1f с, видеокарта: %d, процессор: %d %s %s\n", cues.size(), h.words[0].size(), double(h.done) / double(kFlicks), std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count(), h.gpu, h.cpu, h.trouble.c_str(), h.card.c_str());
    return h.trouble.empty() ? 0 : 1;
}

int main() {
    SetConsoleOutputCP(CP_UTF8);
    const auto handle = [](const wchar_t *s) { return reinterpret_cast<HANDLE>(static_cast<std::uintptr_t>(std::wcstoull(s, nullptr, 16))); };
    int argc = 0;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argc == 5 && !std::wcscmp(argv[1], L"--net")) return cards(handle(argv[2]), handle(argv[3]));
    if (argc == 4 && !std::wcscmp(argv[1], L"--speech")) return loud(handle(argv[2]), handle(argv[3]));
    if (argc > 3) {
        const bool card = !std::wcscmp(argv[1], L"--card");
        return real({argv + 1 + card, argv + argc}, card);
    }
    dir = fs::temp_directory_path() / ("las_dictation_" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    Bench::setHelper(argv[0]);
    sound::SpeechStore::setHelper(argv[0]);
    order();
    keeping();
    trouble();
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("Ход распознавания: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
