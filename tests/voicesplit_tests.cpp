// «Отделить голос от музыки» без нейросети: разложение туда и обратно, куски, края.
//   voicesplit_tests <LasSubbik2Neuro.exe> --real <bandit_v2_speech.onnx> <вход f32 стерео 48 кГц> <выход> [card] — настоящей
#include "voicesplit.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#ifdef LAS_NEURO
#include "splitter.h"
#include <fstream>
#endif

using namespace hear;
static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)

static std::vector<float> noise(std::int64_t n) {
    std::vector<float> s(std::size_t(n) * 2);
    std::uint32_t x = 7;
    for (float &v : s) { x = x * 1664525 + 1013904223; v = float(std::int32_t(x)) / 4294967296.f; }
    return s;
}
// Звук → звук, с подставной нейросетью
struct Ran { std::vector<float> out; int nets = 0; bool ok = false; double last = 0; };
static Ran through(const std::vector<float> &s, const std::function<std::vector<float>(const std::vector<float> &)> &net) {
    Ran r;
    const std::int64_t n = std::int64_t(s.size() / 2);
    SplitIo io;
    io.read = [&](std::int64_t from, float *to, int count) { CHECK(from >= 0 && from + count <= n && count > 0); std::copy_n(s.data() + from * 2, std::size_t(count) * 2, to); return true; };
    io.net = [&](const std::vector<float> &x) { ++r.nets; return net(x); };
    io.write = [&](const float *v, int count) { r.out.insert(r.out.end(), v, v + std::size_t(count) * 2); return true; };
    io.progress = [&](double v) { CHECK(v >= r.last && v <= 1); r.last = v; };
    r.ok = splitVoice(n, io);
    return r;
}
static double worst(const std::vector<float> &a, const std::vector<float> &b, float k = 1) {
    if (a.size() != b.size()) return 1e9;
    double w = 0;
    for (std::size_t i = 0; i < a.size(); ++i) w = std::max(w, std::abs(double(a[i]) * k - b[i]));
    return w;
}

int main(int argc, char **argv) {
#ifdef LAS_NEURO
    if (argc > 5 && !std::strcmp(argv[2], "--real")) {
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        neuro::Bench::setHelper(argv[1]);
        neuro::Bench bench;
        const bool cpu = argc < 7;
        bench.setCpuOnly(cpu);
        std::ifstream f(argv[4], std::ios::binary);
        std::vector<char> raw((std::istreambuf_iterator<char>(f)), {});
        std::vector<float> s(raw.size() / 4);
        std::memcpy(s.data(), raw.data(), s.size() * 4);
        std::ofstream o(argv[5], std::ios::binary);
        SplitIo io;
        io.read = [&](std::int64_t from, float *to, int count) { std::copy_n(s.data() + from * 2, std::size_t(count) * 2, to); return true; };
        io.write = [&](const float *v, int count) { o.write(reinterpret_cast<const char *>(v), std::streamsize(count) * 8); return true; };
        const auto began = std::chrono::steady_clock::now();
        const auto seconds = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count(); };
        io.progress = [&](double v) { std::printf("%.0f%% %.1f; ", v * 100, seconds()); };
        try { const auto r = neuro::splitVoice(bench, argv[3], std::int64_t(s.size() / 2), io, {}, cpu); std::printf("\nвидеокарта %d, перешли на процессор %d %s, %.1f с на %.1f с звука\n", r.how.gpu, r.how.fellBack, r.how.why.c_str(), seconds(), double(s.size()) / 96000); }
        catch (const std::exception &e) { std::printf("не вышло: %s\n", e.what()); return 1; }
        return 0;
    }
#endif
    static_cast<void>(argc);
    static_cast<void>(argv);
    SplitSpectrum p;
    {   // Синус в середине полосы: место и величина как у torch, normalized — деление на корень из суммы квадратов окна
        std::vector<float> s(static_cast<std::size_t>(kSplitChunk));
        for (std::size_t i = 0; i < s.size(); ++i) s[i] = float(std::cos(2 * 3.14159265358979 * 64 * double(i) / kSplitWindow));
        const auto x = p.of(s);
        CHECK(x.size() == std::size_t(751) * 1025 * 2);
        const float *f = x.data() + std::size_t(100) * 1025 * 2;
        CHECK(std::abs(std::hypot(f[128], f[129]) - 512 / std::sqrt(768.)) < 1e-3 && std::abs(f[128] - 512 / std::sqrt(768.)) < 1e-3);
        CHECK(std::hypot(f[200], f[201]) < 1e-4);
    }
    {
        const auto s = noise(kSplitChunk / 2);
        const auto began = std::chrono::steady_clock::now();
        CHECK(worst(s, p.back(p.of(s))) < 2e-6);
        std::printf("кусок туда и обратно: %.0f мс\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count());
    }
    const auto same = [](const std::vector<float> &x) { return x; };
    const auto half = [](std::vector<float> x) { for (float &v : x) v *= .5f; return x; };
    for (const std::int64_t n : {std::int64_t(1), std::int64_t(1000), std::int64_t(kSplitHop - 1), std::int64_t(kSplitHop), std::int64_t(kSplitHop + 1), std::int64_t(kSplitChunk), std::int64_t(kSplitChunk + 5000), std::int64_t(kSplitHop) * 3 + 77}) {
        const auto s = noise(n);
        const Ran r = through(s, same);
        CHECK(r.ok && r.last == 1 && worst(s, r.out) < 3e-6);
    }
    {
        auto s = noise(kSplitHop * 3);
        CHECK(worst(s, through(s, half).out, .5f) < 3e-6);
        // Одинаковые стороны считаются раз, тишина — ни разу
        const int both = through(s, same).nets;
        for (std::size_t i = 0; i < s.size(); i += 2) s[i + 1] = s[i];
        const Ran mono = through(s, same);
        CHECK(both == 8 && mono.nets == 4 && worst(s, mono.out) < 3e-6);
        std::fill(s.begin(), s.end(), 0.f);
        const Ran quiet = through(s, same);
        CHECK(quiet.ok && quiet.nets == 0 && quiet.out == s);
    }
    {   // Остановка
        const auto s = noise(kSplitHop * 3);
        SplitIo io;
        int wrote = 0;
        io.read = [&](std::int64_t from, float *to, int count) { std::copy_n(s.data() + from * 2, std::size_t(count) * 2, to); return true; };
        io.net = same;
        io.write = [&](const float *, int) { return ++wrote < 2; };
        CHECK(!splitVoice(kSplitHop * 3, io) && wrote == 2);
        io.read = [](std::int64_t, float *, int) { return false; };
        CHECK(!splitVoice(kSplitHop * 3, io) && wrote == 2);
    }
    std::printf("Отделение голоса, расчёты: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
