// «Стереть», «Хорошо»: группы масок, куски, отпечатки, участок для нейросети и полка готовых кусков
#include "paintgroups.h"
#include "paintshelf.h"
#include "compound.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
using namespace core;

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
static std::int64_t sec(double s) { return std::int64_t(std::llround(s * double(kFlicks))); }
static const Stamp stamp = [](const std::string &) { return std::string("1"); };
static double ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

static Project film(int w = 1280, int h = 720) {
    Project p;
    ProjectSettings s = *p.settings();
    s.width = w; s.height = h; s.fpsNum = 25; s.fpsDen = 1;
    p.put(s);
    Track t;
    t.id = {1, 1};
    t.order = 5;
    p.put(t);
    Media m;
    m.id = {2, 1};
    m.path = "a.mp4";
    m.duration = sec(1000);
    p.put(m);
    return p;
}
static Id clip(Project &p, double from, double length, Id track = {1, 1}, double in = 0) {
    static std::uint64_t n = 0;
    Clip c;
    c.id = {3, ++n};
    c.track = track;
    c.media = {2, 1};
    c.start = sec(from);
    c.length = sec(length);
    c.in = sec(in);
    p.put(c);
    return c.id;
}
static Id mask(Project &p, double from, double to, Spot a, Spot b, int quality = 1) {
    const Id id = addMask(p, {MaskForm::Rect, a, b, {}}, sec(from));
    changeMask(p, id, [&](MaskLook &l) { l.way = MaskWay::Erase; l.quality = quality; });
    Mask m = *p.get<Mask>(id);
    m.start = sec(from);
    m.end = sec(to);
    p.put(m);
    return id;
}
static PaintPlan plan(const Project &p) { return PaintPlan(p, Grid(p), stamp); }

static void groups() {
    Project p = film();
    clip(p, 0, 10);
    const Id a = mask(p, 1, 3, {.1, .8}, {.4, .9});
    { const PaintPlan x = plan(p); CHECK(x.groups().size() == 1 && x.groups()[0].from == 25 && x.groups()[0].to == 75 && x.groups()[0].parts.size() == 1); }
    // Рядом и по времени вместе — одна группа; далеко, порознь по времени и «Быстро» — нет
    const Id b = mask(p, 2, 6, {.42, .8}, {.6, .9});
    const Id c = mask(p, 5, 7, {.6, .8}, {.8, .9});
    const Id far_ = mask(p, 1, 3, {.8, .05}, {.95, .15});
    const Id fast = mask(p, 1, 3, {.2, .7}, {.4, .8}, 0);
    {
        const PaintPlan x = plan(p);
        CHECK(x.groups().size() == 2);
        const auto w = x.at(a, 50), v = x.at(c, 150), z = x.at(far_, 50);
        CHECK(w && v && z && w->group == v->group && w->group != z->group && !x.at(fast, 50) && !x.at(a, 80) && !x.at(a, 24));
        const PaintGroup &g = x.groups()[std::size_t(w->group)];
        CHECK(g.from == 25 && g.to == 175 && g.masks.size() == 3 && g.parts.size() == 2);
        CHECK(g.w % 8 == 0 && g.h % 8 == 0 && g.w >= g.picW && g.picW == g.area.w() && g.area.h() >= 128 && g.area.x1 <= 1280 && g.area.y1 <= 720 && g.kept.x0 > g.area.x0);
        // На перекрытии — два куска, доли вместе — единица
        const auto lap = x.at(b, 25 + 75);
        CHECK(lap && lap->parts.size() == 2 && lap->parts[0].part == 0 && lap->parts[1].part == 1 && std::abs(lap->parts[0].share + lap->parts[1].share - 1) < 1e-9);
        CHECK(x.at(b, 25 + 69)->parts.size() == 1 && x.at(b, 25 + 80)->parts.size() == 1 && x.at(b, 25 + 80)->parts[0].part == 1);
    }
    // Стык клипов делит маску
    Project q = film();
    clip(q, 0, 2);
    clip(q, 2, 3, {1, 1}, 50);
    const Id s = mask(q, 1, 5.5, {.1, .8}, {.4, .9});
    {
        const PaintPlan x = plan(q);
        CHECK(x.groups().size() == 2 && x.at(s, 49)->group != x.at(s, 50)->group && x.at(s, 124) && !x.at(s, 125));       // дальше видео нет
    }
    // Видео на дорожке выше маски не считается, на дорожке ниже верхней — тоже ничего не делит
    Track t;
    t.id = {1, 2}; t.order = -5;
    q.put(t);
    clip(q, 1.5, 1, t.id);
    t.id = {1, 3}; t.order = 9;
    q.put(t);
    clip(q, 1.2, .5, t.id);
    CHECK(plan(q).groups().size() == 2);
    // Два кадра — слишком мало
    Project z = film();
    clip(z, 0, 2);
    mask(z, 1, 1.08, {.1, .8}, {.4, .9});
    CHECK(plan(z).groups().empty());
    // Выключенная, скрытая, другой способ
    Project o = p;
    for (const Id &id : {a, b, c}) changeMask(o, id, [](MaskLook &l) { l.on = false; });
    changeMask(o, far_, [](MaskLook &l) { l.way = MaskWay::Blur; });
    CHECK(plan(o).groups().empty());
    // Длинная полоса целиком не теряет чёткости, огромный участок уменьшается
    Project big = film(1920, 1080);
    clip(big, 0, 10);
    const Id strip = mask(big, 0, 4, {.2, .85}, {.8, .95});
    { const PaintPlan x = plan(big); const auto &g = x.groups()[0]; CHECK(g.picW == g.area.w() && g.w * g.h <= kPaintDots * 1.05); }
    changeMask(big, strip, [](MaskLook &l) { l.middle = {.5, .5}; l.size = {.9, .9}; });
    { const PaintPlan x = plan(big); const auto &g = x.groups()[0]; CHECK(g.picW < g.area.w() && g.w * g.h <= kPaintDots * 1.05 && g.w % 8 == 0 && g.h % 8 == 0); }
}

