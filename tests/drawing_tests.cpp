// Рисунки карандашом: штрихи, фигуры, ластик, куда ложатся, мышь, таймлайн, составной клип, файл проекта.
#include "compound.h"
#include "drawing.h"
#include "lsub.h"
#include "montage.h"
#include "picturecode.h"
#include "tracks.h"
#include "tracktools.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace core;
static int total = 0, failed = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
static std::int64_t sec(double s) { return std::int64_t(std::llround(s * double(kFlicks))); }
static bool near_(double a, double b, double by = 2e-5) { return std::abs(a - b) <= by; }
static const Canvas kWide(1920, 1080), kTall(1080, 1920);

static Project project(double clip = 10) {
    Project p;
    ProjectSettings s; s.fpsNum = 25; s.fpsDen = 1; p.put(s);
    const Id video = addTrack(p, TrackType::Video, "Видео", true);
    Media m; m.id = {3, 1}; m.path = "a.mp4"; m.duration = sec(20); p.put(m);
    Clip c; c.id = {4, 1}; c.track = video; c.media = m.id; c.length = sec(clip); p.put(c);
    return p;
}
static Strokes line(double x0 = .2, double y0 = .5, double x1 = .8, double y1 = .5, double width = 10) { return {{"#ff0000", width, false, false, 0, {{x0, y0}, {x1, y1}}}}; }
static const Drawing &only(const Project &p) { static Drawing d; p.each<Drawing>([](const Drawing &x) { d = x; }); return d; }
static Track trackOf(const Project &p, const Id &d) { return *p.get<Track>(p.get<Drawing>(d)->track); }

static void shapes() {
    Stroke s = strokeOf({"#112233", 7, false}, {.1, .1, .5});
    CHECK(s.dots.size() == 1 && s.color == "#112233" && s.width == 7);
    CHECK(!addDot(s, {.1004, .1004, 1}) && s.dots.size() == 1 && addDot(s, {.1006, .1006, .33333}) && s.dots[1].press == .333);
    CHECK(near_(inkWidth(10, 1, 1080), 10, 1e-9) && near_(inkWidth(10, 0, 1080), 2.5, 1e-9) && near_(inkWidth(10, 1, 540), 5, 1e-9) && inkWidth(1, 0, 360) == .6);
    const PenStyle pen{"#ff0000", 10, true};
    CHECK(figure(Pen::Rect, {.5, .5}, {.5039, .5039}, false, pen, kWide).empty() && !figure(Pen::Rect, {.5, .5}, {.505, .504}, false, pen, kWide).empty());
    const Strokes r = figure(Pen::Rect, {.6, .6}, {.5, .3}, true, pen, kWide);      // с Shift: сторона — больший сдвиг, знак прежний
    CHECK(r.size() == 1 && r[0].dots.size() == 5 && r[0].sharp && r[0].fill && r[0].dots[0] == r[0].dots[4]);
    CHECK(near_(r[0].dots[2].y, .3) && near_((.6 - r[0].dots[2].x) * 1920, .3 * 1080, .05));
    const Strokes flat = figure(Pen::Rect, {.2, .2}, {.4, .2}, true, pen, kWide);   // нулевой сдвиг — плюс
    CHECK(flat[0].dots[2].y > .2);
    const Strokes o = figure(Pen::Oval, {.2, .2}, {.4, .6}, false, pen, kWide);
    CHECK(o[0].dots.size() == 73 && o[0].dots[0] == o[0].dots[72] && !o[0].sharp && near_(o[0].dots[0].x, .4) && near_(o[0].dots[36].x, .2) && near_(o[0].dots[18].y, .6));
    const Strokes l = figure(Pen::Line, {.2, .2}, {.5, .22}, true, pen, kWide);     // почти ровно — станет ровно, длина та же
    CHECK(l.size() == 1 && l[0].dots.size() == 2 && l[0].dots[1].y == .2 && !l[0].fill && near_((l[0].dots[1].x - .2) * 1920, std::hypot(.3 * 1920, .02 * 1080), .05));
    const Strokes d = figure(Pen::Line, {.2, .2}, {.4, .5}, true, pen, kTall);
    CHECK(near_((d[0].dots[1].x - .2) * 1080, 0, .05) || near_(std::abs(d[0].dots[1].x - .2) * 1080, std::abs(d[0].dots[1].y - .2) * 1920, .05));
    const Strokes a = figure(Pen::Arrow, {.2, .5}, {.7, .5}, false, pen, kWide);
    CHECK(a.size() == 2 && a[0].mark && a[0].mark == a[1].mark && a[1].dots.size() == 3 && a[1].dots[1] == a[0].dots[1]);
    const double wing = std::hypot((a[1].dots[0].x - .7) * 1920, (a[1].dots[0].y - .5) * 1080);
    CHECK(near_(wing, 45, .05) && near_(std::atan2(std::abs(a[1].dots[0].y - .5) * 1080, (.7 - a[1].dots[0].x) * 1920) * 180 / 3.14159265, 28, .05));
    const Strokes tiny = figure(Pen::Arrow, {.2, .5}, {.21, .5}, false, pen, kWide);
    CHECK(near_(std::hypot((tiny[1].dots[0].x - .21) * 1920, (tiny[1].dots[0].y - .5) * 1080), .45 * 19.2, .05));
}

