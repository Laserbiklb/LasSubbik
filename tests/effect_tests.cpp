// Эффекты видео и переходы: хранение, ключи, файл цвета, правила таймлайна. Картинка — в compose_tests и player_tests.
#include "history.h"
#include "join.h"
#include "speed.h"
#include "frameindex.h"
#include <cmath>
#include <cstdio>
#ifdef _WIN32
#include <windows.h>
#endif

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace core;
static const std::int64_t f = kFlicks / 30;

static void stack() {
    Clip c;
    c.id = {1, 1};
    c.start = 100 * f;
    c.length = 60 * f;
    const Grid g(30, 1);
    for (int i = 0; i < kEffectTypes; ++i) CHECK(addEffect(c, EffectType(i)) == i + 1);
    // Сначала — как в таблице плана
    const auto usual = [&](int id, std::vector<double> v) { const Effect &e = *effectOf(c, id); for (std::size_t i = 0; i < v.size(); ++i) if (e.v[i] != v[i]) return false; return e.on; };
    CHECK(usual(1, {0, 0, 0, 0, 0, 0}) && usual(2, {100}) && usual(3, {30}) && usual(4, {12}) && usual(5, {25, 1.5}) && usual(6, {40, 60, 50}) && usual(7, {40, 10, 50}) && usual(8, {0}));
    CHECK(effectOf(c, 7)->color == Rgb{35, 177, 77} && effectOf(c, 5)->seed != 0);
    for (int i = 0; i < 8; ++i) CHECK(addEffect(c, EffectType::Blur) == 9 + i);
    CHECK(addEffect(c, EffectType::Blur) == 0 && c.effects.size() == 16);
    CHECK(pasteEffect(c, copyEffect(c, 3)) == 0);
    // Файл проекта: туда и обратно одно и то же
    c.keys.set("fx4.amount", Row{Blend::Number, {{0, {{0}, {}}, Ease::Linear, {}}, {10 * f, {{100}, {}}, Ease::Linear, {}}}});
    c.keys.set("fx7.color", Row{Blend::Color, {{0, {{0, 0, 0}, {}}, Ease::Linear, {}}, {10 * f, {{250, 100, 50}, {}}, Ease::Linear, {}}}});
    c.keys.set("size", Row{Blend::Number, {{0, {{1}, {}}, Ease::Linear, {}}}});
    effectOf(c, 2)->file = Id{5, 6}.text();
    effectOf(c, 6)->on = false;
    c.joinTo = {9, 9}; c.joinType = 2; c.joinLength = 15 * f;
    const auto back = readObject(Kind::Clip, c.json());
    const Clip &b = static_cast<const Clip &>(*back);
    CHECK(b.effects == c.effects && b.keys == c.keys && b.joinTo == c.joinTo && b.joinType == 2 && b.joinLength == c.joinLength);
    // Испорченное не роняет: чужой вид, повтор номера, числа за краем
    Json bad;
    CHECK(Json::parse(R"([{"id":1,"type":"blur","amount":9999},{"id":1,"type":"blur"},{"id":2,"type":"новое"},{"id":0,"type":"blur"},{"type":"blur"},5,{"id":3,"type":"key","color":[300,-5,10],"on":false}])", bad));
    const auto e = parseEffects(bad);
    CHECK(e.size() == 2 && e[0].v[0] == 300 && e[1].color == Rgb{255, 0, 10} && !e[1].on && e[1].v[0] == 40);
    // Ключи: правка теми же правилами, что у места
    CHECK(clipValue(c, "fx1.contrast").n == std::vector<double>{0} && clipValue(c, "fx1.нет").n.empty() && clipValue(c, "fx99.amount").n.empty() && clipValue(c, "fx7.color").n.size() == 3);
    CHECK(clipLimits(c, "fx4.amount").max == 300 && clipLimits(c, "fx3.amount").max == 200 && clipLimits(c, "size").max == 10 && clipLimits(c, "fx7.color").max == 255);
    setClipValue(c, "fx1.contrast", {{33}, {}});
    CHECK(effectOf(c, 1)->v[1] == 33);
    // Что считать в этот миг
    const auto now = [&](std::int64_t frame) { return effectsAt(c, frame * f, g); };
    const auto find = [](const std::vector<EffectNow> &l, int id) { for (const auto &x : l) if (x.effect.id == id) return &x; return static_cast<const EffectNow *>(nullptr); };
    auto n = now(105);
    CHECK(find(n, 4) && std::abs(find(n, 4)->effect.v[0] - 50) < 1e-9 && !find(n, 6) && find(n, 5)->frame == 5 && find(n, 4)->frame == 0);
    CHECK(std::abs(find(n, 7)->effect.color[0] - 125) < 1e-9 && std::abs(find(n, 7)->effect.color[2] - 25) < 1e-9);
    n = now(100);
    CHECK(!find(n, 4) && n[0].effect.id == 1 && n[1].effect.id == 2);       // сила 0 — считать нечего
    c.keys.set("fx4.amount", Row{Blend::Number, {{0, {{0}, {}}, Ease::Custom, {.5, 5, .5, 5}}, {10 * f, {{300}, {}}, Ease::Linear, {}}}});
    n = now(105);
    CHECK(find(n, 4)->effect.v[0] == 300);                                  // перелёт кривой — не дальше предела
    // Порядок, копия, возврат, удаление
    CHECK(moveEffect(c, 1, 2) && c.effects[2].id == 1 && c.effects[0].id == 2 && c.effects[1].id == 3 && moveEffect(c, 1, 0) && c.effects[0].id == 1 && !moveEffect(c, 1, 0) && !moveEffect(c, 1, -5) && !moveEffect(c, 77, 0));
    dropEffect(c, 16);
    const int copy = pasteEffect(c, copyEffect(c, 4));
    CHECK(copy == 16 && c.effects.back().id == 16 && c.keys.find("fx16.amount") && *c.keys.find("fx16.amount") == *c.keys.find("fx4.amount"));
    CHECK(copyEffect(c, 5).effect.seed == effectOf(c, 5)->seed);
    resetEffect(c, 4);
    CHECK(effectOf(c, 4)->v[0] == 12 && !c.keys.find("fx4.amount") && c.keys.find("fx16.amount") && c.keys.find("size"));
    dropEffect(c, 1);
    CHECK(!effectOf(c, 1) && c.effects.size() == 15 && c.keys.find("fx16.amount"));                       // «fx1» — не «fx16»
}

