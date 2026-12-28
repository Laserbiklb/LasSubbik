// Миниатюры и волна: те ли кадры, та ли волна, кэш на диске, замена файла, рисование на клипах.
#include "awake.h"
#include "engine.h"
#include "files.h"
#include "sequence.h"
#include "strips.h"
#include "mixer.h"
#include <atomic>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
namespace fs = std::filesystem;
using namespace engine;
static fs::path dir;
static std::string shots;
template <class F> static bool until(F f, int ms = 20000) {
    for (const double end = nowMs() + ms; nowMs() < end; Sleep(5)) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        if (f()) return true;
    }
    return false;
}
static bool make(const std::string &args) {
    std::string s = "\"" LAS_FFMPEG_EXE "\" -hide_banner -loglevel error -y " + args;
    std::wstring w(s.begin(), s.end());
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, w.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, dir.c_str(), &si, &pi)) return false;
    WaitForSingleObject(pi.hProcess, 60000);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return code == 0;
}
static std::int64_t sec(double s) { return std::int64_t(s * double(core::kFlicks)); }
static core::Media mediaOf(const char *name, int type, double length) { core::Media m; m.id = core::Id::make(); m.type = type; m.path = core::toUtf8(dir / name); m.duration = sec(length); return m; }

struct Asker {                                 // спрашивает, как рисование: каждый раз всё заново
    std::shared_ptr<player::Indexes> indexes = std::make_shared<player::Indexes>();
    std::atomic<int> news{0};
    std::shared_ptr<sound::EditStore> edits = std::make_shared<sound::EditStore>();
    strips::Store store{indexes, edits, [this] { ++news; }};
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    Asker() { D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, nullptr); if (!device) D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, nullptr); }
    Strips::PicturePtr picture(const core::Media &m, double at, double step) {
        Strips::PicturePtr p;
        const auto ask = [&] { store.begin(device.Get()); store.shape(m); p = store.picture(m, sec(at), sec(step)); store.end(); };
        // Кадр мог дочитаться между вопросом и проверкой тишины: ответ верен, если после тишины спросили ещё раз и работы не прибавилось
        until([&] { ask(); Sleep(5); if (!p || !store.stats().quiet) return false; ask(); Sleep(5); return store.stats().quiet; });
        ask();
        return p;
    }
    Strips::WavePtr wave(const core::Media &m, const core::Clip &c = {}) {
        Strips::WavePtr w;
        until([&] { store.begin(device.Get()); w = store.wave(m, c); store.end(); return w && w->ready() == w->samples() && store.stats().quiet; });
        return w;
    }
};
// Яркость кадра N — 20 + 2·N: по середине миниатюры виден его номер
static int numberOf(const Strips::PicturePtr &p) {
    if (!p) return -1;
    const std::uint32_t c = p->dots[std::size_t(p->h / 2 * p->w + p->w / 2)];
    return int(std::lround(((c >> 8 & 255) * 219. / 255 + 16 - 20) / 2));
}