static void codes() {
    Project p = film();
    const Id c = clip(p, 0, 20);
    const Id a = mask(p, 1, 9, {.1, .8}, {.4, .9});
    const PaintPlan x = plan(p);
    CHECK(x.groups()[0].parts.size() == 3);
    const std::vector<std::string> was{x.code(0, 0), x.code(0, 1), x.code(0, 2)};
    CHECK(was[0].size() == 32 && was[0] != was[1] && was[1] != was[2] && plan(p).code(0, 1) == was[1]);
    // Имя и сила — не правка; мягкий край и форма — правка
    Project q = p;
    changeMask(q, a, [](MaskLook &l) { l.text = "имя"; l.strength = 90; l.color = "#112233"; });
    CHECK(plan(q).code(0, 0) == was[0]);
    changeMask(q, a, [](MaskLook &l) { l.soft = 20; });
    CHECK(plan(q).code(0, 0) != was[0]);
    // Обрезали конец: первые куски прежние
    q = p;
    { Mask m = *q.get<Mask>(a); m.end = sec(8); q.put(m); }
    { const PaintPlan y = plan(q); CHECK(y.code(0, 0) == was[0] && y.code(0, 1) == was[1] && y.code(0, 2) != was[2]); }
    // Ролик целиком сдвинули — всё готово
    q = p;
    { Clip k = *q.get<Clip>(c); k.start = sec(2); q.put(k); Mask m = *q.get<Mask>(a); m.start += sec(2); m.end += sec(2); q.put(m); }
    CHECK(plan(q).code(0, 0) == was[0] && plan(q).code(0, 2) == was[2]);
    // Клип под маской сдвинули сам
    q = p;
    { Clip k = *q.get<Clip>(c); k.in = sec(1); q.put(k); }
    CHECK(plan(q).code(0, 0) != was[0]);
    // Надпись под маской ничего не меняет: берётся только видео
    CHECK(PaintPlan(p, Grid(p), [](const std::string &) { return std::string(); }).code(0, 0).empty());
    // Ключ в конце меняет только последний кусок
    q = p;
    placeMask(q, a, "place", {{.25, .85}, {}}, sec(1), true);
    Project r = q;
    placeMask(r, a, "place", {{.25, .85}, {}}, sec(7.5), true);
    placeMask(r, a, "place", {{.26, .85}, {}}, sec(8.5), true);
    CHECK(plan(q).groups()[0].masks[0].moves);
    // Код картинки знает о куске: соседний кадр куска сменился — сменилась и картинка
    const Grid g(p);
    PaintPlans one(g, stamp), two(g, stamp);
    Project s = p;
    Mask m = *s.get<Mask>(a);
    m.end = sec(3);
    s.put(m);
    CHECK(pictureCode(p, 30, g, stamp, &one) != pictureCode(s, 30, g, stamp, &two) && pictureCode(p, 30, g, stamp) == pictureCode(s, 30, g, stamp));
    CHECK(pictureCode(p, 30, g, stamp, &one) == pictureCode(p, 30, g, stamp, &one));
    Project fast = p;
    {   // «Максимум»: отдельно от «Хорошо», свой отпечаток кадра
        Project most = p;
        changeMask(most, a, [](MaskLook &l) { l.quality = 2; });
        const PaintPlan mine = plan(most);
        const auto spot = mine.at(a, 30);
        CHECK(spot && mine.groups()[std::size_t(spot->group)].best && !plan(p).groups()[0].best && mine.groups()[std::size_t(spot->group)].parts.back().size() >= kRefineFrames);
        PaintPlans three(g, stamp);
        CHECK(PaintPlan::bestCode("ab") != "ab" && PaintPlan::bestCode("ab").size() == 32 && PaintPlan::bestCode("").empty() && pictureCode(most, 30, g, stamp, &three) != pictureCode(p, 30, g, stamp, &one));
    }
    changeMask(fast, a, [](MaskLook &l) { l.quality = 0; });
    CHECK(pictureCode(fast, 30, g, stamp) != pictureCode(p, 30, g, stamp));
}

