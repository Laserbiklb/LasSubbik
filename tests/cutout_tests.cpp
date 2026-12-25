// «Убрать фон»: ровный и пёстрый фон, край, пятна внутри, прозрачность; клипы, копии, файлы.
#include "cutout.h"
#include "montage.h"
#include "sequence.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>

using namespace core;
static int total = 0, failed = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)

struct Ink { int r = 0, g = 0, b = 0, a = 255; };
struct Pic {
    int w, h;
    std::vector<std::uint8_t> d;
    Pic(int w_, int h_, Ink c) : w(w_), h(h_), d(std::size_t(w_) * std::size_t(h_) * 4) { for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) set(x, y, c); }
    std::uint8_t *at(int x, int y) { return d.data() + (std::size_t(y) * std::size_t(w) + std::size_t(x)) * 4; }
    void set(int x, int y, Ink c) { std::uint8_t *p = at(x, y); p[0] = std::uint8_t(c.r); p[1] = std::uint8_t(c.g); p[2] = std::uint8_t(c.b); p[3] = std::uint8_t(c.a); }
    // Круг со сглаженным краем поверх того, что есть
    void ball(double cx, double cy, double r, Ink c) {
        for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
            const double k = std::clamp(r + .5 - std::hypot(x - cx, y - cy), 0., 1.);
            if (k <= 0) continue;
            std::uint8_t *p = at(x, y);
            const int to[3] = {c.r, c.g, c.b};
            for (int i = 0; i < 3; ++i) p[i] = std::uint8_t(std::lround(p[i] + (to[i] - p[i]) * k));
            p[3] = std::uint8_t(std::max(int(p[3]), int(std::lround(255 * k))));
        }
    }
    bool cut() { return cutFlat(d, w, h); }
};

static void flat() {
    Pic p(200, 120, {250, 250, 250});
    p.ball(100, 60, 40, {200, 30, 40});
    p.ball(100, 60, 12, {250, 250, 250});                  // такое же пятно внутри
    CHECK(p.cut());
    CHECK(p.at(3, 3)[3] == 0 && p.at(199, 119)[3] == 0 && p.at(100, 85)[3] == 255 && p.at(100, 60)[3] == 255 && p.at(100, 60)[0] == 250);
    // Край плавный, белой каймы нет: цвет — предмета
    int soft = 0, dirty = 0;
    double area = 0;
    for (int y = 0; y < p.h; ++y) for (int x = 0; x < p.w; ++x) {
        const auto *q = p.at(x, y);
        area += q[3] / 255.;
        if (q[3] == 0 || q[3] == 255) continue;
        ++soft;
        dirty += std::abs(q[0] - 200) > 12 || std::abs(q[1] - 30) > 25 || std::abs(q[2] - 40) > 25;
    }
    CHECK(soft > 100 && dirty == 0);
    CHECK(std::abs(area - 3.14159 * 1600) < 3.14159 * 1600 * .02);
    // Шум как у JPEG фону не мешает
    Pic n(160, 90, {30, 140, 60});
    for (int y = 0; y < n.h; ++y) for (int x = 0; x < n.w; ++x) n.set(x, y, {30 + (x * 7 + y * 13) % 21 - 10, 140 + (x * 11 + y * 5) % 21 - 10, 60 + (x * 3 + y * 17) % 21 - 10});
    n.ball(80, 45, 20, {240, 220, 40});
    CHECK(n.cut() && n.at(0, 0)[3] == 0 && n.at(80, 45)[3] == 255);
}

static void motley() {
    Pic p(100, 100, {});
    for (int y = 0; y < 100; ++y) for (int x = 0; x < 100; ++x) p.set(x, y, {x * 255 / 99, y * 255 / 99, (x * y) % 256});
    const auto was = p.d;
    CHECK(!p.cut() && p.d == was);
    Pic whole(50, 50, {10, 20, 30});                       // убралось бы всё
    CHECK(!whole.cut() && whole.at(5, 5)[3] == 255);
    Pic frame(300, 300, {200, 0, 0});                      // фона меньше 1 %
    for (int i = 0; i < 300; ++i) frame.set(i, 0, {255, 255, 255});
    CHECK(!frame.cut());
    // 60 % ровного края хватает, меньше — нет
    for (const int part : {70, 50}) {
        Pic half(100, 100, {255, 255, 255});
        for (int y = 0; y < 100; ++y) for (int x = part; x < 100; ++x) half.set(x, y, {(x * 37 + y * 91) % 200, (x * 53) % 200, (y * 29) % 200});
        CHECK(half.cut() == (part == 70));
    }
    std::vector<std::uint8_t> none;
    CHECK(!cutFlat(none, 0, 0) && !cutFlat(none, 10, 10));
}

static void holes() {
    // Уже есть прозрачное: краем считается его граница, дыра остаётся дырой
    Pic p(120, 80, {9, 9, 9, 0});
    for (int y = 10; y < 70; ++y) for (int x = 10; x < 110; ++x) p.set(x, y, {255, 255, 255});
    p.ball(60, 40, 15, {0, 0, 200});
    CHECK(p.cut() && p.at(0, 0)[3] == 0 && p.at(12, 12)[3] == 0 && p.at(60, 40)[3] == 255);
    Pic clear(20, 20, {0, 0, 0, 0});
    CHECK(!clear.cut());
    Pic one(1, 1, {5, 5, 5});
    CHECK(!one.cut());
}

