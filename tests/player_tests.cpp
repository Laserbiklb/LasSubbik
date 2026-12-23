// Просмотр: на каждый миг — тот самый кадр. Номер кадра закодирован столбцами прямо в ролике.
//   player_tests [--keep папка]
#include "stage.h"
#include "awake.h"
#include "engine.h"
#include "files.h"
#include "transport.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>

static int failed = 0, total = 0;
#define CHECK(x) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;
using core::kFlicks;
using engine::nowMs;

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
template <class F> static bool until(F f, int ms = 20000) {
    for (const double end = nowMs() + ms; nowMs() < end; Sleep(1)) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        if (f()) return true;
    }
    return false;
}

struct Card { ComPtr<ID3D11Device> device; ComPtr<ID3D11DeviceContext> context; ComPtr<ID3D11RenderTargetView> target; std::string name; bool hard = true; };
static std::vector<Card> cards() {
    std::vector<Card> r;
    ComPtr<IDXGIFactory6> f;
    CreateDXGIFactory2(0, IID_PPV_ARGS(&f));
    const auto add = [&](IDXGIAdapter1 *a, const std::string &name) {
        Card c;
        c.name = name;
        c.hard = a != nullptr;
        if (FAILED(D3D11CreateDevice(a, a ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT | (a ? D3D11_CREATE_DEVICE_VIDEO_SUPPORT : 0), nullptr, 0, D3D11_SDK_VERSION, &c.device, nullptr, &c.context))) return;
        ComPtr<ID3D11Multithread> m;
        if (SUCCEEDED(c.context.As(&m))) m->SetMultithreadProtected(TRUE);
        const CD3D11_TEXTURE2D_DESC d(DXGI_FORMAT_B8G8R8A8_UNORM, 640, 360, 1, 1, D3D11_BIND_RENDER_TARGET);
        ComPtr<ID3D11Texture2D> t;
        c.device->CreateTexture2D(&d, nullptr, &t);
        c.device->CreateRenderTargetView(t.Get(), nullptr, &c.target);
        r.push_back(std::move(c));
    };
    ComPtr<IDXGIAdapter1> a;
    for (UINT i = 0; f->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(a.ReleaseAndGetAddressOf())) == S_OK; ++i) {
        DXGI_ADAPTER_DESC1 d;
        a->GetDesc1(&d);
        if (!(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) add(a.Get(), d.VendorId == 0x10DE ? "NVIDIA" : d.VendorId == 0x8086 ? "Intel" : "видеокарта");
    }
    add(nullptr, "программная");
    return r;
}

static int number(player::Stage &s) {                      // какой кадр сейчас на холсте; −1 — пусто или смазано
    const auto image = s.last();
    if (!image) return -2;
    const auto v = s.composer()->read(image);
    int n = 0;
    for (int i = 0; i < 16; ++i) {
        const float x = v[(std::size_t(image.height / 2) * std::size_t(image.width) + std::size_t(i * image.width / 16 + image.width / 32)) * 4];
        if (x > .4f && x < .6f) return -1;
        if (x >= .6f) n |= 1 << i;
    }
    return n;
}

// a: 100 кадров 30 к/с с нуля; b: из середины, 25 к/с; c: прерывистый файл MKV; между b и c — пустое место в 10 кадров
static core::Project project() {
    core::Project p;
    core::Track t;
    t.id = {1, 1};
    p.put(t);
    const core::Grid g(p);
    const auto clip = [&](int n, const char *file, std::int64_t from, std::int64_t frames, std::int64_t in) {
        core::Media m;
        m.id = {2, std::uint64_t(n)};
        m.path = core::toUtf8(dir / file);
        p.put(m);
        core::Clip c;
        c.id = {3, std::uint64_t(n)};
        c.track = t.id;
        c.media = m.id;
        c.start = g.time(from);
        c.length = g.time(from + frames) - c.start;
        c.in = in;
        p.put(c);
    };
    clip(1, "a.mp4", 0, 100, 0);
    clip(2, "b.mp4", 100, 60, 2 * kFlicks);
    clip(3, "c.mkv", 170, 80, kFlicks / 3);
    return p;
}
// Какой кадр какого файла должен быть виден на кадре проекта n
static int expected(std::int64_t n) {
    if (n < 100) return int(n);
    if (n < 160) return int(std::floor((2 + double(n - 100) / 30) * 25 + 1e-6));
    if (n < 170) return 0;                                 // пусто — чёрное, то есть ноль
    return 10 + int(n - 170);
}

