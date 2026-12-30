// Просмотр: на каждый миг — тот самый кадр. Номер кадра закодирован столбцами прямо в ролике.
//   player_tests [--keep папка] [--part 0…6]   — части независимы: 0–2 видеокарта по счёту, 3 — остальное, 4–6 — скорость клипа на них же
#include "stage.h"
#include "compound.h"
#include "picturecode.h"
#include "awake.h"
#include "engine.h"
#include "files.h"
#include "lightcopy.h"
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
    const auto paint = [&] { s.paint(c.device.Get(), c.context.Get(), c.target.Get(), all, nowMs()); c.context->Flush(); };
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
    s.show(g.time(249));
    CHECK(exact() && number(s) == expected(249));
    // За концом пусто: туда ставят курсор, чтобы вставить
    s.show(g.time(400));
    CHECK(exact() && number(s) == 0);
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
// Ролик, нарезанный из одного файла: куски берут уже открытый файл, а не открывают заново
static void pieces(Card &c) {
    core::Project p = project();
    for (int i = 1; i <= 3; ++i) p.erase<core::Clip>({3, std::uint64_t(i)});
    core::Media m = *p.get<core::Media>({2, 1});
    m.path = core::toUtf8(dir / "d.mp4");
    p.put(m);
    const core::Grid g(p);
    const int from[]{200, 20, 90, 0, 240, 60, 150, 30}, count = 36;
    for (int i = 0; i < 8; ++i) {
        core::Clip k;
        k.id = {3, std::uint64_t(20 + i)};
        k.track = {1, 1};
        k.media = m.id;
        k.start = g.time(i * count);
        k.length = g.time((i + 1) * count) - k.start;
        k.in = g.time(from[i]);
        p.put(k);
    }
    const auto want = [&](std::int64_t n) { return from[n / count] + int(n % count); };
    player::Stage s(dir / "cache");
    s.setProject(p);
    const auto paint = [&] { s.paint(c.device.Get(), c.context.Get(), c.target.Get(), {0, 0, 640, 360}, nowMs()); c.context->Flush(); };
    const auto exact = [&] { return until([&] { paint(); return s.stats().exact; }); };
    for (const bool look : {false, true}) {                // второй проход — что на картинке
        s.show(0);
        CHECK(exact());
        s.clearStats();
        const int was = player::Feed::opened();
        int checks = 0, wrong = 0;
        std::int64_t seen = -1;
        const double t0 = nowMs();
        s.run([&] { return std::int64_t((nowMs() - t0) / 1000 * double(kFlicks)); });
        while (nowMs() - t0 < 8 * count / 30. * 1000 - 40) {
            const double a = nowMs();
            paint();
            const auto now = s.stats();
            if (look && now.frame != seen && now.exact) { ++checks; wrong += number(s) != want(now.frame); }
            seen = now.frame;
            Sleep(DWORD(std::clamp(7 - (nowMs() - a), 1., 7.)));
        }
        const int opened = player::Feed::opened() - was, late = s.stats().late;
        std::printf("  %s, 8 кусков одного файла: открыт %d раз, опоздало %d, сверено %d\n", c.name.c_str(), opened, late, checks);
        CHECK(opened <= 3 && wrong == 0);                 // на экране, следующий и тот, что через один: куски короче двух секунд
        if (c.hard && !look) CHECK(late <= 6);
        if (c.hard && look) CHECK(checks > 60);
    }
    // И на паузе прыжок с куска на кусок показывает свой кадр
    std::mt19937 r(3);
    for (int i = 0; i < 30; ++i) {
        const std::int64_t n = r() % (8 * count);
        s.show(g.time(n));
        CHECK(exact() && number(s) == want(n));
        if (i % 5 == 0) Sleep(550);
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
    // Черновое качество: на ходу холст мельче, кадр тот же, что нужен; встали — полный
    using Q = player::Stage::Quality;
    s.setProject(project());
    for (const auto &[q, less] : {std::pair{Q::Full, 1}, {Q::Half, 2}, {Q::Quarter, 4}}) {
        s.setQuality(q);
        s.show(g.time(10));
        CHECK(exact() && s.stats().less == 1);
        const int full = s.last().width;
        const double from = nowMs();
        s.run([&] { return g.time(10) + std::int64_t((nowMs() - from) / 1000 * double(kFlicks)); });
        int checks = 0, wrong = 0;
        std::int64_t was = -1;
        while (nowMs() - from < (c.hard ? 1500 : 4000) || !checks) {
            paint();
            if (const auto now = s.stats(); now.exact && now.frame != was && now.frame > 12) { was = now.frame; ++checks; wrong += number(s) != expected(now.frame) || s.last().width != full / less || now.less != less; }
            if (nowMs() - from > 7000) break;
            Sleep(3);
        }
        CHECK(checks > 0 && wrong == 0);
        s.show(g.time(60));
        CHECK(exact() && s.last().width == full && number(s) == 60);
        // Быстрый проход — тоже черновой
        s.show(g.time(64), true);
        CHECK(exact() && s.last().width == full / less && number(s) == 64);
        s.show(g.time(64));
        CHECK(exact() && s.last().width == full && number(s) == 64);
    }
    s.setQuality(Q::Auto);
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

// Составной клип: на экране то же, что было до него; со скоростью, назад, вложенный, подвинутый и с эффектом
static void nests(Card &c) {
    core::Project p = project();
    for (int i = 1; i <= 3; ++i) p.erase<core::Clip>({3, std::uint64_t(i)});
    const core::Grid g(p);
    const auto put = [&](int id, const core::Id &on, std::int64_t from, std::int64_t frames, std::int64_t in, double size) {
        core::Media m = *p.get<core::Media>({2, 1}); m.path = core::toUtf8(dir / "d.mp4"); m.duration = g.time(300); p.put(m);
        core::Clip k; k.id = {3, std::uint64_t(id)}; k.track = on; k.media = m.id; k.start = g.time(from); k.length = g.time(frames); k.in = g.time(in); k.size = size;
        p.put(k);
        return k.id;
    };
    const core::Id one = put(21, {1, 1}, 10, 60, 100, 1);
    core::Track over; over.id = {1, 8}; over.order = -3; p.put(over);
    const core::Id two = put(22, over.id, 20, 30, 7, .5);
    core::Clip k = *p.get<core::Clip>(two); k.x = 300; k.y = -200; k.turn = 10; k.opacity = .7; p.put(k);
    player::Stage s(dir / "cache");
    const auto shot = [&](const core::Project &q, std::int64_t frame) {
        s.setProject(q);
        s.show(g.time(frame));
        CHECK(until([&] { s.paint(c.device.Get(), c.context.Get(), c.target.Get(), {0, 0, 640, 360}, nowMs()); c.context->Flush(); return s.stats().exact; }));
        return s.composer()->read(s.last());
    };
    const auto apart = [](const std::vector<float> &a, const std::vector<float> &b) { if (a.size() != b.size() || a.empty()) return 9.; double d = 0; for (std::size_t i = 0; i < a.size(); ++i) if (i % 4 != 3) d = std::max(d, double(std::abs(a[i] - b[i]))); return d; };
    const core::Compounded x = core::compound(p, {one, two}, "Составной");
    const core::Compounded y = core::compound(x.project, {x.clip}, "Составной");
    CHECK(x.clip && y.clip);
    double worst = 0;
    for (const int f : {10, 25, 49, 60, 69}) {
        const auto was = shot(p, f);
        worst = std::max({worst, apart(was, shot(x.project, f)), apart(was, shot(y.project, f))});
    }
    CHECK(s.nested() > 0);
    std::printf("  составной: на экране то же с точностью %.4f\n", worst);
    CHECK(worst < .02);
    CHECK(apart(shot(x.project, 5), std::vector<float>(std::size_t(p.settings()->width) * p.settings()->height * 4)) < 1e-3);     // до него — чёрный
    // Скорость и направление: кадры того же видео по порядку
    const core::Id ids[]{x.clip};
    for (const auto &[pace, name] : {std::pair(core::Pace{{2, 1}, false, true}, 0), {core::Pace{{1, 2}, false, true}, 1}, {core::Pace{{1, 1}, true, true}, 2}}) {
        core::Project q = p;
        q.erase<core::Clip>(two);
        const core::Compounded z = core::compound(q, {one}, "Составной");
        const core::Id only[]{z.clip};
        q = core::setPace(z.project, only, pace).project;
        const core::Clip o = *q.get<core::Clip>(z.clip);
        const int n = int(g.nearest(o.length));
        s.setProject(q);
        for (const int f : {0, 7, n / 2, n - 1}) {
            shot(q, 10 + f);
            const int want = o.reversed ? 100 + 59 - f : 100 + int(f * o.speedNum / o.speedDen), got = number(s);
            if (got != want) std::printf("  скорость %d, кадр %d: виден %d, нужен %d\n", name, f, got, want);
            CHECK(got == want);
        }
    }
    // Правка внутри видна сразу, и код кадра для кэша другой
    const auto stamp = [](const std::string &path) { return path.empty() ? std::string() : std::string("есть"); };
    core::Project in = *core::contentOf(x.project, x.project.get<core::Clip>(x.clip)->media);
    in.erase<core::Clip>(two);
    const core::Project less = core::viewOf(core::wholeOf(in));
    CHECK(apart(shot(x.project, 30), shot(less, 30)) > .1);
    CHECK(!core::pictureCode(less, 30, g, stamp).empty() && core::pictureCode(less, 30, g, stamp) != core::pictureCode(x.project, 30, g, stamp) && core::pictureCode(x.project, 30, g, stamp) == core::pictureCode(x.project, 30, g, stamp));
    // Надпись внутри составного — на его холсте и меняет код кадра; у самого ролика — только на экране
    {
        core::Project sub = *core::contentOf(x.project, x.project.get<core::Clip>(x.clip)->media);
        core::Track lane; lane.id = {1, 9}; lane.type = int(core::TrackType::Subs); lane.order = -9; sub.put(lane);
        core::Cue q; q.id = {5, 1}; q.track = lane.id; q.start = 0; q.end = g.time(60); q.text = "Внутри"; sub.put(q);
        const core::Project with = core::viewOf(core::wholeOf(sub));
        CHECK(apart(shot(x.project, 30), shot(with, 30)) > .5);
        CHECK(core::pictureCode(with, 30, g, stamp) != core::pictureCode(x.project, 30, g, stamp));
        core::Project top = p;
        top.put(lane);
        q.start = g.time(10);
        top.put(q);
        CHECK(apart(shot(p, 30), shot(top, 30)) < 1e-6 && core::pictureCode(top, 30, g, stamp) == core::pictureCode(p, 30, g, stamp));
    }
    // На ходу
    s.setProject(x.project);
    const double from = nowMs();
    s.clearStats();
    s.run([&] { return g.time(10) + std::int64_t((nowMs() - from) / 1000 * double(kFlicks)); });
    const bool ran = until([&] { s.paint(c.device.Get(), c.context.Get(), c.target.Get(), {0, 0, 640, 360}, nowMs()); c.context->Flush(); Sleep(5); return nowMs() - from > 1500; });
    const auto z = s.stats();
    std::printf("  составной на ходу: показано %d, опоздало %d\n", z.shown, z.late);
    CHECK(ran && z.shown > 20);
}

// Тяжёлый ролик: 4K с пятью эффектами. «Авто» снижает качество само, и опоздания прекращаются
static void steps(Card &c, const char *file, int from, bool numbers);
static void heavy(Card &c) {
    if (!c.hard) return;
    CHECK(ffmpeg("-f lavfi -i testsrc2=s=3840x2160:r=30 -frames:v 240 -c:v libopenh264 -g 30 -b:v 20M big.mp4"));
    core::Project p;
    core::ProjectSettings size = *p.settings();
    size.width = 3840;
    size.height = 2160;
    p.put(size);
    core::Track t;
    t.id = {1, 1};
    p.put(t);
    core::Media m;
    m.id = {2, 1};
    m.path = core::toUtf8(dir / "big.mp4");
    p.put(m);
    core::Clip k;
    k.id = {3, 1};
    k.track = t.id;
    k.media = m.id;
    const core::Grid g(p);
    k.length = g.time(240);
    for (const auto e : {core::EffectType::Color, core::EffectType::Sharpen, core::EffectType::Blur, core::EffectType::Grain, core::EffectType::Edges}) core::addEffect(k, e);
    core::effectOf(k, 1)->v[0] = 10;
    for (const bool effects : {false, true}) {
        core::Clip x = k;
        if (!effects) x.effects.clear();
        p.put(x);
        for (const auto q : {player::Stage::Quality::Full, player::Stage::Quality::Auto}) {
            player::Stage s(dir / "cache");
            s.setQuality(q);
            s.setProject(p);
            const auto paint = [&] { s.paint(c.device.Get(), c.context.Get(), c.target.Get(), {0, 0, 640, 360}, nowMs()); c.context->Flush(); };
            s.show(0);
            CHECK(until([&] { paint(); return s.stats().exact; }));
            s.clearStats();
            const double from = nowMs();
            s.run([&] { return std::int64_t((nowMs() - from) / 1000 * double(kFlicks)); });
            int early = 0;
            double longest = 0;
            while (nowMs() - from < 7500) {
                const double t0 = nowMs();
                paint();
                longest = std::max(longest, nowMs() - t0);
                if (nowMs() - from < 3500) early = s.stats().late;
                Sleep(DWORD(std::clamp(7 - (nowMs() - t0), 1., 7.)));
            }
            const auto st = s.stats();
            std::printf("  %s, 4K %s, %s: опоздало за 3,5 с — %d, потом — %d, мельче в %d, видеокарта %.1f мс, рисование до %.0f мс\n", c.name.c_str(), effects ? "и пять эффектов" : "без эффектов", q == player::Stage::Quality::Full ? "полное" : "авто", early, st.late - early, st.less, st.spent, longest);
            if (q == player::Stage::Quality::Auto) CHECK(st.late - early <= 3);
            s.show(g.time(100));
            CHECK(until([&] { paint(); return s.stats().exact; }) && s.last().width == 3840);
        }
    }
}

// Кэш собранных кадров: участок готовится в тишине, играет с диска теми же кадрами, правка сбрасывает только своё
static void stored(Card &c) {
    const fs::path where = dir / ("bank" + c.name.substr(0, 2));
    core::Project p = project();
    { core::Clip k = *p.get<core::Clip>({3, 1}); core::addEffect(k, core::EffectType::Blur); core::effectOf(k, 1)->v[0] = 2; p.put(k); }
    const core::Grid g(p);
    std::atomic<int> changed = 0;
    const auto make = [&] {
        auto s = std::make_unique<player::Stage>(dir / "cache");
        s->keepFrames([&] { ++changed; });
        s->baker()->bank().reserve = 1 << 20;
        s->baker()->bank().setFolder(where, {}, 1ull << 30);
        s->setProject(p);
        return s;
    };
    auto s = make();
    const auto paint = [&] { s->paint(c.device.Get(), c.context.Get(), c.target.Get(), {0, 0, 640, 360}, nowMs()); c.context->Flush(); };
    const auto still = [&](std::int64_t n) { s->show(g.time(n)); return until([&] { paint(); return s->stats().exact; }); };
    const auto ready = [&](std::size_t n, int ms) { return until([&] { return s->baker()->bank().count() >= n && !s->baker()->busy(); }, ms); };
    CHECK(still(0));
    Sleep(2600);
    CHECK(s->baker()->bank().count() == 0 && s->baker()->spans().empty() && !fs::exists(where));   // всё успевает — ничего и не готовится
    // Пока двигают курсор, счёт стоит
    s->baker()->slow({{3, 1}});
    for (int i = 0; i < 30; ++i) { s->show(g.time(i % 5)); paint(); Sleep(100); }
    CHECK(s->baker()->bank().count() == 0);
    CHECK(until([&] { return s->baker()->spans() == std::vector<player::Span>{{0, g.time(100), false}}; }));
    // Рядом делается лёгкая копия — счёт ждёт её
    ++*s->baker()->held();
    CHECK(still(0));
    Sleep(2600);
    CHECK(s->baker()->bank().count() == 0 && !s->baker()->busy());
    --*s->baker()->held();
    CHECK(still(0));
    s->show(g.time(1));
    CHECK(still(0));
    const double t0 = nowMs();
    CHECK(ready(100, 60000));
    const double took = nowMs() - t0 - player::Baker::kCalm;
    CHECK(until([&] { return s->baker()->spans() == std::vector<player::Span>{{0, g.time(100), true}}; }));
    CHECK(changed >= 2);
    // Те же кадры, что считает сам просмотр
    double most = 0;
    for (const int n : {0, 37, 99}) {
        CHECK(still(n));
        const auto a = s->composer()->read(s->last());
        core::Bank &b = s->baker()->bank();
        const auto code = s->baker()->codes(n, 1)[0];
        CHECK(!code.empty() && until([&] { paint(); return bool(b.take(code)); }));
        const auto f = b.take(code);
        if (!f || a.size() != f->data.size() * 4) { CHECK(!"размер"); continue; }
        for (std::size_t i = 0; i < f->data.size(); ++i) for (int k = 0; k < 3; ++k) most = std::max(most, std::abs(std::clamp(double(a[i * 4 + std::size_t(k)]), 0., 1.) - double(f->data[i] >> k * 10 & 1023) / 1023));
    }
    CHECK(most * 1023 < 1.6);
    // Играет с диска, дальше без рывка переходит на обычный клип
    int inside = 0;                                        // сколько кадров готового участка показано
    const auto play = [&](std::int64_t from, int frames, int &wrong) {
        std::int64_t seen = -1;
        inside = 0;
        CHECK(still(from));
        Sleep(300);
        paint();
        s->clearStats();
        wrong = 0;
        int lately = 0;
        std::int64_t checked = from - 9;
        const double start = nowMs();
        s->run([&, from] { return g.time(from) + std::int64_t((nowMs() - start) / 1000 * double(kFlicks)); });
        while (nowMs() - start < frames * 1000. / 30) {
            const double t = nowMs();
            paint();
            const auto st = s->stats();
            if (st.frame != seen && st.frame >= 0 && st.frame < 100) ++inside;
            seen = st.frame;
            if (st.late != lately) { std::printf("      %s: кэш, на кадре %d опоздало %d, из кэша %d, рисование %.1f мс\n", c.name.c_str(), int(st.frame), st.late - lately, st.baked, nowMs() - t); lately = st.late; }
            if (st.exact && c.hard && st.frame >= checked + 9) if (checked = st.frame; true) if (const int n = number(*s); n != expected(st.frame)) ++wrong;
            Sleep(4);
        }
        return s->stats();
    };
    int wrong = 0;
    const auto a = play(0, 130, wrong);
    // Без видеокарты кадров успевает меньше, но каждый показанный — из кэша
    CHECK(a.baked >= (c.hard ? 90 : 15) && a.baked >= inside - 2 && wrong == 0);
    if (c.hard) CHECK(a.late <= 2);
    // На медленном компьютере тяжёлым окажется и второй клип: смотрим только на участок первого
    const auto first = [&](bool ready) {
        std::int64_t at = 0;
        for (const player::Span &x : s->baker()->spans()) if (x.from <= at && x.to > at && at < g.time(100)) { if (x.ready != ready) return false; at = x.to; }
        return at >= g.time(100);
    };
    // Правка другого клипа этот участок не трогает, своя — сбрасывает
    { core::Clip k = *p.get<core::Clip>({3, 2}); k.size = .5; p.put(k); }
    s->setProject(p);
    CHECK(until([&] { return s->baker()->codes(50, 1)[0].size() == 32; }) && s->baker()->bank().has(s->baker()->codes(50, 1)[0]));
    const core::Project was = p;
    { core::Clip k = *p.get<core::Clip>({3, 1}); core::effectOf(k, 1)->v[0] = 4; p.put(k); }
    s->setProject(p);
    CHECK(until([&] { return s->baker()->codes(50, 1)[0].size() == 32; }) && !s->baker()->bank().has(s->baker()->codes(50, 1)[0]));
    CHECK(until([&] { return first(false); }));
    const auto b = play(20, 20, wrong);
    CHECK(b.baked == 0 && wrong == 0);
    p = was;                                               // отменили — готовое снова годится
    s->setProject(p);
    CHECK(until([&] { return first(true); }));
    // Открыли проект в другой раз: готовое находится само
    s.reset();
    s = make();
    CHECK(until([&] { return first(true); }));
    const auto d = play(0, 60, wrong);
    CHECK(d.baked >= (c.hard ? 50 : 10) && d.baked >= inside - 2 && wrong == 0);
    std::printf("  %s, кэш кадров: 100 кадров за %.0f мс, отличие до %.2f из 1023, с диска %d, опоздало %d\n", c.name.c_str(), took, most * 1023, a.baked, a.late);
}

// То, ради чего кэш: 4K с пятью эффектами сначала не успевает, а после паузы играет в полном качестве
static void rescued(Card &c) {
    if (!c.hard) return;
    CHECK(ffmpeg("-f lavfi -i testsrc2=s=3840x2160:r=30 -frames:v 75 -c:v libopenh264 -g 30 -b:v 20M big.mp4"));
    core::Project p;
    { core::ProjectSettings z = *p.settings(); z.width = 3840; z.height = 2160; p.put(z); }
    { core::Track t; t.id = {1, 1}; p.put(t); }
    { core::Media m; m.id = {2, 1}; m.path = core::toUtf8(dir / "big.mp4"); p.put(m); }
    const core::Grid g(p);
    core::Clip k;
    k.id = {3, 1};
    k.track = {1, 1};
    k.media = {2, 1};
    k.length = g.time(75);
    for (const auto e : {core::EffectType::Color, core::EffectType::Sharpen, core::EffectType::Blur, core::EffectType::Grain, core::EffectType::Edges}) core::addEffect(k, e);
    core::effectOf(k, 1)->v[0] = 10;
    p.put(k);
    player::Stage s(dir / "cache");
    s.keepFrames({});
    s.baker()->bank().reserve = 1 << 20;
    s.baker()->bank().setFolder(dir / "bank4", {}, 4ull << 30);
    s.setProject(p);
    const auto paint = [&] { s.paint(c.device.Get(), c.context.Get(), c.target.Get(), {0, 0, 640, 360}, nowMs()); c.context->Flush(); };
    const auto play = [&] {
        s.show(0);
        CHECK(until([&] { paint(); return s.stats().exact; }));
        Sleep(400);
        paint();
        s.clearStats();
        const double from = nowMs();
        double longest = 0;
        s.run([&, from] { return std::int64_t((nowMs() - from) / 1000 * double(kFlicks)); });
        while (nowMs() - from < 2400) { const double t = nowMs(); paint(); longest = std::max(longest, nowMs() - t); Sleep(5); }
        const auto st = s.stats();
        std::printf("  %s, 4K и пять эффектов: опоздало %d, мельче в %d, из кэша %d, рисование до %.0f мс\n", c.name.c_str(), st.late, st.less, st.baked, longest);
        s.show(0);
        paint();
        return st;
    };
    const auto before = play();
    if (before.late < 3) s.baker()->slow({{3, 1}});        // эта видеокарта успевает и так: проверяем сам показ
    const double t = nowMs();
    CHECK(until([&] { return s.baker()->bank().count() == 75; }, 90000));
    std::printf("  %s, 4K: 75 кадров за %.1f с, %.1f МБ на кадр\n", c.name.c_str(), (nowMs() - t - 2000) / 1000, double(s.baker()->bank().size()) / 75e6);
    const auto after = play();
    CHECK(after.baked >= 65 && after.late <= 3 && after.less == 1);
}

// Кадры 4K с диска успевают и при 120 кадрах в секунду: загрузка в видеокарту не задерживает рисование
static void swift(Card &c, bool first) {
    if (!c.hard) return;
    CHECK(ffmpeg("-f lavfi -i testsrc2=s=3840x2160:r=120 -frames:v 240 -c:v libopenh264 -g 30 -b:v 20M swift.mp4"));
    core::Project p;
    { core::ProjectSettings z = *p.settings(); z.width = 3840; z.height = 2160; z.fpsNum = 120; p.put(z); }
    { core::Track t; t.id = {1, 1}; p.put(t); }
    { core::Media m; m.id = {2, 1}; m.path = core::toUtf8(dir / "swift.mp4"); p.put(m); }
    const core::Grid g(p);
    core::Clip k;
    k.id = {3, 1};
    k.track = {1, 1};
    k.media = {2, 1};
    k.length = g.time(240);
    p.put(k);
    player::Stage s(dir / "cache");
    s.keepFrames({});
    s.baker()->bank().reserve = 1 << 20;
    s.baker()->bank().setFolder(dir / ("bank120" + c.name.substr(0, 2)), {}, 8ull << 30);
    s.setProject(p);
    const auto paint = [&] { s.paint(c.device.Get(), c.context.Get(), c.target.Get(), {0, 0, 640, 360}, nowMs()); c.context->Flush(); };
    s.show(0);
    CHECK(until([&] { paint(); return s.stats().exact; }));
    s.baker()->slow({{3, 1}});
    CHECK(until([&] { return s.baker()->bank().count() == 240; }, 90000));
    Sleep(500);
    paint();
    Sleep(500);
    s.clearStats();
    std::vector<double> took;
    const double from = nowMs();
    s.run([&, from] { return std::int64_t((nowMs() - from) / 1000 * double(kFlicks)); });
    while (nowMs() - from < 1900) { const double t = nowMs(); paint(); took.push_back(nowMs() - t); if (took.back() > 25) std::printf("      на %.0f мс, кадр %lld: рисование %.0f мс, из кэша %d\n", t - from, static_cast<long long>(s.stats().frame), took.back(), s.stats().baked); const double next = from + (std::floor((nowMs() - from) / 6.944) + 1) * 6.944; while (nowMs() < next) SwitchToThread(); }   // как экран 144 Гц; Sleep спит по 15 мс
    const auto st = s.stats();
    std::sort(took.begin(), took.end());
    std::printf("  %s, 4K 120 к/с из кэша: показано %d, опоздало %d, из кэша %d, рисование обычно %.1f мс, до %.1f мс\n", c.name.c_str(), st.shown, st.late, st.baked, took[took.size() / 2], took.back());
    // Встроенной столько не осилить: там важно, что идёт, а не стоит
    if (first) CHECK(st.late <= 40 && took.back() < 50);
    else CHECK(st.shown >= 50);
}

// Лёгкая копия: на ходу и при быстром проходе — она, под теми же номерами и на том же месте; на паузе следом встаёт сам файл
static void lighter(Card &c) {
    const std::string draw = "-vf \"geq=lum='if(mod(floor(N/pow(2,floor(X*16/W))),2),225,20)':cb=128:cr=128,scale=3840:2160:flags=neighbor\" ";
    CHECK(ffmpeg("-f lavfi -i color=s=320x180:r=30 " + draw + "-frames:v 150 -c:v libopenh264 -g 250 -b:v 20M wide.mp4"));
    core::Project p = project();
    for (int i = 1; i <= 3; ++i) p.erase<core::Clip>({3, std::uint64_t(i)});
    core::Media m = *p.get<core::Media>({2, 1});
    m.path = core::toUtf8(dir / "wide.mp4");
    p.put(m);
    const core::Grid g(p);
    core::Clip k;
    k.id = {3, 9};
    k.track = {1, 1};
    k.media = m.id;
    k.length = g.time(150);
    p.put(k);
    auto index = std::make_shared<core::FrameIndex>();
    CHECK(media::indexFile(dir / "wide.mp4", *index) == media::Fail::None && index->size() == 150);
    media::LightJob j;
    j.from = dir / "wide.mp4";
    j.to = dir / ("light" + std::to_string(c.hard) + c.name.substr(0, 1) + ".mp4");
    j.index = index;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    {
        player::Stage s(dir / "cache");
        s.keepFrames({});
        s.setProject(p);
        s.show(0);
        CHECK(until([&] { s.paint(c.device.Get(), c.context.Get(), c.target.Get(), {0, 0, 640, 360}, nowMs()); return s.stats().exact; }));
        CHECK(s.baker()->card() && player::quietDevice(*s.baker()->card(), device, context));
    }
    j.device = device.Get();
    j.context = context.Get();
    const double t = nowMs();
    const auto r = media::makeLight(j);
    CHECK(r.fail == media::Fail::None && r.w == 1920 && r.h == 1080);
    std::printf("  %s: копия 150 кадров 4K — %.1f с, %s, %.1f МБ вместо %.1f\n", c.name.c_str(), (nowMs() - t) / 1000, r.encoder.c_str(), double(fs::file_size(j.to)) / 1e6, double(fs::file_size(j.from)) / 1e6);
    for (const bool back : {false, true}) {
        core::Clip x = k;
        x.reversed = back;
        p.put(x);
        player::Stage s(dir / "cache");
        s.setProject(p);
        const auto paint = [&] { s.paint(c.device.Get(), c.context.Get(), c.target.Get(), {0, 0, 640, 360}, nowMs()); c.context->Flush(); };
        const auto real = [&](std::int64_t n) { return back ? 149 - int(n) : int(n); };
        s.show(g.time(40));
        CHECK(until([&] { paint(); return s.stats().exact; }) && s.stats().light == 0 && number(s) == real(40));
        const auto was = s.composer()->read(s.last());
        s.setLights({{core::toUtf8(j.from), j.to}});
        // Сначала копия, потом сам файл; номер всё время тот же
        bool copy = false;
        CHECK(until([&] { paint(); copy = copy || s.stats().light == 1; return copy && s.stats().exact; }) && s.stats().light == 0 && number(s) == real(40));
        const auto now = s.composer()->read(s.last());
        CHECK(was == now);                                 // точка в точку, как без копии
        // Быстрый проход — по копии
        int wrong = 0, seen = 0;
        for (int n = 50; n < 90; n += 4) {
            s.show(g.time(n), true);
            CHECK(until([&] { paint(); return s.stats().exact && s.stats().frame == n; }));
            ++seen;
            wrong += s.stats().light != 1 || number(s) != real(n);
        }
        CHECK(seen == 10 && wrong == 0);
        s.show(g.time(10));
        CHECK(until([&] { paint(); return s.stats().exact; }));
        Sleep(c.hard ? 700 : 1500);
        paint();
        s.clearStats();
        const double from = nowMs();
        s.run([&, from] { return g.time(10) + std::int64_t((nowMs() - from) / 1000 * double(kFlicks)); });
        int lights = 0, all = 0, last = -1, lately = 0;
        wrong = 0;
        while (nowMs() - from < 4000) {
            const double t0 = nowMs();
            paint();
            const auto st = s.stats();
            if (st.late != lately) { std::printf("      на %.0f мс, кадр %d: опоздало %d, рисование %.1f мс\n", t0 - from, int(st.frame), st.late - lately, nowMs() - t0); lately = st.late; }
            if (st.exact && int(st.frame) != last && c.hard && st.frame % 9 == 0) { last = int(st.frame); wrong += number(s) != real(st.frame); }
            ++all;
            lights += st.light == 1;
            Sleep(4);
        }
        const auto st = s.stats();
        std::printf("  %s, из копии%s: опоздало %d\n", c.name.c_str(), back ? " назад" : "", st.late);
        CHECK(wrong == 0 && lights > all * 8 / 10);
        if (c.hard) CHECK(st.late <= 3);
        s.show(g.time(100));
        CHECK(until([&] { paint(); return s.stats().exact; }) && s.stats().light == 0 && number(s) == real(100));
        // Копию стёрли — снова сам файл; чужой файл вместо копии не берётся
        s.setLights({{core::toUtf8(j.from), dir / "a.mp4"}});
        s.show(g.time(60));
        CHECK(until([&] { paint(); return s.stats().exact && s.stats().frame == 60; }) && s.stats().light == 0 && number(s) == real(60));
    }
}

// Файл стабильно не успевает читаться — об этом говорится один раз; успевает — ни разу
static void struggles(Card &c) {
    if (!c.hard) return;
    CHECK(ffmpeg("-f lavfi -i testsrc2=s=3840x2160:r=120 -frames:v 30 -c:v ffv1 -g 1 -pix_fmt yuv422p10le wide1.mkv") && ffmpeg("-stream_loop 27 -i wide1.mkv -c copy wide2.mkv"));
    for (const bool quick : {false, true}) {
        core::Project p = project();
        for (int i = 1; i <= 3; ++i) p.erase<core::Clip>({3, std::uint64_t(i)});
        core::Media m = *p.get<core::Media>({2, 1});
        m.path = core::toUtf8(dir / (quick ? "wide2.mkv" : "a.mp4"));
        p.put(m);
        if (quick) { core::ProjectSettings z = *p.settings(); z.fpsNum = 120; z.fpsDen = 1; p.put(z); }   // 120 к/с в 4K процессор не прочитает
        const core::Grid g(p);
        core::Clip k;
        k.id = {3, 9};
        k.track = {1, 1};
        k.media = m.id;
        k.length = quick ? g.time(830) : g.time(100);
        p.put(k);
        std::atomic<int> told = 0;
        player::Stage s(dir / "cache");
        s.setHeavy([&](const core::Id &id) { if (id == m.id) ++told; });
        s.setProject(p);
        const auto paint = [&] { s.paint(c.device.Get(), c.context.Get(), c.target.Get(), {0, 0, 640, 360}, nowMs()); c.context->Flush(); };
        for (int round = 0; round < 2; ++round) {
            s.show(0);
            CHECK(until([&] { paint(); return s.stats().exact; }));
            s.clearStats();
            const double from = nowMs();
            s.run([&, from] { return std::int64_t((nowMs() - from) / 1000 * double(kFlicks)); });
            while (nowMs() - from < (quick ? 6500 : 3000)) { paint(); Sleep(5); }
            std::printf("  %s, %s: опоздало %d, сказано раз %d\n", c.name.c_str(), quick ? "4K FFV1" : "обычный", s.stats().late, int(told));
        }
        if (!quick) CHECK(told == 0);
        else CHECK(told == 1);
    }
}

// Видеопамяти мало: сначала меньше кадров у курсора, потом копия для тяжёлого; освободилась — запас вернулся
static void tight(Card &c) {
    if (!c.hard) return;
    CHECK(ffmpeg("-f lavfi -i testsrc2=s=3840x2160:r=30 -frames:v 90 -c:v libopenh264 -g 30 -b:v 20M big3.mp4"));
    core::Project p = project();
    for (int i = 1; i <= 3; ++i) p.erase<core::Clip>({3, std::uint64_t(i)});
    core::Media m = *p.get<core::Media>({2, 1});
    m.path = core::toUtf8(dir / "big3.mp4");
    p.put(m);
    const core::Grid g(p);
    core::Clip k;
    k.id = {3, 9};
    k.track = {1, 1};
    k.media = m.id;
    k.length = g.time(90);
    p.put(k);
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIAdapter3> real;
    CHECK(SUCCEEDED(c.device.As(&dxgi)) && SUCCEEDED(dxgi->GetAdapter(&adapter)) && SUCCEEDED(adapter.As(&real)));
    const auto used = [&] { c.context->Flush(); DXGI_QUERY_VIDEO_MEMORY_INFO i{}; real->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &i); return i.CurrentUsage; };
    player::Stage s(dir / "cache");
    std::uint64_t budget = 0, taken = 0;
    std::vector<int> said;
    s.memory = [&] { return player::Stage::Memory{budget, taken}; };
    s.setTight([&](player::Stage::Tight t, const core::Id &id) { said.push_back(int(t)); if (t == player::Stage::Tight::Copy) CHECK(id == m.id); });
    s.setProject(p);
    const auto paint = [&] { s.paint(c.device.Get(), c.context.Get(), c.target.Get(), {0, 0, 640, 360}, nowMs()); c.context->Flush(); };
    s.show(g.time(60));
    CHECK(until([&] { paint(); return s.stats().exact; }));
    const std::size_t was = s.room();
    Sleep(2500);
    const auto before = used();
    CHECK(was > 200u << 20 && said.empty());
    budget = 1000u << 20;
    taken = 990u << 20;
    CHECK(until([&] { paint(); return s.room() < was; }, 2000) && said == std::vector<int>{0});
    CHECK(until([&] { paint(); return said.size() == 2; }, 8000) && said == std::vector<int>({0, 1}) && s.room() == 64u << 20);
    Sleep(500);
    paint();
    const auto after = used();
    std::printf("  %s: видеопамять %.0f → %.0f МБ\n", c.name.c_str(), double(before) / 1e6, double(after) / 1e6);
    CHECK(after + (100u << 20) < before);
    // Просмотр при этом живой: и шаг, и ход
    for (const int n : {61, 60, 59, 30}) { s.show(g.time(n)); CHECK(until([&] { paint(); return s.stats().exact && s.stats().frame == n; })); }
    s.clearStats();
    const double from = nowMs();
    s.run([&, from] { return g.time(30) + std::int64_t((nowMs() - from) / 1000 * double(kFlicks)); });
    while (nowMs() - from < 1500) { paint(); Sleep(5); }
    CHECK(s.stats().shown > 30 && said.size() == 2);       // второй раз не говорим
    s.show(g.time(60));
    taken = 300u << 20;
    const std::size_t low = s.room();
    for (const double t = nowMs(); nowMs() - t < 2000;) { paint(); Sleep(20); }
    CHECK(s.room() == low);                                // не сразу: вдруг ненадолго
    CHECK(until([&] { paint(); return s.room() > low; }, 21000));
}

// Пауза: шаг назад такой же мгновенный, как вперёд, хотя опорный кадр далеко
static void steps(Card &c, const char *file, int from, bool numbers) {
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
    k.length = g.time(from + 10);
    p.put(k);
    player::Stage s(dir / "cache");
    s.setProject(p);
    const auto paint = [&] { s.paint(c.device.Get(), c.context.Get(), c.target.Get(), {0, 0, 640, 360}, nowMs()); c.context->Flush(); };
    const auto exact = [&] { return until([&] { paint(); return s.stats().exact; }); };
    const double t = nowMs();
    s.show(g.time(from));
    CHECK(exact());
    const double jump = nowMs() - t;
    Sleep(c.hard ? 2000 : 4000);
    int now = from, waited = 0, wrong = 0;
    double worst = 0;
    const auto to = [&](int n) {
        now = n;
        s.show(g.time(n));
        const double t0 = nowMs();
        paint();
        if (!s.stats().exact) { ++waited; std::printf("      %s: ждали кадр %d\n", c.name.c_str(), n); }
        CHECK(exact());
        worst = std::max(worst, nowMs() - t0);
        if (numbers) wrong += number(s) != n;
        Sleep(20);
    };
    for (int i = 0; i < 60; ++i) to(now - 1);
    for (int i = 0; i < 5; ++i) to(now + 1);
    for (int i = 0; i < 20; ++i) to(now - 1);
    CHECK(wrong == 0);
    if (c.hard) CHECK(waited <= 1);
    // Держат стрелку назад: 4 кадра 30 раз в секунду
    int seen = 0, all = 0;
    for (int n = now - 4; n > 0 && all < 40; n -= 4, ++all) {
        s.show(g.time(n), true);
        const double t0 = nowMs();
        bool good = false;
        while (nowMs() - t0 < 33) { paint(); good = good || s.stats().exact; Sleep(2); }
        seen += good;
    }
    std::printf("  %s, %s: прыжок %.0f мс, шаг назад до %.1f мс, ждали %d из 85; быстрый проход назад: точных %d из %d\n", c.name.c_str(), file, jump, worst, waited, seen, all);
    // Пуск после паузы: память освобождается, ход ровный
    s.show(g.time(from - 60));
    CHECK(exact());
    s.clearStats();
    const double start = nowMs();
    s.run([&] { return g.time(from - 60) + std::int64_t((nowMs() - start) / 1000 * double(kFlicks)); });
    while (nowMs() - start < 1500) { paint(); Sleep(5); }
    if (c.hard) CHECK(s.stats().late <= 2);
}

// Ход назад в 1080p, опорный кадр раз в 250
static void backwards(Card &c) {
    if (!c.hard) return;
    CHECK(ffmpeg("-f lavfi -i testsrc2=s=1920x1080:r=30 -frames:v 500 -c:v libopenh264 -g 250 -b:v 8M wide.mp4"));
    steps(c, "wide.mp4", 240, false);
    core::Project p = project();
    for (int i = 1; i <= 3; ++i) p.erase<core::Clip>({3, std::uint64_t(i)});
    core::Media m = *p.get<core::Media>({2, 1});
    m.path = core::toUtf8(dir / "wide.mp4");
    p.put(m);
    core::Clip k;
    k.id = {3, 9};
    k.track = {1, 1};
    k.media = m.id;
    k.reversed = true;
    const core::Grid g(p);
    k.length = g.time(500);
    p.put(k);
    player::Stage s(dir / "cache");
    s.setProject(p);
    const auto paint = [&] { s.paint(c.device.Get(), c.context.Get(), c.target.Get(), {0, 0, 640, 360}, nowMs()); c.context->Flush(); };
    s.show(0);
    CHECK(until([&] { paint(); return s.stats().exact; }));
    s.clearStats();
    const double from = nowMs();
    s.run([&] { return std::int64_t((nowMs() - from) / 1000 * double(kFlicks)); });
    double longest = 0;
    while (nowMs() - from < 16000) {
        const double t0 = nowMs();
        const int was = s.stats().late;
        paint();
        longest = std::max(longest, nowMs() - t0);
        if (s.stats().late != was) std::printf("      %s: на кадре %d опоздало %d, рисование %.0f мс, мельче в %d, видеокарта %.1f мс\n", c.name.c_str(), int(s.stats().frame), s.stats().late - was, nowMs() - t0, s.stats().less, s.stats().spent);
        Sleep(DWORD(std::clamp(7 - (nowMs() - t0), 1., 7.)));
    }
    CHECK(s.stats().late <= 5);
    std::printf("  %s, назад в 1080p: опоздало %d из %d, рисование до %.0f мс, мельче в %d\n", c.name.c_str(), s.stats().late, s.stats().shown, longest, s.stats().less);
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
    const auto draw = [&] { s.paint(c.device.Get(), c.context.Get(), c.target.Get(), {0, 0, 640, 360}, nowMs()); c.context->Flush(); };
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
        if (part < 0 || part == std::min(i, 2) + 4) { pieces(list[std::size_t(i)]); speeds(list[std::size_t(i)]); nests(list[std::size_t(i)]); }
        if (part < 0 || part == std::min(i, 2) + 7) { mixes(list[std::size_t(i)]); steps(list[std::size_t(i)], "d.mp4", 240, true); steps(list[std::size_t(i)], "e.mpg", 88, false); }        // переходы и эффекты
    }
    for (int i = 0; i < std::min(2, int(list.size())); ++i) if (part < 0 || part == i + 10) heavy(list[std::size_t(i)]);
    for (int i = 0; i < std::min(2, int(list.size())); ++i) if (part < 0 || part == i + 12) backwards(list[std::size_t(i)]);
    for (int i = 0; i < int(list.size()); ++i) if (part < 0 || part == std::min(i, 2) + 14) stored(list[std::size_t(i)]);
    for (int i = 0; i < std::min(2, int(list.size())); ++i) if (part < 0 || part == i + 17) rescued(list[std::size_t(i)]);
    for (int i = 0; i < std::min(2, int(list.size())); ++i) if (part < 0 || part == i + 24) swift(list[std::size_t(i)], !i);
    for (int i = 0; i < int(list.size()); ++i) if (part < 0 || part == std::min(i, 2) + 19) { lighter(list[std::size_t(i)]); struggles(list[std::size_t(i)]); }
    for (int i = 0; i < std::min(2, int(list.size())); ++i) if (part < 0 || part == i + 22) tight(list[std::size_t(i)]);
    if (part < 0 || part == 3) { bad(); whole(); }
    std::error_code ec;
    if (!keep) fs::remove_all(dir, ec);
    std::printf("Просмотр: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
