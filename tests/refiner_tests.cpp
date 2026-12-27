// «Максимум» настоящей нейросетью, рядом со счётом авторов сборки: refiner_tests <LasSubbik2Neuro.exe> --real <папка diffueraser> <вход> <выход>
// Вход и сверку делает tools/neuro/diffueraser.py. Считает процессором; ещё одно слово в конце — видеокартой, только со сторожем видеопамяти.
#include "refiner.h"
#include <cstdio>
#include <fstream>

int main(int argc, char **argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 6 || std::string(argv[2]) != "--real") { std::printf("нужны файлы, см. начало refiner_tests.cpp\n"); return 0; }
    neuro::Bench::setHelper(argv[1]);
    neuro::Bench bench;
    const bool cpu = argc < 7;
    bench.setCpuOnly(cpu);
    std::ifstream f(argv[4], std::ios::binary);
    std::int32_t head[3];
    f.read(reinterpret_cast<char *>(head), sizeof head);
    const std::size_t dots = std::size_t(head[1]) * std::size_t(head[2]);
    std::vector<core::Pixels> frames, prior;
    std::vector<core::Hole> holes;
    std::vector<std::uint8_t> raw(dots * 3);
    for (auto *to : {&frames, &prior}) for (int i = 0; i < head[0]; ++i) {
        f.read(reinterpret_cast<char *>(raw.data()), std::streamsize(raw.size()));
        core::Pixels p{head[1], head[2], std::vector<std::uint32_t>(dots, 3u << 30)};
        for (std::size_t d = 0; d < dots; ++d) for (std::size_t c = 0; c < 3; ++c) p.data[d] |= std::uint32_t(raw[d * 3 + c] * 1023 / 255.0 + .5) << c * 10;
        to->push_back(std::move(p));
    }
    for (int i = 0; i < head[0]; ++i) { core::Hole h(dots); f.read(reinterpret_cast<char *>(h.data()), std::streamsize(dots)); holes.push_back(std::move(h)); }
    const auto noise = [&](std::size_t n) { std::vector<float> v(n); f.read(reinterpret_cast<char *>(v.data()), std::streamsize(n * 4)); if (!f) throw std::runtime_error("шум кончился"); return v; };
    try {
        const auto from = std::chrono::steady_clock::now();
        const auto out = neuro::refined(bench, argv[3], frames, holes, prior, {}, [&, last = -1](double x) mutable { if (int(x * 20) == last) return; last = int(x * 20); std::printf("%d%% %.0f; ", last * 5, std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count()); }, neuro::kRefineDots, cpu, noise, false);
        std::printf("\nкадров %d, %d × %d, осталось шума %lld\n", head[0], head[1], head[2], [&] { const auto at = f.tellg(); f.seekg(0, std::ios::end); return static_cast<long long>(f.tellg() - at); }());
        std::ofstream o(argv[5], std::ios::binary);
        for (const core::Pixels &p : out) {
            for (std::size_t d = 0; d < dots; ++d) for (std::size_t c = 0; c < 3; ++c) raw[d * 3 + c] = std::uint8_t((p.data[d] >> c * 10 & 1023) * 255 / 1023.0 + .5);
            o.write(reinterpret_cast<const char *>(raw.data()), std::streamsize(raw.size()));
        }
    } catch (const std::exception &e) { std::printf("не вышло: %s\n", e.what()); return 1; }
    return 0;
}
