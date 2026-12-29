// «Прочитать текст в рамке…»: какой клип читается, что с него снимается, куда встаёт реплика
#include "frametext.h"
#include "cuestyle.h"
#include <cmath>
#include <cstdio>

using namespace core;
static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)

int main() {
    Project p;
    ProjectSettings s = *p.settings();
    s.width = 1920;
    s.height = 1080;
    p.put(s);
    const auto file = [&] { Media m; m.id = Id::make(); m.duration = 60 * kFlicks; p.put(m); return m.id; };
    const auto clip = [&](const Id &track, double from, double to) { Clip c; c.id = Id::make(); c.media = file(); c.track = track; c.start = std::int64_t(from * kFlicks); c.length = std::int64_t((to - from) * kFlicks); p.put(c); return c.id; };
    const Id low = addTrack(p, TrackType::Video, "1"), high = addTrack(p, TrackType::Video, "2"), pics = addTrack(p, TrackType::Image, "3");
    const Id a = clip(low, 0, 10), b = clip(high, 4, 6), pic = clip(pics, 0, 10);
    CHECK(clipOnTop(p, 1 * kFlicks)->id == a && clipOnTop(p, 5 * kFlicks)->id == b && !clipOnTop(p, 11 * kFlicks));       // картинка не видео
    { Project q = p; Track t = *q.get<Track>(high); t.visible = false; q.put(t); CHECK(clipOnTop(q, 5 * kFlicks)->id == a); }

    Mask m;
    m.id = Id::make();
    m.track = addTrack(p, TrackType::Mask, "4");
    m.end = 10 * kFlicks;
    p.put(m);
    const Id cue = addCue(p, 0, "текст");
    { Clip c = *p.get<Clip>(a); c.opacity = .3; c.size = 1.5; addEffect(c, EffectType(0)); p.put(c); }
    const Project alone = clipAlone(p, a, 2);
    CHECK(!alone.get<Cue>(cue) && !alone.get<Mask>(m.id) && !alone.get<Clip>(b) && !alone.get<Clip>(pic) && alone.get<Clip>(a)->opacity == 1 && alone.get<Clip>(a)->size == 1.5 && alone.get<Clip>(a)->effects.empty());
    CHECK(alone.settings()->width == 3840 && alone.settings()->height == 2160 && p.get<Clip>(b) && p.settings()->width == 1920);
    CHECK(shotScale(p, {0, 0, 1, 1}) == 1 && shotScale(p, {.4, .4, .45, .42}) == 2);

    // Внизу посередине — обычное место; иначе — своё
    CHECK(placeLike(p, {.3, .8, .7, .9}).isNull());
    const CueStyle own = styleFrom(placeLike(p, {.1, .1, .3, .25}));
    CHECK(own.edge == CueStyle::Bottom && own.offset == 810 && own.side == -576);
    { Project q = p; ProjectSettings t = s; t.width = 1080; t.height = 1920; q.put(t); const CueStyle o = styleFrom(placeLike(q, {.1, .1, .3, .5})); CHECK(o.offset == 960 && o.side == -324); }

    const auto put = [&](double at, const Part &box) { Project q = p; const Id id = addRead(q, std::int64_t(at * kFlicks), "HELLO", box); return *q.get<Cue>(id); };
    const Part usual{.3, .8, .7, .9};
    CHECK(put(1, usual).start == kFlicks && put(1, usual).end == 4 * kFlicks && styleFrom(put(1, usual).style).edge == CueStyle::Bottom && styleFrom(put(1, usual).style).offset > generalStyle(p).offset && put(1, usual).text == "HELLO");
    CHECK(put(5, usual).end == 6 * kFlicks);               // верхний клип кончается раньше
    CHECK(put(9.8, usual).end - put(9.8, usual).start == 3 * kFlicks);     // до конца меньше полсекунды
    CHECK(put(1, {.1, .1, .3, .25}).style["offset"].toDouble() == 810);
    CHECK(!(put(1, usual).track == p.get<Cue>(cue)->track) && put(5, usual).track == p.get<Cue>(cue)->track);      // занято — рядом на другой дорожке
    std::printf("Текст в рамке: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
