// Звук рендера: тот же, что в сведении, отсчёт в отсчёт; отрезок звучит как в целом ролике; норма громкости и пик.
#include "soundtrack.h"
#include "files.h"
#include "meter.h"
#include <cmath>
#include <cstdio>
#include <numbers>
#include <random>
#include <windows.h>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
namespace fs = std::filesystem;
using namespace render;
using sound::kRate;
using sound::kSample;
static fs::path dir;

static void wav(const char *name, const std::vector<float> &s) {
    const std::uint32_t bytes = std::uint32_t(s.size() * 4);
    std::string o;
    const auto put = [&](auto v) { o.append(reinterpret_cast<const char *>(&v), sizeof v); };
    o += "RIFF"; put(std::uint32_t(36 + bytes)); o += "WAVEfmt ";
    put(std::uint32_t(16)); put(std::uint16_t(3)); put(std::uint16_t(2)); put(std::uint32_t(kRate)); put(std::uint32_t(kRate * 8)); put(std::uint16_t(8)); put(std::uint16_t(32));
    o += "data"; put(bytes);
    o.append(reinterpret_cast<const char *>(s.data()), bytes);
    core::writeFile(dir / name, o);
}
// loud(t) — громкость шума в этот миг
template <class F> static std::vector<float> noise(double seconds, F loud) {
    std::mt19937 r(3);
    std::uniform_real_distribution<float> d(-1, 1);
    std::vector<float> s;
    for (int i = 0; i < int(seconds * kRate); ++i) { const float g = float(loud(double(i) / kRate)); s.push_back(d(r) * g); s.push_back(d(r) * g); }
    return s;
}
static core::Project project(const char *file, double seconds) {
    core::Project p;
    core::Track t; t.id = {1, 1}; t.type = 1; p.put(t);
    core::Media m; m.id = {2, 1}; m.type = 1; m.path = core::toUtf8(dir / file); p.put(m);
    core::Clip c; c.id = {3, 1}; c.track = t.id; c.media = m.id; c.length = std::int64_t(seconds * kRate) * kSample; p.put(c);
    return p;
}
static std::vector<float> read(const fs::path &file) {
    std::string s;
    core::readFile(file, s);
    std::vector<float> r(s.size() / 4);
    std::memcpy(r.data(), s.data(), r.size() * 4);
    return r;
}
static SoundJob job(const core::Project &p, double from, double seconds, core::RenderNorm norm = core::RenderNorm::Keep) {
    SoundJob j;
    j.project = p; j.from = std::int64_t(from * kRate) * kSample; j.samples = std::int64_t(seconds * kRate); j.norm = norm; j.to = dir / "out.f32";
    return j;
}
static std::pair<double, double> heard(const std::vector<float> &s) {      // громкость и истинный пик, дБ
    sound::Loudness l(true);
    l.add(s.data(), int(s.size() / 2));
    return {l.whole().value_or(-99), 20 * std::log10(std::max(l.truePeak(), 1e-9))};
}

static void plain() {
    wav("a.wav", noise(20, [](double t) { return .1 + .3 * (std::fmod(t, 3) < 1); }));
    core::Project p = project("a.wav", 20);
    double told = 0; bool grows = true;
    SoundJob j = job(p, 0, 21);
    j.progress = [&](double v) { grows = grows && v >= told; told = v; };
    CHECK(makeSound(j).fail == SoundFail::None && grows && told == 1);
    const auto all = read(j.to);
    sound::Mixer m(true);
    m.setProject(p);
    std::vector<float> want(all.size());
    m.mix(0, want.data(), int(want.size() / 2));
    CHECK(all.size() == 21u * kRate * 2 && all == want);
    // Отрезок с компрессором — тот же кусок целого ролика
    core::Track t = *p.get<core::Track>({1, 1});
    core::addSound(t.sounds, core::SoundFx::Compressor);
    p.put(t);
    CHECK(makeSound(job(p, 0, 20)).fail == SoundFail::None);
    const auto whole = read(j.to);
    CHECK(makeSound(job(p, 12.5, 3)).fail == SoundFail::None);
    const auto part = read(j.to);
    double apart = 0;
    for (std::size_t i = 0; i < part.size(); ++i) apart = std::max(apart, double(std::abs(part[i] - whole[std::size_t(12.5 * kRate) * 2 + i])));
    CHECK(part.size() == 3u * kRate * 2 && apart < 1e-4);
    // Кадры и звук — одной длины
    core::RenderClock c;
    c.num = 30000; c.den = 1001; c.frames = 300;
    CHECK(samplesOf(c) == 480480);
}

