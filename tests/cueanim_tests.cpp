// Анимации надписи и её ключи: движение, пределы времени, буквы, вид на кадре, правила ①–⑤.
#include "cueanim.h"
#include "cuekeys.h"
#include "keyrules.h"
#include "tracks.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace core;

static int total = 0, failed = 0;
#define CHECK(x) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
static std::int64_t sec(double s) { return std::int64_t(s * double(kFlicks)); }
static bool close(double a, double b) { return std::abs(a - b) < 1e-6; }

static void moving() {
    CueStyle s;
    CHECK(!animated(s) && motionAt(s, timingOf(s, 2000), 0).still());
    CHECK(animKinds(AnimPart::In).size() == 25 && animKinds(AnimPart::Out).size() == 26 && animKinds(AnimPart::Loop).size() == 14);
    // Не дольше половины реплики, не короче 40 мс
    CHECK(timingOf(s, 2000).in == 400 && timingOf(s, 500).in == 250 && timingOf(s, 500).out == 250 && timingOf(s, 10).in == 40);
    // Каждое появление начинается невидимым или почти и приходит на место; исчезание — наоборот
    for (const AnimPart part : {AnimPart::In, AnimPart::Out}) for (const int kind : animKinds(part)) if (kind) {
        CueStyle a;
        animOf(a, part) = kind;
        const Timing t = timingOf(a, 2000);
        const bool in = part == AnimPart::In;
        CHECK(animated(a) && motionAt(a, t, 1000).still());
        CHECK(!motionAt(a, t, in ? 0 : 1995).still() && motionAt(a, t, in ? 381 : 1700).still());
    }
    s.in = int(Enter::Up);
    Motion m = motionAt(s, timingOf(s, 2000), 180);    // (180 + 20) / 400 = 0,5
    CHECK(close(m.dy, 90 * .125) && close(m.alpha, .75));
    s.loop = int(Around::Float);
    m = motionAt(s, timingOf(s, 2000), 500);
    CHECK(close(m.dy, 9) && motionAt(s, timingOf(s, 2000), 500, kIn).still());
    s.loopSpeed = 200;
    CHECK(close(motionAt(s, timingOf(s, 2000), 250).dy, 9 + 90 * std::pow(1 - 270 / 400., 3)));
    // Появление букв важнее радуги, а потом она видна
    s = {};
    s.in = int(Enter::Type);
    s.loop = int(Around::Rainbow);
    CHECK(motionAt(s, timingOf(s, 2000), 100).spell == Spell::Type && motionAt(s, timingOf(s, 2000), 900).spell == Spell::Rainbow);
    s.loop = int(Around::Glow);
    CHECK(close(motionAt(s, timingOf(s, 2000), 1000).glow, 80 * .675));
    s.in = 999;                                        // из будущей версии: такого движения нет
    s.loop = 0;
    CHECK(!animated(s));
}

static void letters() {
    const auto seen = [](Spell k, double v, int n) { const LetterMoves m(k, v, n, 2); int r = 0; for (int i = 0; i < n; ++i) r += m.at(i, i >= n / 2).seen; return r; };
    CHECK(seen(Spell::Type, .5, 10) == 5 && seen(Spell::Shuffle, .3, 10) == 3 && seen(Spell::Type, 0, 10) == 0 && seen(Spell::Type, 1, 10) == 10 && seen(Spell::Words, .3, 10) == 5);
    CHECK(LetterMoves(Spell::Cursor, .5, 10, 1).at(4, 0).cursor && !LetterMoves(Spell::Cursor, .5, 10, 1).at(3, 0).cursor);
    for (const Spell k : {Spell::Rise, Spell::Words, Spell::Drop, Spell::Fall, Spell::Lift, Spell::Scatter}) for (int i = 0; i < 10; ++i) {
        const LetterMove m = LetterMoves(k, 1, 10, 2).at(i, i / 5);
        CHECK(m.seen && std::abs(m.dx) + std::abs(m.dy) + std::abs(m.turn) + std::abs(m.size - 1) < 1e-6);
    }
    // Исчезание начинается с первой буквы
    CHECK(!LetterMoves(Spell::Fall, .5, 10, 1).at(0, 0).seen && LetterMoves(Spell::Fall, .5, 10, 1).at(9, 0).seen);
    const std::string a = LetterMoves(Spell::Rainbow, 0, 10, 1).at(0, 0).tint, b = LetterMoves(Spell::Rainbow, 0, 10, 1).at(5, 0).tint;
    CHECK(a == "#ff2626" && b.size() == 7 && a != b);
}