static void eraser() {
    CHECK(eraserRadius(1) == 10 && eraserRadius(20) == 30);
    Strokes s = line();
    CHECK(!erase(s, .5, .9, 20, kWide) && s == line());
    CHECK(erase(s, .5, .5, 20, kWide) && s.size() == 2 && s[0].mark && s[0].mark == s[1].mark && s[0].color == "#ff0000" && s[0].width == 10);
    // Стёрто ровно под кружком: радиус и половина толщины, 25 точек, с точностью до шага дробления
    CHECK((.5 - s[0].dots.back().x) * 1920 >= 25 && (.5 - s[0].dots.back().x) * 1920 < 36 && (s[1].dots.front().x - .5) * 1920 >= 25 && (s[1].dots.front().x - .5) * 1920 < 36);
    Strokes f = figure(Pen::Rect, {.2, .2}, {.6, .6}, false, {"#ff0000", 10, true}, kWide);
    CHECK(!erase(f, .4, .4, 20, kWide) && f[0].fill);                      // середина заливки не держит: стирается контур
    CHECK(erase(f, .4, .2, 20, kWide) && !f[0].fill && f[0].sharp && f.size() == 2);
    Strokes dot = line(.5, .5, .502, .5);
    CHECK(erase(dot, .5, .5, 20, kWide) && dot.empty());
    Strokes two = line();
    two.push_back(line(.2, .5, .8, .5)[0]);
    erase(two, .5, .5, 20, kWide);
    CHECK(two.size() == 4 && two[0].mark == two[1].mark && two[2].mark == two[3].mark && two[0].mark != two[2].mark);
    Strokes tall = line();                                                 // высокий кадр: единица — от ширины
    erase(tall, .5, .5, 20, kTall);
    CHECK((.5 - tall[0].dots.back().x) * 1080 >= 25 && (.5 - tall[0].dots.back().x) * 1080 < 36);
    Strokes press{{"#000000", 10, false, false, 0, {{.2, .5, 0}, {.8, .5, 1}}}};
    erase(press, .5, .5, 20, kWide);
    CHECK(near_(press[0].dots.back().press, (press[0].dots.back().x - .2) / .6, .002));
}

static void places() {
    const InkBox b = inkBox(line(), kWide);
    CHECK(near_(b.left, 384 - 7, 1e-6) && near_(b.right, 1536 + 7, 1e-6) && near_(b.top, 533, 1e-6) && near_(b.bottom, 547, 1e-6) && b.holds(377, 540) && !b.holds(370, 540) && b.holds(372, 540, 6));
    Strokes s = line();
    shift(s, .1, -.1);
    CHECK(near_(s[0].dots[0].x, .3) && near_(s[0].dots[1].y, .4));
    grow(s, .3, .4, 2);
    CHECK(near_(s[0].dots[0].x, .3) && near_(s[0].dots[1].x, 1.5) && s[0].width == 20);
    grow(s, .3, .4, .001);
    CHECK(s[0].width == .5);
    const Strokes r = reframed(line(.5, .5, .6, .7), kWide, kTall);        // меньшая сторона та же — точки на тех же местах от центра
    CHECK(near_((r[0].dots[1].x - .5) * 1080, .1 * 1920, 1e-6) && near_((r[0].dots[1].y - .5) * 1920, .2 * 1080, 1e-6) && r[0].width == 10);
}