static void one(Card &c, bool strict) {
    std::atomic<int> ready = 0;
    player::Stage s(dir / "cache");
    s.setHooks([&] { ++ready; }, {});
    s.setProject(project());
    const core::Grid g(project());
    const D3D11_RECT all{0, 0, 640, 360};
    const auto paint = [&] { s.paint(c.device.Get(), c.context.Get(), c.target.Get(), all, nowMs()); };
    const auto exact = [&] { return until([&] { paint(); return s.stats().exact; }); };
    // Пауза: любой кадр точный, прежний стоит, пока новый не готов
    std::mt19937 r(5);
    double worst = 0, step = 0;
    int before = -5;
    for (int i = 0; i < 40; ++i) {
        const std::int64_t n = i < 3 ? (i ? 98 + i : 0) : std::int64_t(r() % 250);
        s.show(g.time(n));
        const double t0 = nowMs();
        paint();
        if (before != -5 && !s.stats().exact) CHECK(number(s) == before);
        CHECK(exact());
        worst = std::max(worst, nowMs() - t0);
        before = number(s);
        CHECK(before == expected(n));
        if (before != expected(n)) std::printf("      %s: кадр %d, виден %d вместо %d\n", c.name.c_str(), int(n), before, expected(n));
    }
    // Шаг вперёд — кадр уже готов
    for (int n = 20; n < 50; ++n) {
        s.show(g.time(n));
        const double t0 = nowMs();
        CHECK(exact());
        if (n > 20) step = std::max(step, nowMs() - t0);
        CHECK(number(s) == n);
        Sleep(30);
    }
    // Быстрый проход назад: по 4 кадра 30 раз в секунду, на экране всё время что-то новое
    {
        s.show(g.time(95));
        CHECK(exact());
        int seen = -1, different = 0;
        for (int n = 95; n > 3; n -= 4) {
            s.show(g.time(n), true);
            const double t0 = nowMs();
            while (nowMs() - t0 < 33) { paint(); Sleep(3); }
            const int x = number(s);
            CHECK(x >= 0 && x < 100);
            different += x != seen;
            seen = x;
        }
        CHECK(different >= (strict ? 12 : 4));
        s.show(g.time(3));
        CHECK(exact() && number(s) == 3);
    }
    // За концом — последний кадр
    s.show(g.time(400));
    CHECK(exact() && number(s) == expected(249));
    // Воспроизведение: часы идут сами, каждый показанный кадр — нужный
    // Первый раз — только ход: чтение картинки обратно само задерживает. Второй — что на картинке
    player::Stage::Stats stats;
    double longest = 0;
    for (const bool look : {false, true}) {
        s.show(0);
        CHECK(exact());
        s.clearStats();
        const double from = nowMs();
        s.run([&] { return std::int64_t((nowMs() - from) / 1000 * double(kFlicks)); });
        std::int64_t seen = -1;
        int wrong = 0, checks = 0, late = 0;
        while (nowMs() - from < 250 / 30. * 1000 - 50) {
            const double t0 = nowMs();
            paint();
            const auto now = s.stats();
            if (!look) {
                longest = std::max(longest, nowMs() - t0);
                if (now.late > late) std::printf("      %s: опоздал кадр %d, рисование %.1f мс\n", c.name.c_str(), int(now.frame), nowMs() - t0);
                late = now.late;
            } else if (now.frame != seen && now.exact) { ++checks; const int n = number(s); if (n != expected(now.frame)) { ++wrong; std::printf("      %s: на кадре %d виден %d вместо %d\n", c.name.c_str(), int(now.frame), n, expected(now.frame)); } }
            seen = now.frame;
            Sleep(2);
        }
        if (look) { CHECK(wrong == 0); CHECK(checks > (strict ? 100 : 0)); if (wrong) std::printf("      %s: неверных %d из %d\n", c.name.c_str(), wrong, checks); }
        else stats = s.stats();
    }
    if (strict) CHECK(stats.late <= 2);
    // Правка: клип убрали — на его месте пусто
    core::Project p = project();
    p.erase<core::Clip>({3, 1});
    s.setProject(p);
    s.show(g.time(5));
    CHECK(exact() && number(s) == 0);
    // Сброс видеокарты: всё открывается заново
    s.setProject(project());
    s.lost();
    s.show(g.time(42));
    CHECK(exact() && number(s) == 42);
    std::printf("  %s: переход до %.0f мс, шаг вперёд до %.1f мс, опоздало кадров %d из %d, рисование до %.1f мс\n", c.name.c_str(), worst, step, stats.late, stats.shown, longest);
}

