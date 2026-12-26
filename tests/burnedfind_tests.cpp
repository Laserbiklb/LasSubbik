// Поиск вшитых субтитров: придуманные кадры и нейросеть, а с моделью — настоящий ролик:
// burnedfind_tests помощник --real папка_модели ролик ширина высота частота секунд [--cpu]
#include "burnedfind.h"
#include "stage.h"
#include "reel.h"
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <dxgi1_6.h>

using namespace core;
static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
static double ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

static int real(int argc, char **argv) {
    const int w = std::atoi(argv[5]), h = std::atoi(argv[6]), fps = std::atoi(argv[7]), seconds = std::atoi(argv[8]);
    Project p;
    ProjectSettings s = *p.settings();
    s.width = w; s.height = h; s.fpsNum = fps; s.fpsDen = 1;
    p.put(s);
    Media m;
    m.id = Id::make(); m.path = argv[4]; m.duration = seconds * kFlicks;
    p.put(m);
    Clip c;
    c.id = Id::make(); c.media = m.id; c.track = addTrack(p, TrackType::Video, "Видео"); c.length = m.duration;
    p.put(c);
    Microsoft::WRL::ComPtr<IDXGIFactory6> f;
    Microsoft::WRL::ComPtr<IDXGIAdapter1> a;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&f))) || FAILED(f->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&a)))) return 1;
    DXGI_ADAPTER_DESC1 d;
    a->GetDesc1(&d);
    player::Indexes indexes;
    player::Reel reel(indexes, d.AdapterLuid, burnedStage(p, 960));
    neuro::Bench bench;
    if (argc > 9) bench.setCpuOnly(true);
    double pictures = 0;
    int asked = 0;
    neuro::BurnedJob job{burnedWhere(p), double(fps), {0, .5, 1, 1}, [&](std::int64_t n) { const double t = ms(); auto r = reel.frame(n, {}); pictures += ms() - t; ++asked; return r; }};
    // Сколько занимает нейросеть: поиск строк отдельно, чтение вместе с ним
    double finds = 0, reads = 0;
    int findCount = 0, readCount = 0;
    const neuro::Sight inner = neuro::realSight(argv[3]);
    neuro::Sight timed = inner;
    timed.find = [&](neuro::Room &r, const Dots &d) { const double t = ms(); auto x = inner.find(r, d); finds += ms() - t; ++findCount; return x; };
    timed.said = [&](neuro::Room &r, const Dots &d, const std::vector<Cell> &w, double s) { const double t = ms(); auto x = inner.said(r, d, w, s); reads += ms() - t; ++readCount; return x; };
    neuro::BurnedFinder find(std::move(job), timed);
    const double t0 = ms();
    double edges = 0;
    bench.work({}, [&](neuro::Room &r) { find.run(r, [&](const neuro::BurnedDoing &x) { if (x.of && !edges) edges = ms(); }); });
    const double t = ms() - t0;
    std::printf("%d с ролика за %.1f с (края — %.1f с), кадры — %.1f с на %d, прочитано %d\n", seconds, t / 1000, edges ? (t0 + t - edges) / 1000 : 0., pictures / 1000, asked, find.looked());
    std::printf("строки — %.1f с на %d, чтение — %.1f с на %d\n", finds / 1000, findCount, reads / 1000, readCount);
    for (const Burned &b : find.done()) std::printf("%7.2f – %7.2f  [%.3f %.3f %.3f %.3f]%s %s\n", double(b.from) / fps, double(b.to) / fps, b.box.x0, b.box.y0, b.box.x1, b.box.y1, b.keys.empty() ? "" : " едет", b.text.c_str());
    return 0;
}

