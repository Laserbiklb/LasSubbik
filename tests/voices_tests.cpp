// Кто говорит: слова и реплики по участкам речи, знакомые голоса, готовые субтитры.
#include "voices.h"
#include <cmath>
#include <cstdio>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace core;
static std::int64_t ms(double s) { return std::int64_t(std::llround(s * double(kFlicks / 1000))); }
static HeardWord word(double a, double b, const char *t, int who = -1) { return {ms(a), ms(b), t, who}; }
static const Id S1{2, 1}, S2{2, 2};

static void words() {
    const std::vector<Turn> t{{ms(0), ms(1000), 0}, {ms(1000), ms(1300), 1}, {ms(1300), ms(2000), 0}};
    CHECK(whoSpeaks(t, ms(100), ms(500)) == 0 && whoSpeaks(t, ms(900), ms(1250)) == 1 && whoSpeaks(t, ms(0), ms(2000)) == 0 && whoSpeaks(t, ms(3000), ms(4000)) == -1);
    CHECK(whoSpeaks({{ms(0), ms(400), 0}, {ms(400), ms(1000), 1}, {ms(1000), ms(1400), 0}}, 0, ms(1400)) == 0);           // участки одного человека складываются
    std::vector<HeardWord> w{word(100, 300, "a"), word(1050, 1250, "b"), word(2400, 2600, "c"), word(2600, 2800, "d")};
    giveTurns(w, t);
    CHECK(w[0].who == 0 && w[1].who == 1 && w[2].who == 0 && w[3].who == -1);      // 400 мс до участка — его, 600 — ничьё
}

static void cues() {
    const auto cut = [](const std::vector<HeardWord> &w) { return cuesFrom(w, 0, ms(100000)); };
    auto r = cut({word(0, 300, "How", 0), word(300, 600, "are", 0), word(600, 900, "Fine", 1), word(900, 1200, "thanks", 1)});
    CHECK(r.size() == 2 && r[0].text == "How are" && r[0].who == 0 && r[1].text == "Fine thanks" && r[1].who == 1 && r[0].to <= r[1].from);
    // Хвост после запятой другому не достаётся
    r = cut({word(0, 300, "Well,", 0), word(300, 600, "you", 0), word(600, 900, "No", 1)});
    CHECK(r.size() == 2 && r[0].text == "Well, you");
    // Слово без персонажа: в середине — к прежнему, в начале — к следующему
    r = cut({word(0, 300, "a"), word(300, 600, "b", 1), word(600, 900, "c"), word(900, 1300, "d", 0)});
    CHECK(r.size() == 2 && r[0].text == "a b c" && r[0].who == 1 && r[1].who == 0);
    // Короткое чужое слово — ошибка, длинное — нет
    r = cut({word(0, 300, "a", 0), word(300, 550, "b", 1), word(550, 900, "c", 0)});
    CHECK(r.size() == 1 && r[0].who == 0 && r[0].text == "a b c");
    CHECK(cut({word(0, 300, "a", 0), word(300, 620, "b", 1), word(620, 900, "c", 0)}).size() == 3);
    CHECK(cut({word(0, 300, "a", 0), word(300, 420, "b", 1), word(420, 540, "c", 1), word(540, 900, "d", 0)}).size() == 3);
    r = cut({word(0, 300, "a"), word(300, 600, "b")});
    CHECK(r.size() == 1 && r[0].who == -1);
}

static Project project() {
    Project p;
    ProjectSettings s; s.fpsNum = 25; p.put(s);
    for (const Id &id : {S1, S2}) { Track t; t.id = id; t.type = int(TrackType::Subs); t.main = id == S1; t.locked = id == S2; t.name = id == S1 ? "1" : "2"; p.put(t); }
    return p;
}
static Id cue(Project &p, const Id &track, double a, double b, const Id &who = {}) { Cue c; c.id = Id::make(); c.track = track; c.start = ms(a); c.end = ms(b); c.text = "x"; c.speaker = who; p.put(c); return c.id; }

