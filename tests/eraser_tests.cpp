// LaMa вживую: eraser_tests <помощник> --real <lama_fp32.onnx> <кадр.ppm> <куда.ppm> x0 y0 x1 y1 [--cpu]
#include "eraser.h"
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

int main(int argc, char **argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 10 || std::string(argv[2]) != "--real") { std::printf("нужны файлы, см. начало eraser_tests.cpp\n"); return 0; }
    neuro::Bench::setHelper(argv[1]);
    neuro::Bench bench;
    if (argc > 10) bench.setCpuOnly(true);
    std::ifstream f(argv[4], std::ios::binary);
    std::string magic;
    core::Pixels p;
    int most;
    f >> magic >> p.w >> p.h >> most;
    f.get();
    const std::string dots((std::istreambuf_iterator<char>(f)), {});
    for (std::size_t i = 0; i + 2 < dots.size(); i += 3) { std::uint32_t v = 3u << 30; for (std::size_t c = 0; c < 3; ++c) v |= std::uint32_t(std::uint8_t(dots[i + c])) * 1023 / 255 << c * 10; p.data.push_back(v); }
    core::Erasing e;
    const double x0 = atof(argv[6]), y0 = atof(argv[7]), x1 = atof(argv[8]), y1 = atof(argv[9]);
    e.look.way = core::MaskWay::Erase;
    e.box = {{core::Spot{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}, (x0 + x1) / 2, (y0 + y1) / 2, x1 - x0, y1 - y0};
    core::Fill fill;
    core::Pixels out;
    for (int i = 0; i < 4; ++i) {
        double net = 0;
        const auto now = [] { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
        const double t0 = now();
        out = fill.patch(p, {e}, 0, [&](const std::vector<core::FillSheet> &in) { const double t = now(); neuro::Bench::Done how; auto r = neuro::erased(bench, argv[3], in, {}, &how); std::printf("%s %s, ", how.gpu ? "видеокарта" : "процессор", how.why.c_str()); net = now() - t; std::printf("частей %zu, ", in.size()); return r; });
        std::printf("нейросеть %.0f мс, всё %.0f мс\n", net, now() - t0);
    }
    const core::FillArea a = core::fillArea(e, p.w, p.h);
    for (int y = 0; y < out.h; ++y) for (int x = 0; x < out.w; ++x) p.data[std::size_t(y + a.y0) * std::size_t(p.w) + std::size_t(x + a.x0)] = out.data[std::size_t(y) * std::size_t(out.w) + std::size_t(x)];
    std::ofstream o(argv[5], std::ios::binary);
    o << "P6\n" << p.w << ' ' << p.h << "\n255\n";
    for (const std::uint32_t v : p.data) for (int c = 0; c < 3; ++c) o.put(char((v >> c * 10 & 1023) / 4));
    return 0;
}