struct Said { std::int64_t from, to; int x, y, w, h; std::string text; double vx = 0; };
int main(int argc, char **argv) {
    if (argc > 1) neuro::Bench::setHelper(argv[1]);
    if (argc > 8 && std::string_view(argv[2]) == "--real") return real(argc, argv);

    // Надпись — белый прямоугольник; какая — по ширине
    const std::vector<Said> all{{33, 95, 300, 480, 300, 20, "Drop the weapon"}, {95, 160, 280, 480, 340, 20, "I can't do that"}, {60, 100, 100, 100, 200, 20, "Above the field"}, {200, 260, 60, 400, 260, 24, "BREAKING NEWS", 4}, {330, 400, 320, 480, 240, 20, "10:45"}, {420, 424, 320, 480, 220, 20, "Flash"}};
    std::atomic<int> made = 0;
    neuro::BurnedJob job;
    job.where = {{0, 300}, {320, 500}};
    job.fps = 30;
    job.region = {0, .5, 1, 1};
    std::int64_t limit = 1 << 30;
    job.picture = [&](std::int64_t n) -> std::shared_ptr<const Dots> {
        ++made;
        if (n > limit) return {};
        auto d = std::make_shared<Dots>(Dots{960, 540, std::vector<std::uint8_t>(960 * 540 * 3, 20)});
        for (const Said &s : all) if (n >= s.from && n < s.to) for (int y = s.y; y < s.y + s.h; ++y) for (int x = s.x; x < s.x + s.w; ++x) for (int c = 0; c < 3; ++c) d->rgb[std::size_t((y * 960 + x + int(s.vx * double(n - s.from))) * 3 + c)] = 255;
        return d;
    };
    neuro::Sight see;
    int loads = 0;
    see.load = [&](neuro::Room &) { ++loads; };
    see.find = [](neuro::Room &, const Dots &d) {
        std::vector<float> v(std::size_t(d.w) * std::size_t(d.h));
        for (std::size_t i = 0; i < v.size(); ++i) v[i] = d.rgb[i * 3] > 128 ? 1.f : 0.f;
        return linesIn(v.data(), d.w, d.w, d.h);
    };
    int said = 0;
    see.said = [&](neuro::Room &, const Dots &, const std::vector<Cell> &where, double sure) {
        CHECK(sure == .6);
        std::vector<ReadLine> l;
        for (const Cell &c : where) {
            ++said;
            const Said *best = nullptr;            // рамка шире белого на свой запас: сравниваем со всеми
            for (const Said &s : all) if (!best || std::abs(s.w + 2 * int(s.h * .7) + 4 - c.w()) < std::abs(best->w + 2 * int(best->h * .7) + 4 - c.w())) best = &s;
            l.push_back({c, best->text, .9});
        }
        return l;
    };
    neuro::Bench bench;
    neuro::BurnedFinder find(job, see);
    double part = 0;
    int most = 0;
    bool back = false;
    const auto watch = [&](const neuro::BurnedDoing &d) { back = back || d.part < part; part = d.part; most = std::max(most, d.found); };
    // Оборвалось посередине — второй раз продолжает, а не начинает заново
    limit = 150;
    bool threw = false;
    try { bench.work({}, [&](neuro::Room &r) { find.run(r, watch); }); } catch (const std::exception &) { threw = true; }
    CHECK(threw && find.done().empty());
    limit = 1 << 30;
    made = 0;
    bench.work({}, [&](neuro::Room &r) { find.run(r, watch); });
    const auto &r = find.done();
    CHECK(r.size() == 3 && loads >= 2);
    if (r.size() == 3) {
        CHECK(r[0].text == "Drop the weapon" && r[0].from == 33 && r[0].to == 95 && r[1].from == 95 && r[1].text == "I can't do that" && r[1].to == 160 && r[0].keys.empty());
        CHECK(std::abs(r[0].box.x0 - (300 - 16) / 960.) < .002 && std::abs(r[0].box.y0 - (480 - 11) / 540.) < .003 && std::abs(r[0].box.x1 - 616 / 960.) < .002);
        CHECK(r[2].text == "BREAKING NEWS" && r[2].from == 200 && r[2].to == 260 && r[2].keys.size() == 60 && std::abs(r[2].keys[30].box.x0 - r[2].keys[0].box.x0 - 120 / 960.) < .003);
    }
    std::printf("кадров %d, прочитано %d, найдено %d, ход %.2f\n", made.load(), find.looked(), most, part);
    CHECK(!back && part > .8 && part <= 1 && most == 4 && find.looked() < 40 && made < 220);      // стоящая картинка заново не читается
    {   // Остановили — уточнённое раньше осталось
        std::stop_source stop;
        neuro::BurnedFinder half(job, see);
        bool stopped = false;
        try { bench.work(stop.get_token(), [&](neuro::Room &x) { half.run(x, [&](const neuro::BurnedDoing &d) { if (d.of && d.now == 2) stop.request_stop(); }); }); } catch (const neuro::Stopped &) { stopped = true; }
        CHECK(stopped && half.done().size() == 1);
    }
    std::printf("Поиск вшитых: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
