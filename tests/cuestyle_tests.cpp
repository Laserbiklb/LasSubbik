// Оформление надписи: запись, пределы, три уровня, запертые дорожки, готовые и свои стили.
#include "compound.h"
#include "cueplace.h"
#include "cuestyle.h"
#include "cuekeys.h"
#include "letterlook.h"
#include <cstdio>
#include <cstdlib>

using namespace core;

static int total = 0, failed = 0;
#define CHECK(x) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
static std::int64_t sec(double s) { return std::int64_t(s * double(kFlicks)); }


// Реплика на общем виде: добавленная рукой получает свой, а здесь проверяется общий
static Id plainCue(Project &p, std::int64_t at, const std::string &text) { const Id id = addCue(p, at, text); Cue c = *p.get<Cue>(id); c.style = {}; p.put(c); return id; }
static void writing() {
    CueStyle s;
    CHECK(styleFrom(Json()) == s && styleFrom(toJson(s)) == s && s.outline.on && s.shadowColor == "#000000bf");
    s.face = "Georgia";
    s.size = 12.5;
    turnOn(s.gradient, s.color, "#ffd400");
    s.gradient.kind = Gradient::Diamond;
    s.outline.gradient.angle = 30;
    s.corners = Json::Array{Json(1.5), Json(-2.0)};
    s.in = 3;
    Json j;
    CHECK(Json::parse(toJson(s).dump(), j) && styleFrom(j) == s && styleFrom(j).gradient.dots.size() == 2 && styleFrom(j).outline.gradient.angle == 30 && !(styleFrom(j) == CueStyle()));
    // Второе включение точки не трогает
    s.gradient.on = false;
    s.gradient.dots[1].color = "#123456";
    turnOn(s.gradient, "#ffffff", "#ffd400");
    CHECK(s.gradient.on && s.gradient.dots[1].color == "#123456");
    // Старая запись дополняется, испорченная — в пределах
    CHECK(Json::parse(R"({"size":99999,"color":"красный","opacity":-5,"edge":7,"gradient":{"on":true,"dots":[{"color":"#ffffff","at":3}]},"face":""})", j));
    const CueStyle b = styleFrom(j);
    CHECK(b.size == 2000 && b.color == "#ffffff" && b.opacity == 0 && b.edge == 2 && !b.gradient.on && b.gradient.dots.empty() && b.face == "Arial" && b.outline.on);
}

static void placing() {
    CueStyle s;
    CHECK(placedAt(s, CueStyle::Bottom) && !placedAt(s, CueStyle::Top));
    placeAt(s, CueStyle::Center);
    CHECK(s.offset == 0 && placedAt(s, CueStyle::Center));
    s.side = 12;
    CHECK(!placedAt(s, CueStyle::Center));
    // «Вставить оформление»: место прежнее, углы растут с размером, изгиб убирает сетку
    CueStyle was, look = readyStyles()[1].style;
    was.offset = 300; was.turn = 15; was.corners = Json::Array{Json(10.0)}; was.mesh = Json::Array{Json(1)};
    look.size = 112;
    CueStyle r = dressed(was, look);
    CHECK(r.color == "#ffd54a" && r.offset == 300 && r.turn == 15 && r.corners.array()[0].toDouble() == 20 && !r.mesh.isNull());
    look.bend = 2;
    CHECK(dressed(was, look).mesh.isNull());
}

static void levels() {
    Project p;
    const Id a = plainCue(p, sec(1), "а"), b = plainCue(p, sec(1), "б"), c = plainCue(p, sec(4), "в"), d = plainCue(p, sec(4), "г");
    const Id ivan = newPerson(p);                  // a и b — на разных дорожках, c и d — тоже
    setSpeaker(p, {a, b}, ivan);
    { Track t = *p.get<Track>(p.get<Cue>(b)->track); t.locked = true; p.put(t); }
    const auto size = [&](const Id &id) { return styleOf(p, *p.get<Cue>(id)).size; };
    const auto level = [&](const Id &id) { return levelOf(p, *p.get<Cue>(id)); };
    const auto to = [](double v) { return [v](CueStyle &s) { s.size = v; }; };
    CHECK(level(a) == Level::All && !restyle(p, Level::All, {}, to(56)));
    // Общий: у запертых вид прежний
    CHECK(restyle(p, Level::All, {}, to(60)) && size(a) == 60 && size(c) == 60 && size(b) == 56 && size(d) == 56 && level(b) == Level::Cue && generalStyle(p).size == 60);
    // Персонаж: копия общего, остальные не меняются
    CHECK(restyle(p, Level::Person, {a}, to(70)) && size(a) == 70 && size(c) == 60 && level(a) == Level::Person && p.get<Cue>(a)->style.isNull());
    CHECK(restyle(p, Level::All, {}, to(61)) && size(a) == 70 && size(c) == 61);
    CHECK(!restyle(p, Level::Person, {c}, to(5)));                          // без персонажа — некого
    // Реплика: копия того, что видно; запертая не меняется
    CHECK(restyle(p, Level::Cue, {a, b, c}, [](CueStyle &s) { s.italic = true; }) && size(a) == 70 && size(c) == 61 && !styleOf(p, *p.get<Cue>(b)).italic && level(c) == Level::Cue);
    CHECK(canReturn(p, Level::Cue, {a}) && canReturn(p, Level::Person, {a}) && !canReturn(p, Level::Cue, {b}) && !canReturn(p, Level::All, {a}));
    CHECK(giveBack(p, Level::Cue, {a, c}) && level(a) == Level::Person && level(c) == Level::All && !giveBack(p, Level::Cue, {a}));
    CHECK(giveBack(p, Level::Person, {a}) && size(a) == 61 && !giveBack(p, Level::Person, {a}));
    // Запертая реплика персонажа при смене его стиля
    { Cue x = *p.get<Cue>(b); x.style = {}; p.put(x); }
    CHECK(restyle(p, Level::Person, {a}, to(90)) && size(a) == 90 && size(b) == 61);
    // Общий стиль виден и внутри составного, и правка оттуда — общая
    Media m;
    m.id = Id::make();
    m.type = int(MediaType::Compound);
    p.put(m);
    Project in = viewOf(p, m.id);
    CHECK(generalStyle(in).size == 61 && restyle(in, Level::All, {}, to(33)) && generalStyle(wholeOf(in)).size == 33);
}

static void presets() {
    const auto &r = readyStyles();
    CHECK(r.size() == 4 && r[0].style == CueStyle() && r[2].style.box && !r[2].style.outline.on && r[3].style.glowWidth == 24 && indexOf(r, r[3].style) == 3);
    std::vector<NamedStyle> own;
    CueStyle s;
    s.size = 80;
    CHECK(!keepStyle(own, "  ", s) && keepStyle(own, " Б ", s) && keepStyle(own, "А", CueStyle()) && own.size() == 2 && own[0].name == "А" && own[1].name == "Б");
    s.size = 81;
    CHECK(keepStyle(own, "Б", s) && own.size() == 2 && own[1].style.size == 81 && indexOf(own, s) == 1);
    Json j;
    CHECK(Json::parse(toJson(own).dump(), j) && stylesFrom(j).size() == 2 && stylesFrom(j)[1].style == s);
}

// Свой вид выделенных букв: только отличия, остальное идёт за строкой
static void letters_() {
    Project p;
    const Id id = plainCue(p, 0, "Красное слово");
    CueStyle line = styleOf(p, *p.get<Cue>(id));
    const std::size_t word = std::string("Красное").size();
    const auto look = [&](std::size_t at) { return richOf(*p.get<Cue>(id)).at(at); };
    CHECK(restyleLetters(p, id, 0, word, line, [](CueStyle &s) { s.outline.color = "#ff0000"; s.outline.width = 9; s.shadow = false; }));
    CueStyle s = letterStyle(line, look(0));
    CHECK(s.outline.width == 9 && s.outline.color == "#ff0000" && !s.shadow && s.offset == line.offset && look(word).plain());
    CHECK(richOf(*p.get<Cue>(id)).words.size() == 1 && look(0).color.empty() && !look(0).size);
    // Строку перекрасили — у букв меняется то, что не своё
    line.glow = true; line.outline.width = 2;
    s = letterStyle(line, look(0));
    CHECK(s.glow && s.outline.width == 9);
    line = styleOf(p, *p.get<Cue>(id));
    // Шрифт, размер, цвет, снятая жирность
    CHECK(line.bold && restyleLetters(p, id, 0, word, line, [&](CueStyle &x) { x.bold = false; x.size = line.size * 1.5; x.color = "#00ff00"; x.face = "Impact"; }));
    CHECK(look(0).thin && look(0).size == 150 && look(0).color == "#00ff00" && look(0).face == "Impact" && !letterStyle(line, look(0)).bold && letterStyle(line, look(0)).size == line.size * 1.5);
    // Ещё обводка — только этим буквам; запись и чтение
    const Outline more{true, 5, "#0000ff", {}};
    CHECK(restyleLetters(p, id, 0, word, line, strokesArranged({0}, &more)) && letterStyle(line, look(0)).second == more);
    const RichText t = richOf(*p.get<Cue>(id));
    CHECK(wordsFrom(toJson(t.words), t.text.size()) == t.words);
    // Градиент — свой, цвет его не гасит
    CHECK(restyleLetters(p, id, 0, 2, line, [](CueStyle &x) { turnOn(x.gradient, "#ff0000", "#0000ff"); }) && ownGradient(look(0)) && letterStyle(line, look(0)).gradient.on && !ownGradient(look(2)));
    // Вернули как у строки — своего не осталось
    CHECK(restyleLetters(p, id, 0, word, line, [&](CueStyle &x) { x = line; }) && p.get<Cue>(id)->words.isNull());
    CHECK(!restyleLetters(p, id, 0, word, line, [](CueStyle &) {}));
    CHECK(relook(p, id, 0, word, [](WordLook &k) { k.under = true; }) && look(0).under);
    plainLetters(p, id, 0, 4);
    CHECK(look(0).plain() && look(4).under);
}

int main() {
#ifdef _WIN32
    std::system("chcp 65001 >nul");
#endif
    writing(); placing(); levels(); presets();
    letters_();
    std::printf("Оформление надписи: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
