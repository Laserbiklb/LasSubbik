// Счёт нейросетей: очередь, выгрузка, остановка, сбои видеокарты — на подставном помощнике; сам счёт — на настоящем.
// Без ключа видеокарта не трогается; --card — считать и на ней.
#include "statescan.h"
#include "bench.h"
#include <windows.h>
#include <shellapi.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <random>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
namespace fs = std::filesystem;
using namespace neuro;
using namespace std::chrono_literals;
static double seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static fs::path dir;

// ---------------------------------------------------------------- подставной помощник: этот же файл

static bool pour(HANDLE h, void *data, std::size_t size, bool write) {
    for (char *p = static_cast<char *>(data); size;) {
        DWORD n = 0;
        if (!(write ? WriteFile(h, p, DWORD(size), &n, nullptr) : ReadFile(h, p, DWORD(size), &n, nullptr)) || !n) return false;
        p += n;
        size -= n;
    }
    return true;
}
// Имя модели говорит, что с ней случится на видеокарте; на процессоре всё хорошо
static int fake(HANDLE in, HANDLE out, HANDLE stop) {
    bool gpu = false;
    std::string name, said;
    std::uint32_t left = 0;
    for (;;) {
        struct { Order order; std::uint32_t none; std::uint64_t size; } head;
        if (!pour(in, &head, sizeof head, false)) return 0;
        std::vector<char> body(std::size_t(head.size));
        if (!pour(in, body.data(), body.size(), false)) return 0;
        Reader r(body.data(), body.size());
        Writer w;
        Answer a = Answer::Ok;
        const auto fail = [&](Answer x, const char *text) { a = x; w.data.assign(text, text + std::strlen(text)); };
        if (head.order == Order::Cards) {
            w.num(std::uint32_t(2));
            w.text("Встроенная"); w.num(std::uint32_t(0x8086)); w.num(std::uint64_t(128) << 20); w.num(std::int32_t(0));
            w.text("Отдельная"); w.num(std::uint32_t(0x10DE)); w.num(std::uint64_t(4096) << 20); w.num(std::int32_t(1));
        } else if (head.order == Order::Cuda) {
            const std::string at = r.text();
            if (at == "crash") return 9;
            w.num(std::uint8_t(at != "old"));
            w.text(at == "old" ? "старый драйвер" : "");
        } else if (head.order == Order::Load) {
            name = r.text();
            name = name.substr(name.find_last_of("/\\") + 1);
            gpu = r.num<std::int32_t>() == 1;
            const bool cuda = body.back() != 0;    // последним — считать ли через CUDA
            if (cuda && name == "cudacrash") return 8;
            if (cuda && name == "cudamemory") fail(Answer::Memory, "BFCArena");
            else
            if (gpu && name == "crash") return 7;
            if (gpu && name == "memory") fail(Answer::Memory, "8007000E");
            else if (gpu && name == "lost") fail(Answer::Lost, "887A0005");
            else if (name == "bad") fail(Answer::Failed, "не модель");
            else { w.num(std::uint32_t(1)); w.num(std::uint32_t(0)); w.num(std::uint32_t(0)); }
        } else if (head.order == Order::Talk) {
            r.text(); r.text();
            gpu = r.num<std::int32_t>() == 1;
            left = 3;
            w.num(std::uint32_t(7));
        } else if (head.order == Order::Ask) {
            r.num<std::uint32_t>();
            said = r.text();
            const auto n = r.num<std::uint32_t>();
            float sum = 0, v;
            for (std::uint32_t i = 0; i < n; ++i) { std::memcpy(&v, r.raw(4), 4); sum += v; }
            said += "=" + std::to_string(int(sum)) + "/" + std::to_string(r.num<std::uint32_t>());
            left = 3;
            w.num(left);
        } else if (head.order == Order::Read) {
            if (gpu && said.starts_with("потеря")) fail(Answer::Lost, "ErrorDeviceLost");
            else w.num(--left);
        } else if (head.order == Order::Write) {
            const std::string now = said.substr(0, 4);
            said.erase(0, 4);
            w.num(std::uint8_t(!said.empty()));
            w.text(now);
        } else if (head.order == Order::Run) {
            if (name == "hang") Sleep(INFINITE);
            if (name == "slow") for (int i = 0; i < 1000 && a == Answer::Ok; ++i) if (WaitForSingleObject(stop, 10) == WAIT_OBJECT_0) fail(Answer::Stopped, "");
        }
        struct { Answer a; std::uint32_t none; std::uint64_t size; } back{a, 0, w.data.size()};
        if (!pour(out, &back, sizeof back, true) || !pour(out, w.data.data(), w.data.size(), true)) return 0;
    }
}

