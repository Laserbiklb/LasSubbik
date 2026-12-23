// Просмотр: на каждый миг — тот самый кадр. Номер кадра закодирован столбцами прямо в ролике.
//   player_tests [--keep папка] [--part 0…6]   — части независимы: 0–2 видеокарта по счёту, 3 — остальное, 4–6 — скорость клипа на них же
#include "stage.h"
#include "awake.h"
#include "engine.h"
#include "files.h"
#include "speed.h"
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

// Какой кадр сейчас на холсте; −1 — пусто или смазано. У чересстрочного чётные строки дорисованы по соседним кадрам
static int number(player::Stage &s) {
    const auto image = s.last();
    if (!image) return -2;
    const auto v = s.composer()->read(image);
    int n = 0;
    for (int i = 0; i < 16; ++i) {
        const float x = v[(std::size_t(image.height / 2 + 1) * std::size_t(image.width) + std::size_t(i * image.width / 16 + image.width / 32)) * 4];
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

// Скорость клипа и ход назад: номер каждого кадра точный — на паузе и на ходу
static void paced(Card &c, const char *file, int all, std::vector<std::pair<core::Pace, int>> list) {
    for (const auto &[pace, frames] : list) {
        core::Project p = project();
        for (int i = 1; i <= 3; ++i) p.erase<core::Clip>({3, std::uint64_t(i)});
        core::Media m = *p.get<core::Media>({2, 1});
        m.path = core::toUtf8(dir / file);
        p.put(m);
        core::Clip k;
        k.id = {3, 9};
        k.track = {1, 1};
        k.media = m.id;
        const core::Grid g(p);
        k.start = g.time(5);
        k.length = g.time(frames);
        k.in = g.time((all - frames) / 2);
        p.put(k);
        const std::vector<core::Id> ids{k.id};
        p = core::setPace(p, ids, pace).project;
        k = *p.get<core::Clip>(k.id);
        const int first = (all - frames) / 2, n = int(g.nearest(k.length));
        const auto want = [&](std::int64_t i) { return int(k.reversed ? first + frames - i * k.speedNum / k.speedDen - 1 : first + i * k.speedNum / k.speedDen); };
        player::Stage s(dir / "cache");
        s.setProject(p);
        const auto paint = [&] { s.paint(c.device.Get(), c.context.Get(), c.target.Get(), {0, 0, 640, 360}, nowMs()); c.context->Flush(); };   // команды отдаются, как при показе на экран
        const auto exact = [&] { return until([&] { paint(); return s.stats().exact; }); };
        std::mt19937 r(7);
        for (int i = 0; i < 10; ++i) {
            const int at = i == 0 ? 0 : i == 1 ? n - 1 : int(r() % unsigned(n));
            s.show(g.time(5 + at));
            CHECK(exact());
            const int x = number(s);
            CHECK(x == want(at));
            if (x != want(at)) std::printf("      %s, %s: место %d, виден %d вместо %d\n", c.name.c_str(), file, at, x, want(at));
        }
        if (double(n) / 30 > 11) continue;                 // слишком долго ждать: хватит паузы
        // Первый проход — только ход: чтение картинки обратно само задерживает. Второй — что на картинке
        player::Stage::Stats st;
        int wrong = 0, checks = 0;
        double longest = 0;
        for (const bool look : {false, true}) {
        if (!look && !c.hard) continue;                    // без видеокарты вовремя не успеть: проверяем только, те ли кадры
        s.show(g.time(5));
        CHECK(exact());
        s.clearStats();
        const double from = nowMs();
        s.run([&] { return g.time(5) + std::int64_t((nowMs() - from) / 1000 * double(kFlicks)); });
        std::int64_t seen = -1;
        while (nowMs() - from < n / 30. * 1000 - 40) {
            const double t0 = nowMs();
            paint();
            if (!look) longest = std::max(longest, nowMs() - t0);
            const auto now = s.stats();
            if (look && now.frame != seen && now.exact) { ++checks; wrong += number(s) != want(now.frame - 5); }
            seen = now.frame;
            Sleep(DWORD(std::clamp(7 - (nowMs() - t0), 1., 7.)));      // не чаще, чем обновляется экран
        }
        if (!look) st = s.stats();
        }
        CHECK(wrong == 0);
        if (c.hard) { CHECK(longest < 60); CHECK(checks > n / 5); CHECK(st.late <= 2 + n / 50); }
        std::printf("  %s, %s, %.2fx%s: сверено на ходу %d из %d", c.name.c_str(), file, k.speedNum / double(k.speedDen), k.reversed ? " назад" : "", checks, n);
        if (c.hard) std::printf(", опоздало %d, рисование до %.1f мс", st.late, longest);
        std::puts("");
    }
}
// Переходы и эффекты на настоящих файлах. Столбцы номера кадра: белые .954, чёрные .018
static void mixes(Card &c) {
    const core::Grid g(project());
    const auto bits = [](int n) { std::array<double, 16> r; for (int i = 0; i < 16; ++i) r[std::size_t(i)] = n < 0 ? 0 : n >> i & 1 ? 209 / 219. : 4 / 219.; return r; };
    player::Stage s(dir / "cache");
    const auto paint = [&] { s.paint(c.device.Get(), c.context.Get(), c.target.Get(), {0, 0, 640, 360}, nowMs()); c.context->Flush(); };
    const auto exact = [&] { return until([&] { paint(); return s.stats().exact; }); };
    const auto seen = [&] { const auto image = s.last(); const auto v = s.composer()->read(image); const std::size_t w = std::size_t(image.width); std::array<double, 16> r; for (std::size_t i = 0; i < 16; ++i) r[i] = v[(std::size_t(image.height / 2 + 1) * w + i * w / 16 + w / 32) * 4]; return r; };
    const auto far_ = [](const std::array<double, 16> &a, const std::array<double, 16> &b) { double w = 0; for (std::size_t i = 0; i < 16; ++i) w = std::max(w, std::abs(a[i] - b[i])); return w; };
    // Стык на кадре 100. Слева файл кончился ровно на стыке — стоит кадр 99; справа запас есть
    for (const core::JoinType type : {core::JoinType::Dissolve, core::JoinType::Black}) {
        core::Project p = project();
        CHECK(core::setJoin(p, {3, 1}, type, g.time(20)));
        s.setProject(p);
        const auto want = [&](int n) {
            if (n < 90 || n >= 110) return bits(expected(n));
            const double k = (n - 90 + .5) / 20;
            const auto a = bits(std::min(n, 99)), b = bits(int(std::floor((2 + double(n - 100) / 30) * 25 + 1e-6)));
            std::array<double, 16> r;
            for (std::size_t i = 0; i < 16; ++i) r[i] = type == core::JoinType::Dissolve ? a[i] * (1 - k) + b[i] * k : (k < .5 ? a[i] : b[i]) * std::abs(1 - 2 * k);
            return r;
        };
        for (const int n : {89, 90, 95, 99, 100, 101, 104, 109, 110}) {
            s.show(g.time(n));
            CHECK(exact());
            const double w = far_(seen(), want(n));
            CHECK(w < .03);
            if (w >= .03) { std::printf("      %s, переход %d, кадр %d: отличие %.3f; вышло и ждали:", c.name.c_str(), int(type), n, w); const auto a = seen(), b = want(n); for (std::size_t i = 0; i < 8; ++i) std::printf(" %.3f/%.3f", a[i], b[i]); std::puts(""); }
        }
        // На ходу: второй клип открыт заранее, опозданий нет, картинка верная. Сначала ход, потом сверка
        player::Stage::Stats st;
        for (const bool look : {false, true}) {
            if (!look && !c.hard) continue;
            s.show(g.time(20));
            CHECK(exact());
            s.clearStats();
            const double from = nowMs();
            s.run([&] { return g.time(20) + std::int64_t((nowMs() - from) / 1000 * double(kFlicks)); });
            std::int64_t was = -1;
            int checks = 0, wrong = 0;
            while (nowMs() - from < 3500) {
                const double t0 = nowMs();
                paint();
                const auto now = s.stats();
                if (look && now.exact && now.frame != was && now.frame >= 88) { ++checks; wrong += far_(seen(), want(int(now.frame))) >= .03; }
                was = now.frame;
                Sleep(DWORD(std::clamp(7 - (nowMs() - t0), 1., 7.)));
            }
            if (!look) st = s.stats();
            else { CHECK(wrong == 0 && (!c.hard || checks > 6)); std::printf("  %s, переход: сверено на ходу %d, неверных %d", c.name.c_str(), checks, wrong); if (c.hard) std::printf(", опоздало %d", st.late); std::puts(""); }
        }
        if (c.hard) CHECK(st.late <= 2);
    }
    // Эффекты с ключами: светлее от 0 до 100, потом отразить; таблица цвета, которая всё переворачивает
    CHECK(core::writeFile(dir / "neg.cube", "LUT_1D_SIZE 2\n1 1 1\n0 0 0\n") == core::Error::None);
    core::Project p = project();
    core::Media m; m.id = {2, 9}; m.type = int(core::MediaType::Cube); m.path = core::toUtf8(dir / "neg.cube"); p.put(m);
    core::Clip k = *p.get<core::Clip>({3, 1});
    const int light = core::addEffect(k, core::EffectType::Color), flip = core::addEffect(k, core::EffectType::Mirror), cube = core::addEffect(k, core::EffectType::Cube, m.id);
    k.keys.set(core::effectRow(light, "brightness"), {core::Blend::Number, {{0, {{-100}, {}}, core::Ease::Linear, {}}, {g.time(50), {{0}, {}}, core::Ease::Linear, {}}}});
    p.put(k);
    s.setProject(p);
    for (const int n : {0, 25, 50, 77}) {
        s.show(g.time(n));
        CHECK(exact());
        const auto b = bits(n);
        std::array<double, 16> e;
        for (std::size_t i = 0; i < 16; ++i) e[i] = 1 - b[15 - i] * std::exp2(std::min(n, 50) / 50. - 1);
        CHECK(far_(seen(), e) < .03);
    }
    // Файл сменился на диске: после forget читается заново
    CHECK(core::writeFile(dir / "neg.cube", "LUT_1D_SIZE 2\n.5 .5 .5\n.5 .5 .5\n") == core::Error::None);
    s.forget();
    CHECK(until([&] { paint(); if (!s.stats().exact) return false; const auto x = seen(); return std::abs(x[0] - .5) < .01 && std::abs(x[7] - .5) < .01; }, 5000));
    // Файла цвета нет — эффект ничего не меняет, выключенный — тоже; кадр при этом готов
    m.path = core::toUtf8(dir / "нет.cube"); p.put(m);
    core::effectOf(k, light)->on = false; core::effectOf(k, flip)->on = false; k.keys = {};
    p.put(k);
    s.setProject(p);
    s.show(g.time(33));
    CHECK(exact() && number(s) == 33);
    core::dropEffect(k, cube);
    // Шум на паузе стоит, на другом кадре — другой
    const int noise = core::addEffect(k, core::EffectType::Grain);
    core::effectOf(k, noise)->v = {100, 3};
    p.put(k);
    s.setProject(p);
    const auto shot = [&](int n) { s.show(g.time(n)); CHECK(exact()); return s.composer()->read(s.last()); };
    const auto a = shot(10), b = shot(11), again = shot(10);
    CHECK(a == again && a != b);
}

static void speeds(Card &c) {
    const auto x = [](std::int64_t a, std::int64_t b, bool back) { core::Pace r; r.speed = {a, b}; r.reversed = back; return r; };
    paced(c, "d.mp4", 300, {{x(1, 10, false), 60}, {x(3, 2, false), 150}, {x(10, 1, false), 300}, {x(1, 10, true), 60}, {x(1, 2, true), 60}, {x(1, 1, true), 280}, {x(3, 2, true), 280}, {x(10, 1, true), 300}});
    paced(c, "e.mpg", 100, {{x(2, 1, false), 100}, {x(1, 1, true), 100}, {x(3, 1, true), 100}});    // чересстрочный
    // Движение по ключам: холст меняется, даже когда кадр файла тот же; развернули клип на ходу — кадры верные
    core::Project p = project();
    core::Clip k = *p.get<core::Clip>({3, 1});
    k.speedDen = 10;
    k.keys.set("opacity", {core::Blend::Number, {{0, {{0}, {}}, core::Ease::Linear, {}}, {kFlicks, {{1}, {}}, core::Ease::Linear, {}}}});
    p.put(k);
    player::Stage s(dir / "cache");
    s.setProject(p);
    const core::Grid g(p);
    const auto exact = [&] { return until([&] { s.paint(c.device.Get(), c.context.Get(), c.target.Get(), {0, 0, 640, 360}, nowMs()); return s.stats().exact; }); };
    const auto light = [&](int n) { s.show(g.time(n)); CHECK(exact()); const auto v = s.composer()->read(s.last()); return v[(std::size_t(180) * 640 + 20) * 4]; };
    CHECK(light(0) < .01f);
    const float a = light(11), b = light(19);              // оба — второй кадр файла: первый столбец белый
    CHECK(a > .25f && a < .5f && b > a + .2f && light(29) < .1f && light(39) > .85f);
    k.keys = {};
    k.speedDen = 1;
    for (const bool back : {true, false, true}) {
        k.reversed = back;
        p.put(k);
        s.setProject(p);
        for (const int n : {40, 41, 39}) { s.show(g.time(n)); CHECK(exact() && number(s) == (back ? 99 - n : n)); }
    }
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
    int part = -1;
    for (int i = 1; i + 1 < argc; ++i) if (!std::strcmp(argv[i], "--part")) part = std::atoi(argv[i + 1]);
    dir = keep ? fs::path(argv[2]) : fs::temp_directory_path() / ("lassubbik-player-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    const std::string draw = "-vf \"geq=lum='if(mod(floor(N/pow(2,floor(X*16/W))),2),225,20)':cb=128:cr=128\" ";
    CHECK(ffmpeg("-f lavfi -i color=s=640x360:r=30 " + draw + "-frames:v 100 -c:v libopenh264 -g 25 -b:v 2M a.mp4"));
    CHECK(ffmpeg("-f lavfi -i color=s=640x360:r=25 " + draw + "-frames:v 150 -c:v libopenh264 -g 50 -b:v 2M b.mp4"));
    CHECK(ffmpeg("-f lavfi -i color=s=640x360:r=30 " + draw + "-frames:v 100 -c:v libopenh264 -g 25 -b:v 2M c.mkv"));
    CHECK(ffmpeg("-f lavfi -i color=s=640x360:r=30 " + draw + "-frames:v 300 -c:v libopenh264 -g 250 -b:v 2M d.mp4"));
    CHECK(ffmpeg("-f lavfi -i color=s=640x360:r=30 " + draw + "-frames:v 100 -c:v mpeg2video -g 12 -q:v 2 -flags +ildct+ilme -field_order tt e.mpg"));
    const Awake awake;
    auto list = cards();
    for (int i = 0; i < int(list.size()); ++i) {
        if (part < 0 || part == std::min(i, 2)) one(list[std::size_t(i)], list[std::size_t(i)].hard);
        if (part < 0 || part == std::min(i, 2) + 4) speeds(list[std::size_t(i)]);
        if (part < 0 || part == std::min(i, 2) + 7) mixes(list[std::size_t(i)]);        // переходы и эффекты
    }
    if (part < 0 || part == 3) { bad(); whole(); }
    std::error_code ec;
    if (!keep) fs::remove_all(dir, ec);
    std::printf("Просмотр: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
