// Чтение звука: файлы делаются тут же из известного сигнала, место и отсчёты сверяются с ним.
//   sound_tests [--keep папка]
#include "sound.h"
#include "files.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <thread>

static std::atomic<int> failed = 0, total = 0;
#define CHECKF(x, name) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s: %s\n", __FILE__, __LINE__, name, #x); } } while (0)
namespace fs = std::filesystem;
using namespace media;

static fs::path dir;
static bool ffmpeg(const std::string &args) {
    const std::string line = "\"" LAS_FFMPEG_EXE "\" -hide_banner -loglevel error -y " + args;
    std::wstring w(line.begin(), line.end());
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, w.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, dir.c_str(), &si, &pi)) return false;
    DWORD code = 1;
    if (WaitForSingleObject(pi.hProcess, 60000) == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code); else TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code == 0;
}

// Сигнал: медленно ползущие тона, слева и справа разные. Одинаковых мест в нём нет
static constexpr double kSeconds = 20;
static double signal(double t, int ch) {
    return .22 * std::sin(6.283185307 * (200 * t + 45 * t * t + ch * 90 * t)) + .16 * std::sin(6.283185307 * (1500 * t - 20 * t * t)) + .1 * std::sin(6.283185307 * (3100 + ch * 500) * t);
}
static void source(const char *name, int rate, int channels) {
    std::string s;
    for (int i = 0; i < int(kSeconds * rate); ++i)
        for (int c = 0; c < channels; ++c) { const float v = float(signal(double(i) / rate, c & 1)); s.append(reinterpret_cast<const char *>(&v), 4); }
    core::writeFile(dir / name, s);
}

struct File {
    const char *name, *args;
    double error;              // отличие от сигнала в среднем, не больше
    double begin = 0;          // когда звук начинается в файле, с
    int channels = 2;
};
static const char *k48 = "-f f32le -ar 48000 -ac 2 -i s48.raw ", *k44 = "-f f32le -ar 44100 -ac 2 -i s44.raw ", *kMono = "-f f32le -ar 44100 -ac 1 -i m44.raw ";
static const char *kPicture = "-f lavfi -i color=s=64x64:r=30:d=20 ";

static void one(const File &f, const std::string &line) {
    if (!ffmpeg(line)) { CHECKF(!"файл не сделан", f.name); return; }
    Sound a;
    const Fail e = a.open(dir / f.name);
    CHECKF(e == Fail::None, f.name);
    if (e != Fail::None) return;
    const int all = int(kSeconds * kRate), edge = kRate / 5;
    std::vector<float> whole(std::size_t(all) * 2);
    for (int i = 0; i < all; i += 1024) a.read(i, whole.data() + i * 2, std::min(1024, all - i));
    CHECKF(a.seeks() == 0, f.name);                    // подряд — без поиска
    // Сдвиг и отличие от сигнала
    const auto differ = [&](int shift) {
        double sum = 0;
        int n = 0;
        for (int i = int(f.begin * kRate) + edge; i < all - edge; i += 7)
            for (int c = 0; c < 2; ++c, ++n) { const double d = whole[std::size_t(i) * 2 + c] - signal(double(i + shift) / kRate - f.begin, f.channels == 1 ? 0 : c); sum += d * d; }
        return std::sqrt(sum / n);
    };
    int best = -100;
    double least = 1e9;
    for (int s = -60; s <= 60; ++s) if (const double d = differ(s); d < least) { least = d; best = s; }
    CHECKF(best == 0, f.name);
    CHECKF(least < f.error, f.name);
    double before = 0;
    for (int i = 0; i < int(f.begin * kRate) - 2100; ++i) before = std::max(before, double(std::abs(whole[std::size_t(i) * 2])));
    CHECKF(before < .002, f.name);
    // С любого места — те же отсчёты, что подряд
    std::mt19937 g(7);
    double worst = 0, slow = 0;
    for (int k = 0; k < 60; ++k) {
        const int n = 1 + int(g() % 6000), from = k < 2 ? k * 13 : int(g() % unsigned(all - n));
        std::vector<float> x(std::size_t(n) * 2);
        const auto t = std::chrono::steady_clock::now();
        CHECKF(a.read(from, x.data(), n), f.name);
        slow = std::max(slow, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count());
        double here = 0;
        for (int i = 0; i < n * 2; ++i) here = std::max(here, double(std::abs(x[std::size_t(i)] - whole[std::size_t(from * 2 + i)])));
        if (here > .001) std::printf("      %s: с места %d, отсчётов %d — отличие %.4f\n", f.name, from, n, here);
        for (int i = 0; i < n * 2; ++i) worst = std::max(worst, double(std::abs(x[std::size_t(i)] - whole[std::size_t(from * 2 + i)])));
    }
    CHECKF(worst < .001, f.name);
    // До начала и после конца — тишина
    std::vector<float> x(8000, 1);
    a.read(-3000, x.data(), 2000);
    CHECKF(std::all_of(x.begin(), x.begin() + 4000, [](float v) { return v == 0; }), f.name);
    a.read(all + kRate, x.data(), 4000);
    CHECKF(std::all_of(x.begin(), x.end(), [](float v) { return v == 0; }), f.name);
    a.read(kRate * 3, x.data(), 4000);                 // и обратно
    CHECKF(std::abs(x[0] - whole[std::size_t(kRate) * 6]) < .001, f.name);
    // Остановка посередине ничего не портит
    std::stop_source stop;
    stop.request_stop();
    CHECKF(!a.read(kRate * 9, x.data(), 4000, stop.get_token()), f.name);
    CHECKF(a.read(kRate * 9, x.data(), 4000) && std::abs(x[0] - whole[std::size_t(kRate) * 18]) < .001, f.name);
    std::printf("  %-16s сдвиг %d, отличие %.5f, с любого места %.6f, поиск до %.1f мс\n", f.name, best, least, worst, slow);
}