static void troubles() {
    wchar_t self[32768];
    GetModuleFileNameW(nullptr, self, DWORD(std::size(self)));
    Bench::setHelper(self);
    Bench b(300ms);
    const auto cards = b.cards();
    CHECK(cards.size() == 2 && bestCard(cards) && bestCard(cards)->name == "Отдельная" && levelOf(cards[1]) == Level::Middle && levelOf(cards[0]) == Level::Weak);
    CHECK(levelOf({"", 0, std::uint64_t(8188) << 20, 0}) == Level::Strong && levelOf({"", 0, std::uint64_t(3599) << 20, 0}) == Level::Weak);

    for (const char *name : {"crash", "memory", "lost"}) {
        int times = 0;
        std::vector<int> on;
        const auto d = b.work({}, [&](Room &r) { ++times; on.push_back(r.card()); r.load(name)->run({}, {}); });
        CHECK(times == 2 && on == std::vector{1, -1} && !d.gpu && d.fellBack && !d.why.empty());
        const auto e = b.work({}, [&](Room &r) { r.load("good")->run({}, {}); });
        CHECK(e.gpu && !e.fellBack);               // следующая работа снова пробует видеокарту
    }
    // Дополнение CUDA: сначала она, потом видеокарта без неё, потом процессор
    {
        const auto job = [&](const char *name, std::vector<std::pair<int, bool>> &on) { return b.work({}, [&](Room &r) { const bool cuda = r.cuda(); on.emplace_back(r.card(), cuda); r.load(name, false, {}, false, 0, cuda)->run({}, {}); }); };
        using On = std::vector<std::pair<int, bool>>;
        On on;
        CHECK(job("good", on).gpu && on == On{{1, false}});                    // дополнения нет
        Bench::setCuda("good");
        CHECK(!b.loaded());                                                    // свободный помощник закрылся и отпустил файлы
        on = {}; auto d = job("good", on);
        CHECK(d.gpu && !d.fellBack && on == On{{1, true}});
        on = {}; d = job("cudamemory", on);                                    // памяти не хватило — только в этот раз
        CHECK(d.gpu && !d.fellBack && on == On{{1, true}, {1, false}});
        on = {}; job("good", on); CHECK(on == On{{1, true}});
        on = {}; d = job("crash", on);                                         // падает везде, кроме процессора
        CHECK(!d.gpu && d.fellBack && on == On{{1, true}, {1, false}, {-1, false}});
        Bench::setCuda(""); Bench::setCuda("good");                            // скачали заново — снова пробует
        on = {}; d = job("cudacrash", on);
        CHECK(d.gpu && !d.fellBack && on == On{{1, true}, {1, false}});
        on = {}; job("good", on); CHECK(on == On{{1, false}});                 // подвела — до перезапуска без неё
        Bench::setCuda("old");
        on = {}; CHECK(job("good", on).gpu && on == On{{1, false}});
        Bench::setCuda("crash");
        on = {}; d = b.work({}, [&](Room &r) { const bool cuda = r.cuda(); on.emplace_back(r.card(), cuda); });
        CHECK(d.gpu && on == On{{1, false}});
        // На видеокарте в 4 ГБ помощники не лежат в памяти вдвоём: CUDA закрывает свободных соседей и ждёт занятого
        Bench::setCuda({}); Bench::setCuda("good");
        {
            Bench other(5s);
            other.work({}, [&](Room &r) { r.load("good"); });
            CHECK(other.loaded());
            on = {}; job("good", on);
            CHECK(on == On{{1, true}} && !other.loaded() && b.loaded());
            other.work({}, [&](Room &r) { r.load("good"); });              // и без CUDA соседу с ней места нет
            CHECK(!b.loaded());
            // Занят тяжёлой: лёгкие соседи считают процессором, а освободился — снова видеокартой
            std::atomic<bool> in{false}, out{false};
            int light = 5;
            {
                std::jthread busy([&] { other.work({}, [&](Room &r) { r.cuda(); in = true; std::this_thread::sleep_for(300ms); out = true; }, Bench::Use::Cuda); });
                while (!in) std::this_thread::sleep_for(1ms);
                const auto x = b.work({}, [&](Room &r) { light = r.card(); CHECK(!r.cuda()); });
                CHECK(light == -1 && !x.gpu && !x.fellBack);
            }
            CHECK(b.work({}, [&](Room &r) { light = r.card(); }).gpu && light == 1);
            // Тяжёлые ждут друг друга и остаются на видеокарте; ждать можно перестать
            for (const Bench::Use use : {Bench::Use::Cuda, Bench::Use::Heavy}) {
                in = out = false;
                bool met = false, stopped = false;
                std::jthread busy([&] { other.work({}, [&](Room &) { in = true; std::this_thread::sleep_for(300ms); out = true; }, Bench::Use::Heavy); });
                while (!in) std::this_thread::sleep_for(1ms);
                std::stop_source s;
                std::jthread later([&] { std::this_thread::sleep_for(50ms); s.request_stop(); });
                const double t0 = seconds();
                try { b.work(s.get_token(), [&](Room &r) { r.cuda(); }, use); } catch (const Stopped &) { stopped = true; }
                CHECK(stopped && seconds() - t0 < .25 && !out);
                b.work({}, [&](Room &r) { r.cuda(); met = out; light = r.card(); }, use);
                CHECK(met && light == 1);
            }
        }
        b.setCpuOnly(true);
        on = {}; job("good", on); CHECK(on == On{{-1, false}});
        b.setCpuOnly(false);
        Bench::setCuda({});
    }
    // Большая модель остаётся только для своей же работы: перед чужой помощник начинает заново
    {
        b.work({}, [&](Room &r) { r.clear(); r.talk("text", "sound", 100); r.brief(); }, Bench::Use::Light, true);
        bool same = false, other = true, later = false;
        b.work({}, [&](Room &r) { same = r.has("text"); }, Bench::Use::Light, true);
        b.work({}, [&](Room &r) { other = r.has("text"); r.talk("text", "sound", 100); });
        b.work({}, [&](Room &r) { later = r.has("text"); r.clear(); });      // обычная лежит и дальше
        CHECK(same && !other && later);
    }
    // Разговор: вопрос по кускам, ответ порциями, ход только вперёд; видеокарта потерялась — всё сначала на процессоре
    for (const bool lost : {false, true}) {
        std::string s;
        std::vector<std::pair<double, int>> steps;
        const auto d = b.work({}, [&](Room &r) {
            steps.clear();
            const auto t = r.talk("text", "sound", 100);
            CHECK(r.has("text") && !r.has("другая") && r.talk("text", "sound", 100) == t);
            s = t->answer(lost ? "потеря" : "вопрос", {1, 2, 4}, 9, [&](double p, int n) { steps.emplace_back(p, n); });
            r.clear();
            CHECK(!r.has("text"));
            CHECK(r.talk("text", "sound", 100)->answer("ещё", {}, 1) == "ещё=0/1");       // помощник новый и отвечает
        });
        CHECK(s == (lost ? "потеря=7/9" : "вопрос=7/9") && d.gpu != lost && d.fellBack == lost);
        CHECK(steps.size() == 6 && steps[2] == std::pair(1., 0) && steps.back() == std::pair(1., 24) && std::is_sorted(steps.begin(), steps.end()));
    }
    // Плохой файл — не вина видеокарты, но и процессор его не прочтёт
    bool caught = false;
    try { b.work({}, [&](Room &r) { r.load("bad"); }); } catch (const Trouble &t) { caught = t.kind == Trouble::Failed && std::string(t.what()) == "не модель"; }
    CHECK(caught);
    b.setCpuOnly(true);
    CHECK(!b.work({}, [&](Room &r) { r.load("crash")->run({}, {}); }).gpu);
    b.setCpuOnly(false);

    // Остановка: послушный прекращает сам и остаётся жить, зависшего закрываем
    for (const bool hang : {false, true}) {
        std::stop_source s;
        std::jthread later([&] { std::this_thread::sleep_for(150ms); s.request_stop(); });
        const double t = seconds();
        bool stopped = false;
        try { b.work(s.get_token(), [&](Room &r) { r.load(hang ? "hang" : "slow")->run({}, {}); }); } catch (const Stopped &) { stopped = true; }
        CHECK(stopped && seconds() - t < 1.3);
        CHECK(b.work({}, [&](Room &r) { r.load("good")->run({}, {}); }).gpu);
    }

    // По одной; ждущую можно остановить
    std::atomic<int> now = 0, most = 0;
    {
        std::vector<std::jthread> all;
        for (int i = 0; i < 4; ++i) all.emplace_back([&] { b.work({}, [&](Room &) { most = std::max(most.load(), ++now); std::this_thread::sleep_for(20ms); --now; }); });
    }
    CHECK(most == 1);
    {
        std::atomic<bool> in = false, let = false, stopped = false;
        std::jthread first([&] { b.work({}, [&](Room &) { in = true; while (!let) std::this_thread::sleep_for(1ms); }); });
        while (!in) std::this_thread::sleep_for(1ms);
        std::stop_source s;
        std::jthread second([&] { try { b.work(s.get_token(), [](Room &) {}); } catch (const Stopped &) { stopped = true; } });
        std::this_thread::sleep_for(30ms);
        s.request_stop();
        second.join();
        CHECK(stopped);
        b.release();                               // считает — не трогаем
        CHECK(b.loaded());
        let = true;
    }

    // Загруженное берётся готовым, после простоя уходит само
    std::shared_ptr<Model> one, two;
    b.work({}, [&](Room &r) { one = r.load("good"); });
    b.work({}, [&](Room &r) { two = r.load("good"); });
    CHECK(one && one == two && b.loaded());
    for (int i = 0; i < 200 && b.loaded(); ++i) std::this_thread::sleep_for(10ms);
    CHECK(!b.loaded());
    b.work({}, [&](Room &) {});
    b.release();
    CHECK(!b.loaded());

    Bench::setHelper(dir / L"нет такого.exe");
    Bench none;
    caught = false;
    try { none.work({}, [](Room &) {}); } catch (const Trouble &t) { caught = t.kind == Trouble::NoHelper; }
    CHECK(caught);
    Bench::setHelper({});
}