static void cubes() {
    Cube c;
    const std::string two = "0 0 0\n1 0 0\n0 1 0\n1 1 0\n0 0 1\n1 0 1\n0 1 1\n1 1 1\n";
    CHECK(parseCube("\xEF\xBB\xBF# заметка\r\nTITLE \"Имя 3\"\r\nLUT_3D_SIZE 2\r\nDOMAIN_MIN 0 0 0\r\nDOMAIN_MAX 1 1 2\r\n\r\n0 0 0\r\n1 0 0\r\n0 1 0\r\n1 1 0\r\n0 0 1\r\n1 0 1\r\n0 1 1\r\n  1\t1  1e0  \r\n", c));
    CHECK(c.side == 2 && !c.line && c.points.size() == 8 && c.points[1][0] == 1 && c.points[7][2] == 1 && c.max[2] == 2);
    CHECK(parseCube("LUT_1D_SIZE 3\n0 0 0\n.5 +.25 -.1\n1 1 1", c) && c.line == 3 && !c.side && c.points[1][1] == .25f && c.points[1][2] == -.1f);
    CHECK(parseCube("LUT_1D_SIZE 2\nLUT_1D_INPUT_RANGE 0.0 2.0\n0 0 0\n1 1 1\n", c) && c.max[0] == 2);
    CHECK(parseCube("LUT_1D_SIZE 2\nLUT_1D_INPUT_RANGE 0 1\nLUT_3D_SIZE 2\nLUT_3D_INPUT_RANGE 0 1\n0 0 0\n1 1 1\n" + two, c) && c.line == 2 && c.side == 2 && c.points.size() == 10);
    const Cube was = c;
    for (const std::string &s : {std::string(), std::string("привет"), std::string("LUT_3D_SIZE 2\n") + two.substr(6), "LUT_3D_SIZE 1\n" + two, "LUT_3D_SIZE 66\n" + two, "LUT_3D_SIZE 2.5\n" + two, "LUT_3D_SIZE 2\n1 2\n" + two,
                                 "LUT_3D_SIZE 2\n" + two + "1 1 1\n", "LUT_3D_SIZE 2\nDOMAIN_MAX 0 1 1\n" + two, two, "LUT_1D_SIZE 65537\n" + two, "LUT_3D_SIZE 2\nnan 0 0\n" + two.substr(6), "LUT_3D_SIZE 2\n0 0 0 0\n" + two.substr(6), std::string("\0\1\2LUT", 6)}) CHECK(!parseCube(s, c));
    CHECK(c.points == was.points);                                          // не вышло — прежнее цело
}

