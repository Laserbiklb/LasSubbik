// Водяной знак и обложка: хранение, первое включение, углы, анимация, перенос мышью, файл обложки.
#include "captiondrag.h"
#include "markplace.h"
#include "drawing.h"
#include "reframe.h"
#include "sequence.h"
#include "tracktools.h"
#include <cmath>
#include <cstdio>
#include <fstream>
#include <cstdlib>
#include <memory>

using namespace core;
static int total = 0, failed = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
struct One : letters::Fonts {
    std::optional<letters::FontFile> find(const letters::FontWish &w) override { letters::FontFile f; f.path = std::string(LAS_FONTS) + (w.bold ? "/Inter-Bold.ttf" : "/Inter-Regular.ttf"); return f; }
    std::optional<letters::FontFile> fallback(std::u32string_view, const letters::FontWish &) override { return {}; }
};
static std::int64_t sec(double s) { return std::int64_t(std::llround(s * double(kFlicks))); }
static Project project(int w = 1920, int h = 1080) {
    Project p;
    ProjectSettings s; s.width = w; s.height = h; p.put(s);
    Cue c; c.id = {1, 1}; c.end = sec(25); c.text = "а"; p.put(c);
    return p;
}

static void keeping() {
    Project p = project();
    const WaterMark none = markOf(p);
    CHECK(!none.on && none.text.empty() && !none.seen() && none.style.size == 34 && !none.style.bold && none.style.outline.on && none.style.outline.width == 2 && !none.style.shadow && none.style.opacity == 55 && none.style.offset == 30 && none.seconds == 10);
    CHECK(p.settings()->mark.isNull());
    turnMark(p, true);
    CHECK(markOf(p).on && !markOf(p).seen() && markOf(p).style.side == 720);       // 960 − 240
    WaterMark m = markOf(p);
    m.text = "  ";
    CHECK(!m.seen());
    m.text = "@laserbik";
    m.corners = true;
    m.seconds = 7;
    m.style.in = 1;
    setMark(p, m);
    CHECK(markOf(p) == m && m.seen());
    const ObjectPtr back = readObject(Kind::Settings, p.settings()->json());
    Project q;
    q.putObject(back);
    CHECK(markOf(q) == m);
    // Своя узкая дорожка: сначала под субтитрами; двигается как любая; выключили — нет её, включили — на прежнем месте
    {
        Project w;
        const Id subs = addTrack(w, TrackType::Subs, "Субтитры"), video = addTrack(w, TrackType::Video, "Видео", true);
        WaterMark k; k.on = true; k.text = "знак"; setMark(w, k);
        auto lane = w.get<Track>(kMarkTrack);
        CHECK(lane && lane->height == kMarkHeight && w.get<Track>(subs)->order < lane->order && lane->order < w.get<Track>(video)->order && markLane(w) == lane->order);
        Rows r = rowsOf(w);
        CHECK(r.rows.size() == 3 && r.rows[1]->track->id == kMarkTrack && r.rows[1]->note == "знак" && r.rows[1]->bars.empty());
        k.text = "другой"; Project z = w; setMark(z, k);
        CHECK(rowsOf(z, w, r).rows[1]->note == "другой");
        CHECK(moveTrack(z, rowsOf(z), kMarkTrack, 0) && markLane(z) < z.get<Track>(subs)->order);
        const double top = markLane(z);
        turnMark(z, false);
        CHECK(!z.get<Track>(kMarkTrack) && markLane(z) == kOnTop);
        turnMark(z, true);
        CHECK(markLane(z) == top);
        Track eye = *z.get<Track>(kMarkTrack); eye.visible = false; z.put(eye);
        CHECK(markOf(z).on && !markOf(z).seen());
        CHECK(removeTrack(z, kMarkTrack) && !markOf(z).on && markOf(z).text == "другой");
        CHECK(rankOf(int(TrackType::Mark)) == 1);
    }
    turnMark(p, false);
    CHECK(!markOf(p).on && markOf(p).text == "@laserbik");
    m.style.side = 100;
    setMark(p, m);
    turnMark(p, false);
    turnMark(p, true);
    CHECK(markOf(p).style.side == 100);                                    // двигали — место прежнее
    Project tall = project(400, 1080);
    turnMark(tall, true);
    CHECK(markOf(tall).style.side == 300);                                 // 540 − 240: единица — от меньшей стороны
    Json bad{Json::Object()};
    bad.set("seconds", 0); bad.set("style", 5); bad.set("on", "да");
    ProjectSettings s = *p.settings(); s.mark = bad; p.put(s);
    CHECK(markOf(p).seconds == 1 && !markOf(p).on && markOf(p).style == markStyle());
}