// ---------------------------------------------------------------- настоящий счёт

// Модель ONNX — это protobuf; крошечную проще записать самим
static std::string varint(std::uint64_t v) { std::string s; for (; v > 127; v >>= 7) s += char((v & 127) | 128); return s + char(v); }
static std::string num(int f, std::uint64_t v) { return varint(std::uint64_t(f) << 3) + varint(v); }
static std::string msg(int f, const std::string &s) { return varint(std::uint64_t(f) << 3 | 2) + varint(s.size()) + s; }
static fs::path multiply(const char *file, int side, int steps) {
    const auto value = [&](const char *name) { const std::string d = msg(1, num(1, std::uint64_t(side))); return msg(1, name) + msg(2, msg(1, num(1, 1) + msg(2, d + d))); };
    std::string g;
    for (int i = 0; i < steps; ++i) g += msg(1, msg(1, i ? "t" + std::to_string(i) : "A") + msg(1, "B") + msg(2, i + 1 < steps ? "t" + std::to_string(i + 1) : "Y") + msg(4, "MatMul"));
    g += msg(2, "proba") + msg(11, value("A")) + msg(11, value("B")) + msg(12, value("Y"));
    const std::string all = num(1, 8) + msg(7, g) + msg(8, num(2, 13));
    const fs::path p = dir / fs::path(std::u8string(reinterpret_cast<const char8_t *>(file)));
    std::ofstream(p, std::ios::binary) << all;
    return p;
}

