// Распознавание через сервис целиком: куски, хранение готового, обрыв связи, остаток, уточнение времени слов. Сеть и нейросеть — подставные.
#include "flac.h"
#include "json.h"
#include "online.h"
#include "wav.h"
#include <windows.h>
#include <shellapi.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
namespace fs = std::filesystem;
using namespace neuro;
using core::kFlicks;
using D = OnlineHearing;
static fs::path dir;
static std::int64_t sec(double s) { return std::int64_t(std::llround(s * 1000)) * (kFlicks / 1000); }
static bool about(std::int64_t t, double s) { return std::abs(double(t) / double(kFlicks) - s) < .002; }

static bool pour(HANDLE h, void *data, std::size_t size, bool write) {
    for (char *p = static_cast<char *>(data); size;) {
        DWORD n = 0;
        if (!(write ? WriteFile(h, p, DWORD(size), &n, nullptr) : ReadFile(h, p, DWORD(size), &n, nullptr)) || !n) return false;
        p += n;
        size -= n;
    }
    return true;
}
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
static core::Media file(const char *name, double length) {
    std::vector<float> x(std::size_t(length * 48000) * 2);
    for (std::size_t i = 0; i < x.size(); ++i) x[i] = float(.3 * std::sin(double(i / 2) * .05));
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
    h.clip.id = core::Id::make();
    h.clip.start = sec(at);
    h.clip.in = sec(in);
    h.clip.length = sec(length);
    h.clip.speedNum = speed;
    h.from = h.clip.start;
    h.to = h.from + h.clip.length;
    return h;
}

