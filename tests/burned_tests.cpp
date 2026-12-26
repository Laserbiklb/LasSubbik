// Поиск вшитых субтитров без нейросети: одна и та же надпись, её кадры и путь, маски и реплики
#include "burned.h"
#include "tracktools.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

using namespace core;
static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)

// Придуманный ролик: что и где написано на каждом кадре
struct Line { std::int64_t from, to; std::string text; Part box; double vx = 0; };
struct Film {
    std::vector<Line> lines;
    int asked = 0;
    Part at(const Line &l, std::int64_t f) const { const double d = l.vx * double(f - l.from); return {l.box.x0 + d, l.box.y0, l.box.x1 + d, l.box.y1}; }
    std::vector<SeenText> see(std::int64_t f) const { std::vector<SeenText> r; for (const Line &l : lines) if (f >= l.from && f < l.to) r.push_back({l.text, at(l, f)}); return r; }
    LinesNear near_() { return [this](std::int64_t f, const Part &w) { ++asked; std::vector<Part> r; for (const SeenText &t : see(f)) if (t.box.x0 >= w.x0 - 1e-9 && t.box.x1 <= w.x1 + 1e-9 && t.box.y0 >= w.y0 - 1e-9 && t.box.y1 <= w.y1 + 1e-9) r.push_back(t.box); return r; }; }
    TextsNear read() { return [this](std::int64_t f, const Part &w) { ++asked; std::vector<SeenText> r; for (const SeenText &t : see(f)) if (t.box.x1 > w.x0 && t.box.x0 < w.x1 && t.box.y1 > w.y0 && t.box.y0 < w.y1) r.push_back(t); return r; }; }
    std::vector<Burned> run(std::int64_t end, std::int64_t step, double fps) {
        BurnedSearch s;
        for (std::int64_t f = 0; f < end; f += step) s.see(f, see(f));
        std::vector<Burned> r;
        const auto all = s.done(fps, step);
        for (std::size_t i = 0; i < all.size(); ++i) r.push_back(refined(all, i, 0, end, step, near_(), read()));
        return r;
    }
};

