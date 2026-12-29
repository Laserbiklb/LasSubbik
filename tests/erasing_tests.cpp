// «Стереть» без нейросети: части полосы, дыры, склейка, повтор прошлого куска, коды
#include "compound.h"
#include "erasing.h"
#include "picturecode.h"
#include <chrono>
#include <cmath>
#include <cstdio>

using namespace core;
static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)

static std::uint32_t dot(double r, double g, double b) { const auto c = [](double v) { return std::uint32_t(std::clamp(v, 0., 1.) * 1023 + .5); }; return c(r) | c(g) << 10 | c(b) << 20 | 3u << 30; }
static double red(std::uint32_t v) { return (v & 1023) / 1023.; }
static double blue(std::uint32_t v) { return (v >> 20 & 1023) / 1023.; }
static Pixels slope(int w, int h) { Pixels p{w, h, {}}; for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) p.data.push_back(dot(double(x) / w, double(y) / h, .5)); return p; }
static Erasing box(int n, double x0, double y0, double x1, double y1, double soft = 0) {
    Erasing e;
    e.mask = Id::parse("00000000-0000-4000-8000-00000000000" + std::to_string(n));
    e.look.way = MaskWay::Erase;
    e.look.soft = soft;
    e.box = {{Spot{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}, (x0 + x1) / 2, (y0 + y1) / 2, x1 - x0, y1 - y0};
    return e;
}
// Подставная нейросеть: что показали, то и возвращает, а дыру красит
struct Fake {
    std::vector<FillSheet> seen;
    int calls = 0;
    bool keep = false;                                     // дыру не красит
    FillNet net() { return [this](const std::vector<FillSheet> &in) {
        ++calls;
        seen = in;
        std::vector<std::vector<float>> r;
        for (const FillSheet &s : in) { r.push_back(s.rgb); if (!keep) for (std::size_t i = 0; i < s.hole.size(); ++i) if (s.hole[i] > 0) { r.back()[i] = 0; r.back()[s.hole.size() * 2 + i] = 1; } }
        return r;
    }; }
};

int main() {
    const int w = 1280, h = 720;
    const Pixels f = slope(w, h);
    CHECK(fillLess(1920, 1080) == 1 && fillLess(3840, 2160) == 2 && fillLess(2560, 1601) == 1);
    {   // Ровная полоса: внутри — ответ нейросети, запас вокруг — сам кадр
        Fake n;
        Fill fill;
        const std::vector<Erasing> all{box(1, 200, 600, 1000, 660)};
        const FillArea a = fillArea(all[0], w, h);
        CHECK(a == FillArea{198, 598, 1002, 662});
        const Pixels p = fill.patch(f, all, 0, n.net());
        CHECK(p.w == a.w() && p.h == a.h() && n.seen.size() == 3 && n.calls == 1 && !fill.reused());
        double worst = 0;
        bool same = true;
        for (int y = a.y0; y < a.y1; ++y) for (int x = a.x0; x < a.x1; ++x) {
            const std::uint32_t v = p.data[std::size_t(y - a.y0) * std::size_t(p.w) + std::size_t(x - a.x0)];
            if (x < 200 || x >= 1000 || y < 600 || y >= 660) same = same && v == f.data[std::size_t(y) * w + std::size_t(x)];
            else if (x > 203 && x < 996 && y > 603 && y < 656) worst = std::max({worst, red(v), 1 - blue(v)});
        }
        CHECK(same && worst < .01);
        // Дыра соседней части видна и в этой: иначе буквы оттуда вернулись бы
        CHECK(n.seen[1].hole[std::size_t(420) * 512 + 2] == 1 && n.seen[1].hole[std::size_t(420) * 512 + 509] == 1 && n.seen[1].hole[std::size_t(20) * 512 + 256] == 0);
    }
    {   // Нейросеть вернула то же самое — швов между частями нет
        Fake n;
        n.keep = true;
        Fill fill;
        for (const Erasing &e : {box(1, 100, 300, 1200, 360), box(1, 600, 10, 660, 700)}) {
            const FillArea a = fillArea(e, w, h);
            const Pixels p = fill.patch(f, {e}, 0, n.net());
            double worst = 0;
            for (int y = a.y0; y < a.y1; ++y) for (int x = a.x0; x < a.x1; ++x) worst = std::max(worst, std::abs(red(p.data[std::size_t(y - a.y0) * std::size_t(p.w) + std::size_t(x - a.x0)]) - red(f.data[std::size_t(y) * w + std::size_t(x)])));
            CHECK(n.seen.size() == (a.w() > a.h() ? 3u : 2u) && worst < .004);
        }
    }
    {   // Соседняя надпись рядом — тоже дыра, далёкая — нет; маска у края и за краем
        Fake n;
        Fill fill;
        const Erasing a = box(1, 500, 600, 700, 640), b = box(2, 500, 550, 700, 590), away = box(3, 10, 10, 60, 40);
        fill.patch(f, {a}, 0, n.net());
        const auto one = n.seen[0].hole;
        fill.patch(f, {a, away}, 0, n.net());
        CHECK(n.seen[0].hole == one);
        fill.patch(f, {a, b}, 0, n.net());
        CHECK(n.seen[0].hole != one);
        CHECK(fillCode("v", {a}, 0, w, h) == fillCode("v", {a, away}, 0, w, h) && fillCode("v", {a}, 0, w, h) != fillCode("v", {a, b}, 0, w, h) && fillCode("v", {a}, 0, w, h) != fillCode("u", {a}, 0, w, h));
        CHECK(fillCode("v", {a}, 0, w, h) != fillCode("v", {box(1, 500, 600, 700, 641)}, 0, w, h) && fillCode("v", {a}, 0, w, h) != fillCode("v", {box(1, 500, 600, 700, 640, 9)}, 0, w, h) && fillCode("", {a}, 0, w, h).empty());
        const Erasing side = box(1, -50, 680, 80, 800), out = box(1, 1300, 0, 1400, 50);
        const Pixels p = fill.patch(f, {side}, 0, n.net());
        CHECK(p.w == 82 && p.h == 42 && !fillArea(out, w, h) && fill.patch(f, {out}, 0, n.net()).data.empty() && fillCode("v", {out}, 0, w, h).empty());
    }
    {   // Кадры подряд: почти та же картинка — прошлый кусок; въехало что-то яркое, сдвинулась маска — новый
        Fake n;
        Fill fill;
        const std::vector<Erasing> all{box(1, 500, 600, 700, 640)};
        fill.patch(f, all, 0, n.net(), true);
        Pixels g = f;
        for (auto &v : g.data) v = dot(red(v) + .004, .5, .5);
        for (std::size_t i = 0; i < g.data.size(); ++i) g.data[i] = (g.data[i] & 1023) | (f.data[i] & ~1023u);
        fill.patch(g, all, 0, n.net(), true);
        CHECK(fill.reused() && n.calls == 1);
        fill.patch(g, all, 0, n.net());
        CHECK(!fill.reused() && n.calls == 2);
        for (int y = 590; y < 600; ++y) for (int x = 500; x < 530; ++x) g.data[std::size_t(y) * w + std::size_t(x)] = dot(1, 1, 1);
        fill.patch(g, all, 0, n.net(), true);
        CHECK(!fill.reused() && n.calls == 3);
        fill.patch(g, {box(1, 501, 600, 701, 640)}, 0, n.net(), true);
        CHECK(!fill.reused() && n.calls == 4);
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 5; ++i) fill.patch(f, {box(1, 200, 600, 1000, 660)}, 0, n.net());
        std::printf("подготовка и сборка куска 800 × 60: %.1f мс\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 5);
    }
    {   // Код видео под маской: чужие дорожки, надписи и сами маски на него не влияют
        Project p;
        ProjectSettings set;
        set.id = Id::make(); set.width = w; set.height = h;
        p.put(set);
        std::vector<std::shared_ptr<const Track>> lanes;
        for (int i = 1; i <= 2; ++i) { Track t; t.id = Id::make(); t.type = int(TrackType::Video); t.order = 3 - i; p.put(t); lanes.push_back(p.get<Track>(t.id)); }
        const auto clip = [&](const Track &t, const char *path) {
            Media m; m.id = Id::make(); m.type = int(MediaType::Video); m.path = path; m.duration = 100 * kFlicks;
            Clip c; c.id = Id::make(); c.track = t.id; c.media = m.id; c.length = 10 * kFlicks;
            p.put(m); p.put(c);
        };
        const Stamp stamp = [](const std::string &s) { return s + "!"; };
        clip(*lanes[0], "a.mp4");
        const Grid g(p);
        const double mid = (lanes[0]->order + lanes[1]->order) / 2;
        const std::string one = videoCode(p, 5, g, stamp, mid);
        clip(*lanes[1], "b.mp4");
        addMask(p, {MaskForm::Rect, {.1, .1}, {.4, .4}, {}}, 0);
        CHECK(!one.empty() && videoCode(p, 5, g, stamp, mid) == one && videoCode(p, 5, g, stamp, -1e300) != one && videoCode(p, 6, g, stamp, mid) != one && videoCode(p, 5, g, stamp, 1e300).empty());
        { Project signed_ = p; ProjectSettings own = *signed_.settings(); own.mark = Json(Json::Object()); signed_.put(std::move(own)); CHECK(videoUnder(signed_, mid).settings()->mark.isNull()); }
        const Project u = videoUnder(p, mid);
        CHECK(u.table(Kind::Clip).size() == 1 && u.table(Kind::Mask).size() == 0 && videoUnder(p, -1e300).table(Kind::Clip).size() == 2);
    }
    {   // Сколько считать: по длине, по отрезку, внутри составного; выключенная и размытие не в счёт
        Project p;
        Track t; t.id = Id::make(); t.type = int(TrackType::Video); p.put(t);
        Media m; m.id = Id::make(); m.type = int(MediaType::Video); m.path = "a.mp4"; m.duration = 100 * kFlicks; p.put(m);
        Clip c; c.id = Id::make(); c.track = t.id; c.media = m.id; c.length = 10 * kFlicks; p.put(c);
        const auto s = p.settings();
        const double fps = double(s->fpsNum) / s->fpsDen;
        const Id id = addMask(p, {MaskForm::Rect, {.45, .45}, {.55, .55}, {}}, 0);
        Mask k = *p.get<Mask>(id); k.start = 0; k.end = 4 * kFlicks; p.put(k);
        CHECK(eraseWork(p, 0, 10 * kFlicks) == 0);
        changeMask(p, id, [](MaskLook &l) { l.way = MaskWay::Erase; });
        CHECK(std::abs(eraseWork(p, 0, 10 * kFlicks) - 4 * fps) <= 1 && std::abs(eraseWork(p, 3 * kFlicks, 10 * kFlicks) - fps) <= 1 && eraseWork(p, 5 * kFlicks, 10 * kFlicks) == 0);
        const Compounded in = compound(p, {c.id, id}, "Составной");
        CHECK(in.clip && std::abs(eraseWork(in.project, 0, 10 * kFlicks) - 4 * fps) <= 2 && eraseWork(in.project, 6 * kFlicks, 9 * kFlicks) == 0);
        changeMask(p, id, [](MaskLook &l) { l.on = false; });
        CHECK(eraseWork(p, 0, 10 * kFlicks) == 0);
    }
    std::printf("«Стереть»: проверок %d, не прошло %d\n", total, failed);
    return failed != 0;
}