static Id lane(Project &p) { Track t; t.id = Id::make(); t.type = int(TrackType::Subs); t.order = 1; p.put(t); return t.id; }
static Id cue(Project &p, const Id &t, double a, double b) { Cue c; c.id = Id::make(); c.track = t; c.start = sec(a); c.end = sec(b); c.text = "Слово"; p.put(c); return c.id; }

static void leaves() {
    // Что записали, то и прочли — у каждой настройки
    CueStyle s, t;
    s.size = 71.5; s.color = "#11223344"; s.outline.width = 7; s.outline.color = "#abcdef"; s.face = "Georgia"; s.bold = false; s.side = 12; s.offset = -30; s.blend = 2;
    turnOn(s.gradient, "#ff0000", "#0000ff80");
    s.gradient.angle = 33;
    int n = 0;
    eachLeaf(s, [&](const CueLeaf &l) { ++n; setCueValue(t, l.name, l.get()); CHECK(cueValue(t, l.name) == l.get()); });
    CHECK(n > 50 && t == s && !canKeyCue("edge") && !canKeyCue("in") && !canKeyCue("frameWide") && canKeyCue("place") && canKeyCue("second.gradient.dots"));
    CHECK(cueBlend("color") == Blend::Color && cueBlend("face") == Blend::Step && cueBlend("size") == Blend::Number && cueLimits("opacity").max == 100);
}

static void rules() {
    Project p;
    const Id t = lane(p), a = cue(p, t, 1, 3), b = cue(p, t, 4, 6);
    const auto at = [&](const Id &id, double s) { return styleAt(p, *p.get<Cue>(id), sec(s)); };
    const auto keys = [&](const Id &id, const char *n) { const Row *r = p.get<Cue>(id)->keys.find(n); return r ? int(r->keys.size()) : 0; };
    const auto size = [](double v) { return [v](CueStyle &s) { s.size = v; }; };
    // ① Запись выключена — общий вид; включена — первый ключ этой реплики, общий прежний
    CHECK(restyleAt(p, Level::All, {a}, {sec(1), false}, size(60)) && generalStyle(p).size == 60 && !keys(a, "size"));
    CHECK(restyleAt(p, Level::All, {a}, {sec(1), true}, size(80)) && generalStyle(p).size == 60 && keys(a, "size") == 1 && at(a, 1).size == 80 && at(b, 5).size == 60 && p.get<Cue>(a)->style.isNull());
    // ③ Запись включена, кадр без ключа — новый; пишется только то, что меняли
    CHECK(restyleAt(p, Level::All, {a}, {sec(2), true}, size(100)) && keys(a, "size") == 2 && close(at(a, 1.5).size, 90) && p.get<Cue>(a)->keys.names().size() == 1);
    // ② Стоим на ключе — правится он, при любой записи
    CHECK(restyleAt(p, Level::All, {a}, {sec(2), false}, size(120)) && at(a, 2).size == 120 && at(a, 1).size == 80);
    // ④ Между ключами с выключенной записью — всё движение целиком; остальное — у своего уровня
    CHECK(restyleAt(p, Level::All, {a}, {sec(1.5), false}, size(110)) && close(at(a, 1).size, 90) && close(at(a, 2).size, 130) && generalStyle(p).size == 60);
    CHECK(restyleAt(p, Level::All, {a}, {sec(1.5), false}, [](CueStyle &s) { s.color = "#ff0000"; }) && generalStyle(p).color == "#ff0000" && !keys(a, "color"));
    // ⑤ Вне реплики ключ не ставится
    CHECK(restyleAt(p, Level::All, {a}, {sec(5), true}, size(131)) && keys(a, "size") == 2 && close(at(a, 2).size, 131) && close(at(a, 1).size, 91));
    // Цвет едет плавно, вместе с прозрачностью; переключатель — на ключе
    CHECK(restyleAt(p, Level::Cue, {a}, {sec(1), true}, [](CueStyle &s) { s.shadowColor = "#00000000"; s.box = true; }) && restyleAt(p, Level::Cue, {a}, {sec(2), true}, [](CueStyle &s) { s.shadowColor = "#ff000080"; s.box = false; }));
    CHECK(at(a, 1.5).shadowColor == "#80000040" && at(a, 1.5).box && !at(a, 2).box && p.get<Cue>(a)->style.isNull());
    // Свой вид реплики не забирает в себя значения ключей
    CHECK(restyleAt(p, Level::Cue, {a}, {sec(1.5), false}, [](CueStyle &s) { s.italic = true; }) && levelOf(p, *p.get<Cue>(a)) == Level::Cue && styleOf(p, *p.get<Cue>(a)).size == 60 && at(a, 1.5).italic);
    // Несколько выбранных: у каждой — по-своему
    CHECK(restyleAt(p, Level::Cue, {a, b}, {sec(5), false}, size(100)) && close(at(a, 2).size, 100) && at(b, 5).size == 100 && !keys(b, "size"));
    // Готовый вид ключей не ставит, а движение остаётся движением
    const double was = at(a, 2).size - at(a, 1).size;
    CHECK(restyleAt(p, Level::Cue, {a}, {sec(2), false, true}, [](CueStyle &s) { s = readyStyles()[1].style; }) && close(at(a, 2).size - at(a, 1).size, was) && at(a, 2).size == 56);
    // Запертая не меняется
    Track lock = *p.get<Track>(t);
    lock.locked = true;
    p.put(lock);
    const Project before = p;
    CHECK(!restyleAt(p, Level::Cue, {a}, {sec(1), true}, size(5)) && same(p, before));
}

