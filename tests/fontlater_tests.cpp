// Отложенное применение шрифта: кому ляжет, когда снимается.
#include "fontlater.h"
#include "person.h"
#include <cstdio>
#include <cstdlib>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace core;

int main() {
#ifdef _WIN32
    std::system("chcp 65001 >nul");
#endif
    Project p;
    Track t; t.id = {2, 1}; t.type = int(TrackType::Subs); p.put(t);
    Person ann; ann.id = {5, 1}; ann.name = "Аня"; p.put(ann);
    for (std::uint64_t i = 1; i <= 3; ++i) { Cue c; c.id = {3, i}; c.track = t.id; c.start = std::int64_t(i) * kFlicks; c.end = c.start + kFlicks / 2; c.text = "Раз"; if (i > 1) c.speaker = ann.id; p.put(c); }
    const Id one{3, 1}, two{3, 2}, three{3, 3};
    const auto face = [&](const Id &id) { return styleOf(p, *p.get<Cue>(id)).face; };
    const std::string was = generalStyle(p).face;
    const auto set = [&](Level l, const Picked &c, const char *f) { restyleAt(p, l, c, {}, [f](CueStyle &s) { s.face = f; }); };

    // Реплики: одну удалили, другой шрифт сменили — ложится на оставшуюся
    FontLater l = fontLater(p, Level::Cue, {one, two, three}, {}, "Lobster");
    CHECK(l.was.size() == 3 && keepLater(p, l) && l.was.size() == 3);
    p.erase<Cue>(one);
    set(Level::Cue, {two}, "Impact");
    CHECK(keepLater(p, l) && l.was.size() == 1 && l.was.count(three));
    // Вернули прежний шрифт — всё равно меняли
    set(Level::Cue, {two}, was.c_str());
    CHECK(keepLater(p, l) && l.was.size() == 1);
    CHECK(putLater(p, l) && face(three) == "Lobster" && face(two) == was && !putLater(p, l));
    // Другие настройки ждать не мешают
    l = fontLater(p, Level::Cue, {two}, {}, "Caveat");
    restyleAt(p, Level::Cue, {two}, {}, [](CueStyle &s) { s.size += 5; });
    CHECK(keepLater(p, l) && putLater(p, l) && face(two) == "Caveat");
    p.erase<Cue>(two);
    CHECK(!keepLater(p, l));

    // Персонаж: ложится на него, даже если тех реплик уже нет; удалили его — никуда
    Cue c = *p.get<Cue>(three); c.style = {}; p.put(c);
    l = fontLater(p, Level::Person, {three}, {}, "Pacifico");
    CHECK(l.was.size() == 1 && l.was.count(ann.id));
    p.erase<Cue>(three);
    CHECK(keepLater(p, l) && putLater(p, l) && styleFrom(p.get<Person>(ann.id)->style).face == "Pacifico" && generalStyle(p).face == was);
    l = fontLater(p, Level::Person, {}, {}, "Pacifico");
    CHECK(!keepLater(p, l));
    p.put(c);
    l = fontLater(p, Level::Person, {three}, {}, "Play");
    p.erase<Person>(ann.id);
    CHECK(!keepLater(p, l));

    // Общий вид
    l = fontLater(p, Level::All, {}, {}, "Play");
    CHECK(keepLater(p, l) && putLater(p, l) && generalStyle(p).face == "Play" && !keepLater(p, l));

    // Ждать могут сразу несколько; новое нажатие снимает прежнее только у своих целей
    Cue d = c; d.id = {3, 4}; p.put(d);
    std::vector<FontLater> all{fontLater(p, Level::Cue, {three, d.id}, {}, "A"), fontLater(p, Level::All, {}, {}, "B")};
    const FontLater by = fontLater(p, Level::Cue, {three}, {}, "C");
    CHECK(!sameTargets(all[0], by));
    dropLater(all, by);
    CHECK(all.size() == 2 && sameTargets(all[0], fontLater(p, Level::Cue, {d.id}, {}, "Z")));
    dropLater(all, fontLater(p, Level::Cue, {three, d.id}, {}, "C"));
    CHECK(all.size() == 1 && all[0].font == "B");
    std::printf("Отложенный шрифт: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