int main() {
    CHECK(alike("Hello", "hello") == 1 && std::abs(alike("abcd", "bcde") - .75) < 1e-9 && alike("abc", "xyz") == 0 && alike("", "") == 1 && alike("a", "") == 0);
    CHECK(std::abs(alike("I can't believe", "can't believe") - 26. / 28) < 1e-9 && alike("Привет", "ПРИВЕТ") == 1);

    const Part low{.3, .85, .7, .9}, up{.1, .1, .3, .15};
    {   // Две подряд на одном месте, вторая сразу за первой; короткая вспышка; ещё одна наверху в то же время
        Film f{{{13, 71, "Drop the weapon", low}, {71, 120, "I can't do that", low}, {150, 154, "FLASH", low}, {40, 90, "LEVEL 7", up}}};
        const auto r = f.run(300, 5, 30);
        CHECK(r.size() == 3 && r[0].text == "Drop the weapon" && r[0].from == 13 && r[1].text == "LEVEL 7" && r[1].from == 40 && r[1].to == 90 && r[2].text == "I can't do that");
        CHECK(r.size() == 3 && r[2].to == 120 && r[0].to == 71 && r[2].from == 71 && r[0].box == low && r[0].keys.empty());
        CHECK(f.asked < 30);                       // делением пополам, а не на каждом кадре
    }
    {   // Прочиталась по-разному — одна надпись, самый частый вариант; у края того, что искали, не выходит за край
        BurnedSearch s;
        for (int i = 0; i < 10; ++i) s.see(100 + i * 5, {{i % 3 == 1 ? "Drop the weap0n" : "Drop the weapon", low}});
        CHECK(s.count() == 1);
        Film f{{{0, 1000, "Drop the weapon", low}}};
        const auto d = s.done(30, 5);
        const Burned b = refined(d, 0, 100, 148, 5, f.near_(), f.read());
        CHECK(d.size() == 1 && b.text == "Drop the weapon" && b.from == 100 && b.to == 148);
    }
    {   // Едет вбок: место на каждом кадре, на одном не нашлась — между соседними проверками
        Film f{{{20, 80, "BREAKING NEWS", {.1, .5, .3, .56}, .005}}};
        auto r = f.run(200, 5, 30);
        CHECK(r.size() == 1 && r[0].from == 20 && r[0].to == 80 && r[0].keys.size() == 60 && std::abs(r[0].keys[30].box.x0 - .25) < 1e-9 && std::abs(r[0].box.x1 - .595) < 1e-9);
        BurnedSearch s;
        for (std::int64_t i = 20; i < 80; i += 5) s.see(i, f.see(i));
        const LinesNear all = f.near_();
        const Burned b = refined(s.done(30, 5), 0, 0, 200, 5, [&](std::int64_t n, const Part &w) { return n == 47 ? std::vector<Part>() : all(n, w); }, f.read());
        CHECK(b.keys.size() == 60 && std::abs(b.keys[27].box.x0 - .235) < 1e-9);
    }
    {   // Перескочила недалеко — та же; похожее по тексту, но вдвое крупнее — другая
        BurnedSearch s;
        s.see(0, {{"NEWS TODAY", {.1, .5, .2, .55}}});
        s.see(5, {{"NEWS TODAY", {.3, .5, .4, .55}}});
        CHECK(s.count() == 1);
        s.see(10, {{"NEWS TODAY", {.6, .5, .8, .62}}});
        CHECK(s.count() == 2);
    }
    {   // Стоит, но дважды прочиталась без последнего слова: не едет
        BurnedSearch s;
        for (int i = 0; i < 10; ++i) s.see(i * 5, {i == 3 || i == 6 ? SeenText{"Drop the weap", {.3, .85, .6, .9}} : SeenText{"Drop the weapon", low}});
        Film f{{{0, 50, "Drop the weapon", low}}};
        CHECK(s.count() == 1 && refined(s.done(30, 5), 0, 0, 200, 5, f.near_(), f.read()).keys.empty());
    }
    CHECK(sameNear({{0, 0, 1, .5}, {.3, .85, .7, .9}, {.4, .91, .6, .95}}, low)->y1 == .95 && !sameNear({{0, 0, 1, .5}}, low) && !sameNear({}, low));

    // ---- таймлайн
    Project p;
    ProjectSettings z = *p.settings();
    z.width = 1920; z.height = 1080; z.fpsNum = 25; z.fpsDen = 1;
    p.put(z);
    const auto file = [&] { Media m; m.id = Id::make(); m.duration = 600 * kFlicks; p.put(m); return m.id; };
    const auto clip = [&](const Id &track, int from, int to) { Clip c; c.id = Id::make(); c.media = file(); c.track = track; c.start = from * kFlicks; c.length = (to - from) * kFlicks; p.put(c); return c.id; };
    CHECK(burnedWhere(p).empty());
    const Id video = addTrack(p, TrackType::Video, "1"), over = addTrack(p, TrackType::Video, "2");
    const Id a = clip(video, 0, 10);
    clip(video, 10, 20);
    clip(over, 15, 30);
    clip(video, 40, 50);
    CHECK(burnedWhere(p) == std::vector<BurnedSpan>{{0, 750}, {1000, 1250}});
    { Project q = p; setRangeStart(q, 5 * kFlicks); setRangeEnd(q, 45 * kFlicks); CHECK(burnedWhere(q) == std::vector<BurnedSpan>{{125, 750}, {1000, 1125}}); }
    CHECK(burnedStage(p, 960).settings()->height == 540 && burnedStage(p, 960).table(Kind::Clip).size() == 4);
    { Project q = p; CHECK(sameUnder(p, q, kFlicks)); Clip c = *q.get<Clip>(a); c.x = .1; q.put(c); CHECK(!sameUnder(p, q, kFlicks) && sameUnder(p, q, 12 * kFlicks)); c.x = 0; c.start = kFlicks; q.put(c); CHECK(!sameUnder(p, q, 2 * kFlicks)); }

    // Маски с запасом и реплики
    Burned still{25, 100, "Drop the weapon", low, {}}, high{50, 52, "Drop the weapon", up, {}}, run{200, 260, "BREAKING", {.1, .5, .6, .56}, {}};
    for (int i = 0; i < 60; ++i) run.keys.push_back({200 + i, {.1 + .005 * i, .5, .3 + .005 * i, .56}});
    PlacedBurned r = placeBurned(p, {still, high, run}, {MaskWay::Color, 40, "#112233", true});
    std::vector<Mask> m;
    std::vector<Cue> c;
    r.project.each<Mask>([&](const Mask &x) { m.push_back(x); });
    r.project.each<Cue>([&](const Cue &x) { c.push_back(x); });
    std::sort(m.begin(), m.end(), [](const Mask &x, const Mask &y) { return x.start < y.start; });
    std::sort(c.begin(), c.end(), [](const Cue &x, const Cue &y) { return x.start < y.start; });
    CHECK(r.count == 3 && m.size() == 3 && c.size() == 3);
    if (m.size() == 3 && c.size() == 3) {
        const MaskLook l = lookOf(m[0]), n = lookOf(m[1]);
        CHECK(l.way == MaskWay::Color && l.color == "#112233" && l.text == "Drop the weapon" && std::abs(l.size.y - .075) < 1e-9 && std::abs(l.size.x - (.4 + .05 * 1080 / 1920)) < 1e-9 && std::abs(l.middle.y - .875) < 1e-9);
        CHECK(m[0].start == kFlicks && m[0].end == 4 * kFlicks && m[1].end - m[1].start == kFlicks / 5 && !(m[0].track == m[1].track) && m[2].track == m[0].track);
        CHECK(l.number != n.number);               // одинаковые имена — с номерами
        CHECK(m[2].keys.find("place")->keys.size() == 2 && m[2].keys.find("size")->keys.size() == 2 && m[0].keys.empty());       // ровный путь — два ключа
        const MaskBox b = maskBox(m[2], lookOf(m[2]), m[2].start + 30 * kFlicks / 25, 1920, 1080);
        CHECK(std::abs(b.cx - (.2 + .15) * 1920) < 1);
        CHECK(c[0].style.isNull() && !c[1].style.isNull() && c[0].text == "Drop the weapon" && c[1].end == m[1].end && r.project.get<Track>(m[0].track)->order < p.get<Track>(over)->order);
    }
    CHECK(placeBurned(p, {still}, {MaskWay::Blur, 40, "#000000", false}).project.table(Kind::Cue).size() == 0);

    {   // Полнометражный фильм: две тысячи надписей
        std::vector<Burned> many;
        for (int i = 0; i < 2000; ++i) many.push_back({i * 60, i * 60 + 50, "Line " + std::to_string(i), i % 5 ? low : up, {}});
        const auto t = std::chrono::steady_clock::now();
        const int n = placeBurned(p, many, {}).count;
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
        std::printf("Две тысячи надписей встали за %.0f мс\n", ms);
        CHECK(n == 2000 && ms < 1500);
    }
    std::printf("Вшитые субтитры: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