static void corners() {
    Project p = project();
    One f;
    WaterMark m;
    m.on = true; m.text = "Канал"; m.style = markStyle(); m.style.side = 200; m.style.turn = 15;
    auto x = letters::markAt(p, m, sec(12), sec(25), f);
    CHECK(x && x->style == m.style && !x->moves);
    m.corners = true;
    const auto box = [&](double t) { x = letters::markAt(p, m, sec(t), sec(25), f); return letters::lay(x->text, x->style, 1920, 1080, f).frame; };
    const auto rows = [&](double t) { x = letters::markAt(p, m, sec(t), sec(25), f); return letters::lay(x->text, x->style, 1920, 1080, f).rows[0]; };
    CHECK(std::abs(1920 - 34 - (rows(0).x + rows(0).width)) <= 1 && std::abs(rows(10).x - 34) <= 1 && std::abs(rows(20).x - 34) <= 1 && x->style.turn == 0);
    CHECK(std::abs(1080 - 34 - box(9.99).bottom) <= 1 && std::abs(1080 - 34 - box(10).bottom) <= 1 && std::abs(box(20).top - 34) <= 1 && std::abs(box(30).top - 34) <= 1 && x->style.side > 0);
    CHECK(markSlot(m, sec(40), sec(100)).corner == 0 && markSlot(m, sec(12.5), sec(100)).at == 2500 && markSlot(m, sec(12.5), sec(100)).length == 10000 && markSlot(m, sec(21), sec(25)).length == 5000);
    m.text = std::string(400, 'w') + " " + std::string(400, 'w');          // шире кадра — по середине, выше кадра — от низа
    m.style.size = 200;
    m.style.frameWide = 3000;                                              // обычная строка не шире кадра, а своя рамка может быть
    x = letters::markAt(p, m, sec(20), sec(25), f);
    CHECK(x->style.side == 0 && x->style.offset == 34);
    m = {};
    CHECK(!letters::markAt(p, m, 0, sec(25), f));
}

static void moves() {
    Project p = project();
    One f;
    WaterMark m;
    m.on = true; m.text = "Канал"; m.style = markStyle();
    m.style.in = int(Enter::Fade); m.style.inMs = 1000;
    m.style.out = int(Enter::Fade); m.style.outMs = 1000;
    const auto alpha = [&](double t) { const auto x = letters::markAt(p, m, sec(t), sec(25), f); return x->motion.alpha; };
    CHECK(alpha(.1) < .5 && alpha(12) == 1 && alpha(24.9) < .5);           // весь ролик — одна надпись
    m.corners = true;                                                      // а по углам — заново с каждой смены
    CHECK(alpha(9.9) < .5 && alpha(10.1) < .5 && alpha(15) == 1 && alpha(24.9) < .5);
}

