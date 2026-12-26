// Слежение «По форме» без нейросети: контур, запись формы, форма между ключами, точки, вставка найденного.
#include "follow.h"
#include "formline.h"
#include "keyrules.h"
#include "montage.h"
#include "picturecode.h"
#include <chrono>
#include <cmath>
#include <cstdio>

using namespace core;
static int total = 0, failed = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
static std::int64_t sec(double s) { return std::int64_t(std::llround(s * double(kFlicks))); }
static bool near_(double a, double b, double by = 1e-3) { return std::abs(a - b) <= by; }
static constexpr double kWide = 16. / 9;

static Project project() {
    Project p;
    ProjectSettings s; s.fpsNum = 25; s.fpsDen = 1; p.put(s);
    const Id video = addTrack(p, TrackType::Video, "Видео", true);
    Media m; m.id = {3, 1}; m.path = "a.mp4"; m.duration = sec(20); p.put(m);
    Clip c; c.id = {4, 1}; c.track = video; c.media = m.id; c.length = sec(10); p.put(c);
    return p;
}
static Id mask(Project &p, MaskForm f = MaskForm::Rect, double at = 0) { return addMask(p, {f, {.25, .25}, {.75, .75}, {}}, sec(at)); }
static std::string code(const Project &p, double at) { const Grid g(p); return core::pictureCode(p, g.nearest(sec(at)), g, [](const std::string &x) { return x; }); }
static std::vector<Spot> tri(double x, double y, double s = .2) { return {{x, y}, {x + s, y + s}, {x, y + s}}; }
static MaskBox box(const Project &p, const Id &id, double at) { const auto m = p.get<Mask>(id); return maskBox(*m, lookOf(*m), sec(at), 1920, 1080); }

