// Ключи клипа: ромб у числа, «Ключ на этом кадре», ромбики на таймлайне, плавность.
#include "keyrules.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace core;
static std::int64_t sec(double s) { return std::int64_t(std::llround(s * double(kFlicks))); }
static bool close(double a, double b, double by = 1e-6) { return std::abs(a - b) < by; }
static const Id kClip{1, 1};
static Clip get(const Project &p) { return *p.get<Clip>(kClip); }
static Project project() {
    Project p;
    ProjectSettings s; s.fpsNum = 25; s.fpsDen = 1; p.put(s);
    Track t; t.id = {2, 1}; p.put(t);
    Media m; m.id = {3, 1}; m.duration = sec(20); p.put(m);
    Clip c; c.id = kClip; c.track = t.id; c.media = m.id; c.start = sec(10); c.length = sec(5); p.put(c);
    return p;
}

static void marks() {
    Project p = project();
    const std::int64_t a = sec(11), b = sec(13);
    CHECK(keyMark(p, get(p), "size", a) == KeyMark::None);
    CHECK(toggleKey(p, kClip, "size", a) && keyMark(p, get(p), "size", a) == KeyMark::Here && keyMark(p, get(p), "size", b) == KeyMark::Elsewhere && keyMark(p, get(p), "turn", a) == KeyMark::None);
    toggleKey(p, kClip, "size", b);
    changePlace(p, kClip, "size", {{2}, {}}, b);           // на ключе — правится он
    CHECK(close(placementAt(get(p), a).size, 1) && close(placementAt(get(p), b).size, 2) && close(placementAt(get(p), sec(12)).size, 1.5));
    changePlace(p, kClip, "size", {{1.6}, {}}, sec(12));   // между ключами — едут оба
    CHECK(close(placementAt(get(p), a).size, 1.1) && close(placementAt(get(p), b).size, 2.1));
    changePlace(p, kClip, "size", {{3}, {}}, sec(12), true);       // «Запись ключей» — новый ключ
    CHECK(get(p).keys.find("size")->keys.size() == 3 && close(placementAt(get(p), sec(12)).size, 3) && close(placementAt(get(p), a).size, 1.1));
    changePlace(p, kClip, "size", {{1.2}, {}}, sec(20), true);     // вне клипа ключ не ставится
    CHECK(get(p).keys.find("size")->keys.size() == 3 && !toggleKey(p, kClip, "size", sec(20)) && !toggleKey(p, kClip, "size", sec(15)));
    for (const std::int64_t t : {a, b, sec(12)}) toggleKey(p, kClip, "size", t);
    CHECK(get(p).keys.empty() && get(p).size > 1);         // последний убран — его значение осталось
    changePlace(p, kClip, "turn", {{30}, {}}, a, true);
    CHECK(keyMark(p, get(p), "turn", a) == KeyMark::Here && get(p).keys.names().size() == 1);
}

static void here() {
    Project p = project();
    CHECK(keyHere(p, kClip, sec(11)) && get(p).keys.names() == std::vector<std::string>({"opacity", "place", "size", "turn"}) && keyedHere(p, get(p), sec(11)) && !keyedHere(p, get(p), sec(12)));
    CHECK(!keyHere(p, kClip, sec(11)) && !keyHere(p, kClip, sec(3)));
    p = project();
    toggleKey(p, kClip, "left", sec(11));
    CHECK(keyHere(p, kClip, sec(12)) && get(p).keys.names().size() == 1);
    CHECK(keyFrames(p, get(p)) == std::vector<std::int64_t>({sec(1), sec(2)}));
    dropKeysAt(p, kClip, sec(1));
    CHECK(keyFrames(p, get(p)) == std::vector<std::int64_t>({sec(2)}));
}

static void effects() {
    Project p = project();
    Clip c = get(p);
    const int key = addEffect(c, EffectType::Key), blur = addEffect(c, EffectType::Blur), mirror = addEffect(c, EffectType::Mirror);
    p.put(c);
    const std::string color = effectRow(key, "color"), amount = effectRow(blur, "amount");
    CHECK(toggleKey(p, kClip, amount, sec(11)) && toggleKey(p, kClip, color, sec(11)) && !toggleKey(p, kClip, effectRow(mirror, "down"), sec(11)) && !canKey(get(p), "fx99.amount"));
    CHECK(get(p).keys.find(color)->blend == Blend::Color);
    toggleKey(p, kClip, "place", sec(11));
    const auto all = keyedSettings(get(p));
    CHECK(all.size() == 3 && all[0].name == "place" && all[1].name == color && all[2].name == amount && all[2].count == 1);
    changePlace(p, kClip, color, {{0, 0, 255}, {}}, sec(13), true);
    const Value mid = valueAt(*get(p).keys.find(color), sec(2));
    CHECK(close(mid.n[2], (0x4d + 255) / 2., .01));
    changePlace(p, kClip, amount, {{999}, {}}, sec(11));   // предел — свой у каждой настройки
    CHECK(valueAt(*get(p).keys.find(amount), sec(1)).n[0] == 300);
}

static void moving() {
    Project p = project();
    for (const double t : {11., 13.}) { toggleKey(p, kClip, "size", sec(t)); toggleKey(p, kClip, "turn", sec(t)); }
    changePlace(p, kClip, "size", {{2}, {}}, sec(13));
    toggleKey(p, kClip, "turn", sec(13));
    shiftKeys(p, kClip, sec(1), sec(3));                   // на чужой ключ: у «Размера» остаётся перенесённый
    CHECK(get(p).keys.find("size")->keys.size() == 1 && close(placementAt(get(p), sec(12)).size, 1) && keyFrames(p, get(p)) == std::vector<std::int64_t>({sec(3)}));
    shiftKeys(p, kClip, sec(3), sec(50));
    CHECK(keyFrames(p, get(p)) == std::vector<std::int64_t>({sec(4.96)}));
    shiftKeys(p, kClip, sec(4.96), sec(-7));
    CHECK(keyFrames(p, get(p)) == std::vector<std::int64_t>({0}));
}

static void eases() {
    Project p = project();
    for (const double t : {11., 12., 13.}) toggleKey(p, kClip, "size", sec(t));
    toggleKey(p, kClip, "turn", sec(11));
    CHECK(easeAt(p, get(p), sec(1)).ease == Ease::Linear);
    setEase(p, kClip, sec(1), Ease::Smooth, {}, false, "size");
    CHECK(!easeAt(p, get(p), sec(1)).ease && easeAt(p, get(p), sec(1), "size").ease == Ease::Smooth && easeAt(p, get(p), sec(2)).ease == Ease::Linear);
    setEase(p, kClip, sec(1), Ease::Hold, {}, true);
    CHECK(easeAt(p, get(p), sec(1)).ease == Ease::Hold && easeAt(p, get(p), sec(3)).ease == Ease::Hold);
    const Curve q{.1, 1.4, .6, 1};
    setEase(p, kClip, sec(2), Ease::Custom, q, false);
    CHECK(easeAt(p, get(p), sec(2)).ease == Ease::Custom && easeAt(p, get(p), sec(2)).curve == q && !easeAt(p, get(p), sec(4)).ease);
}

int main() {
#ifdef _WIN32
    std::system("chcp 65001 >nul");
#endif
    marks(); here(); effects(); moving(); eases();
    std::printf("Ключи клипа: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
