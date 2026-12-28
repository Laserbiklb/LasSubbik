// «Стереть», «Хорошо», в движке с подставными нейросетями: счёт в фоне, просмотр, рендер, отказы.   paints_tests [--card]
#include "awake.h"
#include "baker.h"
#include "compound.h"
#include "files.h"
#include "paints.h"
#include "stage.h"
#include <optional>
#include <cmath>
#include <cstdio>
#include <fstream>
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
    core::changeMask(p, mask, [](core::MaskLook &l) { l.way = core::MaskWay::Erase; l.quality = 1; });
    core::Mask k = *p.get<core::Mask>(mask);
    k.end = 3 * kFlicks;
    p.put(k);
    return p;
}
static core::Project moved(core::Project p, double by) { core::placeMask(p, mask, "place", {{.5 + by, .625}, {}}, 0); return p; }

// «Хорошо» красит дыру своим цветом, которого в ролике нет, «Быстро» — синим
struct Net {
    std::atomic<int> calls = 0, most = 0, least = 1000, limit = 1000;
    std::atomic<bool> bad = false;
    int slow = 0;
    player::Paints::Net net() { return [this](const std::vector<core::Pixels> &in, const std::vector<core::Hole> &holes, std::stop_token stop) {
        ++calls;
        most = std::max<int>(most, int(in.size()));
        least = std::min<int>(least, int(in.size()));
        for (int i = 0; i < slow && !stop.stop_requested(); i += 5) Sleep(5);
        if (stop.stop_requested()) throw 1;
        if (bad || int(in.size()) > limit) throw std::runtime_error("не хватило памяти");
        auto r = in;
        for (std::size_t f = 0; f < r.size(); ++f) for (std::size_t i = 0; i < r[f].data.size(); ++i) if (holes[f][i]) r[f].data[i] = 300u | 300u << 10 | 900u << 20 | 3u << 30;
        return r;
    }; }
};
static player::Fills::Net fast() { return [](const std::vector<core::FillSheet> &in, std::stop_token) {
    std::vector<std::vector<float>> r;
    for (const core::FillSheet &s : in) { r.push_back(s.rgb); const std::size_t n = s.hole.size(); for (std::size_t i = 0; i < n; ++i) if (s.hole[i] > 0) { r.back()[i] = r.back()[n + i] = 0; r.back()[n * 2 + i] = 1; } }
    return r;
}; }
struct Dot { float r = 0, g = 0, b = 0; bool blue() const { return r < .02f && g < .02f && b > .98f; } bool good() const { return std::abs(r - .293f) < .02f && std::abs(g - .293f) < .02f && std::abs(b - .88f) < .02f; } };
static Dot at(engine::Composer *c, const engine::Composer::Image &i, double x, double y) {
    const auto v = c->read(i);
    const std::size_t n = (std::size_t(y * i.height) * std::size_t(i.width) + std::size_t(x * i.width)) * 4;
    return v.size() > n + 2 ? Dot{v[n], v[n + 1], v[n + 2]} : Dot{};
}
// Всё, что вокруг просмотра: закрывается в нужном порядке
struct Desk {
    std::shared_ptr<player::Paints> paints;
    std::unique_ptr<player::Stage> stage = std::make_unique<player::Stage>(dir / "cache");
    const Eye &e;
    Desk(const Eye &eye_, Net *n, const fs::path &folder = {}) : e(eye_) {
        paints = std::make_shared<player::Paints>(stage->indexes());
        paints->calm = 200;
        paints->shelf().reserve = 0;
        if (!folder.empty()) paints->shelf().setFolders({folder});
        if (n) paints->setNet(n->net());
        stage->indexes().paints = paints;
        auto f = std::make_shared<player::Fills>();
        f->setNet(fast());
        stage->indexes().fills = f;
        stage->keepFrames({});
    }
    ~Desk() { paints->stop(); }
    void put(const core::Project &p) { stage->setProject(p); paints->setProject(p); }
    void paint() { stage->paint(e.device.Get(), e.context.Get(), e.target.Get(), {0, 0, 640, 360}, nowMs()); }
    Dot dot(double x, double y) { return at(stage->composer(), stage->last(), x, y); }
    bool idle(int ms = 20000) { return until([&] { paint(); return paints->needed() && paints->state().left == 0 && !paints->state().working; }, ms); }
    bool good(double x = .5, double y = .6) { return until([&] { paint(); return stage->stats().exact && dot(x, y).good(); }); }
};