// Мышью: знак — как надпись, а в ролик уходит только его оформление
static void mouse() {
    Project p = project();
    WaterMark m;
    m.on = true; m.text = "Канал"; m.style = markStyle();
    m.style.side = 300;
    const auto fonts = std::make_shared<One>();
    const Project stage = markStage(p, m);
    CHECK(markFrom(stage, m) == m && projectEnd(stage) == sec(25));
    letters::CaptionDrag d(stage, {kMark}, kMark, {letters::CaptionHit::Body, -1}, false, 1000, 1000, 0, fonts);
    WaterMark to = markFrom(d.to({1050, 900, false, false}), m);
    CHECK(std::abs(to.style.side - 350) < 1e-6 && std::abs(to.style.offset - 130) < 1e-6 && to.text == m.text);
    const auto shown = letters::markAt(p, m, 0, sec(25), *fonts);
    const FrameBox b = letters::captionBox(*shown, 1920, 1080, *fonts);
    letters::CaptionDrag g(stage, {kMark}, kMark, {letters::CaptionHit::Corner, 2}, false, b.x[2], b.y[2], 0, fonts);
    to = markFrom(g.to({b.cx + (b.x[2] - b.cx) * 2, b.cy + (b.y[2] - b.cy) * 2, false, false}), m);
    CHECK(std::abs(to.style.size - 68) < .01);
}

static void cover() {
    Project p = project();
    CHECK(!coverOf(p).on && !coverOf(p).media && p.settings()->cover.isNull());
    Media a; a.path = "data/cover_frame_1.png"; a.size = 5; a.print = "x";
    putCover(p, a, false);
    const Cover first = coverOf(p);
    CHECK(first.on && first.media && !first.own && p.get<Media>(first.media)->type == int(MediaType::Image));
    putCover(p, a, true);
    CHECK(coverOf(p).media == first.media && coverOf(p).own && p.table(Kind::Media).size() == 1);
    Media b = a; b.path = "b.png";
    putCover(p, b, true);
    CHECK(!(coverOf(p).media == first.media) && p.table(Kind::Media).size() == 1);         // прежний файл больше не нужен
    Clip c; c.id = {9, 9}; c.media = coverOf(p).media; c.length = sec(1); p.put(c);
    putCover(p, a, true);
    CHECK(p.table(Kind::Media).size() == 2);                                               // а этот стоит на таймлайне
    Cover off = coverOf(p);
    off.on = false;
    setCover(p, off);
    Project q;
    q.putObject(readObject(Kind::Settings, p.settings()->json()));
    CHECK(!coverOf(q).on && coverOf(q) == off);
}

static void files() {
    const fs::path d = fs::temp_directory_path() / ("las-cover-" + Id::make().text());
    fs::create_directories(d);
    const auto file = [&](const char *n) { std::ofstream(d / n) << "x"; };
    CHECK(freeCover(d, "cover_frame") == "cover_frame_1.png");
    for (const char *n : {"cover_frame_1.png", "cover_frame_2.png", "cover_gpt_1.png", "own.png", "cover_frame_9.jpg"}) file(n);
    CHECK(freeCover(d, "cover_frame") == "cover_frame_3.png");
    State s;
    Media m; m.path = dataName("cover_frame_2.png");
    putCover(s.project, m, false);
    CHECK(coversIn(s) == std::set<std::string>{dataName("cover_frame_2.png")});
    sweepCovers(d, coversIn(s), 0);                        // снимок раньше файлов: их ещё не трогают
    CHECK(fs::exists(d / "cover_frame_1.png"));
    sweepCovers(d, coversIn(s), nowMs() + 60000);
    CHECK(!fs::exists(d / "cover_frame_1.png") && !fs::exists(d / "cover_gpt_1.png") && fs::exists(d / "cover_frame_2.png") && fs::exists(d / "own.png") && fs::exists(d / "cover_frame_9.jpg"));
    fs::remove_all(d);
}