static void pictures() {
    CHECK(make("-f lavfi -i color=black:s=640x360:r=25:d=4,format=yuv420p,geq=lum='20+2*N':cb=128:cr=128 -c:v libopenh264 -g 10 -b:v 4M film.mp4"));
    CHECK(make("-f lavfi -i testsrc2=s=300x600 -frames:v 1 tall.png"));
    const core::Media film = mediaOf("film.mp4", 0, 4), tall = mediaOf("tall.png", 2, 0), none = mediaOf("none.mp4", 0, 4);
    const fs::path cache = dir / "cache";
    {
        Asker a;
        a.store.setFolder(cache, [&] { fs::create_directories(cache); });
        // Мелкий шаг — точный кадр
        for (const int n : {0, 7, 33, 99}) {
            const auto p = a.picture(film, (n + .5) / 25, .01);
            CHECK(p && p->w == 192 && p->h == 108 && std::abs(numberOf(p) - n) <= 1);
            if (p && std::abs(numberOf(p) - n) > 1) std::printf("  нужен кадр %d, показан %d\n", n, numberOf(p));
        }
        // Крупный — кадр не дальше шага
        for (const double at : {.4, 1.7, 3.2}) { const auto p = a.picture(film, at, .7); CHECK(p && std::abs(numberOf(p) / 25. - at) <= .7); }
        const auto p = a.picture(tall, 0, 1);
        CHECK(p && p->w == 54 && p->h == 108);
        a.store.begin(a.device.Get());
        CHECK(std::abs(a.store.shape(film) - 640. / 360) < .01 && std::abs(a.store.shape(tall) - .5) < .01);
        a.store.end();
        until([&] { a.store.begin(a.device.Get()); a.store.shape(none); a.store.end(); return a.store.stats().quiet; }, 500);
        CHECK(!a.store.shape(none) && a.store.stats().read >= 6 && a.store.stats().loaded == 0);
        // Шаг по кадрам — степень двойки: при другом масштабе готовое берётся снова
        const int read = a.store.stats().read;
        a.picture(film, .4, .69);
        CHECK(a.store.stats().read == read);
    }
    // Открыли снова: кадры из кэша, видео не читается
    Asker b;
    b.store.setFolder(cache, {});
    CHECK(std::abs(numberOf(b.picture(film, 33.5 / 25, .01)) - 33) <= 2 && b.store.stats().loaded >= 1 && b.store.stats().read == 0);
    // Файл заменили другим — прежние миниатюры не подходят
    b.store.forget();
    CHECK(until([&] { return DeleteFileW((dir / "film.mp4").c_str()) != 0; }));    // и файл никто не держит
    CHECK(make("-f lavfi -i color=black:s=360x360:r=25:d=4,format=yuv420p,geq=lum='200-N':cb=128:cr=128 -c:v libopenh264 -b:v 4M film.mp4"));
    const auto p = b.picture(film, 33.5 / 25, .01);
    CHECK(p && p->w == 108 && p->h == 108 && numberOf(p) > 60);
    // Идёт воспроизведение — видео в стороне не читается
    Asker c;
    std::atomic<bool> on{true};
    c.store.wait = [&] { return on.load(); };
    const double end = nowMs() + 600;
    while (nowMs() < end) { c.store.begin(c.device.Get()); c.store.shape(film); c.store.picture(film, 0, sec(1)); c.store.end(); Sleep(10); }
    CHECK(c.store.stats().read == 0);
    on = false;
    CHECK(c.picture(film, 0, 1));
}

static void waves() {
    // Секунда тишины, секунда тона −6 дБ, секунда громче слева
    CHECK(make("-f lavfi -i aevalsrc='if(lt(t,1),0,if(lt(t,2),.5*sin(2*PI*100*t),.8*sin(2*PI*50*t)))|if(lt(t,1),0,if(lt(t,2),.5*sin(2*PI*100*t),.1*sin(2*PI*50*t)))':s=48000:d=3 -c:a pcm_s16le tone.wav"));
    const core::Media m = mediaOf("tone.wav", 1, 3);
    const fs::path cache = dir / "cache2";
    const auto peak = [](const Strips::WavePtr &w, double from, double to) { return w->over(std::int64_t(from * 48000), std::int64_t(to * 48000), 1); };
    {
        Asker a;
        a.store.setFolder(cache, [&] { fs::create_directories(cache); });
        const auto w = a.wave(m);
        CHECK(w && w->samples() == 144000);
        if (w) {
            CHECK(std::abs(peak(w, .1, .9).hi) < 5 && std::abs(peak(w, 1.1, 1.9).hi - 16384) < 40 && std::abs(peak(w, 1.1, 1.9).lo + 16384) < 40 && std::abs(peak(w, 2.1, 2.9).hi - 26214) < 60);
        }
        // Крупно: по отсчётам
        Strips::WavePtr b;
        until([&] { a.store.begin(a.device.Get()); b = a.store.block(m, {}, 1); a.store.end(); return bool(b); });
        CHECK(b && b->first() == 1 && b->samples() == 65536);
        if (b) { const std::int64_t at = std::int64_t(1.7525 * 48000) - 65536; CHECK(std::abs(b->over(at, at + 1, 0).hi - std::int16_t(16384 * std::sin(2 * 3.14159265 * 100 * 1.7525))) < 40); }
        a.edits->setFolder(dir / "edits", {});
        // Разовый эффект: волна видна уже после него, остальное место прежнее
        core::Clip c;
        c.length = sec(3);
        c.media = m.id;
        core::EditStep e = core::newEdit(c, core::SoundEdit::Amplify);
        e.v[0] = -6;
        e.whole = false; e.from = 48000; e.to = 96000;
        const auto made = sound::makeEdit(m, c, e, *a.edits);
        c = *core::withEdit(c, c, made.step);
        const auto after = a.wave(m, c);
        CHECK(after && until([&] { const auto x = a.wave(m, c); return x && std::abs(peak(x, 1.1, 1.9).hi - 8211) < 60 && std::abs(peak(x, 2.1, 2.9).hi - 26214) < 60; }));
        CHECK(std::abs(peak(a.wave(m), 1.1, 1.9).hi - 16384) < 40);
    }
    Asker b;
    b.store.setFolder(cache, {});
    const double t = nowMs();
    const auto w = b.wave(m);
    CHECK(w && std::abs(peak(w, 1.1, 1.9).hi - 16384) < 40 && nowMs() - t < 500);
    CHECK(!b.store.wave(mediaOf("none.wav", 1, 3), {}));
    // Скорость: десять минут звука
    CHECK(make("-f lavfi -i sine=300:r=48000:d=600 -c:a aac long.m4a"));
    Asker c;
    const double from = nowMs();
    const auto l = c.wave(mediaOf("long.m4a", 1, 600));
    std::printf("  волна десяти минут AAC: %.0f мс\n", nowMs() - from);
    CHECK(l && nowMs() - from < 30000);          // в облаке на четырёх занятых ядрах — до 20 с
}