static void real(bool gpu) {
    Bench b;
    b.setCpuOnly(!gpu);
    constexpr int n = 64;
    const fs::path file = multiply("умножение.onnx", n, 1);
    std::mt19937 rnd(1);
    std::normal_distribution<float> d(0, .1f);
    std::vector<float> a(n * n), m(n * n), want(n * n), want2(n * n);
    for (float &x : a) x = d(rnd);
    for (float &x : m) x = d(rnd);
    const auto mul = [&](const std::vector<float> &x, std::vector<float> &to) { for (int i = 0; i < n; ++i) for (int j = 0; j < n; ++j) { float s = 0; for (int k = 0; k < n; ++k) s += x[std::size_t(i * n + k)] * m[std::size_t(k * n + j)]; to[std::size_t(i * n + j)] = s; } };
    mul(a, want);
    mul(want, want2);
    const auto apart = [&](const Tensor &t, const std::vector<float> &w) { double e = 0; for (std::size_t i = 0; i < w.size(); ++i) e = std::max(e, double(std::abs(t.as<float>()[i] - w[i]))); return e; };
    const Tensor ta({n, n}, a), tb({n, n}, m);
    const auto done = b.work({}, [&](Room &r) {
        const auto x = r.load(file);
        CHECK(x->ins.size() == 2 && x->ins[0].name == "A" && x->ins[0].dims == std::vector<std::int64_t>{n, n} && x->outs.size() == 1 && x->outs[0].type == Type::Float);
        const auto y = x->run({{"A", ta}, {"B", tb}}, {{"Y"}});
        CHECK(y.size() == 1 && y[0].value.dims == std::vector<std::int64_t>{n, n} && apart(y[0].value, want) < 1e-5);
        // Отложенное остаётся в помощнике и идёт в следующий счёт, как память у распознавания
        auto k = x->run({{"A", ta}, {"B", tb}}, {{"Y", true}});
        CHECK(k[0].kept && k[0].value.data.empty() && k[0].kept->dims == std::vector<std::int64_t>{n, n});
        const auto z = x->run({{"A", k[0].kept}, {"B", tb}}, {{"Y"}});
        CHECK(apart(z[0].value, want2) < 1e-5);
        k.clear();
        k = x->run({{"A", ta}, {"B", tb}}, {{"Y", true}});
        for (int i = 0; i < 300; ++i) k = x->run({{"A", k[0].kept}, {"B", tb}}, {{"Y", true}});
    });
    CHECK(done.gpu == gpu && !done.fellBack);
    if (gpu) std::printf("Видеокарта: %s\n", bestCard(b.cards())->name.c_str());

    bool caught = false;
    std::ofstream(dir / "мусор.onnx", std::ios::binary) << "это не модель";
    try { b.work({}, [&](Room &r) { r.load(dir / "мусор.onnx"); }); } catch (const Trouble &t) { caught = t.kind == Trouble::Failed && *t.what(); }
    CHECK(caught);
    // Библиотеки llama.cpp на месте и отвечают: жалуются на файл, а не на себя
    caught = false;
    std::ofstream(dir / "мусор.gguf", std::ios::binary) << "это не модель";
    try { b.work({}, [&](Room &r) { r.talk(dir / "мусор.gguf", {}, 256); }); } catch (const Trouble &t) { caught = t.kind == Trouble::Failed && std::string(t.what()).starts_with("модель не загрузилась: "); if (!caught) std::printf("%s\n", t.what()); }
    CHECK(caught);
    caught = false;
    const Tensor small({1, 1}, std::vector<float>{1});
    try { b.work({}, [&](Room &r) { r.load(file)->run({{"A", small}, {"B", tb}}, {{"Y"}}); }); } catch (const Trouble &t) { caught = t.kind == Trouble::Failed; }
    CHECK(caught);

    // Долгий счёт останавливается за секунду, помощник остаётся жив
    constexpr int big = 1500;
    const fs::path slow = multiply("долго.onnx", big, 200);
    const Tensor ones({big, big}, std::vector<float>(big * big, .0001f));
    std::stop_source s;
    std::jthread later([&] { std::this_thread::sleep_for(700ms); s.request_stop(); });
    double t = seconds();
    bool stopped = false;
    int runs = 0;                                  // видеокарта успевает посчитать раньше остановки — пусть считает снова
    try { b.work(s.get_token(), [&](Room &r) { const auto x = r.load(slow); for (;; ++runs) x->run({{"A", ones}, {"B", ones}}, {{"Y"}}); }); } catch (const Stopped &) { stopped = true; }
    std::printf("Остановка: %.2f с после просьбы, успело счётов: %d\n", seconds() - t - .7, runs);
    CHECK(stopped && seconds() - t < 1.9);

    // Сколько стоит дорога до помощника и обратно
    b.work({}, [&](Room &r) {
        const auto x = r.load(file);
        x->run({{"A", ta}, {"B", tb}}, {{"Y"}});
        t = seconds();
        for (int i = 0; i < 500; ++i) x->run({{"A", ta}, {"B", tb}}, {{"Y"}});
        const double one = (seconds() - t) / 500;
        std::printf("Вопрос с ответом: %.3f мс\n", one * 1000);
        CHECK(one < (gpu ? .05 : .01));
    });
}