// Другой размер кадра
static void framed() {
    CHECK(keptSide(-700, 1920, 1080) == -280 && keptSide(700, 1920, 1080) == 280 && keptSide(100, 1920, 1080) == 100);
    CHECK(keptSide(-700, 1920, 1080, 400, 300) == -330);   // до левого края — столько же
    Project p = project();
    Track t; t.id = {2, 1}; t.type = int(TrackType::Video); p.put(t);
    Media video; video.id = {3, 1}; video.type = int(MediaType::Video); p.put(video);
    Media image; image.id = {3, 2}; image.type = int(MediaType::Image); p.put(image);
    Clip v; v.id = {4, 1}; v.track = t.id; v.media = video.id; v.length = sec(5); v.x = 30; v.y = 40;
    v.keys.set("size", {Blend::Number, {{0, {{1}, {}}}, {sec(1), {{2}, {}}}}});
    p.put(v);
    Clip i = v; i.id = {4, 2}; i.media = image.id; i.keys = {}; i.size = .2; i.x = -800; i.y = 400; p.put(i);
    Drawing d; d.id = {6, 1}; d.end = sec(1);
    Stroke line; line.dots = {{.5, .5, 1}, {.75, .5, 1}};
    d.strokes = std::make_shared<const Strokes>(Strokes{line});
    p.put(d);
    Cue own = *p.get<Cue>({1, 1});
    CueStyle s; s.side = 700; s.offset = 90; s.edge = CueStyle::Top;
    own.style = toJson(s);
    own.keys.set("place", {Blend::Number, {{0, {{-700, 60}, {}}}, {sec(1), {{0, 60}, {}}}}});
    p.put(own);
    WaterMark m = markOf(p); m.on = true; m.text = "знак"; m.style.side = 720; setMark(p, m);
    FrameTools tools;
    tools.shape = [](const Id &) { return 16. / 9; };
    const Project q = withFrame(p, 1080, 1920, tools);
    CHECK(q.settings()->width == 1080 && q.settings()->height == 1920);
    const auto a = q.get<Clip>(v.id), b = q.get<Clip>(i.id);
    CHECK(std::abs(a->size - 16. / 9) < 1e-9 && a->x == 30 && a->y == 40);               // пример из «Уточнений»: 177,8 %
    CHECK(std::abs(a->keys.find("size")->keys[1].value.n[0] - 32. / 9) < 1e-9);
    CHECK(std::abs(b->size - .2 * 16 / 9) < 1e-9 && b->x == -380 && b->y == 820);        // у левого нижнего угла
    const auto w = q.get<Drawing>(d.id);
    CHECK(std::abs((*w->strokes)[0].dots[1].x - (.5 + 480. / 1080)) < 1e-9);
    const auto c = q.get<Cue>({1, 1});
    const CueStyle r = styleFrom(c->style);
    CHECK(r.side == 280 && r.offset == 90 && r.edge == CueStyle::Top);
    CHECK(c->keys.find("place")->keys[0].value.n[0] == -280 && c->keys.find("place")->keys[1].value.n[0] == 0);
    CHECK(markOf(q).style.side == 300 && markOf(q).text == "знак");
    // Тот же размер — ничего; вдвое крупнее той же формы — места прежние
    CHECK(same(withFrame(p, 1920, 1080, tools), p));
    const Project big = withFrame(p, 3840, 2160, tools);
    CHECK(std::abs(big.get<Clip>(v.id)->size - 1) < 1e-9 && big.get<Clip>(i.id)->x == -800 && markOf(big).style.side == 720);
    // Настоящая ширина букв: надпись у левого края остаётся на том же отступе
    One fonts;
    tools.wide = [&](const RichText &x, const CueStyle &y, int W, int H) { const auto f = letters::lay(x, y, W, H, fonts).frame; return f.right - f.left; };
    Project l = project();
    Cue one = *l.get<Cue>({1, 1});
    one.text = "Длинная строка, которая в узком кадре перенесётся на вторую строчку";
    CueStyle left; left.side = -330; left.size = 40;
    one.style = toJson(left);
    l.put(one);
    const auto gap = [&](const Project &x) { const auto z = x.get<Cue>({1, 1}); return letters::lay({z->text, {}}, styleFrom(z->style), x.settings()->width, x.settings()->height, fonts).frame.left; };
    CHECK(std::abs(gap(l) - gap(withFrame(l, 1080, 1920, tools))) < .5);
}

int main() {
    files(); framed(); keeping(); corners(); moves(); mouse(); cover();
    std::printf("Проверок: %d, не прошло: %d\n", total, failed);
    return failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
