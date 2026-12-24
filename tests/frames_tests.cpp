// Папка кадров как видео: порядок, точный кадр, прозрачность, испорченный кадр, место на таймлайне. Только процессор.
#include "arrange.h"
#include "filetools.h"
#include "reader.h"
#include "sequence.h"
#include "speed.h"
extern "C" {
#include <libavutil/frame.h>
#include <libavutil/pixdesc.h>
}
#include <windows.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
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
// Яркость кадра N — 20 + 5·N
static int number(const Frame &f) {
    if (!f) return -1;
    const AVFrame *a = f.av();
    const AVPixFmtDescriptor *p = av_pix_fmt_desc_get(AVPixelFormat(a->format));
    const AVComponentDescriptor &c = p->comp[p->flags & AV_PIX_FMT_FLAG_RGB ? 1 : 0];
    const std::uint8_t *at = a->data[c.plane] + a->linesize[c.plane] * (a->height / 2) + a->width / 2 * c.step + c.offset;
    return (int(c.depth > 8 && !(p->flags & AV_PIX_FMT_FLAG_BE) ? at[1] : at[0]) - 20 + 2) / 5;
}
// Кадры first…: сделаны ffmpeg, потом переименованы — в именах русские буквы и «%»
static fs::path make(const char *name, const char *end, const char *format, int first, int count, int digits, const char *prefix) {
    const fs::path to = dir / core::fromUtf8(name);
    fs::create_directories(dir / "raw");
    fs::create_directories(to);
    CHECK(ffmpeg(std::string("-f lavfi -i color=black:s=64x48:r=25,format=rgba,geq=r='20+5*N':g='20+5*N':b='20+5*N':a=128 -frames:v ") + std::to_string(count) + " -start_number 0 -pix_fmt " + format + " raw/%d" + end));
    core::FrameRun r{prefix, end, digits, first, count};
    for (int i = 0; i < count; ++i) fs::rename(dir / "raw" / (std::to_string(i) + end), to / core::fromUtf8(r.name(i)));
    core::writeFile(to / "notes.txt", "x");
    return to;
}

static void reading() {
    struct Case { const char *name, *end, *format; int first, digits; const char *prefix; bool alpha; };
    for (const Case &c : {Case{"сцена %d 100%", ".png", "rgba", 97, 4, "кадр %02d_", true}, Case{"jpg", ".jpg", "yuvj444p", 8, 0, "", false}, Case{"tif", ".tif", "rgba", 0, 3, "a.", true}, Case{"big", ".png", "rgb48be", 1, 5, "x", false}}) {
        const fs::path f = make(c.name, c.end, c.format, c.first, 30, c.digits, c.prefix);
        auto x = std::make_shared<core::FrameIndex>();
        core::FrameIndex slow;
        CHECK(indexFile(f, *x) == Fail::None && x->size() == 30 && x->duration() == 30 * core::kFlicks / 25);
        CHECK(indexFile(f, slow, {}, {}, false) == Fail::None && slow == *x);          // читать подряд — то же самое
        Reader r;
        CHECK(r.open(f) == Fail::None);
        const Info &i = r.info();
        CHECK(i.video && !i.still && i.width == 64 && i.height == 48 && i.fpsNum == 25 * i.fpsDen && i.alpha == c.alpha && i.audio.empty());
        CHECK(i.color.full && i.color.matrix == (std::string(c.end) == ".jpg" ? Matrix::Bt601 : Matrix::Rgb));
        r.setIndex(x);
        int wrong = 0;
        const auto look = [&](int n) { const Frame q = r.read(n); if (!q || q.damaged || q.index != n || number(q) != n) { if (!wrong++) std::printf("  %s: кадр %d, пришёл %d, %s\n", c.name, n, number(q), r.detail().c_str()); } };
        for (int n = 0; n < 30; ++n) look(n);
        std::mt19937 g(4);
        for (int k = 0; k < 40; ++k) look(int(g() % 30));
        for (int n = 29; n >= 0; --n) look(n);
        CHECK(!wrong);
        Reader loose;                              // миниатюры открывают так, чтобы файл можно было стереть
        CHECK(loose.open(f, nullptr, -1, true) == Fail::None);
    }
    // Одна картинка остаётся картинкой, «%» в её имени — не шаблон
    Reader one;
    CHECK(one.open(dir / core::fromUtf8("сцена %d 100%/кадр %02d_0098.png")) == Fail::None && one.info().still);
    fs::create_directories(dir / "none");
    core::writeFile(dir / "none/1.txt", "x");
    core::FrameIndex x;
    CHECK(one.open(dir / "none") != Fail::None && indexFile(dir / "none", x) != Fail::None && !core::stampOf(dir / "none"));
}