static void halves() {
    int bad = 0;
    for (int i = 0; i < 65536; ++i) { const float f = fromHalf(std::uint16_t(i)); if (!std::isnan(f) && toHalf(f) != i) ++bad; }
    CHECK(bad == 0);
    CHECK(toHalf(1) == 0x3c00 && toHalf(-2) == 0xc000 && toHalf(65504) == 0x7bff && toHalf(1e6f) == 0x7c00 && toHalf(1e-9f) == 0 && fromHalf(0x3555) > .3332f && fromHalf(0x3555) < .3334f);
    CHECK(std::isnan(fromHalf(toHalf(NAN))));
    bool caught = false;
    try { bytesOf(Type::Float, {1 << 20, 1 << 20, 4}); } catch (const std::exception &) { caught = true; }
    CHECK(caught);
}

// Избирательный проход: AVX2 против простого счёта, кусками каналов, вперёд и назад
static void scan() {
    constexpr int kRows = 2, kFrames = 37, kChannels = 43, kRank = 5, kWide = kRank + 2 * kScanStates;
    std::uint32_t seed = 7;
    const auto random = [&](std::size_t n, float k) { std::vector<float> v(n); for (float &x : v) { seed = seed * 1664525u + 1013904223u; x = k * (float(seed >> 8) / 8388608.f - 1); } return v; };
    const auto u = random(kRows * kFrames * kChannels, 1), p = random(kRows * kFrames * kWide, 2), w = random(kRank * kChannels, 1), b = random(kChannels, 5), d = random(kChannels, 1);
    auto r = random(kChannels * kScanStates, 8);
    for (float &x : r) x = -std::abs(x);
    for (const bool back : {false, true}) {
        std::vector<float> a(u.size()), c(u.size(), 9.f);
        ScanJob j{u.data(), p.data(), w.data(), b.data(), r.data(), d.data(), a.data(), kFrames, kChannels, kRank, back};
        for (int n = 0; n < kRows; ++n) scanRow(j, n, 0, kChannels, false);
        j.y = c.data();
        for (int n = 0; n < kRows; ++n) { scanRow(j, n, 0, 16, fastScan()); scanRow(j, n, 16, kChannels, fastScan()); }
        double miss = 0, all = 0;
        for (std::size_t i = 0; i < a.size(); ++i) { miss += std::pow(double(a[i]) - c[i], 2); all += double(a[i]) * a[i]; }
        CHECK(all > 0 && miss < all * 1e-11);
        // Первый по счёту кадр прошлого не знает: y = шаг · u · (b · c) + d · u
        const int f = back ? kFrames - 1 : 0;
        double step = b[3], bc = 0;
        for (int k = 0; k < kRank; ++k) step += double(p[std::size_t(f * kWide + k)]) * w[std::size_t(k * kChannels + 3)];
        step = std::log1p(std::exp(step));
        for (int k = 0; k < kScanStates; ++k) bc += double(p[std::size_t(f * kWide + kRank + k)]) * p[std::size_t(f * kWide + kRank + kScanStates + k)];
        const double x = u[std::size_t(f * kChannels + 3)];
        CHECK(std::abs(a[std::size_t(f * kChannels + 3)] - (step * x * bc + d[3] * x)) < 1e-4);
    }
}

int main() {
    SetConsoleOutputCP(CP_UTF8);
    const auto handle = [](const wchar_t *s) { return reinterpret_cast<HANDLE>(static_cast<std::uintptr_t>(std::wcstoull(s, nullptr, 16))); };
    int argc = 0;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argc == 5 && !std::wcscmp(argv[1], L"--net")) return fake(handle(argv[2]), handle(argv[3]), handle(argv[4]));
    dir = fs::temp_directory_path() / ("las_neuro_" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    halves();
    scan();
    troubles();
    real(false);
    if (argc > 1 && !std::wcscmp(argv[1], L"--card")) real(true);
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("Нейросети: проверок %d, не прошло %d\n", total, failed);
    return failed != 0;
}