static void sheets() {
    Project p = film(640, 360);
    clip(p, 0, 10);
    const Id a = mask(p, 0, 2, {.25, .5}, {.5, .6});
    const PaintPlan x = plan(p);
    const PaintGroup &g = x.groups()[0];
    Pixels f;
    f.w = 640; f.h = 360;
    for (int y = 0; y < 360; ++y) for (int i = 0; i < 640; ++i) f.data.push_back(std::uint32_t(i) | std::uint32_t(y) << 10 | 3u << 30);
    const Pixels s = x.sheet(0, f);
    CHECK(s.w == g.w && s.h == g.h && s.data[0] == f.data[std::size_t(g.area.y0) * 640 + std::size_t(g.area.x0)]);
    const Hole h = x.hole(0, 10);
    const auto at = [&](int i, int y) { return h[std::size_t(y - g.area.y0) * std::size_t(g.w) + std::size_t(i - g.area.x0)]; };
    CHECK(at(200, 200) == 1 && at(161, 181) == 1 && at(155, 200) == 0 && at(200, 222) == 0);
    Pixels blue = s;
    for (auto &v : blue.data) v = 1023u << 20 | 3u << 30;
    const Pixels b = x.back(0, 10, blue);
    const auto got = [&](int i, int y) { return b.data[std::size_t(y - g.kept.y0) * std::size_t(b.w) + std::size_t(i - g.kept.x0)]; };
    CHECK(b.w == g.kept.w() && b.h == g.kept.h() && got(200, 200) == (1023u << 20 | 3u << 30) && got(157, 200) == (1023u << 20 | 3u << 30) && got(g.kept.x0, g.kept.y0) == 3u << 30);
    // Уменьшенный участок возвращается в размер кадра
    Project q = film(1920, 1080);
    clip(q, 0, 10);
    mask(q, 0, 2, {.05, .05}, {.95, .95});
    const PaintPlan y = plan(q);
    Pixels all;
    all.w = 1920; all.h = 1080;
    all.data.assign(1920u * 1080u, 500u | 3u << 30);
    const Pixels small_ = y.sheet(0, all), full = y.back(0, 5, small_);
    CHECK(small_.w == y.groups()[0].w && full.w == y.groups()[0].kept.w() && full.data[full.data.size() / 2 + std::size_t(full.w) / 2] == (500u | 3u << 30));
    CHECK(y.hole(0, 5)[std::size_t(small_.h / 2) * std::size_t(small_.w) + std::size_t(small_.w / 2)] == 1);
    // Едущая маска на повторяющихся кадрах: дыра помнит и прежнее место
    Project m = p;
    { Clip c; m.each<Clip>([&](const Clip &k) { c = k; }); c.speedNum = 1; c.speedDen = 4; m.put(c); }
    placeMask(m, a, "place", {{.375, .55}, {}}, 0, true);
    placeMask(m, a, "place", {{.375, .55}, {}}, sec(.4), true);
    placeMask(m, a, "place", {{.7, .55}, {}}, sec(.44), true);
    const PaintPlan w = plan(m);
    CHECK(w.groups()[0].masks[0].back >= 3);
    const auto &wg = w.groups()[0];
    const Hole after = w.hole(0, 12), later = w.hole(0, 30);
    const std::size_t old = std::size_t(200 - wg.area.y0) * std::size_t(wg.w) + std::size_t(200 - wg.area.x0);
    CHECK(after[old] == 1 && later[old] == 0);
    // Смешивание
    Pixels one, two;
    one.w = two.w = 1; one.h = two.h = 1;
    one.data = {0u | 1023u << 10 | 100u << 20 | 3u << 30};
    two.data = {1023u | 0u << 10 | 300u << 20 | 3u << 30};
    CHECK(mixed(one, two, 0).data == one.data && mixed(one, two, 1).data == two.data);
    const std::uint32_t half = mixed(one, two, .5).data[0];
    CHECK((half & 1023) == 512 && (half >> 10 & 1023) == 512 && (half >> 20 & 1023) == 200 && half >> 30 == 3);
}

