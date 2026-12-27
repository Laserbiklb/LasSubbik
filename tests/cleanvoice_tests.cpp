// «Чистка голоса», «Лёгкая»: разложение, куски, стыки и стерео. Нейросеть — подставная; настоящая — вручную: --real.
#pragma warning(disable : 4996)
#include "cleanvoice.h"
#ifdef LAS_NEURO
#include "cleaner.h"
#include "painter.h"
#endif
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace hear;
// Нейросеть, которая ничего не убирает: отвечает про кадр, что был четыре назад, как настоящая. gain — по полосам
static std::vector<float> late(const std::vector<float> &x, int lanes, int frames, const std::function<float(int bin)> &gain) {
    std::vector<float> y(x.size());
    for (int n = 0; n < lanes; ++n) for (int f = 4; f < frames; ++f) for (int k = 0; k < kCleanBins; ++k) for (int c = 0; c < 2; ++c)
        y[((std::size_t(n) * std::size_t(frames) + std::size_t(f)) * kCleanBins + std::size_t(k)) * 2 + std::size_t(c)] = gain(k) * x[((std::size_t(n) * std::size_t(frames) + std::size_t(f - 4)) * kCleanBins + std::size_t(k)) * 2 + std::size_t(c)];
    return y;
}
static std::vector<float> run(const std::vector<float> &s, int lanes, const std::function<float(int)> &gain, int *calls = nullptr) {
    std::vector<float> out;
    CleanIo io;
    const std::int64_t n = std::int64_t(s.size() / 2);
    io.read = [&](std::int64_t from, float *to, int count) { CHECK(from >= 0 && from + count <= n); std::copy_n(s.data() + from * 2, std::size_t(count) * 2, to); return true; };
    io.net = [&](const std::vector<float> &x, int l, int f) { if (calls) ++*calls; return late(x, l, f, gain); };
    io.write = [&](const float *v, int count) { out.insert(out.end(), v, v + std::size_t(count) * 2); return true; };
    CHECK(cleanVoice(n, io, lanes));
    return out;
}
static double differ(const std::vector<float> &a, const std::vector<float> &b) { double d = 1e-20, e = 1e-20; for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i) { d += (a[i] - b[i]) * (a[i] - b[i]); e += a[i] * a[i]; } return 10 * std::log10(d / e); }