static void bad() {
    auto list = cards();
    Card &c = list.back();
    player::Stage s;
    core::Project p = project();
    core::Media m = *p.get<core::Media>({2, 1});
    m.path = core::toUtf8(dir / "нет.mp4");
    p.put(m);
    s.setProject(p);
    s.show(0);
    CHECK(until([&] { s.paint(c.device.Get(), c.context.Get(), c.target.Get(), {0, 0, 640, 360}, nowMs()); return s.stats().exact; }) && number(s) == 0);
    // Проект закрыли, а просмотр скрыт и больше не рисуется: файл отпущен. Вернулись к проекту — о пропаже скажут снова
    fs::copy_file(dir / "c.mkv", dir / "свой.mkv");
    m.path = core::toUtf8(dir / "свой.mkv");
    p.put(m);
    int lost = 0;
    s.setHooks({}, [&](const core::Id &, bool missing) { lost += missing; });
    const auto draw = [&] { s.paint(c.device.Get(), c.context.Get(), c.target.Get(), {0, 0, 640, 360}, nowMs()); };
    s.setProject(p);
    s.forget();
    CHECK(until([&] { draw(); return s.stats().exact; }));
    std::error_code ec;
    CHECK(!fs::remove(dir / "свой.mkv", ec));                 // пока открыт — занят
    for (int i = 1; i <= 2; ++i) {
        s.setProject({});
        s.forget();
        CHECK(until([&] { return fs::remove(dir / "свой.mkv", ec) || !fs::exists(dir / "свой.mkv", ec); }));
        s.setProject(p);
        s.forget();
        CHECK(until([&] { draw(); return lost == i; }));
    }
    // Указатель хранится в кэше и сбрасывается, когда файл поменялся
    player::Indexes one(dir / "cache2"), two(dir / "cache2");
    const auto a = one.get(dir / "c.mkv");
    CHECK(a && a->size() == 100 && std::distance(fs::directory_iterator(dir / "cache2"), {}) == 1);
    const auto b = two.get(dir / "c.mkv");
    CHECK(b && *a == *b && one.get(dir / "c.mkv") == a);
    fs::last_write_time(dir / "c.mkv", fs::last_write_time(dir / "c.mkv") + std::chrono::seconds(3));
    CHECK(two.get(dir / "c.mkv") != b && std::distance(fs::directory_iterator(dir / "cache2"), {}) == 2);
    media::Fail why{};
    CHECK(!one.get(dir / "нет.mkv", {}, {}, &why) && why == media::Fail::NotFound);
}

// Всё вместе: движок рисует в невидимое окно, время ведёт звук
static void whole() {
    engine::Engine e;
    const HWND w = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP, 0, 0, 640, 360, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    auto stage = std::make_shared<player::Stage>();
    stage->setHooks([&] { e.refresh(w); }, {});
    sound::Transport t(sound::silentOutput());
    stage->setProject(project());
    t.setProject(project());
    engine::PreviewScene scene;
    scene.painter = stage;
    e.attach(w, 640, 360);
    e.setScene(w, scene);
    CHECK(until([&] { return stage->stats().exact; }));
    stage->clearStats();
    t.play(0);
    stage->run([&] { return t.now(); });
    e.setRunning(w, true);
    const double t0 = nowMs();
    CHECK(until([&] { return t.now() >= 8 * kFlicks; }));
    const double took = nowMs() - t0;
    const auto s = stage->stats();
    CHECK(took > 7900 && took < 8600 && std::llabs(s.frame - 240) < 12);
    // Вдвое быстрее: кадры успевают
    t.setRate(2);
    t.play(0);
    stage->run([&] { return t.now(); }, 2);
    Sleep(100);
    stage->clearStats();
    CHECK(until([&] { return t.now() >= 7 * kFlicks; }));
    const auto fast = stage->stats();
    CHECK(std::llabs(fast.frame - 210) < 12);
    if (cards().front().hard) CHECK(fast.late < 20);        // без видеокарты кадры не успевают и на 1x
    std::printf("  2x: показано %d, опоздало %d\n", fast.shown, fast.late);
    t.setRate(1);
    e.setRunning(w, false);
    const std::int64_t at = t.now();
    t.stop();
    stage->show(at);
    e.refresh(w);
    CHECK(until([&] { return stage->stats().exact && stage->stats().frame == core::Grid(30, 1).frame(at); }));
    CHECK(e.error().empty());
    // Приближение не пересобирает кадр и не ломает рисование
    scene.zoom = {4, .2, .5};
    e.setScene(w, scene);
    Sleep(100);
    e.loseDeviceForTest();
    Sleep(50);
    CHECK(until([&] { return e.restarts() == 1 && stage->stats().exact; }) && e.error().empty());
    std::printf("  вместе с движком: 8 с за %.0f мс, показано %d, опоздало %d\n", took, s.shown, s.late);
    e.detachAndWait(w);
    DestroyWindow(w);
}

int main(int argc, char **argv) {
    SetConsoleOutputCP(CP_UTF8);
    const bool keep = argc > 2 && !std::strcmp(argv[1], "--keep");
    dir = keep ? fs::path(argv[2]) : fs::temp_directory_path() / ("lassubbik-player-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    const std::string draw = "-vf \"geq=lum='if(mod(floor(N/pow(2,floor(X*16/W))),2),225,20)':cb=128:cr=128\" ";
    CHECK(ffmpeg("-f lavfi -i color=s=640x360:r=30 " + draw + "-frames:v 100 -c:v libopenh264 -g 25 -b:v 2M a.mp4"));
    CHECK(ffmpeg("-f lavfi -i color=s=640x360:r=25 " + draw + "-frames:v 150 -c:v libopenh264 -g 50 -b:v 2M b.mp4"));
    CHECK(ffmpeg("-f lavfi -i color=s=640x360:r=30 " + draw + "-frames:v 100 -c:v libopenh264 -g 25 -b:v 2M c.mkv"));
    const Awake awake;
    for (Card &c : cards()) one(c, c.hard);
    bad();
    whole();
    std::error_code ec;
    if (!keep) fs::remove_all(dir, ec);
    std::printf("Просмотр: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