static void broken() {
    const fs::path f = make("bad", ".png", "rgb24", 0, 10, 2, "b");
    const auto was = core::stampOf(f);
    CHECK(was && core::stampOf(f)->text() == was->text());
    core::writeFile(f / "b04.png", "это не картинка");
    CHECK(core::stampOf(f)->text() != was->text());                                 // заменили один кадр — кэш старый
    auto x = std::make_shared<core::FrameIndex>();
    CHECK(indexFile(f, *x) == Fail::None && x->size() == 10);
    Reader r;
    CHECK(r.open(f) == Fail::None);
    r.setIndex(x);
    const Frame bad = r.read(4);
    std::printf("  испорченный: есть %d, помечен %d, №%d, %s; дальше %d %d %d\n", int(bool(bad)), int(bad.damaged), bad.index, r.detail().c_str(), number(r.read(5)), number(r.read(3)), number(r.read(9)));
    CHECK(bad && bad.damaged);                                                      // вместо него соседний
    CHECK(number(r.read(5)) == 5 && number(r.read(3)) == 3 && number(r.read(9)) == 9);
    {                                                                               // и в середине длинного ряда, и два подряд
        const fs::path l = make("long", ".png", "rgb24", 0, 46, 2, "l");
        for (const char *n : {"l20.png", "l21.png", "l45.png"}) core::writeFile(l / n, "x");
        auto y = std::make_shared<core::FrameIndex>();
        CHECK(indexFile(l, *y) == Fail::None && y->size() == 46);
        Reader q;
        CHECK(q.open(l) == Fail::None);
        q.setIndex(y);
        int wrong = 0;
        const auto look = [&](int n) { const Frame z = q.read(n); const bool spoiled = n == 20 || n == 21 || n == 45; if (!z || z.index != n || z.damaged != spoiled || number(z) != (n == 45 ? 44 : spoiled ? 19 : n)) { ++wrong; std::printf("  кадр %d: пришёл %d, помечен %d\n", n, number(z), int(z.damaged)); } };
        for (int n = 0; n < 46; ++n) look(n);
        for (int n = 45; n >= 0; --n) look(n);
        for (const int n : {21, 5, 45, 20, 22}) look(n);
        CHECK(!wrong);
    }
    fs::remove(f / "b07.png");                                                      // дыра: самый длинный ряд — до неё
    CHECK(indexFile(f, *x) == Fail::None && x->size() == 7);
}

// На таймлайне: одна картинка — один кадр проекта
static void placing() {
    core::NewFile film, run;
    film.media.path = "a.mp4"; film.media.duration = 4 * core::kFlicks; film.fpsNum = 30000; film.fpsDen = 1001; film.width = 1920; film.height = 1080;
    run.media.path = "кадры"; run.media.duration = 48 * core::kFlicks / 25; run.fpsNum = 25; run.width = 640; run.height = 480; run.frames = true;
    const core::NewFile first[] = {film}, one[] = {run};
    core::Added a = core::addFiles({}, one, 0);
    const auto frames = [](const core::Project &p, const core::Clip &c) { return core::Grid(p).nearest(c.length); };
    core::Clip c = *a.project.get<core::Clip>(a.clips[0]);
    CHECK(a.project.settings()->fpsNum == 25 && frames(a.project, c) == 48 && c.speedNum == c.speedDen);
    core::FrameIndex x;
    std::vector<core::Packet> all;
    for (int i = 0; i < 48; ++i) all.push_back({i, i, 1, true, false});
    x = core::FrameIndex::build(all, 1, 25, 0);
    const core::Project base = core::addFiles({}, first, 0).project;
    for (const bool drop : {false, true}) {
        a = drop ? core::addFilesAt(base, one, {5 * core::kFlicks, {}}) : core::addFiles(base, one, 0);
        c = *a.project.get<core::Clip>(a.clips[0]);
        CHECK(frames(a.project, c) == 48 && c.speedNum * 1001 * 25 == c.speedDen * 30000);
        const core::Grid grid(a.project);
        const std::int64_t from = grid.nearest(c.start);
        int wrong = 0;
        for (int i = 0; i < 48; ++i) wrong += core::shownFrame(c, x, grid.time(from + i)) != i;
        CHECK(!wrong);
    }
}

static void moving() {
    const fs::path f = make("home/shots", ".png", "rgb24", 1, 5, 4, "s");
    core::State s;
    core::Media m;
    m.id = {1, 1};
    m.path = core::toUtf8(f);
    m.size = std::int64_t(core::stampOf(f)->size);
    m.print = core::printOf(f);
    s.project.put(m);
    s.project = core::withRelative(s.project, dir / "home");
    const core::PackPlan plan = core::packPlan(s, "p", {});
    CHECK(plan.items.size() == 5 && plan.missing.empty() && plan.size == std::uint64_t(m.size));
    if (!plan.items.empty()) CHECK(plan.items[0].name == core::toUtf8(core::fromUtf8("Файлы/shots/s0001.png")) || plan.items[0].name == "Файлы/shots/s0001.png");
    fs::rename(dir / "home", dir / "away");
    CHECK(core::missingFiles(s.project).size() == 1 && core::relink(s, dir / "away") == 1 && core::missingFiles(s.project).empty());
}

int main() {
    SetConsoleOutputCP(CP_UTF8);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    dir = fs::temp_directory_path() / ("LasFrames" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    reading(); broken(); placing(); moving();
    // Большая папка: список и отметка — без чтения картинок
    fs::create_directories(dir / "many");
    for (int i = 0; i < 5000; ++i) { const HANDLE h = CreateFileW((dir / "many" / ("f" + std::to_string(100000 + i) + ".png")).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr); CloseHandle(h); }
    const auto t = std::chrono::steady_clock::now();
    CHECK(core::stampOf(dir / "many") && core::framesIn(dir / "many")->count == 5000);
    std::printf("  папка из 5000 кадров: %.0f мс\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count());
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("Папка кадров: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