static const char *kGroq = R"({"segments":[{"start":0,"end":2,"text":" Hello, world. Bye."}],"words":[{"word":"Hello","start":0.5,"end":1.0},{"word":"world","start":1.0,"end":1.4},{"word":"Bye","start":3.0,"end":3.5}]})";
struct Net {
    int asks = 0, good = 1000;                     // good — после скольких ответов пропадает связь
    bool assembly = false;
    std::size_t sent = 0;
    bool marks = false;
    int marked = 0;
    std::function<void()> on;
    Online way() {
        Online o;
        o.service = assembly ? hear::Service::Assembly : hear::Service::Groq;
        o.key = "ключ";
        o.secondMs = .01;
        o.wire = [this](const hear::Ask &a, std::stop_token) -> hear::Answer {
            if (on) on();
            if (++asks > good) return {};
            if (!assembly) return {200, kGroq};
            if (a.url.ends_with("/upload")) { sent = a.body.size(); CHECK(a.body.starts_with("fLaC")); return {200, R"({"upload_url":"https://x/1"})"}; }
            if (a.post) { marked += a.body.find("speaker_labels") != std::string::npos; return {200, R"({"id":"1"})"}; }
            if (marks) return {200, R"({"status":"completed","words":[{"text":"Hello,","start":500,"end":1000,"speaker":"A"},{"text":"world.","start":1000,"end":1500,"speaker":"B"}]})"};
            return {200, R"({"status":"completed","words":[{"text":"Hello,","start":500,"end":1000},{"text":"world.","start":1000,"end":999000}]})"};
        };
        return o;
    }
};

static void groq(const core::Media &m) {
    Net n;
    std::vector<OnlineHearing> seen;
    const core::HeardClip a = clip(m, 100, 5, 10), fast = clip(m, 200, 0, 5, 2);
    OnlineHeard h = dictateOnline(n.way(), {a, fast}, {}, {}, [&](const OnlineHearing &x) { seen.push_back(x); });
    CHECK(h.trouble.empty() && !h.service && h.asked && h.speech && n.asks == 2 && h.done == h.all && h.all == sec(15) && h.left.empty() && !h.refined);
    CHECK(h.words[0].size() == 3 && h.words[0][0].text == "Hello," && about(h.words[0][0].from, 100.5) && about(h.words[0][2].to, 103.5));
    CHECK(h.words[1].size() == 3 && about(h.words[1][0].from, 200.25) && about(h.words[1][2].from, 201.5));      // вдвое быстрее
    bool grows = true;
    for (std::size_t i = 1; i < seen.size(); ++i) grows = grows && seen[i].part >= seen[i - 1].part - 1e-9;
    CHECK(grows && seen[0].doing == D::Reading && seen[1].doing == D::Sending && seen[1].now == 1 && seen[1].of == 1 && seen.back().part < 1);
    // Пропавший файл рядом с целым; пропали все
    core::Media gone = m;
    gone.path = core::toUtf8(dir / L"нет.wav");
    h = dictateOnline(n.way(), {clip(gone, 0, 0, 5), a}, {}, {});
    CHECK(h.trouble.empty() && h.words[0].empty() && h.words[1].size() == 3 && h.done == sec(10) && h.left.empty());
    CHECK(dictateOnline(n.way(), {clip(gone, 0, 0, 5)}, {}, {}).kind == Trouble::Lost);
}

static void lost(const core::Media &m) {
    // Связь пропала на втором клипе: первый готов, остальное — в остатке
    const core::HeardClip a = clip(m, 0, 0, 5), b = clip(m, 10, 5, 5), c = clip(m, 20, 10, 5);
    const Keep keep{[] { return dir / "данные"; }, [] {}};
    Net n;
    n.good = 1;
    OnlineHeard h = dictateOnline(n.way(), {a, b, c}, keep, {});
    CHECK(h.service && h.service->kind == hear::ServiceTrouble::NoLink && !h.trouble.empty() && !h.stopped && h.words[0].size() == 3 && h.words[1].empty() && h.done == sec(5));
    CHECK(h.left.size() == 2 && h.left[0].clip.id == b.clip.id && h.left[0].from == b.from && h.left[0].to == b.to && h.left[1].clip.id == c.clip.id);
    // Повтор берёт готовое, другой сервис — нет
    n = {};
    h = dictateOnline(n.way(), {a, b, c}, keep, {});
    CHECK(n.asks == 2 && h.words[0].size() == 3 && h.words[2].size() == 3 && h.left.empty());
    n = {};
    h = dictateOnline(n.way(), {a, b, c}, keep, {});
    CHECK(!n.asks && !h.asked && h.words[1].size() == 3 && h.done == h.all);
    // Остановка: и клипы, до которых не дошли, — в остатке
    std::stop_source stop;
    n = {};
    n.on = [&] { stop.request_stop(); };
    h = dictateOnline(n.way(), {a, b}, {}, stop.get_token());
    CHECK(h.stopped && h.trouble.empty() && h.left.size() == 2 && !h.done);
}

static void assembly(const core::Media &m) {
    Net n;
    n.assembly = true;
    std::vector<OnlineHearing> seen;
    const OnlineHeard h = dictateOnline(n.way(), {clip(m, 0, 0, 5), clip(m, 50, 5, 10)}, {}, {}, [&](const OnlineHearing &x) { seen.push_back(x); });
    CHECK(h.trouble.empty() && n.asks == 6 && h.words[1].size() == 2 && about(h.words[1][0].from, 50.5) && about(h.words[1][1].to, 60));      // слово не выходит за клип
    CHECK(n.sent > 1000 && n.sent < 10 * 32000);
    CHECK(std::any_of(seen.begin(), seen.end(), [&](const OnlineHearing &x) { return x.doing == D::Sending && x.now == 2 && x.of == 2 && x.flac && x.bytes == n.sent; }));
}

static void speakers(const core::Media &m) {
    const Keep keep{[] { return dir / "голоса"; }, [] {}};
    Net n;
    n.assembly = n.marks = true;
    Online way = n.way();
    way.speakers = true;
    const auto one = clip(m, 0, 0, 5), other = clip(m, 50, 5, 5);
    CHECK(!needVoices({one}, keep) && needVoices({one, other}, keep));      // ещё не распознано — сервис отметит сам
    for (int i = 0; i < 2; ++i) {                  // и сохранённое — с метками
        const auto h = dictateOnline(way, {one}, keep, {});
        CHECK(h.words[0].size() == 2 && h.words[0][0].who == 0 && h.words[0][1].who == 1 && n.marked == 1 && n.asks == 3);
    }
    dictateOnline(way, {other, clip(m, 80, 10, 5)}, {}, {});
    CHECK(n.marked == 1);                          // клипов два: метки не связаны, не заказываются
    n.marks = way.speakers = false;
    CHECK(dictateOnline(way, {other}, keep, {}).words[0][0].who == -1 && n.marked == 1);
    CHECK(!needVoices({one}, keep) && needVoices({other}, keep));
    // Текст уже есть, но без меток: звук повторно не уходит
    way.speakers = true;
    const int asks = n.asks;
    CHECK(dictateOnline(way, {other}, keep, {}).words[0][0].who == -1 && n.asks == asks);
}

static void refining(const core::Media &m) {
    Bench bench;
    Ears e;
    int times = 0;
    bool broken = false;
    e.name = "ultra";
    e.times = [&](Room &, const std::vector<float> &x, const std::vector<std::string> &w) {
        ++times;
        if (broken) throw std::runtime_error("не вышло");
        CHECK(x.size() > 8000 && x.size() < 16000 * 3);
        std::vector<hear::Times> t;
        for (std::size_t i = 0; i < w.size(); ++i) t.push_back({250 + 100. * double(i), 340 + 100. * double(i)});
        return t;
    };
    const Keep keep{[] { return dir / "точнее"; }, [] {}};
    Net n;
    Online way = n.way();
    way.bench = &bench;
    way.ears = &e;
    std::vector<OnlineHearing> seen;
    OnlineHeard h = dictateOnline(way, {clip(m, 0, 0, 10)}, keep, {}, [&](const OnlineHearing &x) { seen.push_back(x); });
    CHECK(h.trouble.empty() && h.refined && h.gpu && !h.cpu && times == 2);          // «Hello, world.» и «Bye.»
    CHECK(h.words[0].size() == 3 && about(h.words[0][0].from, .5) && about(h.words[0][1].from, .6) && about(h.words[0][2].from, 3));
    CHECK(seen.back().doing == D::Refining && seen.back().now == 2 && seen.back().of == 2 && seen.back().part > .85 && seen.back().part < 1);
    h = dictateOnline(way, {clip(m, 0, 0, 10)}, keep, {});
    CHECK(n.asks == 1 && times == 2 && h.words[0].size() == 3 && !h.refined && about(h.words[0][1].from, .6));       // и уточнённое хранится
    broken = true;
    h = dictateOnline(way, {clip(m, 0, 10, 10)}, keep, {});
    CHECK(h.trouble.empty() && !h.refined && h.words[0].size() == 3 && about(h.words[0][1].from, 1));                 // не вышло — время от сервиса
}

static void flac() {
    std::string s = media::flacOf(16000 * 25, [](std::int64_t a, std::int64_t b) { std::vector<float> x; for (std::int64_t i = a; i < b; ++i) x.push_back(float(.5 * std::sin(double(i) * .03))); return x; });
    CHECK(s.starts_with("fLaC") && s.size() < 25 * 32000);
    if (s.size() > 42) {   // число отсчётов вписано в начало файла
        std::uint64_t count = std::uint64_t(static_cast<unsigned char>(s[21]) & 15);
        for (int i = 22; i < 26; ++i) count = count << 8 | static_cast<unsigned char>(s[std::size_t(i)]);
        CHECK(count == 16000 * 25);
    }
    CHECK(core::writeFile(dir / "речь.flac", s) == core::Error::None);
    core::Media m;
    m.path = core::toUtf8(dir / L"речь.flac");
    m.duration = sec(25);
    sound::FileSpeech f;
    CHECK(f.open(m));
    const auto x = f.read(0, 16000 * 24);
    double worst = 0;
    for (std::size_t i = 1000; i + 1000 < x.size(); ++i) worst = std::max(worst, std::abs(double(x[i]) - .5 * std::sin(double(i) * .03)));
    CHECK(x.size() == 16000 * 24 && worst < .02);
    if (worst >= .02) std::printf("  разница %.4f\n", worst);
    std::stop_source stop;
    stop.request_stop();
    CHECK(media::flacOf(16000, [](std::int64_t, std::int64_t) { return std::vector<float>(16000); }, stop.get_token()).empty() && media::flacOf(0, {}).empty());
}

int main() {
    SetConsoleOutputCP(CP_UTF8);
    const auto handle = [](const wchar_t *s) { return reinterpret_cast<HANDLE>(static_cast<std::uintptr_t>(std::wcstoull(s, nullptr, 16))); };
    int argc = 0;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argc == 5 && !std::wcscmp(argv[1], L"--net")) return cards(handle(argv[2]), handle(argv[3]));
    dir = fs::temp_directory_path() / ("las_online_" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    Bench::setHelper(argv[0]);
    const core::Media m = file("речь.wav", 20);
    groq(m);
    lost(m);
    assembly(m);
    speakers(m);
    refining(m);
    flac();
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("Распознавание в интернете: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