static void shelf() {
    const fs::path dir = fs::temp_directory_path() / fromUtf8("полка кусков"), a = dir / "a", b = dir / "b";
    std::error_code ec;
    fs::remove_all(dir, ec);
    const auto until = [](auto f) { for (const double end = ms() + 5000; ms() < end; std::this_thread::sleep_for(std::chrono::milliseconds(2))) if (f()) return true; return false; };
    std::vector<Pixels> frames(5);
    for (int i = 0; i < 5; ++i) { frames[std::size_t(i)].w = 40; frames[std::size_t(i)].h = 20; frames[std::size_t(i)].data.assign(800, std::uint32_t(i * 100) | 3u << 30); }
    const std::string code(32, 'a'), other(32, 'b'), late(32, 'c');
    const auto near_ = [](const PixelsPtr &p, int v) { return p && p->w == 40 && std::abs(int(p->data[400] & 1023) - v) <= 1; };
    {
        PaintShelf s;
        s.reserve = 0;
        CHECK(!s.put(other, frames) && s.has(other));      // папки нет — живёт в памяти
        s.want({{other, 3}});
        CHECK(until([&] { return near_(s.take({other, 3}), 300); }));
        s.setFolders({a});
        CHECK(until([&] { return !s.loading(); }) && !s.has(code) && s.has(other));
        CHECK(s.put(code, frames) && s.has(code) && fs::exists(a / fromUtf8(code + ".fill")));
        s.want({{code, 4}, {code, 0}, {late, 1}});
        CHECK(until([&] { return near_(s.take({code, 4}), 400) && near_(s.take({code, 0}), 0); }) && !s.take({late, 1}) && !s.take({other, 3}));
        CHECK(s.put(late, frames) && until([&] { return near_(s.take({late, 1}), 100); }));
        CHECK(s.sweep({}) == 0);                           // всё было в деле в этот раз
    }
    {
        PaintShelf s;
        s.setFolders({b, a});                              // только для чтения: пишется в другое место
        CHECK(until([&] { return !s.loading(); }) && s.has(code) && s.sweep({}) == 0);
        s.reserve = 0;
        CHECK(s.put(other, frames) && fs::exists(b / fromUtf8(other + ".fill")));
        s.setFolders({a});
        CHECK(until([&] { return !s.loading(); }) && !s.has(other) && s.sweep({}) == 1 && !fs::exists(a / fromUtf8(late + ".fill")) && s.has(code));
        // Испорчен — как будто его нет
        fs::resize_file(a / fromUtf8(code + ".fill"), 60, ec);
        s.want({{code, 2}});
        CHECK(until([&] { return !s.has(code); }));
        CHECK(s.put(code, frames) && until([&] { return near_(s.take({code, 2}), 200); }));
    }
    fs::remove_all(dir, ec);
}

// Час с тысячей надписей: сколько ждать
static void speed() {
    Project p = film(1920, 1080);
    for (int i = 0; i < 400; ++i) clip(p, i * 9, 9, {1, 1}, i);
    for (int i = 0; i < 1000; ++i) mask(p, i * 3.6, i * 3.6 + 3, {.2, .85}, {.8, .92});
    double t = ms();
    const PaintPlan x = plan(p);
    const double made = ms() - t;
    t = ms();
    int n = 0;
    for (std::size_t g = 0; g < x.groups().size(); ++g) for (std::size_t k = 0; k < x.groups()[g].parts.size(); ++k) n += !x.code(int(g), int(k)).empty();
    std::printf("час, 1000 масок: групп %d за %.1f мс, отпечатков %d за %.0f мс\n", int(x.groups().size()), made, n, ms() - t);
    CHECK(x.groups().size() >= 1000 && n >= 1000);
}

int main() {
    groups();
    codes();
    sheets();
    shelf();
    speed();
    std::printf("Группы «Хорошо»: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