static void lands() {
    Project p = project();
    const Inked a = addStrokes(p, line(), {}, sec(2));
    CHECK(a.made && only(p).start == sec(2) && only(p).end == sec(5) && only(p).name == "Рисунок 1" && trackOf(p, a.drawing).type == int(TrackType::Drawing) && trackOf(p, a.drawing).name == "Рисунки 1");
    const Inked b = addStrokes(p, figure(Pen::Arrow, {.2, .2}, {.5, .5}, false, {}, kWide), {}, sec(3));
    const Inked c = addStrokes(p, figure(Pen::Arrow, {.2, .2}, {.5, .5}, false, {}, kWide), {}, sec(3));
    CHECK(!b.made && b.drawing == a.drawing && c.drawing == a.drawing && only(p).strokes->size() == 5 && (*only(p).strokes)[1].mark != (*only(p).strokes)[3].mark);
    CHECK(currentDrawing(p, {}, sec(5)) == Id{} && currentDrawing(p, {}, sec(4.9)) == a.drawing);      // конец не входит
    const Inked d = addStrokes(p, line(), {}, sec(8));                     // до конца клипа две секунды
    CHECK(d.made && p.get<Drawing>(d.drawing)->end == sec(10) && p.get<Drawing>(d.drawing)->name == "Рисунок 2" && p.get<Drawing>(d.drawing)->track == p.get<Drawing>(a.drawing)->track);
    Project q = project();
    CHECK(only((addStrokes(q, line(), {}, sec(9.8)), q)).end == sec(12.8));        // меньше полусекунды — всё равно три
    // Запертая и скрытая дорожки не берутся
    Track t = trackOf(p, a.drawing);
    t.locked = true;
    p.put(t);
    const Inked e = addStrokes(p, line(), a.drawing, sec(3));
    CHECK(e.made && !(e.drawing == a.drawing) && !(trackOf(p, e.drawing).id == t.id) && trackOf(p, e.drawing).order < t.order);
    CHECK(drawingsAt(p, sec(3)).size() == 2 && drawingsAt(p, sec(3))[0]->id == e.drawing);
    t.locked = false;
    p.put(t);
    CHECK(currentDrawing(p, a.drawing, sec(3)) == a.drawing && currentDrawing(p, {}, sec(3)) == e.drawing);        // выделенный главнее верхнего
    t.visible = false;
    p.put(t);
    CHECK(currentDrawing(p, a.drawing, sec(3)) == e.drawing && drawingsAt(p, sec(3)).size() == 1);
    // Под видео рисунок не виден
    t.visible = true;
    t.order = 1000;
    p.put(t);
    CHECK(!drawingSeen(p, *p.get<Drawing>(a.drawing), sec(3)) && drawingsAt(p, sec(3)).size() == 1);
    CHECK(eraseAt(p, .5, .5, 20, sec(3)) && p.get<Drawing>(e.drawing)->strokes->size() == 2 && p.get<Drawing>(a.drawing)->strokes->size() == 5);
    for (double x = .15; x < .86; x += .01) eraseAt(p, x, .5, 20, sec(3));
    CHECK(!p.get<Drawing>(e.drawing) && p.get<Drawing>(a.drawing));        // стёрли всё — рисунка нет
    CHECK(!eraseAt(p, .5, .5, 20, sec(3)));
}

static void mouse() {
    Project p = project();
    const Id low = addStrokes(p, line(.2, .2, .4, .4), {}, 0).drawing;
    Track t = trackOf(p, low); t.locked = true; p.put(t);
    const Id top = addStrokes(p, line(.3, .3, .6, .6), {}, 0).drawing;
    t.locked = false; p.put(t);
    const auto at = [&](double x, double y, const Picked &s, const Id &main) { return hitDrawing(p, s, main, 0, x * 1920, y * 1080, 12); };
    CHECK(at(.35, .35, {}, {}).drawing == top && at(.35, .35, {low}, low).drawing == low && at(.21, .21, {}, {}).drawing == low && !at(.9, .9, {}, {}).drawing);
    const Dot k = cornerOf(inkBox(*p.get<Drawing>(low)->strokes, kWide), 3);
    CHECK(hitDrawing(p, {low}, low, 0, k.x + 8, k.y - 8, 12).corner == 3 && hitDrawing(p, {}, {}, 0, k.x + 8, k.y - 8, 12).corner == -1);
    t.locked = true; p.put(t);
    CHECK(!at(.21, .21, {low}, low).drawing);
}