// На клипах: миниатюры и волна там, где должны
static void drawing() {
    Engine e;
    std::vector<std::vector<std::byte>> fonts;
    for (const char *n : {"Regular.ttf", "SemiBold.ttf"}) {
        std::ifstream f(std::string(LAS_FONT) + n, std::ios::binary);
        const std::vector<char> s((std::istreambuf_iterator<char>(f)), {});
        fonts.emplace_back(reinterpret_cast<const std::byte *>(s.data()), reinterpret_cast<const std::byte *>(s.data()) + s.size());
    }
    e.setFont(std::move(fonts));
    CHECK(make("-f lavfi -i testsrc2=s=640x360:r=25:d=20 -c:v libopenh264 -g 25 -b:v 2M show.mp4"));
    const HWND h = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP, 0, 0, 800, 300, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    e.attach(h, 1000, 264);
    core::Project p;
    const auto track = [&](int n, int type) { core::Track t; t.id = {2, std::uint64_t(n)}; t.type = type; t.order = n; p.put(t); return t.id; };
    core::Media film = mediaOf("show.mp4", 0, 20), tone = mediaOf("tone.wav", 1, 3), pic = mediaOf("tall.png", 2, 0);
    for (const auto &m : {film, tone, pic}) p.put(m);
    int n = 0;
    const auto clip = [&](core::Id on, const core::Media &m, double at, double length, double in) { core::Clip c; c.id = {3, std::uint64_t(++n)}; c.track = on; c.media = m.id; c.start = sec(at); c.length = sec(length); c.in = sec(in); return c; };
    const auto v1 = track(1, 0), v2 = track(2, 0), i = track(3, 3), a1 = track(4, 1), a2 = track(5, 1);
    p.put(clip(v1, film, 0, 6, 0)); p.put(clip(v1, film, 6, 4, 6));
    core::Clip back = clip(v2, film, 0, 4, 0); back.reversed = true; p.put(back);
    core::Clip fast = clip(v2, film, 5, 4, 0); fast.speedNum = 2; p.put(fast);
    p.put(clip(i, pic, 0, 5, 0));
    p.put(clip(a1, tone, 0, 3, 0));
    core::Clip off = clip(a1, tone, 4, 3, 0); off.off = true; p.put(off);
    core::Clip slow = clip(a2, tone, 0, 6, 0); slow.speedDen = 2; p.put(slow);
    core::Clip rev = clip(a2, tone, 6.5, 3, 0); rev.reversed = true; p.put(rev);
    auto store = std::make_shared<strips::Store>(std::make_shared<player::Indexes>(), std::make_shared<sound::EditStore>(), [&e, h] { e.refresh(h); });
    TimelineScene s;
    s.rows = std::make_shared<core::Rows>(core::rowsOf(p));
    s.lanes = core::lanes(*s.rows, 240);
    s.view = {0, 100};
    s.cursor = 9.99;
    s.strips = store;
    e.setScene(h, s);
    struct Shot { int w, h; std::vector<UINT> d; };
    const auto shoot = [&](const char *name) {
        auto r = std::make_shared<Shot>();
        // Тихо бывает и до первого рисования. Снимок верен, если само рисование ничего нового не попросило
        const auto work = [&] { const auto x = store->stats(); return x.read + x.loaded + x.waves + x.blocks; };
        CHECK(until([&] {
            until([&] { Sleep(60); return store->stats().quiet; });
            Sleep(100);
            const auto before = work();
            auto done = std::make_shared<std::atomic<bool>>(false);
            e.capture(h, [=](int w, int hh, std::vector<UINT> d) { *r = {w, hh, std::move(d)}; *done = true; });
            if (!until([&] { return done->load(); })) return false;
            Sleep(100);
            return store->stats().quiet && work() == before;
        }, 60000));
        if (!shots.empty()) {
            BITMAPFILEHEADER f{0x4d42, DWORD(54 + r->d.size() * 4), 0, 0, 54};
            BITMAPINFOHEADER bi{40, r->w, -r->h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
            std::ofstream o(shots + "/" + name + ".bmp", std::ios::binary);
            o.write(reinterpret_cast<const char *>(&f), 14).write(reinterpret_cast<const char *>(&bi), 40).write(reinterpret_cast<const char *>(r->d.data()), std::streamsize(r->d.size() * 4));
        }
        return r;
    };
    const auto a = shoot("strips_100");
    CHECK(e.error().empty());
    const int top = 24 + s.lanes[3].y + 1, high = s.lanes[3].h - 2;
    const auto tallAt = [&](const Shot &q, double x, int y0, UINT ink) { int c = 0; for (int y = 0; y < high; ++y) { const UINT d = q.d[std::size_t((y0 + y) * q.w + int(x))] & 0xffffff; c += std::abs(int(d >> 8 & 255) - int(ink >> 8 & 255)) < 20; } return double(c) / high; };
    CHECK(tallAt(*a, 50, top, 0x7d9c8e) < .1);                                       // тишина — тонкая линия
    std::printf("  высота волны: тон −6 дБ %.2f, громче %.2f; выключенный %.2f\n", tallAt(*a, 150, top, 0x75899a), tallAt(*a, 250, top, 0x75899a), tallAt(*a, 550, top, 0x6a6a6a));
    CHECK(std::abs(tallAt(*a, 150, top, 0x75899a) - .48) < .08 && std::abs(tallAt(*a, 250, top, 0x75899a) - .77) < .09 && std::abs(tallAt(*a, 550, top, 0x6a6a6a) - .48) < .08);
    const int top2 = 24 + s.lanes[4].y + 1;
    CHECK(tallAt(*a, 150, top2, 0x75899a) < .1 && tallAt(*a, 300, top2, 0x75899a) + tallAt(*a, 301, top2, 0x75899a) > .4);      // 0,5×: на столбик — полволны
    CHECK(std::abs(tallAt(*a, 700, top2, 0x75899a) - .77) < .09 && tallAt(*a, 900, top2, 0x75899a) < .1);      // назад
    // Миниатюры: разрез не сдвигает картинку, пустых мест нет
    const int row = 24 + s.lanes[0].y + s.lanes[0].h - 6;
    int plain = 0;
    for (int x = 5; x < 990; ++x) plain += (a->d[std::size_t(row * a->w + x)] & 0xffffff) == 0x364250;
    CHECK(plain < 60);
    for (const double scale : {20., 1500., 48000.}) {
        s.view = {scale > 1000 ? 1.5 : 0, scale};
        s.lasts = 0;
        e.setScene(h, s);
        shoot(("strips_" + std::to_string(int(scale))).c_str());
        CHECK(e.error().empty());
    }
    // Рисование с полосками остаётся быстрым
    s.view = {0, 100};
    const double t0 = nowMs();
    s.clock = [t0] { return std::fmod((nowMs() - t0) / 1000, 9); };
    e.setScene(h, s);
    e.setRunning(h, true);
    until([] { return false; }, 1500);
    const auto f = e.frames(h, nowMs() - 1000, 1e18);
    std::printf("  с миниатюрами и волной: %zu кадров за секунду\n", f.size());
    CHECK(f.size() > 25);
    e.setRunning(h, false);
    store->close();
    e.detachAndWait(h);
    DestroyWindow(h);
}

int main(int argc, char **argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc > 1) shots = argv[1];
    dir = fs::temp_directory_path() / ("lassubbik-strips-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    pictures(); waves();
    { const Awake awake; drawing(); }
    std::error_code ec;
    fs::remove_all(dir, ec);
    CHECK(!fs::exists(dir, ec));
    std::printf("Миниатюры и волна: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