static std::vector<Spot> line(int n, const std::function<double(double, double)> &f) {
    std::vector<float> v(std::size_t(n) * std::size_t(n));
    for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) v[std::size_t(y * n + x)] = float(f((x + .5) / n, (y + .5) / n));
    return formLine(v.data(), n, n, kWide);
}
static void lines() {
    constexpr double pi = 3.14159265358979;
    const auto disc = [](double cx, double cy, double r) { return [=](double x, double y) { return (r - std::hypot(x - cx, y - cy)) * 100; }; };
    const auto a = line(256, disc(.4, .5, .2));
    CHECK(a.size() >= 12 && a.size() <= kFormMost && near_(formArea(a), pi * .04, .002));
    double worst = 0;
    for (const Spot &s : a) worst = std::max(worst, std::abs(std::hypot(s.x - .4, s.y - .5) - .2));
    CHECK(worst < .001);                                   // точнее точки ответа (1/256)
    // Самая большая часть; дыра не хранится
    const auto two = line(256, [&](double x, double y) { return std::max(disc(.3, .5, .2)(x, y), disc(.8, .5, .05)(x, y)); });
    CHECK(near_(formArea(two), pi * .04, .002));
    const auto ring = line(256, [&](double x, double y) { return std::min(disc(.5, .5, .3)(x, y), -disc(.5, .5, .1)(x, y)); });
    CHECK(near_(formArea(ring), pi * .09, .003));
    // У края кадра — ровно по краю; весь кадр — четыре угла
    const auto edge = line(256, disc(0, .5, .2));
    CHECK(near_(formArea(edge), pi * .02, .002) && std::any_of(edge.begin(), edge.end(), [](const Spot &s) { return s.x == 0; }));
    CHECK(near_(formArea(line(64, [](double, double) { return 1.; })), 1, 1e-9) && line(64, [](double, double) { return 1.; }).size() == 4);
    CHECK(line(64, [](double, double) { return -1024.; }).empty());
    CHECK(line(256, disc(.5, .5, .003)).empty());          // меньше 16 точек кадра 960
    // Рваный край — не больше девяноста точек; касание углами не роняет
    const auto star = line(256, [&](double x, double y) { const double t = std::atan2(y - .5, x - .5); return (.3 + .08 * std::sin(41 * t) - std::hypot(x - .5, y - .5)) * 100; });
    CHECK(star.size() >= 30 && star.size() <= kFormMost);
    const auto chess = line(64, [](double x, double y) { return (int(x * 64) + int(y * 64)) % 2 ? 1. : -1.; });
    CHECK(chess.size() <= kFormMost);
    const auto from = std::chrono::steady_clock::now();
    for (int i = 0; i < 20; ++i) line(256, disc(.4, .5, .2));
    std::printf("  контур: %.2f мс\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count() / 20);
    // Запись
    const auto back = unpackForm(packForm(a));
    CHECK(back.size() == a.size());
    for (std::size_t i = 0; i < back.size(); ++i) if (!near_(back[i].x, a[i].x, 1.3e-4) || !near_(back[i].y, a[i].y, 1.3e-4)) { CHECK(false); break; }
    CHECK(packForm(back) == packForm(a) && unpackForm("abc").empty() && unpackForm("AAAAAAAAAAA*").empty() && unpackForm("").empty());
}

static void forms() {
    Project p = project();
    const Id id = mask(p, MaskForm::Oval);
    std::vector<FormAt> f;
    for (int i = 25; i <= 50; ++i) if (i != 40) f.push_back({i, tri(.1 + i * .01, .3)});
    CHECK(putForms(p, id, f, 25) == 25);
    auto m = p.get<Mask>(id);
    CHECK(formed(*m) && keyFrames(p, *m).size() == 26);     // и ключ в начале — со старым местом
    CHECK(near_(box(p, id, 0).cx, 960) && near_(box(p, id, 1).cx, (.35 + .1) * 1920, .1) && near_(box(p, id, 2).cx, (.6 + .1) * 1920, .1) && near_(box(p, id, 2).w, .2 * 1920, .1));
    CHECK(lookAt(*m, sec(1)).points.size() == 3 && lookAt(*m, sec(0)).points.size() == 72 && lookAt(*m, sec(.4)).points.size() == 72 && lookAt(*m, sec(.6)).points.size() == 3);
    CHECK(keyedSettings(*m).back().name == "form" && !m->keys.find("turn"));
    const auto seen = masksAt(p, sec(1));
    CHECK(seen.size() == 1 && seen[0].look.form == MaskForm::Poly && seen[0].look.points.size() == 3);
    // Чтение назад — то же самое; кадр кэша у соседних форм разный
    CHECK(Keys::parse(m->keys.json()) == m->keys);
    CHECK(code(p, 1) != code(p, 1.04));
    Project still = project();                             // рамка та же, форма другая
    const Id b = mask(still);
    putForms(still, b, {{0, {{.2, .2}, {.4, .4}, {.2, .4}}}, {1, {{.4, .2}, {.4, .4}, {.2, .4}}}}, 0);
    CHECK(near_(box(still, b, 0).cx, box(still, b, .04).cx) && code(still, 0) != code(still, .04));
    // Углов по отдельности у такой маски нет
    Project q = p;
    freeCorners(q, id);
    CHECK(!lookOf(*q.get<Mask>(id)).corners && formed(*q.get<Mask>(id)));
    // Второй проход меняет только свой отрезок
    q = p;
    CHECK(putForms(q, id, {{30, tri(.7, .7)}, {31, tri(.7, .7)}}, 30) == 2);
    CHECK(near_(box(q, id, 1.2).cx, .8 * 1920, .1) && near_(box(q, id, 1.12).cx, box(p, id, 1.12).cx) && near_(box(q, id, 1.28).cx, box(p, id, 1.28).cx) && keyFrames(q, *q.get<Mask>(id)).size() == 26);
    // Карандаш за рамкой: форма каждого ключа остаётся на месте кадра
    q = p;
    const auto at = [](const Project &x, const Id &i, double t, std::size_t k) { const auto n = x.get<Mask>(i); const MaskLook l = lookAt(*n, sec(t)); return onMask(box(x, i, t), l.mesh, l.points[k].x, l.points[k].y); };
    const Spot before = at(p, id, 1.4, 1);
    CHECK(penMask(q, id, sec(1), {{100, 100}}, 20, false) == Penned::Yes);
    const Spot after = at(q, id, 1.4, 1);
    CHECK(near_(before.x, after.x, .6) && near_(before.y, after.y, .6));
    // «Убрать все»: форма и место этого кадра
    q = p;
    dropMaskKeys(q, id, sec(1));
    CHECK(q.get<Mask>(id)->keys.empty() && lookOf(*q.get<Mask>(id)).points.size() == 3 && near_(box(q, id, 0).cx, box(p, id, 1).cx, .1));
    q = p;
    CHECK(keyHere(q, id, sec(1.6)) && keyMark(q, *q.get<Mask>(id), "form", sec(1.6)) == KeyMark::Here);
    dropKeysAt(q, id, sec(1.6));
    CHECK(keyMark(q, *q.get<Mask>(id), "form", sec(1.6)) != KeyMark::Here);
    // Одна форма: без ключей маска просто становится такой, с ключами — ключ
    q = project();
    const Id one = mask(q);
    CHECK(putForm(q, one, {10, tri(.5, .5)}) && q.get<Mask>(one)->keys.empty() && lookOf(*q.get<Mask>(one)).points.size() == 3 && near_(box(q, one, 0).cx, .6 * 1920, .1));
    q = p;
    CHECK(putForm(q, id, {40, tri(.05, .05)}) && near_(box(q, id, 1.6).cx, .15 * 1920, .1));
    // Углы по отдельности слежение выключает; запертая не меняется; мимо маски — ничего
    q = project();
    const Id c = mask(q);
    freeCorners(q, c);
    CHECK(putForms(q, c, {{0, tri(.1, .1)}, {1, tri(.2, .1)}}, 0) == 2 && !lookOf(*q.get<Mask>(c)).corners && keyFrames(q, *q.get<Mask>(c)).size() == 2);
    CHECK(putForms(q, c, {{200, tri(.1, .1)}}, 0) == 0);
    Track t = *q.get<Track>(q.get<Mask>(c)->track);
    t.locked = true;
    q.put(t);
    CHECK(putForms(q, c, {{0, tri(.4, .1)}}, 0) == 0);
}

static void led() {                                        // маска едет за другой: на экране — там, где нашли
    Project p = project();
    const Id lead = mask(p), id = mask(p);
    CHECK(bindTo(p, {id}, lead, 0));
    Project q = p;
    placeMask(q, lead, "place", {{.5, .5}, {}}, 0, true);
    placeMask(q, lead, "place", {{.7, .6}, {}}, sec(1), true);
    placeMask(q, lead, "turn", {{0}, {}}, 0, true);
    placeMask(q, lead, "turn", {{30}, {}}, sec(1), true);
    placeMask(q, lead, "size", {{.5, .5}, {}}, 0, true);
    placeMask(q, lead, "size", {{.25, .25}, {}}, sec(1), true);
    const auto want = tri(.3, .4);
    CHECK(putForms(q, id, {{25, want}, {26, want}}, 0) == 2);
    const auto m = q.get<Mask>(id);
    const MaskLook l = lookAt(*m, sec(1));
    const MaskBox b = carried(maskBox(*m, l, sec(1), 1920, 1080), rideNow(q, m->bind, sec(1)));
    for (std::size_t i = 0; i < 3; ++i) { const Spot s = onMask(b, l.mesh, l.points[i].x, l.points[i].y); CHECK(near_(s.x, want[i].x * 1920, 1) && near_(s.y, want[i].y * 1080, 1)); }
}

static void hints() {
    Project p = project();
    const Id id = mask(p, MaskForm::Rect, 1);
    auto s = followStart(p, id, sec(1));
    CHECK(s && near_(s->from.x, .25) && near_(s->to.y, .75) && s->dots.empty());
    putHint(p, id, sec(2), .5, .5, true);
    putHint(p, id, sec(2), .8, .5, true);
    putHint(p, id, sec(2), .3, .3, false);
    auto l = lookOf(*p.get<Mask>(id));
    CHECK(l.hints && l.hints->dots.size() == 3 && l.hints->at == sec(1));
    s = followStart(p, id, sec(2));
    CHECK(s && s->dots.size() == 3 && near_(s->to.x, .83) && near_(s->from.x, .25));      // «это он» снаружи — рамка шире
    CHECK(followStart(p, id, sec(1.5))->dots.empty());     // с другого кадра — только по рамке
    putHint(p, id, sec(2), .805, .51, false);              // щелчок по точке убирает её
    CHECK(lookOf(*p.get<Mask>(id)).hints->dots.size() == 2);
    // Подрезка начала и перенос: точки на своём кадре; разрез: у той половины, где кадр
    Project q = p;
    shiftEdge(q, id, true, sec(.5));
    CHECK(hintsHere(q, *q.get<Mask>(id), *lookOf(*q.get<Mask>(id)).hints, sec(2)));
    q = p;
    const auto halves = [&](double at) {
        Project x = p;
        Mask left = *x.get<Mask>(id), right = left;
        right.id = Id::make();
        left.end = right.start = sec(at);
        shiftHints(right, sec(at) - left.start);
        x.put(left);
        x.put(right);
        shareHints(x, id, right.id);
        return std::pair(bool(lookOf(*x.get<Mask>(id)).hints), bool(lookOf(*x.get<Mask>(right.id)).hints));
    };
    CHECK(halves(3) == std::pair(true, false) && halves(1.5) == std::pair(false, true));
    // Точки не картинка: кадр в кэше остаётся
    CHECK(!code(p, 2).empty() && code(p, 2) == [&] { Project x = p; dropHints(x, id); return code(x, 2); }());
    putHint(p, id, sec(3), .4, .4, true);                  // другой кадр — заново
    CHECK(lookOf(*p.get<Mask>(id)).hints->dots.size() == 1);
    putHint(p, id, sec(3), .4, .4, true);
    CHECK(!lookOf(*p.get<Mask>(id)).hints);
    placeMask(p, id, "place", {{3, 3}, {}}, sec(1));
    CHECK(!followStart(p, id, sec(1)));
}

static void codes() {
    Project p = project();
    const Id id = mask(p);
    const std::string was = followCode(p, id);
    Project q = p;
    changeMask(q, id, [](MaskLook &l) { l.strength = 77; l.way = MaskWay::Color; l.soft = 9; l.hints = Hints{0, {}, {}, {{.5, .5, true}}}; });
    CHECK(!was.empty() && followCode(q, id) == was);       // способ, сила и край слежению не мешают
    q = p;
    placeMask(q, id, "place", {{.4, .4}, {}}, 0);
    CHECK(followCode(q, id) != was);
    q = p;
    Clip c = *q.get<Clip>({4, 1});
    c.in = sec(1);
    q.put(c);
    CHECK(followCode(q, id) != was);
    q = p;
    q.erase<Mask>(id);
    CHECK(followCode(q, id).empty());
}

static void ways() {                                       // видео под маской и куда идти
    Project p = project();
    const Id id = mask(p, MaskForm::Rect, 1);              // с 1-й секунды по 4-ю
    const auto m = p.get<Mask>(id);
    const double order = p.get<Track>(m->track)->order;
    const auto shape = [](const Id &) { return 16. / 9; };
    const auto under = clipUnder(p, sec(2), order, {.4, .4}, {.4, .4}, shape);
    CHECK(under && under->id == Id{4, 1});
    CHECK(!clipUnder(p, sec(11), order, {.4, .4}, {.4, .4}, shape) && !clipUnder(p, sec(2), order, {.4, .4}, {.4, .4}, [](const Id &) { return 0.; }));
    CHECK(!clipUnder(p, sec(2), order, {.05, .2}, {.1, .8}, [](const Id &) { return 9. / 16; }) && clipUnder(p, sec(2), order, {.05, .2}, {.4, .8}, [](const Id &) { return 9. / 16; }));      // чёрные поля — не видео
    if (!under) return;
    const FollowWay f = followWay(p, *m, *under, sec(2), false), b = followWay(p, *m, *under, sec(2), true);
    CHECK(f.from == 50 && f.to == 99 && b.from == 50 && b.to == 25);
    CHECK(followWay(p, *m, *under, sec(3.96), false).to == 99 && followWay(p, *m, *under, sec(1), true).to == 25);
    Clip c = *under;
    c.length = sec(3);
    CHECK(followWay(p, *m, c, sec(2), false).to == 74);
    const Project s = followStage(p, order);
    CHECK(s.settings()->width == 1024 && s.settings()->height == 576 && !s.table(Kind::Mask).size() && s.table(Kind::Clip).size() == 1);
}

int main() {
    ways();
    lines();
    forms();
    led();
    hints();
    codes();
    std::printf("Слежение по форме: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