// Рисунок на таймлайне — как маска: порядок дорожек, разрез, перенос в составной, буфер
static void timeline() {
    Project p = project();
    const Id subs = addTrack(p, TrackType::Subs, "Субтитры"), mask = addTrack(p, TrackType::Mask, "Маски"), image = addTrack(p, TrackType::Image, "Картинки");
    const Id a = addStrokes(p, line(), {}, sec(2)).drawing;
    const double o = trackOf(p, a).order;
    CHECK(p.get<Track>(subs)->order < p.get<Track>(image)->order && p.get<Track>(image)->order < o && o < p.get<Track>(mask)->order);
    const Rows rows = rowsOf(p);
    const Bar *bar = nullptr;
    for (const auto &r : rows.rows) for (const Bar &b : r->bars) if (b.id == a) bar = &b;
    CHECK(bar && bar->look == Look::Drawing && barName(*bar) == "Рисунок 1" && barKeys(*bar) == 0 && projectEnd(p) == sec(10));
    Project q = p;
    std::vector<Id> right;
    CHECK(cutPiece(q, a, sec(3), &right) == Cut::Done && q.table(Kind::Drawing).size() == 2);
    int whole = 0;
    q.each<Drawing>([&](const Drawing &d) { whole += *d.strokes == line(); });
    CHECK(whole == 2 && q.get<Drawing>(a)->end == sec(3));                 // штрихи — у обеих половин
    const Rows after = rowsOf(q, p, rows);
    CHECK(after.rows.size() == rows.rows.size() && [&] { for (const auto &r : after.rows) if (r->track->id == p.get<Drawing>(a)->track) return r->bars.size() == 2; return false; }());
    const Pasted copy = duplicate(p, {a});
    CHECK(copy.pieces.size() == 1 && copy.project.get<Drawing>(*copy.pieces.begin())->start == p.get<Drawing>(a)->start);
    const Clipboard c = copyOut(p, {a});
    CHECK(!c.empty() && pasteIn(p, c, sec(7)).project.table(Kind::Drawing).size() == 2);
    CHECK(erase(p, {a}, {}).project.table(Kind::Drawing).size() == 0);
    CHECK(removeTrack(q, p.get<Drawing>(a)->track) && !q.table(Kind::Drawing).size());
    // Готовый кадр помнит, что на нём нарисовано и между чем
    const Stamp stamp = [](const std::string &) { return std::string("1"); };
    const auto code = [&](const Project &x, double t) { return pictureCode(x, Grid(x).frame(sec(t)), Grid(x), stamp); };
    Project more = p;
    addStrokes(more, line(.1, .1, .2, .2), {}, sec(3));
    CHECK(code(p, 3) != code(more, 3) && code(p, 1) == code(more, 1) && !code(p, 3).empty());
    Project same_ = p;
    { Drawing d = *p.get<Drawing>(a); d.strokes = std::make_shared<const Strokes>(*d.strokes); same_.put(d); }
    CHECK(code(p, 3) == code(same_, 3) && same(p, same_));
    // Другая частота кадров
    CHECK(withFps(p, 24, 1).get<Drawing>(a)->end == sec(5));
}

static void saved() {
    Project p = project();
    Strokes s = figure(Pen::Arrow, {.2, .2}, {.5, .5}, false, {"#ff000080", 12.5, false}, kWide);
    s.push_back(figure(Pen::Rect, {.2, .2}, {.5, .5}, false, {"#00ff00", 3, true}, kWide)[0]);
    s.push_back({"#0000ff", 5, false, false, 0, {{.1, .2, .333}, {-.1, 1.2, .5}}});
    const Id a = addStrokes(p, s, {}, sec(1)).drawing;
    const ObjectPtr back = readObject(Kind::Drawing, p.get<Drawing>(a)->json());
    CHECK(back && *static_cast<const Drawing &>(*back).strokes == *p.get<Drawing>(a)->strokes && back->json().dump() == p.get<Drawing>(a)->json().dump());
    Json bad{Json::Object()};
    bad.set("id", Id::make().text());
    Json one{Json::Object()};
    one.set("color", "красный"); one.set("width", -5); one.set("dots", Json::Array{1, 2, 3, 4});
    bad.set("strokes", Json::Array{one, Json(5), Json(Json::Object())});
    const auto o = std::static_pointer_cast<const Drawing>(readObject(Kind::Drawing, bad));
    CHECK(o && o->strokes->size() == 1 && (*o->strokes)[0].color == "#101010" && (*o->strokes)[0].width == .5 && (*o->strokes)[0].dots.size() == 1 && (*o->strokes)[0].dots[0].press == 1);
    Project q = p;
    apply(q, diff(p, project()), false);
    CHECK(!q.table(Kind::Drawing).size());
}