int main(int argc, char **argv) {
    SetConsoleOutputCP(CP_UTF8);
    const bool keep = argc > 2 && !std::strcmp(argv[1], "--keep");
    dir = keep ? fs::path(argv[2]) : fs::temp_directory_path() / ("lassubbik-sound-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    source("s48.raw", 48000, 2);
    source("s44.raw", 44100, 2);
    source("m44.raw", 44100, 1);
    const std::string a = k48, b = k44, m = kMono, v = kPicture;
    const std::vector<std::pair<File, std::string>> files{
        {{"wav.wav", "", 1e-4}, a + "-c:a pcm_s24le"},
        {{"wav44.wav", "", 1e-3}, b + "-c:a pcm_f32le"},
        {{"mono.wav", "", 1e-3, 0, 1}, m + "-c:a pcm_s16le"},
        {{"flac.flac", "", 1e-3}, b + "-c:a flac"},
        {{"aac.m4a", "", .02}, a + "-c:a aac -b:a 256k"},
        {{"aac44.mp4", "", .02}, b + v + "-c:v libopenh264 -c:a aac -b:a 256k"},
        {{"aac.mkv", "", .02}, b + v + "-c:v libopenh264 -c:a aac -b:a 256k"},
        {{"mp3.mp3", "", .02}, b + "-c:a libmp3lame -b:a 256k"},
        {{"opus.webm", "", .03}, a + "-c:a libopus -b:a 256k"},
        {{"vorbis.ogg", "", .03}, b + "-c:a libvorbis -q:a 8"},
        {{"ac3.mkv", "", .02}, a + "-c:a ac3 -b:a 448k"},
        {{"late.mp4", "", .02, 1.5}, v + a + "-c:v libopenh264 -af asetpts=PTS+1.5/TB -c:a aac -b:a 256k -t 20"},
    };
    std::vector<std::thread> t;
    std::atomic<std::size_t> next = 0;
    for (int i = 0; i < 6; ++i) t.emplace_back([&] { for (std::size_t k; (k = next++) < files.size();) one(files[k].first, files[k].second + " " + files[k].first.name); });
    for (auto &x : t) x.join();
    // Не звук
    core::writeFile(dir / "bad.mp3", "это не звук");
    Sound s;
    CHECKF(s.open(dir / "bad.mp3") != Fail::None && s.open(dir / "нет.mp3") == Fail::NotFound, "bad");
    std::error_code ec;
    if (!keep) fs::remove_all(dir, ec);
    std::printf("Чтение звука: проверок %d, не прошло %d\n", int(total), int(failed));
    return failed ? 1 : 0;
}