int main(int argc, char **argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
#ifdef LAS_NEURO
    if (argc > 5 && !std::strcmp(argv[2], "--real")) {         // помощник --real модель вход.f32 выход.f32 (стерео 48 кГц)
        neuro::Bench::setHelper(argv[1]);
        neuro::Bench bench;
        std::ifstream f(argv[4], std::ios::binary);
        std::vector<char> raw((std::istreambuf_iterator<char>(f)), {});
        std::vector<float> s(raw.size() / 4);
        std::memcpy(s.data(), raw.data(), s.size() * 4);
        std::ofstream o(argv[5], std::ios::binary);
        CleanIo io;
        io.read = [&](std::int64_t from, float *to, int count) { std::copy_n(s.data() + from * 2, std::size_t(count) * 2, to); return true; };
        io.write = [&](const float *v, int count) { o.write(reinterpret_cast<const char *>(v), std::streamsize(count) * 8); return true; };
        const auto t = std::chrono::steady_clock::now();
        // Седьмое слово: gentle или strong; восьмое: cpu или папка CUDA
        const std::string kind = argc > 6 ? argv[6] : "";
        try {
            if (kind.empty()) CHECK(neuro::cleanLight(bench, argv[3], std::int64_t(s.size() / 2), io, {}));
            else {
                bench.setCpuOnly(argc > 7 && !std::strcmp(argv[7], "cpu"));
                if (argc > 7 && std::strcmp(argv[7], "cpu")) neuro::Bench::setCuda(argv[7]);
                const auto r = neuro::cleanWhole(bench, argv[3], kind == "gentle" ? kGentle : kStrong, std::int64_t(s.size() / 2), io, {});
                CHECK(!r.stopped);
                std::printf("%s%s\n", r.how.gpu ? "видеокарта" : "процессор", r.how.fellBack ? (", видеокарта не справилась: " + r.how.why).c_str() : "");
            }
        } catch (const std::exception &e) { std::printf("не вышло: %s\n", e.what()); return 1; }
        // Сразу следом «Стереть»: LAS_PAINT — папка ProPainter, LAS_PAINT_IN — вход painter_tests. Помощник чистки должен уступить видеопамять
        if (const char *folder = std::getenv("LAS_PAINT")) {
            std::ifstream p(std::getenv("LAS_PAINT_IN"), std::ios::binary);
            std::int32_t size[3];
            p.read(reinterpret_cast<char *>(size), sizeof size);
            const std::size_t dots = std::size_t(size[1]) * std::size_t(size[2]);
            std::vector<core::Pixels> frames(static_cast<std::size_t>(size[0]));
            std::vector<core::Hole> holes(frames.size());
            std::vector<unsigned char> b(dots * 3);
            for (auto &x : frames) { p.read(reinterpret_cast<char *>(b.data()), std::streamsize(b.size())); x.w = size[1]; x.h = size[2]; x.data.resize(dots); for (std::size_t i = 0; i < dots; ++i) x.data[i] = std::uint32_t(b[i * 3]) << 2 | std::uint32_t(b[i * 3 + 1]) << 12 | std::uint32_t(b[i * 3 + 2]) << 22 | 3u << 30; }
            for (auto &h : holes) { h.resize(dots); p.read(reinterpret_cast<char *>(h.data()), std::streamsize(dots)); }
            neuro::Bench second;
            const auto t1 = std::chrono::steady_clock::now();
            try { CHECK(neuro::painted(second, folder, frames, holes, {}).size() == frames.size()); } catch (const std::exception &e) { ++failed; std::printf("стереть не вышло: %s\n", e.what()); }
            std::printf("следом «Стереть», %d кадров %d×%d: %.1f с; чистка %s\n", size[0], size[1], size[2], std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count(), bench.loaded() ? "ещё в памяти" : "уступила");
            CHECK(!bench.loaded());
        }
        std::printf("%.1f с на %.1f с звука\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count(), double(s.size()) / 96000);
        return failed ? 1 : 0;
    }
#endif
    static_cast<void>(argc);
    static_cast<void>(argv);
    std::vector<float> s;
    for (int i = 0; i < 48000 * 23 + 777; ++i) { const double t = i / 48000.; s.push_back(float(.3 * std::sin(6.2831853 * (200 + 3 * t) * t) + .1 * std::sin(6.2831853 * 3100 * t))); s.push_back(s.back()); }
    int calls = 0;
    const auto one = run(s, 1, [](int) { return 1.f; }, &calls), four = run(s, 4, [](int) { return 1.f; });
    std::printf("туда и обратно: %.1f дБ; по одному и по четыре: %.1f дБ\n", differ(s, one), differ(one, four));
    CHECK(calls == 3 && one.size() == s.size() && differ(s, one) < -90 && differ(one, four) < -100);
    const auto none = run(s, 4, [](int) { return 0.f; }), half = run(s, 4, [](int) { return .5f; });
    double e = 0; for (const float v : none) e += double(v) * v;
    CHECK(e < 1e-3);
    { auto x = s; for (float &v : x) v /= 2; CHECK(differ(x, half) < -40); }
    // Стерео: каналы разные и остаются на своих местах
    auto wide = s; for (std::size_t i = 1; i < wide.size(); i += 2) wide[i] *= .3f;
    CHECK(differ(wide, run(wide, 2, [](int) { return 1.f; })) < -60);
    CHECK(run(std::vector<float>(2000), 3, [](int) { return 1.f; }).size() == 2000);
    // Окна целиком: стыки не слышны, каналы на местах, одинаковые каналы считаются один раз, короткое дополняется тишиной
    for (const CleanWindows &w : {kGentle, kStrong}) for (const std::size_t n : {std::size_t(48000 * 23 + 777), std::size_t(w.window), std::size_t(w.window + 1), std::size_t(3000)}) {
        for (const bool stereo : {false, true}) {
            std::vector<float> x(s.begin(), s.begin() + std::ptrdiff_t(std::min(n * 2, s.size()))), got;
            if (stereo) for (std::size_t i = 1; i < x.size(); i += 2) x[i] *= .3f;
            int most = 0, asked = 0;
            double last = 0;
            CleanIo io;
            io.read = [&](std::int64_t from, float *o, int count) { CHECK(from >= 0 && std::size_t(from + count) * 2 <= x.size()); std::copy_n(x.data() + from * 2, std::size_t(count) * 2, o); return true; };
            io.net = [&](const std::vector<float> &v, int lanes, int wide) { most = std::max(most, lanes); ++asked; CHECK(wide == w.window && v.size() == std::size_t(lanes) * std::size_t(wide)); return v; };
            io.write = [&](const float *v, int count) { got.insert(got.end(), v, v + count * 2); return true; };
            io.progress = [&](double v) { CHECK(v >= last && v <= 1); last = v; };
            CHECK(cleanWindows(std::int64_t(x.size() / 2), io, w) && got.size() == x.size() && differ(x, got) < -100 && most == (stereo ? 2 : 1) && last == 1);
            CHECK(asked == (x.size() / 2 <= std::size_t(w.window) ? 1 : 1 + int((x.size() / 2 - std::size_t(w.window) + std::size_t(w.window - w.overlap) - 1) / std::size_t(w.window - w.overlap))));
        }
    }
    CleanIo stop; stop.read = [](std::int64_t, float *, int) { return false; };
    CHECK(!cleanVoice(48000, stop, 2));
    std::printf("Чистка голоса, расчёты: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
