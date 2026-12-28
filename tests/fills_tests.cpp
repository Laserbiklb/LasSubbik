// «Стереть» в движке с подставной нейросетью: просмотр на паузе, на ходу, кэш, рендер, сбои.   fills_tests [--card]
#include "awake.h"
#include "baker.h"
#include "compound.h"
#include "files.h"
#include "stage.h"
#include <optional>
#include <cmath>
#include <cstdio>
#include <cstring>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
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
template <class F> static bool until(F f, int ms = 20000) { for (const double end = nowMs() + ms; nowMs() < end; Sleep(2)) if (f()) return true; return false; }

struct Eye { ComPtr<ID3D11Device> device; ComPtr<ID3D11DeviceContext> context; ComPtr<ID3D11RenderTargetView> target; };
static Eye eye(bool card) {
    Eye e;
    D3D11CreateDevice(nullptr, card ? D3D_DRIVER_TYPE_HARDWARE : D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &e.device, nullptr, &e.context);
    ComPtr<ID3D11Multithread> m;
    if (SUCCEEDED(e.context.As(&m))) m->SetMultithreadProtected(TRUE);
    const CD3D11_TEXTURE2D_DESC d(DXGI_FORMAT_B8G8R8A8_UNORM, 640, 360, 1, 1, D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11Texture2D> t;
    e.device->CreateTexture2D(&d, nullptr, &t);
    e.device->CreateRenderTargetView(t.Get(), nullptr, &e.target);
    return e;
}
static core::Id mask;
static core::Project project() {
    core::Project p;
    core::ProjectSettings s = *p.settings();
    s.width = 640; s.height = 360;
    p.put(s);
    core::Track t;
    t.id = {1, 1};
    t.order = 5;
    p.put(t);
    core::Media m;
    m.id = {2, 1};
    m.path = core::toUtf8(dir / "a.mp4");
    p.put(m);
    core::Clip c;
    c.id = {3, 1};
    c.track = t.id;
    c.media = m.id;
    c.length = 3 * kFlicks;
    p.put(c);
    mask = core::addMask(p, {core::MaskForm::Rect, {.25, .5}, {.75, .75}, {}}, 0);
    core::changeMask(p, mask, [](core::MaskLook &l) { l.way = core::MaskWay::Erase; });
    core::Mask k = *p.get<core::Mask>(mask);
    k.end = 3 * kFlicks;
    p.put(k);
    return p;
}
static core::Project moved(core::Project p, double by) { core::placeMask(p, mask, "place", {{.5 + by, .625}, {}}, 0); return p; }

// Дыру красит синим; число — сколько раз спрашивали
struct Net {
    std::atomic<int> calls = 0;
    std::atomic<bool> bad = false;
    int slow = 0;
    player::Fills::Net net() { return [this](const std::vector<core::FillSheet> &in, std::stop_token) {
        ++calls;
        Sleep(DWORD(slow));
        if (bad) throw std::runtime_error("сломалась");
        std::vector<std::vector<float>> r;
        for (const core::FillSheet &s : in) { r.push_back(s.rgb); const std::size_t n = s.hole.size(); for (std::size_t i = 0; i < n; ++i) if (s.hole[i] > 0) { r.back()[i] = r.back()[n + i] = 0; r.back()[n * 2 + i] = 1; } }
        return r;
    }; }
};
struct Dot { float r = 0, g = 0, b = 0; bool blue() const { return r < .02f && g < .02f && b > .98f; } };
static Dot at(engine::Composer *c, const engine::Composer::Image &i, double x, double y) {
    const auto v = c->read(i);
    const std::size_t n = (std::size_t(y * i.height) * std::size_t(i.width) + std::size_t(x * i.width)) * 4;
    return v.size() > n + 2 ? Dot{v[n], v[n + 1], v[n + 2]} : Dot{};
}

int main(int argc, char **argv) {
    SetConsoleOutputCP(CP_UTF8);
    dir = fs::temp_directory_path() / ("lassubbik-fills-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    CHECK(ffmpeg("-f lavfi -i testsrc2=s=640x360:r=30 -frames:v 90 -c:v libopenh264 -g 30 -b:v 4M a.mp4"));
    std::optional<Awake> awake;
    if (argc > 1 && !std::strcmp(argv[1], "--card")) awake.emplace();      // без видеокарты будить нечего
    const bool card = argc > 1 && !std::strcmp(argv[1], "--card");
    const Eye e = eye(card);
    const core::Project p = project();
    const core::Grid g(p);
    const auto fresh = [&](Net *n) {
        auto f = std::make_shared<player::Fills>();
        f->bank().reserve = 0;
        f->bank().setFolder(dir / "bank", [] { fs::create_directories(dir / "bank"); }, 1 << 28);
        if (n) f->setNet(n->net());
        until([&] { return !f->bank().loading(); });
        return f;
    };
    Net n;
    {   // Просмотр: сразу размытие, постоял — дорисовано; тот же кадр второй раз не считается
        const auto fills = fresh(&n);
        std::atomic<int> busy = 0, idle = 0;
        fills->onBusy = [&](bool on) { ++(on ? busy : idle); };
        player::Stage s(dir / "cache");
        s.indexes().fills = fills;
        s.keepFrames({});
        s.setProject(p);
        s.show(g.time(10));
        const auto paint = [&] { s.paint(e.device.Get(), e.context.Get(), e.target.Get(), {0, 0, 640, 360}, nowMs()); };
        const auto exact = [&] { return until([&] { paint(); return s.stats().exact; }); };
        const auto filled = [&] { return until([&] { paint(); return s.stats().exact && s.lacks().empty(); }); };
        CHECK(exact() && !s.lacks().empty() && !at(s.composer(), s.last(), .5, .6).blue() && n.calls == 0);
        const double t0 = nowMs();
        CHECK(filled() && at(s.composer(), s.last(), .5, .6).blue() && n.calls == 1 && nowMs() - t0 > 250);
        CHECK(at(s.composer(), s.last(), .26, .51).blue() && at(s.composer(), s.last(), .74, .74).blue() && !at(s.composer(), s.last(), .24, .6).blue() && !at(s.composer(), s.last(), .4, .77).blue());
        CHECK(until([&] { return idle == 1; }) && busy == 1);
        // Маску ведут: пока едет — не считается; отпустили — один раз
        for (int i = 1; i <= 8; ++i) { s.setProject(moved(p, i * .01)); exact(); Sleep(40); }
        CHECK(n.calls == 1);
        CHECK(filled() && n.calls == 2 && at(s.composer(), s.last(), .82, .6).blue() && !at(s.composer(), s.last(), .3, .6).blue());
        // Отменили — прежний кусок
        s.setProject(p);
        CHECK(filled() && n.calls == 2 && at(s.composer(), s.last(), .26, .6).blue());
        // На ходу ничего не считается, готовое видно
        const double began = nowMs();
        s.run([&, began] { return g.time(8) + std::int64_t((nowMs() - began) / 1000 * double(kFlicks) / 10); }, .1);       // медленно: облачной машине хватает времени на каждый кадр
        bool blue = false, hazy = false;
        until([&] { paint(); const auto f = s.stats().frame; if (f == 10) blue = blue || at(s.composer(), s.last(), .5, .6).blue(); if (f == 12) hazy = hazy || !at(s.composer(), s.last(), .5, .6).blue(); return f >= 14; });
        CHECK(blue && hazy && n.calls == 2);
        s.show(g.time(10));
        CHECK(filled() && n.calls == 2);
        CHECK(fills->bank().count() == 2);
    }
    {   // Другой запуск: кусок с диска. Нейросети нет — размытие и просьба скачать
        const auto fills = fresh(nullptr);
        int asked = 0;
        fills->onAsked = [&] { ++asked; };
        player::Stage s(dir / "cache");
        s.indexes().fills = fills;
        s.keepFrames({});
        s.setProject(p);
        const auto filled = [&] { return until([&] { s.paint(e.device.Get(), e.context.Get(), e.target.Get(), {0, 0, 640, 360}, nowMs()); return s.stats().exact && s.lacks().empty(); }, 5000); };
        s.show(g.time(10));
        CHECK(filled() && at(s.composer(), s.last(), .5, .6).blue() && asked == 0);
        s.show(g.time(20));
        CHECK(!filled() && asked > 0 && s.stats().exact);
        fills->setNet(n.net());                            // скачалась — кадр досчитался сам
        CHECK(filled() && at(s.composer(), s.last(), .5, .6).blue());
    }
    const auto film = [&](player::Stage &s, std::int64_t f, engine::Composer::Image &out, int ms = 20000) { return until([&] { return s.film(e.device.Get(), e.context.Get(), f, out); }, ms); };
    const auto filming = [&](player::Stage &s, const core::Project &q) { s.setFilm({{640, 360, 0, 0, 640, 360}, core::Grid(q), false}, false); s.setProject(q); };
    {   // Ролик: каждый кадр дорисован, в том числе внутри составного клипа
        player::Indexes x(dir / "cache");
        x.fills = fresh(&n);
        const int before = n.calls;
        {
            player::Stage s(x);
            filming(s, p);
            engine::Composer::Image out;
            bool all = true;
            for (int f = 30; f < 42; ++f) all = all && film(s, f, out) && at(s.composer(), out, .5, .6).blue() && !at(s.composer(), out, .2, .6).blue();
            CHECK(until([&] { return x.fills->bank().count() >= 14; }));      // два из просмотра и двенадцать кадров
            CHECK(all && n.calls > before && n.calls <= before + 14 && s.trouble().empty());
        }
        // Нет нейросети — размытие, кадр не ждёт
        player::Indexes y(dir / "cache");
        y.fills = std::make_shared<player::Fills>();
        player::Stage s(y);
        filming(s, p);
        engine::Composer::Image out;
        CHECK(film(s, 60, out) && !at(s.composer(), out, .5, .6).blue());
    }
    {   // Сорвалась: ролик об этом узнаёт
        Net bad;
        bad.bad = true;
        player::Indexes x(dir / "cache");
        x.fills = std::make_shared<player::Fills>();
        x.fills->setNet(bad.net());
        player::Stage s(x);
        filming(s, p);
        engine::Composer::Image out;
        CHECK(until([&] { return s.film(e.device.Get(), e.context.Get(), 70, out) || !s.trouble().empty(); }) && s.trouble() == "сломалась" && !s.film(e.device.Get(), e.context.Get(), 70, out));
    }
    {   // Закрыть посреди счёта — быстро; кадр в стороне без готового не точный
        Net lazy;
        lazy.slow = 300;
        const auto fills = std::make_shared<player::Fills>();
        fills->setNet(lazy.net());
        double t0 = 0;
        {
            player::Indexes x(dir / "cache");
            x.fills = fills;
            player::Stage s(x);
            filming(s, p);
            engine::Composer::Image out;
            until([&] { s.film(e.device.Get(), e.context.Get(), 5, out); return lazy.calls > 0; });
            t0 = nowMs();
        }
        CHECK(nowMs() - t0 < 1500);
        player::Indexes x(dir / "cache");
        x.fills = fills;
        player::Stage s(x);
        s.setStrict();
        s.setProject(p);
        s.show(g.time(80));
        const int before = lazy.calls;
        CHECK(!until([&] { s.paint(e.device.Get(), e.context.Get(), e.target.Get(), {0, 0, 640, 360}, nowMs()); return s.stats().exact; }, 1500) && s.lacks().size() == 1 && lazy.calls == before);
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("«Стереть» в движке: проверок %d, не прошло %d\n", total, failed);
    return failed != 0;
}
