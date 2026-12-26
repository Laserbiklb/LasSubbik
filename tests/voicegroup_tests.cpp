// «Кто говорит»: полосы звука и группировка голосов. Образцы (tests/etalon/golosa.txt) посчитаны исходным кодом pyannote.audio,
// см. tools/etalon/golosa.py. С настоящей моделью: voicegroup_tests <папка модели> <речь.etalon.txt>
#include "fbank.h"
#include "voicegroup.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace hear;

static std::vector<float> sound(int n) {
    std::vector<float> r;
    std::int64_t v = 1;
    for (int i = 0; i < n; ++i) {
        v = (v * 1103515245 + 12345) % 2147483648;
        r.push_back(float((i * 7 % 160 / 160. - .5) * .4 * (i / 3000 % 3) + (double(v) / 2147483648. - .5) * .02));
    }
    return r;
}

static void compare(const char *file, const Plda &plda) {
    std::ifstream f(file);
    CHECK(bool(f));
    std::vector<VoiceWindow> all;
    std::vector<int> first;
    std::vector<std::vector<double>> share, people;
    std::vector<VoicePart> parts;
    std::int64_t samples = 0;
    int cases = 0, voice = 0;
    for (std::string line, kind; std::getline(f, line);) {
        std::istringstream s(line);
        s >> kind;
        if (kind == "fbank") {
            const auto x = sound(23456);
            const auto b = fbankOf(x.data(), x.size());
            std::size_t frames = 0;
            s >> frames;
            CHECK(b.size() == frames * 80 && frames == 145);
            double worst = 0, v = 0;
            for (std::size_t i = 0; i < frames; i += 9) for (std::size_t k = 0; k < 80; k += 7) { s >> v; worst = std::max(worst, std::abs(v - double(b[i * 80 + k]))); }
            std::printf("Полосы: расхождение %.2g\n", worst);
            CHECK(s && worst < 2e-3);
        } else if (kind == "case") {
            all.clear(); first.clear(); share.clear(); people.clear(); parts.clear();
            s >> samples;
        } else if (kind == "window") {
            VoiceWindow w;
            std::size_t n = 0, at = 0;
            int bits = 0;
            for (s >> n; n--;) { s >> at >> bits; w.who.resize(589); std::fill(w.who.begin() + std::ptrdiff_t(at), w.who.end(), std::uint8_t(bits)); }
            all.push_back(std::move(w));
            voice = 0;
        } else if (kind == "print") {
            for (float v; s >> v;) all.back().print[std::size_t(voice)].push_back(v);
            ++voice;
        } else if (kind == "first") {
            for (int v; s >> v;) first.push_back(v);
        } else if (kind == "share") {
            std::size_t n = 0;
            s >> n;
            for (double v; s >> v;) { if (share.empty() || share.back().size() == n) share.emplace_back(); share.back().push_back(v); }
        } else if (kind == "person") {
            people.emplace_back();
            for (double v; s >> v;) people.back().push_back(v);
        } else if (kind == "part") {
            VoicePart p;
            s >> p.from >> p.to >> p.who;
            parts.push_back(p);
        } else if (kind == "end") {
            ++cases;
            CHECK(windowsOf(samples) == int(all.size()));
            std::vector<std::vector<float>> good;
            for (const VoiceWindow &w : all) for (int v = 0; v < 3; ++v) if (std::count(w.who.begin(), w.who.end(), 1 << v) >= .2 * 589 && !w.print[std::size_t(v)].empty()) good.push_back(w.print[std::size_t(v)]);
            CHECK(good.size() == first.size());
            if (good.size() > 1) {
                // Номера групп могут быть другими, разбиение — нет
                const auto mine = nearGroups(good, .6);
                std::map<int, int> to, back;
                bool same = true;
                for (std::size_t i = 0; i < mine.size(); ++i) same = same && to.emplace(first[i], mine[i]).first->second == mine[i] && back.emplace(mine[i], first[i]).first->second == first[i];
                CHECK(same);
                const auto got = steadyGroups(good, first, plda, {});
                double worst = got[0].size() == share[0].size() ? 0 : 1;
                for (std::size_t t = 0; !worst && t < got.size(); ++t) for (std::size_t k = 0; k < got[t].size(); ++k) worst = std::max(worst, std::abs(got[t][k] - share[t][k]));
                CHECK(worst < 1e-4);
            }
            const auto t0 = std::chrono::steady_clock::now();
            const Voices v = voicesOf(all, plda, samples);
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            CHECK(v.prints.size() == people.size() && v.parts.size() == parts.size());
            std::map<int, int> to;
            std::int64_t off = 0, whole = 0;
            for (std::size_t i = 0; i < std::min(parts.size(), v.parts.size()); ++i) {
                off += std::abs(v.parts[i].from - parts[i].from) + std::abs(v.parts[i].to - parts[i].to);
                whole += parts[i].to - parts[i].from;
                CHECK(to.emplace(parts[i].who, v.parts[i].who).first->second == v.parts[i].who);
            }
            CHECK(off <= std::int64_t(parts.size()) * 2);         // округление до отсчёта
            double worst = 0;
            for (const auto &[theirs, own] : to) for (std::size_t i = 0; i < v.prints[std::size_t(own)].size(); ++i) worst = std::max(worst, std::abs(double(v.prints[std::size_t(own)][i]) - people[std::size_t(theirs)][i]));
            CHECK(worst < 1e-4);
            std::printf("Окон %zu, людей %zu, участков %zu, расхождение %.2f %%, %.1f мс\n", all.size(), v.prints.size(), v.parts.size(), 100. * double(off) / double(std::max<std::int64_t>(1, whole)), ms);
        }
    }
    CHECK(cases > 0);
}

int main(int argc, char **argv) {
    const char *real = argc > 2 ? argv[2] : nullptr;
    const std::filesystem::path folder = real ? argv[1] : ETALON;
    const Plda plda = readPlda(folder / (real ? "plda_xvec_transform.npz" : "golosa_transform.npz"), folder / (real ? "plda_plda.npz" : "golosa_plda.npz"));
    compare(real ? real : ETALON "/golosa.txt", plda);

    CHECK(windowsOf(0) == 0 && windowsOf(100) == 1 && windowsOf(160000) == 1 && windowsOf(160001) == 2 && windowsOf(176000) == 2 && windowsOf(176001) == 3);
    CHECK(fbankOf(nullptr, 0).empty());
    CHECK(voicesOf({}, plda, 0).parts.empty());
    VoiceWindow quiet;
    quiet.who.assign(589, 0);
    CHECK(voicesOf({quiet, quiet}, plda, 176000).prints.empty() && clearFrames(quiet, 0).empty());
    quiet.who[100] = 1;
    quiet.who[101] = 3;
    CHECK(clearFrames(quiet, 0)[101] == 1.f);                 // одному говорить почти не пришлось — берётся и общее
    for (int i = 200; i < 210; ++i) quiet.who[std::size_t(i)] = 1;
    CHECK(clearFrames(quiet, 0)[101] == 0.f && clearFrames(quiet, 0)[205] == 1.f);
    bool stopped = false;
    try { std::vector<std::vector<float>> many(200, std::vector<float>(plda.in(), 1.f)); nearGroups(many, .6, [] { throw 1; }); } catch (int) { stopped = true; }
    CHECK(stopped);
    try { readPlda(folder / "golosa.txt", folder / "golosa.txt"); CHECK(false); } catch (const std::runtime_error &) { CHECK(true); }
    std::printf("Группировка голосов: проверок %d, не прошло %d\n", total, failed);
    return failed != 0;
}
