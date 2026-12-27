// ProPainter вживую: painter_tests <помощник> --real <папка моделей> <вход> <выход> [--cpu или папка CUDA]
// Вход: числа кадров, ширины, высоты (int32), потом кадры по 3 байта на точку, потом дыры по байту. Выход — кадры.
// Вход и сверку с исходным кодом делает tools/neuro/propainter.py
#pragma warning(disable : 4996)
#include "painter.h"
#include "eraser.h"
#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <fstream>
#include <string>

int main(int argc, char **argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    // Одна часть на пустых таблицах: painter_tests <помощник> --part <файл> <раз> [--free] feats=14,128,136,240 …
    if (argc > 4 && std::string(argv[2]) == "--part") {
        neuro::Bench::setHelper(argv[1]);
        neuro::Bench bench;
        const auto now = [] { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
        try {
            bench.work({}, [&](neuro::Room &r) { try {
                if (r.card() < 0) throw neuro::NoCard("видеокарта не справилась");
                std::map<std::string, std::vector<std::int64_t>> dims;
                neuro::Room::Sizes sizes;
                bool loose = false, apart = false;
                for (int i = 5; i < argc; ++i) {
                    const std::string a = argv[i];
                    if (a == "--free") { loose = true; continue; }
                    if (a == "--apart") { apart = true; continue; }
                    const auto e = a.find('=');
                    std::vector<std::int64_t> d;
                    for (std::size_t p = e; p != std::string::npos; p = a.find(',', p + 1)) d.push_back(std::atoll(a.c_str() + p + 1));
                    for (std::size_t k = 0; k < d.size(); ++k) sizes[a.substr(0, e) + std::to_string(k)] = d[k];
                    dims[a.substr(0, e)] = std::move(d);
                }
                const double from = now();
                const auto m = r.load(argv[3], false, loose ? neuro::Room::Sizes{} : sizes, apart);
                std::printf("загрузка %.1f;", now() - from);
                std::vector<neuro::Tensor> all(m->ins.size());
                std::vector<neuro::Input> in;
                for (std::size_t i = 0; i < all.size(); ++i) {
                    all[i].type = m->ins[i].type;
                    all[i].dims = dims.count(m->ins[i].name) ? dims[m->ins[i].name] : m->ins[i].dims;
                    all[i].data.resize(std::size_t(neuro::bytesOf(all[i].type, all[i].dims)));
                    in.emplace_back(m->ins[i].name, all[i]);
                }
                std::vector<neuro::Want> out;
                for (const auto &o : m->outs) out.push_back({o.name});
                for (int k = 0; k < std::atoi(argv[4]); ++k) { const double t = now(); m->run(in, out); std::printf(" %.2f", now() - t); }
                std::printf(" с; ");
                std::fflush(stdout);
                std::system("nvidia-smi --query-gpu=memory.used --format=csv,noheader");
            } catch (const neuro::Trouble &t) { std::printf("сбой: %.600s\n", t.what()); throw; } });
        } catch (const std::exception &e) { std::printf("не вышло: %s\n", e.what()); }
        return 0;
    }
    if (argc < 6 || std::string(argv[2]) != "--real") { std::printf("нужны файлы, см. начало painter_tests.cpp\n"); return 0; }
    neuro::Bench::setHelper(argv[1]);
    neuro::Bench bench, quick;                         // LAS_LAMA — файл «Быстро»: дорисовать неоткрытое
    const bool cpu = argc > 6 && std::string(argv[6]) == "--cpu";
    if (argc > 6 && !cpu) neuro::Bench::setCuda(argv[6]);        // папка дополнения CUDA
    bench.setCpuOnly(cpu);
    std::ifstream f(argv[4], std::ios::binary);
    std::int32_t head[3];
    f.read(reinterpret_cast<char *>(head), sizeof head);
    const std::size_t dots = std::size_t(head[1]) * std::size_t(head[2]);
    std::vector<core::Pixels> frames;
    std::vector<core::Hole> holes;
    std::vector<std::uint8_t> raw(dots * 3);
    for (int i = 0; i < head[0]; ++i) {
        f.read(reinterpret_cast<char *>(raw.data()), std::streamsize(raw.size()));
        core::Pixels p{head[1], head[2], std::vector<std::uint32_t>(dots)};
        for (std::size_t d = 0; d < dots; ++d) for (std::size_t c = 0; c < 3; ++c) p.data[d] |= std::uint32_t(raw[d * 3 + c] * 1023 / 255.0 + .5) << c * 10;
        frames.push_back(std::move(p));
    }
    for (int i = 0; i < head[0]; ++i) { core::Hole h(dots); f.read(reinterpret_cast<char *>(h.data()), std::streamsize(dots)); holes.push_back(std::move(h)); }
    try {
        for (int k = 0; k < (cpu ? 1 : 2); ++k) {
            neuro::PaintTime t;
            const auto tell = [&] { for (const auto &[part, all] : t) { std::printf("\n   %s ×%zu:", part.c_str(), all.size()); for (std::size_t i = 0; i < std::min<std::size_t>(8, all.size()); ++i) std::printf(" %.2f", all[i]); } std::printf("\n"); };
            const auto out = neuro::painted(bench, argv[3], frames, holes, {}, [&, last = -1, from = std::chrono::steady_clock::now()](double x) mutable { if (int(x * 20) == last) return; last = int(x * 20); std::printf("%d%% %.1f; ", last * 5, std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count()); if (std::getenv("LAS_PARTS")) { std::fflush(stdout); std::system("nvidia-smi --query-gpu=memory.used --format=csv,noheader"); } }, cpu, &t, std::getenv("LAS_LAMA") ? core::FillNet([&](const std::vector<core::FillSheet> &x) { std::printf("«Быстро»; "); return neuro::erased(quick, std::getenv("LAS_LAMA"), x, {}); }) : core::FillNet());
            std::printf("\nкадров %d, %d × %d\n", head[0], head[1], head[2]);
            tell();
            std::ofstream o(argv[5] + std::string(k ? ".2" : ""), std::ios::binary);
            for (const core::Pixels &p : out) {
                for (std::size_t d = 0; d < dots; ++d) for (std::size_t c = 0; c < 3; ++c) raw[d * 3 + c] = std::uint8_t((p.data[d] >> c * 10 & 1023) * 255 / 1023.0 + .5);
                o.write(reinterpret_cast<const char *>(raw.data()), std::streamsize(raw.size()));
            }
        }
    } catch (const std::exception &e) { std::printf("не вышло: %s\n", e.what()); return 1; }
    return 0;
}