int main(int argc, char **argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    dir = fs::temp_directory_path() / ("lassubbik-paints-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    CHECK(ffmpeg("-f lavfi -i testsrc2=s=640x360:r=30 -frames:v 90 -c:v libopenh264 -g 30 -b:v 4M a.mp4"));
    std::optional<Awake> awake;
    if (argc > 1 && !std::strcmp(argv[1], "--card")) awake.emplace();      // без видеокарты будить нечего
    const Eye e = eye(argc > 1 && !std::strcmp(argv[1], "--card"));
    const core::Project p = project();
    const core::Grid g(p);
    const fs::path shelf = dir / "shelf";
    {   // Просмотр: сначала «Быстро», в фоне досчиталось — само сменилось. Полоска, перекрытие, ход
        Net n;
        n.slow = 400;
        Desk d(e, &n, shelf);
        std::atomic<int> news = 0;
        d.paints->onChanged = [&] { ++news; };
        d.put(p);
        d.stage->show(g.time(10));
        CHECK(until([&] { d.paint(); return d.stage->stats().exact && d.dot(.5, .6).blue(); }) && !d.stage->lacks().empty());
        CHECK(until([&] { d.paint(); return d.paints->state().working; }) && d.paints->state().left == 2);
        const auto s = d.paints->spans();
        CHECK(s->contains(mask) && s->at(mask).size() == 1 && !s->at(mask)[0].ready && s->at(mask)[0].from == 0 && s->at(mask)[0].to == 3 * kFlicks);
        CHECK(d.idle() && n.calls == 2 && n.most == 80 && n.least == 20 && news > 3);
        CHECK(d.good() && d.stage->lacks().empty() && d.dot(.26, .51).good() && !d.dot(.24, .6).good() && !d.dot(.4, .77).good());
        CHECK(d.paints->spans()->at(mask).size() == 1 && d.paints->spans()->at(mask)[0].ready);
        for (const int f : {0, 69, 74, 85, 89}) { d.stage->show(g.time(f)); CHECK(d.good()); }
        // На ходу — готовое
        d.stage->show(g.time(8));
        CHECK(d.good());
        const double began = nowMs();
        d.stage->run([&, began] { return g.time(8) + std::int64_t((nowMs() - began) / 1000 * double(kFlicks) / 4); }, .25);
        int good = 0, other = 0;
        until([&] { d.paint(); const auto f = d.stage->stats().frame; if (f > 9) ++(d.dot(.5, .6).good() ? good : other); return f >= 14; });
        CHECK(good > 0 && other == 0);
        d.stage->show(g.time(10));
        // Правка пересчитывает, отмена — нет
        d.put(moved(p, .1));
        CHECK(until([&] { d.paint(); return d.paints->state().left == 2; }) && d.idle() && n.calls == 4 && d.good(.8));
        d.put(p);
        CHECK(d.idle() && n.calls == 4 && d.good(.27));
        // Имя — не правка
        core::Project named = p;
        core::changeMask(named, mask, [](core::MaskLook &l) { l.text = "имя"; });
        d.put(named);
        Sleep(400);
        CHECK(d.idle() && n.calls == 4);
    }
    // Список готового ещё читается с диска: нейросеть из-за этого не просят. Папка полна чужих кусков, чтобы чтение было не мгновенным
    {
        const fs::path full = dir / "full";
        fs::copy(shelf, full, fs::copy_options::recursive);
        for (int i = 0; i < 3000; ++i) { char name[40]; std::snprintf(name, sizeof name, "%032x.fill", i); std::ofstream(full / name) << 'x'; }
        for (int k = 0; k < 6; ++k) {
            Desk d(e, nullptr);
            d.put(p);
            d.stage->show(g.time(10));
            CHECK(until([&] { d.paint(); return d.stage->stats().exact && d.dot(.5, .6).blue(); }));      // видео уже открыто
            int asked = 0;
            d.paints->onAsked = [&](bool) { ++asked; };
            d.paints->shelf().setFolders({full});
            d.stage->show(g.time(11));
            CHECK(d.good() && asked == 0);
        }
    }
    {   // Другой запуск: с диска, без нейросети
        Desk d(e, nullptr, shelf);
        int asked = 0;
        d.paints->onAsked = [&](bool) { ++asked; };
        d.put(p);
        d.stage->show(g.time(10));
        CHECK(d.good() && asked == 0);
        d.put(moved(p, -.05));
        CHECK(until([&] { d.paint(); return asked > 0 && d.dot(.5, .6).blue(); }));
    }
    {   // Уступает видеокарту, на ходу новых не начинает, «Остановить» — до правки
        Net n;
        n.slow = 3000;
        Desk d(e, &n);
        std::atomic<int> freed = 0;
        d.paints->onFree = [&] { ++freed; };
        d.put(p);
        d.stage->show(g.time(85));
        d.paints->setCursor({}, g.time(85));
        CHECK(until([&] { d.paint(); return n.calls == 1; }) && n.most == 20);      // ближний к курсору — первым
        double t = nowMs();
        d.paints->setHold(true);
        CHECK(until([&] { return !d.paints->state().working && freed == 1; }) && nowMs() - t < 1000 && d.paints->state().left == 2);
        Sleep(300);
        CHECK(n.calls == 1);
        d.paints->setPlaying(true);
        d.paints->setHold(false);
        Sleep(300);
        CHECK(n.calls == 1);
        d.paints->setPlaying(false);
        CHECK(until([&] { return n.calls == 2; }));
        t = nowMs();
        d.paints->refuse();
        CHECK(until([&] { return !d.paints->state().working; }) && nowMs() - t < 1000 && d.paints->state().left == 0);
        Sleep(300);
        CHECK(n.calls == 2);
        n.slow = 0;
        d.put(moved(p, .02));
        CHECK(until([&] { return d.paints->state().left == 2; }) && d.idle() && n.calls == 4);
    }
    {   // Не хватает памяти — тот же кусок частями; снаружи разницы нет
        Net n;
        n.limit = 40;
        Desk d(e, &n);
        d.put(p);
        d.stage->show(g.time(75));
        CHECK(d.idle() && n.calls == 5 && d.good());       // 80 — нет, 40 + 40 + 20, потом 20
    }
    {   // Не справилась совсем: до конца — «Быстро», сказано один раз
        Net n;
        n.bad = true;
        Desk d(e, &n);
        std::atomic<int> told = 0;
        d.paints->onBroken = [&](const std::string &) { ++told; };
        d.put(p);
        d.stage->show(g.time(10));
        CHECK(until([&] { d.paint(); return told == 1; }) && !d.paints->able() && !d.paints->missing() && d.paints->state().left == 0 && n.calls == 3);
        CHECK(until([&] { d.paint(); return d.stage->stats().exact && d.dot(.5, .6).blue(); }));
        // И в ролике
        player::Stage s(d.stage->indexes());
        s.setFilm({{640, 360, 0, 0, 640, 360}, g, false}, false);
        s.setProject(p);
        engine::Composer::Image out;
        CHECK(until([&] { return s.film(e.device.Get(), e.context.Get(), 30, out); }) && at(s.composer(), out, .5, .6).blue());
    }
    const auto film = [&](player::Stage &s, std::int64_t f, engine::Composer::Image &out) { return until([&] { return s.film(e.device.Get(), e.context.Get(), f, out); }); };
    {   // Ролик считает недостающее сам, даже когда фон стоит; второй раз — готовое
        Net n;
        Desk d(e, &n);
        d.paints->setHold(true);
        d.paints->setProject(p);
        CHECK(until([&] { return d.paints->needed().has_value(); }) && d.paints->work(0, 3 * kFlicks) > d.paints->work(0, kFlicks) && d.paints->work(0, kFlicks) > 0);
        player::Stage s(d.stage->indexes());
        s.setFilm({{640, 360, 0, 0, 640, 360}, g, false}, false);
        s.setProject(p);
        engine::Composer::Image out;
        bool all = true;
        for (const int f : {0, 1, 50, 72, 88}) all = all && film(s, f, out) && at(s.composer(), out, .5, .6).good() && !at(s.composer(), out, .2, .6).good();
        CHECK(all && n.calls == 2 && d.paints->work(0, 3 * kFlicks) == 0);
    }
    {   // «Максимум»: сперва видно «Хорошо», потом доработанное; рендер ждёт доработанного; не справился — остаётся «Хорошо»
        core::Project m = p;
        core::changeMask(m, mask, [](core::MaskLook &l) { l.quality = 2; });
        std::atomic<int> calls = 0;
        std::atomic<bool> hold = true, bad = false, same = true;
        const player::Paints::Best best = [&](const std::vector<core::Pixels> &in, const std::vector<core::Hole> &holes, const std::vector<core::Pixels> &prior, std::stop_token stop) {
            ++calls;
            while (hold && !stop.stop_requested()) Sleep(5);
            if (stop.stop_requested()) throw 1;
            if (bad) throw std::runtime_error("не хватило памяти");
            same = same && in.size() >= 22 && in.size() == prior.size();
            auto r = in;
            for (std::size_t f = 0; f < r.size(); ++f) for (std::size_t i = 0; i < r[f].data.size(); ++i) if (holes[f][i]) { same = same && prior[f].data[i] == (300u | 300u << 10 | 900u << 20 | 3u << 30); r[f].data[i] = 900u | 300u << 10 | 300u << 20 | 3u << 30; }
            return r;
        };
        const auto fine = [](const Dot &x) { return std::abs(x.r - .88f) < .02f && std::abs(x.g - .293f) < .02f && std::abs(x.b - .293f) < .02f; };
        const fs::path own = dir / "best";
        {   // Нет «Максимума» — «Хорошо», и он предлагается
            Net n;
            Desk d(e, &n);
            std::atomic<int> asked = 0;
            d.paints->onAsked = [&](bool b) { asked += b ? 1 : 1000000; };
            d.put(m);
            d.stage->show(g.time(10));
            CHECK(d.idle() && d.good() && asked > 0 && asked < 1000000 && !d.paints->best() && d.paints->spans()->at(mask)[0].ready);
        }
        {
            Net n;
            Desk d(e, &n, own);
            d.paints->setBest(best);
            d.put(m);
            d.stage->show(g.time(10));
            CHECK(until([&] { d.paint(); return calls == 1; }) && d.good() && n.calls == 1 && d.paints->state().left == 2 && !d.stage->lacks().empty());
            CHECK(!d.paints->spans()->at(mask)[0].ready);
            // Прервали — основу второй раз не считает
            d.paints->setHold(true);
            CHECK(until([&] { return !d.paints->state().working; }));
            hold = false;
            d.paints->setHold(false);
            CHECK(d.idle() && calls == 3 && n.calls == 2 && same);
            CHECK(until([&] { d.paint(); return d.stage->stats().exact && fine(d.dot(.5, .6)); }) && d.stage->lacks().empty() && !fine(d.dot(.2, .6)));
            CHECK(d.paints->spans()->at(mask).size() == 1 && d.paints->spans()->at(mask)[0].ready && d.paints->needed()->size() == 4);
            for (const int f : {0, 65, 72, 89}) { d.stage->show(g.time(f)); CHECK(until([&] { d.paint(); return d.stage->stats().exact && fine(d.dot(.5, .6)); })); }
        }
        {   // Другой компьютер, где «Максимума» нет: доработанное лежит рядом с проектом
            Desk d(e, nullptr, own);
            d.put(m);
            d.stage->show(g.time(10));
            CHECK(until([&] { d.paint(); return d.stage->stats().exact && fine(d.dot(.5, .6)); }));
            CHECK(until([&] { return d.paints->needed().has_value(); }) && d.paints->needed()->size() == 4);
        }
        {   // Ролик
            Net n;
            Desk d(e, &n);
            d.paints->setBest(best);
            d.paints->setHold(true);
            d.paints->setProject(m);
            CHECK(until([&] { return d.paints->needed().has_value(); }) && d.paints->work(0, 3 * kFlicks, true) > 0);
            player::Stage s(d.stage->indexes());
            s.setFilm({{640, 360, 0, 0, 640, 360}, g, false}, false);
            s.setProject(m);
            engine::Composer::Image out;
            bool all = true;
            for (const int f : {0, 50, 72, 88}) all = all && film(s, f, out) && fine(at(s.composer(), out, .5, .6));
            CHECK(all && n.calls == 2 && d.paints->work(0, 3 * kFlicks, true) == 0 && d.paints->work(0, 3 * kFlicks) == 0);
        }
        {   // Не справился: сказано один раз, дальше «Хорошо» — и на экране, и в ролике
            bad = true;
            calls = 0;
            Net n;
            Desk d(e, &n);
            std::atomic<int> told = 0;
            d.paints->onBestBroken = [&](const std::string &) { ++told; };
            d.paints->setBest(best);
            d.put(m);
            d.stage->show(g.time(10));
            CHECK(d.idle() && told == 1 && calls == 1 && d.good() && d.paints->able() && !d.paints->best() && d.paints->bestBroken());
            player::Stage s(d.stage->indexes());
            s.setFilm({{640, 360, 0, 0, 640, 360}, g, false}, false);
            s.setProject(m);
            engine::Composer::Image out;
            CHECK(film(s, 40, out) && at(s.composer(), out, .5, .6).good());
        }
    }
    {   // Внутри составного: сначала считается то, что внутри, потом маска над ним
        core::Project q = p;
        core::Picked all;
        q.each<core::Clip>([&](const core::Clip &c) { all.insert(c.id); });
        q.each<core::Mask>([&](const core::Mask &m) { all.insert(m.id); });
        core::Compounded c = core::compound(core::viewOf(q), all, "Составной");
        CHECK(c.clip);
        core::Id over = core::addMask(c.project, {core::MaskForm::Rect, {.7, .55}, {.95, .8}, {}}, 0);
        core::changeMask(c.project, over, [](core::MaskLook &l) { l.way = core::MaskWay::Erase; l.quality = 1; });
        { core::Mask m = *c.project.get<core::Mask>(over); m.end = 3 * kFlicks; c.project.put(m); }
        Net n;
        {
            Desk d(e, &n);
            d.put(c.project);
            d.stage->show(g.time(10));
            CHECK(until([&] { d.paint(); return d.paints->needed(); }) && d.paints->needed()->size() == 4 && d.paints->spans()->size() == 2);
            CHECK(d.idle() && n.calls == 4 && d.good(.4) && d.good(.9, .7));
        }
        {
            Net m;
            Desk d(e, &m);
            player::Stage s(d.stage->indexes());
            s.setFilm({{640, 360, 0, 0, 640, 360}, g, false}, false);
            s.setProject(c.project);
            engine::Composer::Image out;
            CHECK(film(s, 40, out) && at(s.composer(), out, .4, .6).good() && at(s.composer(), out, .9, .7).good());
        }
    }
    {   // Закрыть посреди счёта — быстро
        Net n;
        n.slow = 5000;
        double t = 0;
        {
            Desk d(e, &n);
            d.put(p);
            d.stage->show(0);
            CHECK(until([&] { d.paint(); return n.calls > 0; }));
            t = nowMs();
        }
        CHECK(nowMs() - t < 1500);
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("«Хорошо» в движке: проверок %d, не прошло %d\n", total, failed);
    return failed != 0;
}