static void prints() {
    CHECK(apart({1, 0}, {5, 0}) < 1e-6 && std::abs(apart({1, 0}, {0, 1}) - std::sqrt(2.)) < 1e-6 && std::abs(apart({1, 0}, {-1, 0}) - 2) < 1e-6);
    CHECK(apart({}, {}) == 2 && apart({1, 0}, {1, 0, 0}) == 2 && apart({0, 0}, {1, 0}) == 2);
    Project p = project();
    const auto first = castFor(p, {-1, 1, 0, 1}, {}, {{0, {1, 0, 0}}, {1, {0, 3, 0}}});
    CHECK(first.size() == 2 && p.get<Person>(first.at(1))->name == "Персонаж 1" && p.get<Person>(first.at(0))->name == "Персонаж 2" && p.get<Person>(first.at(1))->color != p.get<Person>(first.at(0))->color);
    CHECK(printsOf(*p.get<Person>(first.at(1))) == std::vector<Print>{{0, 1, 0}});
    // Узнаётся похожий; один отпечаток — одному голосу, самому похожему
    auto same = sameVoices(p, {{5, {1, .3f, 0}}, {6, {1, .1f, 0}}, {7, {0, 0, 1}}});
    CHECK(same.size() == 1 && same.at(6) == first.at(0));
    // У объединённого отпечатков два — и голосов может достаться два
    mergePersons(p, first.at(1), first.at(0));
    CHECK(printsOf(*p.get<Person>(first.at(0))).size() == 2);
    same = sameVoices(p, {{5, {1, 0, 0}}, {6, {0, 1, 0}}});
    CHECK(same.size() == 2 && same.at(5) == first.at(0) && same.at(6) == first.at(0));
    // Созданный вручную получает отпечаток, а у кого он есть — не меняется
    const Id hand = newPerson(p);
    const auto next = castFor(p, {5, 6}, {{5, hand}, {6, first.at(0)}}, {{5, {0, 0, 1}}, {6, {1, 1, 1}}});
    CHECK(next.at(5) == hand && printsOf(*p.get<Person>(hand)).size() == 1 && printsOf(*p.get<Person>(first.at(0))).size() == 2);
    // Персонажа за это время удалили — будет новый
    CHECK(!(castFor(p, {1}, {{1, Id{9, 9}}}).at(1) == Id{9, 9}));
    Person bad;
    addPrint(bad, {0, 0});
    addPrint(bad, {NAN, 1});
    CHECK(bad.voice.isNull() && printsOf(bad).empty());
}

static void times() {
    Project p = project();
    const Id a = newPerson(p), b = newPerson(p);
    cue(p, S1, 0, 1000, a); cue(p, S1, 1000, 1500, b); cue(p, S2, 2000, 3000, b); cue(p, S1, 5000, 9000);
    const auto same = sameTimes(p, {{ms(0), ms(900), "x", 3}, {ms(1000), ms(1500), "x", 4}, {ms(2000), ms(3000), "x", 4}, {ms(0), ms(100), "x", 5}, {ms(5000), ms(6000), "x", 6}, {ms(0), ms(1000), "x", -1}});
    CHECK(same.size() == 2 && same.at(3) == a && same.at(4) == b);     // 5-му прежний уже не достаётся, у 6-го реплика без персонажа
    const PlacedCues placed = placeHeard(p, {{ms(10000), ms(11000), "new", 3}, {ms(11000), ms(12000), "none", -1}}, "Автосубтитры", {}, {}, same);
    placed.project.each<Cue>([&](const Cue &c) { if (c.text == "new") CHECK(c.speaker == a && !c.byHand); if (c.text == "none") CHECK(!c.speaker); });
}

static void ready() {
    Project p = project();
    const Id one = cue(p, S1, 0, 1000), two = cue(p, S1, 1000, 2000), silent = cue(p, S1, 8000, 9000), locked = cue(p, S2, 0, 1000), hand = cue(p, S1, 2000, 3000), late = cue(p, S1, 3000, 4000), gone = cue(p, S1, 4000, 5000);
    const Id me = newPerson(p);
    CHECK(setSpeaker(p, {hand}, me));
    const auto was = readyCues(p);
    CHECK(was.size() == 5 && was[0].id == one && was.back().id == silent);
    p.erase<Cue>(gone);
    { Cue c = *p.get<Cue>(late); c.end += ms(40); p.put(c); }
    const std::vector<Turn> turns{{ms(0), ms(900), 7}, {ms(900), ms(7000), 2}};
    const GivenVoices g = giveVoices(p, was, turns, {{7, {1, 0}}, {2, {0, 1}}});
    const auto name = [&](const Id &id) { const auto x = speakerOf(p, *p.get<Cue>(id)); return x ? x->name : std::string(); };
    CHECK(g.cues == 2 && g.people == 2 && name(one) == "Персонаж 2" && name(two) == "Персонаж 3" && name(silent).empty() && name(locked).empty() && name(hand) == "Персонаж 1" && name(late).empty());
    CHECK(!p.get<Cue>(one)->byHand);
    // Ещё раз: те же люди, новых не появилось
    const GivenVoices again = giveVoices(p, readyCues(p), {{ms(0), ms(900), 0}, {ms(900), ms(2000), 1}}, {{0, {.98f, .05f}}, {1, {.05f, .98f}}});
    CHECK(again.cues == 2 && name(one) == "Персонаж 2" && name(two) == "Персонаж 3" && persons(p).size() == 3);
    CHECK(giveVoices(p, readyCues(p), {}, {}).cues == 0 && name(one) == "Персонаж 2");
    CHECK(g.changed == g.cues && g.changed > 0);
    {
        const std::vector<Turn> same{{ms(0), ms(900), 0}, {ms(900), ms(2000), 1}};
        const std::map<int, Print> prints{{0, {.98f, .05f}}, {1, {.05f, .98f}}};
        giveVoices(p, readyCues(p), same, prints);
        const GivenVoices still = giveVoices(p, readyCues(p), same, prints);
        CHECK(still.cues > 0 && still.changed == 0);       // те же говорящие — менять нечего
    }
}

int main() {
    words();
    cues();
    prints();
    times();
    ready();
    std::printf("Кто говорит: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
