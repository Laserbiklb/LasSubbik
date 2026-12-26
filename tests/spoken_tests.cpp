// Речь в текст и время слов. Без ключей — только то, чему не нужны модели.
// spoken_tests --text <папка модели> <звук.wav 16 кГц моно> [секунд]   — распознать
// spoken_tests --times <папка модели> <звук.wav> <текст.txt> [секунд]  — время слов
// spoken_tests --same <модель для видеокарты> <та же для процессора> — совпадают ли ответы на придуманных числах; любая сторона — 12
// --card — считать на видеокарте; без него — процессором. --half — процессором, но сборкой для видеокарты: та же точность, медленно.
#include "spoken.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <random>
#include <sstream>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
namespace fs = std::filesystem;
using namespace neuro;
static double seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static std::string whole(const fs::path &p) { std::ifstream f(p, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }
static bool throws(const std::function<void()> &f) { try { f(); } catch (const std::runtime_error &) { return true; } return false; }

static std::vector<float> wav(const fs::path &p, double most) {
    const std::string s = whole(p);
    const auto at = s.find("data");
    std::vector<float> r;
    if (at == std::string::npos) return r;
    for (std::size_t i = at + 8; i + 1 < s.size() && double(r.size()) < most * 16000; i += 2) { std::int16_t v; std::memcpy(&v, s.data() + i, 2); r.push_back(float(v) / 32768); }
    return r;
}
static SpokenFiles listener(const fs::path &d) {
    return {{d / "onnx/audio_encoder_yd-q8mf16.onnx", d / "onnx/decoder.onnx"}, {d / "cpu/audio_encoder.onnx", d / "cpu/decoder.onnx"}, d / "onnx/embed_tokens_fp16.onnx", d / "tokenizer.json", {}};
}
static SpokenFiles timer(const fs::path &d) {
    return {{d / "onnx/audio.onnx", d / "onnx/text.onnx"}, {d / "onnx/audio.onnx", d / "onnx/text.onnx"}, d / "onnx/words.onnx", d / "tokenizer.json", d / "onnx/head.onnx"};
}

// Самый маленький файл ONNX с одной таблицей половинной точности
static std::string field(int n, const std::string &data) {
    std::string r(1, char(n << 3 | 2));
    for (std::size_t v = data.size(); ; v >>= 7) { r += char((v & 127) | (v > 127 ? 128 : 0)); if (v <= 127) break; }
    return r + data;
}
static std::string table(int rows, int width, const std::vector<float> &v) {
    std::string raw;
    for (float x : v) { const auto h = toHalf(x); raw.append(reinterpret_cast<const char *>(&h), 2); }
    const std::string t = {8, char(rows), 8, char(width), 16, 10};
    return field(7, field(5, t + field(8, "words") + field(9, raw)));
}

int main(int argc, char **argv) {
    std::vector<std::string> a(argv + 1, argv + argc);
    bool card = false, half = false;
    std::erase_if(a, [&](const std::string &s) { if (s == "--half") half = true; return s == "--half"; });
    std::erase_if(a, [&](const std::string &s) { if (s == "--card") card = true; return s == "--card"; });
    if (!a.empty() && a[0] == "--same") {
        std::vector<std::vector<float>> got[2];
        std::vector<std::string> names;
        for (int side = 0; side < 2; ++side) {
            Bench bench;
            bench.setCpuOnly(side == 1);
            const auto d = bench.work({}, [&](Room &r) {
                const auto m = r.load(a.at(std::size_t(side) + 1));
                std::minstd_rand dice(7);
                std::vector<Tensor> all;
                for (const auto &i : m->ins) {
                    auto dims = i.dims;
                    for (auto &v : dims) if (v < 0) v = 12;
                    const std::size_t n = std::size_t(bytesOf(Type::Byte, dims));
                    std::vector<float> f(n);
                    std::vector<std::int64_t> k(n);
                    std::vector<std::uint16_t> h(n);
                    std::vector<std::int32_t> w(n, 11);
                    for (std::size_t x = 0; x < n; ++x) { f[x] = float(dice() % 2001) / 1000 - 1; h[x] = toHalf(f[x]); k[x] = std::int64_t(x); }
                    all.push_back(i.type == Type::Half ? Tensor(Type::Half, dims, h.data()) : i.type == Type::Int64 ? Tensor(dims, k) : i.type == Type::Int32 ? Tensor(Type::Int32, dims, w.data()) : Tensor(dims, f));
                }
                std::vector<Input> in;
                std::vector<Want> want;
                names.clear();
                got[side].clear();
                for (std::size_t i = 0; i < all.size(); ++i) in.emplace_back(m->ins[i].name, all[i]);
                for (const auto &o : m->outs) { want.push_back({o.name}); names.push_back(o.name); }
                for (const auto &g : m->run(in, want)) {
                    std::vector<float> f(g.value.count());
                    for (std::size_t x = 0; x < f.size(); ++x) f[x] = g.value.type == Type::Half ? fromHalf(g.value.as<std::uint16_t>()[x]) : g.value.as<float>()[x];
                    got[side].push_back(std::move(f));
                }
            });
            if (!side) std::printf("видеокарта: %d %s\n", d.gpu, d.why.c_str());
        }
        for (std::size_t o = 0; o < names.size(); ++o) {
            double worst = 0, top = 0;
            for (std::size_t x = 0; x < got[0][o].size(); ++x) { const double e = std::abs(got[0][o][x] - got[1][o][x]); if (!(e <= worst)) worst = e; top = std::max(top, double(std::abs(got[1][o][x]))); }
            std::printf("%s: разница %.4g из %.4g%s\n", names[o].c_str(), worst, top, worst <= .02 * top ? "" : "  <- НЕ СОВПАЛО");
        }
        return 0;
    }
    if (!a.empty()) {
        Bench bench;
        bench.setCpuOnly(!card);
        const bool text = a[0] == "--text";
        const std::size_t limit = text ? 3 : 4;
        const auto sound = wav(a.at(2), a.size() > limit ? std::stod(a[limit]) : 170);
        std::printf("Звука %.1f с\n", double(sound.size()) / 16000);
        try {
            double start = seconds();
            Bench::Done d;
            if (text) {
                SpokenFiles f = listener(a[1]);
                if (half) f.cpu = f.card;
                const Listener l(f);
                std::printf("Словарь: %.2f с\n", seconds() - start);
                for (int k = 0; k < (card ? 2 : 1); ++k) {
                    start = seconds();
                    std::string s;
                    d = bench.work({}, [&](Room &r) { const auto h = l.hear(r, sound); std::printf("Прослушано: %.1f с\n", seconds() - start); s = l.text(r, h); });
                    std::printf("%s\n%.1f с, видеокарта: %d, не справилась: %d %s\n", s.c_str(), seconds() - start, d.gpu, d.fellBack, d.why.c_str());
                }
            } else {
                SpokenFiles f = timer(a[1]);
                if (half) f.cpu = f.card;
                const Timer t(f);
                std::istringstream in(whole(a.at(3)));
                const std::vector<std::string> words{std::istream_iterator<std::string>(in), {}};
                for (int k = 0; k < (card ? 2 : 1); ++k) {
                    start = seconds();
                    std::vector<hear::Times> r;
                    d = bench.work({}, [&](Room &room) { const auto h = t.hear(room, sound); std::printf("Прослушано: %.1f с\n", seconds() - start); r = t.times(room, h, sound, words); });
                    if (!k) for (std::size_t i = 0; i < r.size(); ++i) std::printf("%.1f %.1f %s\n", r[i].from, r[i].to, words[i].c_str());
                    std::printf("%.1f с, видеокарта: %d, не справилась: %d %s\n", seconds() - start, d.gpu, d.fellBack, d.why.c_str());
                }
            }
        } catch (const std::exception &e) { std::printf("НЕ ВЫШЛО: %s\n", e.what()); return 1; }
        return 0;
    }

    std::string many;
    for (int i = 0; i < 30; ++i) many += "да, ";
    CHECK(unloop("Ну " + many + "вот") == "Ну да, вот" && unloop("a" + std::string(50, 'b') + "c") == "abc" && unloop(std::string(21, 'x')) == "x");
    CHECK(unloop(std::string(20, 'b')) == std::string(20, 'b') && unloop("").empty() && unloop("Обычный текст, обычный.") == "Обычный текст, обычный.");

    const fs::path file = fs::temp_directory_path() / "las_rows.onnx";
    std::ofstream(file, std::ios::binary) << table(3, 2, {0, .5f, 1, -2, 100, .25f});
    {
        const Rows r(file);
        float v[2];
        r.copy(2, v);
        CHECK(r.count() == 3 && r.width() == 2 && v[0] == 100 && v[1] == .25f);
        CHECK(throws([&] { r.copy(3, v); }) && throws([&] { r.copy(-1, v); }));
    }
    const std::string good = table(3, 2, {0, .5f, 1, -2, 100, .25f});
    for (std::size_t n = 0; n < good.size(); ++n) {        // оборванный файл
        std::ofstream(file, std::ios::binary) << good.substr(0, n);
        CHECK(throws([&] { Rows r(file); }));
    }
    fs::remove(file);
    CHECK(throws([&] { Rows r(file); }));
    std::printf("Речь: проверок %d, не прошло %d\n", total, failed);
    return failed != 0;
}