static Project line(std::vector<int> frames, std::int64_t in = 0) {
    Project p;
    Track t; t.id = {1, 1}; t.type = int(TrackType::Video); p.put(t);
    Track a; a.id = {1, 2}; a.type = int(TrackType::Audio); a.order = 1; p.put(a);
    std::uint64_t n = 0;
    std::int64_t at = 0;
    for (const int k : frames) {
        Media m; m.id = {2, ++n}; m.path = "v" + std::to_string(n); m.duration = 100 * kFlicks; p.put(m);
        Clip c; c.id = {3, n}; c.track = t.id; c.media = m.id; c.start = at * f; c.length = k * f; c.in = in; p.put(c);
        at += k;
    }
    return p;
}
static const Clip clip(const Project &p, std::uint64_t n) { return *p.get<Clip>({3, n}); }

static void joins() {
    Project p = line({100, 60, 80});
    CHECK(setJoin(p, {3, 1}, JoinType::Dissolve) && clip(p, 1).joinTo == Id{3, 2} && clip(p, 1).joinLength == 15 * f);
    JoinSpan s = joinSpan(p, clip(p, 1));
    CHECK(s.from == 93 && s.count == 15 && s.right->id == Id{3, 2});        // посередине стыка
    CHECK(!setJoin(p, {3, 3}, JoinType::Dissolve) && !setJoin(p, {3, 9}, JoinType::Dissolve));
    // Пределы: 0,1–5 с и не больше половины каждого клипа
    CHECK(setJoin(p, {3, 1}, JoinType::Slide, 5 * kFlicks) && clip(p, 1).joinLength == 30 * f && clip(p, 1).joinType == 2);
    CHECK(clip(p, 1).joinSide == 0 && setJoin(p, {3, 1}, JoinType::Slide, 5 * kFlicks, JoinSide::Up) && clip(p, 1).joinSide == 3 && setJoin(p, {3, 1}, JoinType::Slide, 5 * kFlicks) && clip(p, 1).joinSide == 3);
    CHECK(setJoin(p, {3, 1}, JoinType::Page, 5 * kFlicks) && clip(p, 1).joinSide == int(JoinSide::Left) && setJoin(p, {3, 1}, JoinType::Circle, 5 * kFlicks, JoinSide::Down) && clip(p, 1).joinSide == 0);
    CHECK(setJoin(p, {3, 1}, JoinType::Slide, 0) && clip(p, 1).joinLength == 3 * f && joinLimit(p, clip(p, 1), clip(p, 2)) == 30 * f);
    { Project q = line({900, 900}); CHECK(setJoin(q, {3, 1}, JoinType::Wipe, 60 * kFlicks) && clip(q, 1).joinLength == 5 * kFlicks); }
    { Project q = line({100, 5}); CHECK(!setJoin(q, {3, 1}, JoinType::Wipe)); }
    { Project q = line({100, 100}); Track t = *q.get<Track>({1, 1}); t.locked = true; q.put(t); CHECK(!setJoin(q, {3, 1}, JoinType::Wipe)); }
    // Что видно
    p = line({100, 60, 80});
    setJoin(p, {3, 1}, JoinType::Black, 10 * f);
    setJoin(p, {3, 2}, JoinType::Dissolve, 10 * f);
    const auto at = [&](std::int64_t n) { return layersAt(p, n * f); };
    auto l = at(94);
    CHECK(l.size() == 1 && l[0].join == -1 && l[0].from == 0 && l[0].to == 105 * f);
    l = at(95);
    CHECK(l.size() == 2 && l[0].clip->id == Id{3, 1} && l[1].clip->id == Id{3, 2} && l[0].join == 1 && l[1].join == -1 && std::abs(l[0].part - .05) < 1e-9 && l[1].from == 95 * f && l[1].at == -5 * f);
    l = at(104);
    CHECK(l.size() == 2 && l[0].clip->id == Id{3, 1} && l[1].clip->id == Id{3, 2} && std::abs(l[0].part - .95) < 1e-9 && l[0].at == 104 * f);
    CHECK(at(105).size() == 1 && at(105)[0].clip->id == Id{3, 2} && at(105)[0].from == 95 * f && at(105)[0].to == 165 * f && at(160).size() == 2 && at(160)[0].clip->id == Id{3, 2});
    { Track t = *p.get<Track>({1, 1}); t.visible = false; Project q = p; q.put(t); CHECK(layersAt(q, 100 * f).empty()); }
    // Дырка, сдвиг, удаление — перехода нет; клип короче — и переход короче
    { Project q = p; Clip c = clip(q, 2); c.start += f; c.length -= f; q.put(c); CHECK(layersAt(q, 98 * f).size() == 1); settleJoins(q); CHECK(!clip(q, 1).joinTo && clip(q, 2).joinTo); }
    { Project q = p; q.erase<Clip>({3, 2}); settleJoins(q); CHECK(!clip(q, 1).joinTo && !clip(q, 1).joinLength); }
    { Project q = p; Clip c = clip(q, 2); c.length = 8 * f; q.put(c); CHECK(joinSpan(q, clip(q, 1)).count == 4); settleJoins(q); CHECK(clip(q, 1).joinLength == 4 * f && !clip(q, 2).joinTo); }
    { Project q = p; settleJoins(q); CHECK(same(p, q)); dropJoin(q, {3, 1}); CHECK(!clip(q, 1).joinTo && clip(q, 2).joinTo); }
    // Смена скорости: длина перехода прежняя, не хватает клипа — короче
    const std::vector<Id> second{{3, 2}};
    { Pace x; x.speed = {2, 1}; const Project q = setPace(p, second, x).project; CHECK(clip(q, 1).joinLength == 10 * f && clip(q, 2).joinLength == 10 * f && clip(q, 3).start == 130 * f); }
    { Pace x; x.speed = {4, 1}; const Project q = setPace(p, second, x).project; CHECK(clip(q, 2).length == 15 * f && clip(q, 1).joinLength == 7 * f && clip(q, 2).joinLength == 7 * f); }
    { Pace x; x.speed = {2, 1}; const Project q = setPace(p, second, x, {true, false}).project; CHECK(clip(q, 1).joinTo && !clip(q, 2).joinTo); }   // осталась дырка
    { const Project q = withFps(p, 25, 1); const JoinSpan n = joinSpan(q, clip(q, 1)); CHECK(n.count == 8 && Grid(q).time(n.from + n.count / 2) == clip(q, 2).start); }

    // Файл кончился: стоит крайний кадр, и ключи клипа стоят на том же миге
    std::vector<Packet> pk;
    for (int i = 0; i < 100; ++i) pk.push_back({i, i, 1, i % 10 == 0, false});
    const FrameIndex x = FrameIndex::build(pk, 1, 30, 0);
    Clip c;
    c.start = 200 * f; c.length = 50 * f; c.in = 45 * f;                    // после конца в файле ещё 5 кадров, перед началом — 45
    CHECK(liveTime(c, x, 210 * f) == 210 * f && liveTime(c, x, 254 * f) == 254 * f && liveTime(c, x, 254 * f + f / 2) == 254 * f + f / 2 && liveTime(c, x, 258 * f) == 255 * f - 1 && shownFrame(c, x, liveTime(c, x, 258 * f)) == 99);
    CHECK(liveTime(c, x, 160 * f) == 160 * f && liveTime(c, x, 150 * f) == 155 * f && shownFrame(c, x, 155 * f) == 0);
    c.reversed = true;                                                      // назад: после конца — кадры 44…0, перед началом — 95…99
    CHECK(liveTime(c, x, 290 * f) == 290 * f && liveTime(c, x, 300 * f) == 295 * f - 1 && liveTime(c, x, 190 * f) == 195 * f && shownFrame(c, x, 195 * f) == 99);
    c.reversed = false; c.speedNum = 2;                                     // вдвое быстрее — запаса вдвое меньше
    c.length = 25 * f;
    CHECK(liveTime(c, x, 227 * f) == 227 * f && liveTime(c, x, 230 * f) == 200 * f + 55 * f / 2 - 1);
    const FrameIndex still = FrameIndex::build(std::vector<Packet>{{0, 0, 1, true, false}}, 1, 30, 0);
    CHECK(liveTime(c, still, 0) == c.start && liveTime(c, still, 400 * f) == c.start + c.length - 1);
}

int main() {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
    stack();
    cubes();
    joins();
    std::printf("Эффекты и переходы: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