static void levels() {
    using core::RenderNorm;
    // Хватает громкости: форма звука прежняя
    core::Project p = project("a.wav", 20);
    wav("quiet.wav", noise(20, [](double) { return .02; }));
    CHECK(makeSound(job(project("quiet.wav", 20), 0, 20)).fail == SoundFail::None);
    const auto raw = read(dir / "out.f32");
    auto r = makeSound(job(project("quiet.wav", 20), 0, 20, RenderNorm::Tv));
    auto s = read(dir / "out.f32");
    auto [loud, peak] = heard(s);
    CHECK(r.fail == SoundFail::None && !r.limited && r.reached && std::abs(loud + 23) < .02 && std::abs(*r.lufs - loud) < .01 && s.size() == raw.size());
    const double g = std::pow(10., r.gain / 20);
    double apart = 0;
    for (std::size_t i = 0; i < s.size(); ++i) apart = std::max(apart, std::abs(s[i] - raw[i] * g));
    CHECK(apart < 1e-5 && !fs::exists(dir / "out.f32.raw"));
    // Тихая речь и редкие громкие удары: без ограничителя до −14 не поднять
    wav("hits.wav", noise(20, [](double t) { return std::fmod(t, 2) < .02 ? .9 : .08; }));
    const double t0 = double(GetTickCount64());
    r = makeSound(job(project("hits.wav", 20), 0, 20, RenderNorm::Net));
    const double took = double(GetTickCount64()) - t0;
    s = read(dir / "out.f32");
    std::tie(loud, peak) = heard(s);
    std::printf("  удары: %.2f LUFS, пик %.2f дБ, поднято на %.1f дБ, %.0f мс на 20 с звука\n", loud, peak, r.gain, took);
    CHECK(r.limited && r.reached && std::abs(loud + 14) <= .11 && peak <= -1 + .011 && s.size() == 20u * kRate * 2);
    // Удар остался на своём месте: задержка ограничителя возмещена
    CHECK(makeSound(job(project("hits.wav", 20), 0, 20)).fail == SoundFail::None);
    const auto was = read(dir / "out.f32");
    double best = 0; int shift = -99;
    for (int d = -6; d <= 6; ++d) { double sum = 0; for (std::size_t i = kRate; i < 3u * kRate; ++i) sum += double(was[i * 2]) * s[std::size_t(int(i) + d) * 2]; if (sum > best) { best = sum; shift = d; } }
    CHECK(shift == 0);
    // Громче нормы — тише; тише чем на 20 дБ — сколько вышло
    r = makeSound(job(p, 0, 20, RenderNorm::Tv));
    CHECK(r.gain < 0 && r.reached && std::abs(heard(read(dir / "out.f32")).first + 23) < .02);
    wav("faint.wav", noise(5, [](double) { return .0005; }));
    r = makeSound(job(project("faint.wav", 5), 0, 5, RenderNorm::Net));
    CHECK(r.fail == SoundFail::None && !r.reached && std::abs(r.gain - 20) < 1e-9);
    // Тишина — тишиной и остаётся
    r = makeSound(job(core::Project(), 0, 2, RenderNorm::Net));
    s = read(dir / "out.f32");
    CHECK(r.fail == SoundFail::None && !r.lufs && s.size() == 2u * kRate * 2 && std::all_of(s.begin(), s.end(), [](float v) { return v == 0; }));
}

static void trouble() {
    std::stop_source stop;
    SoundJob j = job(project("a.wav", 20), 0, 20, core::RenderNorm::Net);
    j.progress = [&](double v) { if (v > .1) stop.request_stop(); };
    CHECK(makeSound(j, stop.get_token()).fail == SoundFail::Stopped && !fs::exists(j.to) && !fs::exists(dir / "out.f32.raw"));
    j.progress = {};
    j.to = dir / "nowhere" / "x.f32";
    CHECK(makeSound(j).fail == SoundFail::Disk);
}

int main() {
    SetConsoleOutputCP(CP_UTF8);
    dir = fs::temp_directory_path() / ("lassubbik-soundtrack-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    plain();
    levels();
    trouble();
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("Звук рендера: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