static void clips() {
    Project p;
    Media m; m.id = Id::make(); m.type = int(MediaType::Image); m.path = "D:/фото/стрелка.png"; m.print = "один"; m.size = 10; p.put(m);
    Track t; t.id = Id::make(); t.type = int(TrackType::Image); p.put(t);
    Track shut = t; shut.id = Id::make(); shut.order = 1; shut.locked = true; p.put(shut);
    std::vector<Id> ids;
    for (int i = 0; i < 3; ++i) { Clip c; c.id = Id::make(); c.track = i == 2 ? shut.id : t.id; c.media = m.id; c.start = i * 2 * kFlicks; c.length = kFlicks; c.size = .5; p.put(c); ids.push_back(c.id); }
    CHECK(canCut(p, *p.get<Clip>(ids[0])) && !canCut(p, *p.get<Clip>(ids[2])) && !canUncut(p, *p.get<Clip>(ids[0])) && !cutFor(p, m));
    Media cut; cut.type = m.type; cut.path = dataName("cut/1/стрелка.png"); cut.print = "вырез"; cut.size = 7;
    const Project before = p;
    CHECK(putCut(p, {ids[0], ids[2]}, m.id, cut));
    CHECK(isCut(p, *p.get<Clip>(ids[0])) && !isCut(p, *p.get<Clip>(ids[1])) && !isCut(p, *p.get<Clip>(ids[2])) && p.get<Clip>(ids[0])->size == .5);
    // Второму такому же клипу считать заново не нужно
    const Id ready = cutFor(p, m);
    CHECK(ready && ready == p.get<Clip>(ids[0])->media && putCut(p, {ids[1]}, m.id, *p.get<Media>(ready)) && p.table(Kind::Media).size() == 2);
    CHECK(!putCut(p, {ids[1]}, m.id, cut));
    // Запись и чтение
    const ObjectPtr back = readObject(Kind::Media, p.get<Media>(ready)->json());
    CHECK(back && static_cast<const Media &>(*back).source == m.id && static_cast<const Media &>(*back).taken == "один");
    CHECK(m.json().dump().find("taken") == std::string::npos);
    // Вставка в другой проект приносит и исходную: фон можно вернуть и там
    const Pasted there = pasteIn(Project(), copyOut(p, {ids[0]}), 0);
    std::vector<Id> pasted;
    there.project.each<Clip>([&](const Clip &c) { pasted.push_back(c.id); });
    CHECK(pasted.size() == 1 && canUncut(there.project, *there.project.get<Clip>(pasted[0])));
    Project other = there.project;
    CHECK(dropCut(other, pasted) && other.get<Media>(other.get<Clip>(pasted[0])->media)->path == m.path);
    // Исходную переписали: вырезанное сброшено, размер и отпечаток новые
    const auto list = cutSources(p);
    CHECK(list.size() == 1 && list[0].media == m.id && list[0].taken == "один");
    Project q = p;
    CHECK(!renewSource(q, m.id, 10, "один") && renewSource(q, m.id, 11, "два") && !isCut(q, *q.get<Clip>(ids[0])) && !isCut(q, *q.get<Clip>(ids[1])) && q.get<Media>(m.id)->print == "два" && !cutFor(q, *q.get<Media>(m.id)));
    CHECK(dropCut(p, {ids[0], ids[1]}) && p.get<Clip>(ids[0])->media == m.id && !dropCut(p, ids) && cutSources(p).empty());
    (void)before;
}

static void files() {
    const fs::path d = fs::temp_directory_path() / ("las-cut-" + Id::make().text());
    CHECK(freeCut(d, "a") == "cut/1/a.png");
    for (const char *n : {"cut/1", "cut/2", "cut/своё"}) { fs::create_directories(d / fromUtf8(n)); std::ofstream(d / fromUtf8(n) / "a.png") << "x"; }
    CHECK(freeCut(d, "a") == "cut/3/a.png");
    State s;
    Media m; m.id = Id::make(); m.path = dataName("cut/2/a.png"); s.project.put(m);
    CHECK(cutsIn(s) == std::set<std::string>{m.path});
    sweepCuts(d, cutsIn(s), 0);
    CHECK(fs::exists(d / "cut/1/a.png"));
    sweepCuts(d, cutsIn(s), nowMs() + 60000);
    CHECK(!fs::exists(d / "cut/1") && fs::exists(d / "cut/2/a.png") && fs::exists(d / fromUtf8("cut/своё/a.png")));
    fs::remove_all(d);
}

static void fast() {
    Pic p(4000, 3000, {255, 255, 255});
    for (int y = 800; y < 2200; ++y) for (int x = 1000; x < 3000; ++x) p.set(x, y, {30, 60, 90});
    const auto t = std::chrono::steady_clock::now();
    CHECK(p.cut());
    std::printf("  12 Мп: %.0f мс\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count());
}

int main() {
#ifdef _WIN32
    std::system("chcp 65001 >nul");
#endif
    flat(); motley(); holes(); clips(); files(); fast();
    std::printf("«Убрать фон»: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