static void placing() {
    Project p;
    const Id t = lane(p), a = cue(p, t, 1, 3);
    const auto c = [&] { return *p.get<Cue>(a); };
    CHECK(keyHere(p, a, sec(1)) && c().keys.names() == std::vector<std::string>({"opacity", "place", "size", "turn"}) && !keyHere(p, a, sec(1)) && keyedHere(p, c(), sec(1)) && !keyHere(p, a, sec(3.5)));
    CHECK(keyHere(p, a, sec(3)) && keyFrames(p, c()) == std::vector<std::int64_t>({0, sec(2)}));           // кадр конца входит
    CHECK(keyMark(p, c(), "size", sec(2)) == KeyMark::Elsewhere && keyMark(p, c(), "color", sec(1)) == KeyMark::None);
    shiftKeys(p, a, sec(2), sec(9));
    CHECK(keyFrames(p, c()).back() == sec(2));
    shiftKeys(p, a, sec(2), sec(1));
    setEase(p, a, 0, Ease::Smooth, {}, false);
    CHECK(keyFrames(p, c()).back() == sec(1) && easeAt(p, c(), 0).ease == Ease::Smooth && easeAt(p, c(), sec(1)).ease == Ease::Linear);
    CHECK(toggleKey(p, a, "color", sec(1)) && toggleKey(p, a, "color", sec(1)) && !c().keys.find("color") && !toggleKey(p, a, "frameWide", sec(1)));
    // Убрали последний ключ — надпись осталась как в нём
    CHECK(restyleAt(p, Level::All, {a}, {sec(2), true}, [](CueStyle &s) { s.size = 99; }));
    dropKeysAt(p, a, 0);
    CHECK(c().keys.frames().size() == 1 && c().style.isNull());
    dropKeysAt(p, a, sec(1));
    CHECK(c().keys.empty() && styleOf(p, c()).size == 99 && generalStyle(p).size == 56);
}

