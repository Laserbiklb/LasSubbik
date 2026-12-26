// Звук и текст для нейросетей распознавания: сверка с образцами (tests/etalon/sluh.txt, пишет tools/etalon/sluh.py).
// Настоящий словарь в программу не вложен: с ним сверка идёт, если его назвать: hear_tests tokenizer.json.
#include "excerpts.h"
#include "mel.h"
#include "tokens.h"
#include "wordtimes.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <filesystem>
#include <functional>
#include <memory>
#include <sstream>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
namespace fs = std::filesystem;

static std::vector<float> sound(int n) {
    std::vector<float> r;
    std::int64_t v = 1;
    for (int i = 0; i < n; ++i) {
        v = (v * 1103515245 + 12345) % 2147483648;
        r.push_back(float((i * 7 % 160 / 160. - .5) * .4 * (i / 3000 % 3) + (double(v) / 2147483648. - .5) * .02));
    }
    return r;
}
static std::string unhex(const std::string &s) {
    std::string r;
    for (std::size_t i = 0; i + 1 < s.size(); i += 2) r += char(std::stoi(s.substr(i, 2), nullptr, 16));
    return r;
}
static bool throws(const std::function<void()> &f) { try { f(); } catch (const std::runtime_error &) { return true; } return false; }

int main(int argc, char **argv) {
    const auto x = sound(23456);
    std::ifstream f(ETALON "/sluh.txt");
    const char *real = argc > 1 ? argv[1] : nullptr;
    std::unique_ptr<hear::Tokens> words;
    if (real) words = std::make_unique<hear::Tokens>(real);
    int seen = 0;
    for (std::string line; std::getline(f, line); ++seen) {
        std::istringstream s(line);
        std::string kind;
        s >> kind;
        if (kind == "mel") {
            const auto m = hear::melOf(x.data(), x.size());
            int frames = 0;
            s >> frames;
            CHECK(frames == m.frames && m.frames == 146);
            double worst = 0, v = 0;
            for (int b = 0; b < 128; b += 7) for (int k = 0; k < m.frames; k += 9) { s >> v; worst = std::max(worst, std::abs(v - m.at(b, k))); }
            std::printf("Полосы: расхождение %.2g\n", worst);
            CHECK(s && worst < 1e-3);
        } else if (kind == "look") {
            const auto a = hear::lookAround(x.data(), x.size(), {0, 80, 640, 1400, 1466});
            double worst = 0, v = 0;
            for (int i = 0; i < 5; ++i) for (int k = 0; k < 41; k += 8) for (int p = 0; p < 91; p += p < 72 ? 9 : p < 80 ? 80 - p : 1) {
                s >> v;
                worst = std::max(worst, std::abs(v - a[std::size_t((i * 41 + k) * 91 + p)]));
            }
            std::printf("Окрестности: расхождение %.2g\n", worst);
            CHECK(s && worst < 2e-3);
        } else if (kind == "order") {
            std::vector<int> in, out;
            std::string w;
            while (s >> w && w != "|") in.push_back(std::stoi(w));
            while (s >> w) out.push_back(std::stoi(w));
            CHECK(in.size() == 24 && hear::inOrder(in) == out);
        } else if (kind == "text" && words) {
            std::string hex;
            s >> hex;
            std::vector<std::int64_t> want;
            for (std::int64_t v; s >> v;) want.push_back(v);
            const std::string text = unhex(hex);
            const auto got = words->encode(text);
            if (got != want) { std::printf("%s:", text.c_str()); for (auto v : got) std::printf(" %lld", static_cast<long long>(v)); std::printf("\n"); }
            CHECK(got == want);
            if (hex.find("cc81") == std::string::npos) CHECK(words->decode(got) == text);
        }
    }
    CHECK(seen == 23);
    if (words) CHECK(words->special("<|im_end|>") == 151645 && words->special("<asr_text>") == 151704);

    // Длина: короткое дополняется, метки считаются по кускам в секунду
    CHECK(hear::melOf(x.data(), 100).frames == 50 && hear::melOf(x.data(), 0).frames == 50);
    CHECK(hear::tokensOf(3000) == 390 && hear::tokensOf(100) == 13 && hear::tokensOf(0) == 0 && hear::tokensOf(1) == 1 && hear::tokensOf(146) == 19 && hear::tokensOf(99) == 13);
    // Слова без знаков
    CHECK(hear::bare("\"Don\u2019t!\"") == "Don't" && hear::bare("—").empty() && hear::bare("'").empty() && hear::bare("Привет,") == "Привет" && hear::bare("co-op") == "coop" && hear::bare("$5") == "5");
    CHECK(hear::inOrder({}).empty() && hear::inOrder({80, 80, 160}) == std::vector<int>({80, 80, 160}));

    // Поправка: все оценки равны — сдвига нет; одна намного выше — почти она
    std::vector<float> s(13, 0.f);
    CHECK(std::abs(hear::shiftOf(s.data())) < 1e-9);
    s[12] = 60;
    CHECK(std::abs(hear::shiftOf(s.data()) - 60) < 1e-6);
    // Слова не накладываются, не короче 10 мс и не выходят за звук
    auto t = hear::settle({0, 80, 80, 80, 400, 480}, {-20, 30, -40, 0, 0, 60}, 500);
    CHECK(t.size() == 3 && t[0].from == 0 && t[2].to <= 500);
    for (std::size_t i = 0; i < t.size(); ++i) CHECK(t[i].to - t[i].from >= 10 - 1e-9 && (!i || t[i].from >= t[i - 1].to));
    t = hear::settle({0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0}, 15);         // слов больше, чем влезает
    CHECK(t[2].to <= 15 + 1e-9 && t[0].to > t[0].from && t[2].from >= t[1].to - 1e-9);

    // Отрывки
    {
        using P = hear::Part;
        const std::int64_t k = 16000;
        std::vector<float> q(std::size_t(400 * k), .1f);
        CHECK(hear::excerpts({}, q).empty() && hear::excerpts({{5, 5}, {500 * k, 600 * k}}, q).empty());
        CHECK(hear::excerpts({{k, 2 * k}, {10 * k, 12 * k}, {40 * k, 41 * k}}, q) == std::vector<P>({{k * 3 / 4, 12 * k + k / 4}, {40 * k - k / 4, 41 * k + k / 4}}));
        CHECK(hear::excerpts({{0, 100 * k}, {101 * k, 180 * k}}, q) == std::vector<P>({{0, 100 * k + k / 4}, {101 * k - k / 4, 180 * k + k / 4}}));      // вместе длиннее 170 с
        CHECK(hear::excerpts({{0, 100 * k}, {100 * k + 1000, 180 * k}}, q) == std::vector<P>({{0, 100 * k + 500}, {100 * k + 500, 180 * k + k / 4}}));     // запасы не заходят друг на друга
        std::fill_n(q.begin() + 160 * k, k / 5, 0.f);             // тихое место в сплошной речи
        const auto e = hear::excerpts({{0, 400 * k}}, q);
        CHECK(e.size() == 3 && e[0].to >= 160 * k && e[0].to <= 160 * k + k / 5 && e[0].from == 0 && e[2].to == 400 * k);
        for (std::size_t i = 0; i < e.size(); ++i) CHECK(e[i].to - e[i].from <= 170 * k && (!i || e[i].from == e[i - 1].to));
    }

    // Чужие файлы вместо словаря
    const fs::path file = fs::temp_directory_path() / "las_hear_words.json";
    for (const char *bad : {"", "{", "{}", "[1,2]", R"({"model":{"vocab":{"a":-5}}})", R"({"model":{"vocab":{"a":0},"merges":[["a","b"]]}})"}) {
        std::ofstream(file, std::ios::binary) << bad;
        CHECK(throws([&] { hear::Tokens w(file); }));
    }
    fs::remove(file);
    CHECK(throws([&] { hear::Tokens w(file); }));

    // Скорость: 170 секунд звука
    const auto large = sound(170 * 16000);
    const auto from = std::chrono::steady_clock::now();
    CHECK(hear::melOf(large.data(), large.size()).frames == 17000);
    std::printf("170 секунд звука в полосы: %.0f мс\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count());
    std::printf("Слух: проверок %d, не прошло %d%s\n", total, failed, words ? "" : " (без настоящего словаря)");
    return failed != 0;
}
