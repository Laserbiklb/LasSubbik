// Водяной знак и обложка: хранение, первое включение, углы, анимация, перенос мышью, файл обложки.
#include "captiondrag.h"
#include "markplace.h"
#include "sequence.h"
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

int main() {
    files(); keeping(); corners(); moves(); mouse(); cover();
    std::printf("Проверок: %d, не прошло: %d\n", total, failed);
    return failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