// Градиент: состав точек один у всех ключей, вид и «Обратный» — сразу во всех
static void paints() {
    Project p;
    const Id t = lane(p), a = cue(p, t, 1, 3), b = cue(p, t, 4, 6);
    const auto at = [&](const Id &id, double s) { return styleAt(p, *p.get<Cue>(id), sec(s)); };
    const auto keys = [&](const char *n) { const Row *r = p.get<Cue>(a)->keys.find(n); return r ? r->keys.size() : 0; };
    Gradient g;
    turnOn(g, "#000000", "#ffffff");
    CHECK(repaint(p, Level::All, {a}, {sec(1), false}, Paint::Letters, g) && generalStyle(p).gradient == g && at(b, 5).gradient == g);
    CHECK(!repaint(p, Level::All, {a}, {sec(1), false}, Paint::Letters, g));
    CHECK(repaint(p, Level::All, {}, {sec(1), false}, Paint::Second, g) && generalStyle(p).second.gradient == g && !generalStyle(p).outline.gradient.on);
    // Два ключа: чёрный — белый и красный — белый с сужением
    CHECK(toggleKey(p, a, "gradient.dots", sec(1)));
    Gradient h = g;
    h.dots = {{"#ff0000", .2}, {"#ffffff", .6}};
    CHECK(repaint(p, Level::All, {a}, {sec(3), true}, Paint::Letters, h) && keys("gradient.dots") == 2 && !keys("gradient.kind") && generalStyle(p).gradient == g);
    CHECK(at(a, 1).gradient.dots == g.dots && at(a, 3).gradient.dots == h.dots);
    // Новая точка посередине промежутка на втором ключе — и на первом посередине, цветом его полоски
    Gradient m = h;
    m.dots.insert(m.dots.begin() + 1, {"#00ff00", .4});
    CHECK(repaint(p, Level::All, {a}, {sec(3), false}, Paint::Letters, m));
    CHECK(at(a, 3).gradient.dots == m.dots && at(a, 1).gradient.dots.size() == 3 && close(at(a, 1).gradient.dots[1].at, .5) && at(a, 1).gradient.dots[1].color == "#808080" && at(a, 2).gradient.dots.size() == 3 && keys("gradient.dots") == 2);
    // Между ключами: точка появляется в обоих, а цвета и места ключей прежние
    m = at(a, 2).gradient;
    m.dots.push_back({"#ffffff", 1});
    const auto first = at(a, 1).gradient.dots;
    CHECK(repaint(p, Level::All, {a}, {sec(2), false}, Paint::Letters, m) && at(a, 1).gradient.dots.size() == 4 && at(a, 3).gradient.dots.size() == 4 && keys("gradient.dots") == 2);
    CHECK(at(a, 1).gradient.dots[0] == first[0] && at(a, 1).gradient.dots[1] == first[1] && close(at(a, 3).gradient.dots[3].at, 1));
    // Убрана первая — убрана первая у каждого
    m = at(a, 2).gradient;
    m.dots.erase(m.dots.begin());
    CHECK(repaint(p, Level::All, {a}, {sec(2), false}, Paint::Letters, m) && at(a, 1).gradient.dots.size() == 3 && at(a, 1).gradient.dots[0] == first[1] && at(a, 3).gradient.dots[0].color == "#00ff00");
    // Вид — во всех ключах, своих ключей не заводит, даже когда они пишутся
    m = at(a, 3).gradient;
    m.kind = Gradient::Diamond;
    m.reversed = true;
    CHECK(repaint(p, Level::All, {a}, {sec(3), true}, Paint::Letters, m) && !keys("gradient.kind") && at(a, 1).gradient.kind == Gradient::Diamond && at(b, 5).gradient.reversed);
    CHECK(toggleKey(p, a, "gradient.kind", sec(1)) && toggleKey(p, a, "gradient.kind", sec(3)));
    m.kind = Gradient::Radial;
    CHECK(repaint(p, Level::All, {a}, {sec(3), false}, Paint::Letters, m) && at(a, 1).gradient.kind == Gradient::Radial && at(a, 3).gradient.kind == Gradient::Radial);
    // Несколько выбранных — всем целиком, и во все ключи
    CHECK(repaint(p, Level::Cue, {a, b}, {sec(3), false}, Paint::Letters, h) && at(a, 1).gradient.dots == h.dots && at(a, 3).gradient.dots == h.dots && at(b, 5).gradient.dots == h.dots);
}

// Вид сразу у многих — то же самое, что у каждой по очереди: с ключами и без, свой вид, персонажа и общий, запертые
static void many() {
    Project p;
    const Id lane = addTrack(p, TrackType::Subs, "Субтитры", true), shut = addTrack(p, TrackType::Subs, "Заперто");
    { Track t = *p.get<Track>(shut); t.locked = true; p.put(t); }
    Person who; who.id = {8, 1}; who.name = "Иван"; { CueStyle s; s.size = 70; s.corners = Json::Array{1., 2., 3., 4., 5., 6., 7., 8.}; who.style = toJson(s); } p.put(who);
    Picked all;
    for (int i = 0; i < 60; ++i) {
        Cue c; c.id = {3, std::uint64_t(i + 1)}; c.track = i % 11 == 10 ? shut : lane; c.start = sec(i); c.end = sec(i + 1); c.text = "Реплика";
        if (i % 3 == 1) { CueStyle s; s.size = 40 + i % 4; c.style = toJson(s); }
        if (i % 3 == 2) c.speaker = who.id;
        if (i % 7 == 0) { Row r; r.keys = {{0, {{50}, {}}}, {sec(.5), {{90}, {}}}}; c.keys.set("size", r); }
        p.put(c);
        all.insert(c.id);
    }
    const Restyle grow = [](CueStyle &s) { s.size = s.size * 1.5 + 1; s.italic = true; };
    for (const KeyPlace at : {KeyPlace{sec(14.2)}, KeyPlace{sec(14.2), true}, KeyPlace{sec(14.2), false, true}}) {
        Project a = p, b = p;
        CHECK(restyleAt(a, Level::Cue, all, at, grow));
        for (const Id &id : all) restyleAt(b, Level::Cue, {id}, at, grow);
        CHECK(same(a, b) && !same(a, p));
    }
    Project q = p;
    CHECK(!restyleAt(q, Level::Cue, all, {sec(14.2)}, [](CueStyle &) {}) && same(p, q));
}

int main() {
#ifdef _WIN32
    std::system("chcp 65001 >nul");
#endif
    moving(); letters(); leaves(); rules(); placing(); paints(); many();
    std::printf("Анимации и ключи надписи: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