static void times() {
    Project p = project();
    const Id a = addStrokes(p, figure(Pen::Line, {.2, .2}, {.5, .5}, false, {}, kWide), {}, sec(1)).drawing;
    const Id track = p.get<Drawing>(a)->track;
    CHECK(timeDrawing(p, a, sec(2), sec(1)) && p.get<Drawing>(a)->start == sec(2) && p.get<Drawing>(a)->end == sec(3) && p.get<Drawing>(a)->track == track);
    CHECK(!timeDrawing(p, a, sec(2), sec(1)) && !timeDrawing(p, Id::make(), 0, sec(1)));
    CHECK(timeDrawing(p, a, -5, 0) && p.get<Drawing>(a)->start == 0 && p.get<Drawing>(a)->end > 0);       // не короче кадра
    timeDrawing(p, a, 0, sec(1));
    Drawing b = *p.get<Drawing>(a);
    b.id = Id::make(); b.start = sec(2); b.end = sec(4);
    p.put(b);
    CHECK(timeDrawing(p, a, sec(3), sec(2)) && !(p.get<Drawing>(a)->track == track) && p.get<Drawing>(b.id)->track == track);      // место занято — другая дорожка
}

// Время маски, рисунка и картинки числом, «На весь ролик»
static void spans() {
    Project p = project(10);
    const Grid g(p);
    const auto put = [&](const Id &id, double a, double b, const Id &track) { Mask m; m.id = id; m.track = track; m.start = g.snap(sec(a)); m.end = g.snap(sec(b)); p.put(m); };
    const Id lane = addTrack(p, TrackType::Mask, "Маски", true), A{7, 1}, B{7, 2};
    put(A, 1, 4, lane);
    put(B, 5, 6, lane);
    CHECK(timePiece(p, A, sec(2), sec(5), true) && p.get<Mask>(A)->start == g.snap(sec(2)) && p.get<Mask>(A)->end == g.snap(sec(5)) && p.get<Mask>(A)->track == lane);
    CHECK(!timePiece(p, A, sec(2), sec(5), true));
    CHECK(timePiece(p, A, sec(2), sec(3), false) && p.get<Mask>(A)->end == g.snap(sec(3)));
    CHECK(wholeFilm(p, A) && p.get<Mask>(A)->start == 0 && p.get<Mask>(A)->end == projectEnd(p) && !(p.get<Mask>(A)->track == lane) && p.get<Mask>(B)->track == lane);       // место занято — другая дорожка
    CHECK(p.get<Track>(p.get<Mask>(A)->track)->type == int(TrackType::Mask) && !wholeFilm(p, A));
    { Track t = *p.get<Track>(lane); t.locked = true; p.put(t); }
    CHECK(!wholeFilm(p, B));
    const Id image = addTrack(p, TrackType::Image, "Картинки", true);
    Media m; m.id = {3, 9}; m.type = int(MediaType::Image); m.path = "a.png"; p.put(m);
    Clip c; c.id = {4, 9}; c.track = image; c.media = m.id; c.start = g.snap(sec(3)); c.length = g.snap(sec(2)); p.put(c);
    CHECK(wholeFilm(p, c.id) && p.get<Clip>(c.id)->start == 0 && p.get<Clip>(c.id)->length == projectEnd(p) && p.get<Clip>(c.id)->in >= 0);
}

int main() {
    times(); shapes(); eraser(); places(); lands(); mouse(); timeline(); saved(); spans();
    std::printf("Проверок: %d, не прошло: %d\n", total, failed);
    return failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
