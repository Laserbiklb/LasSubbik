// Вкладка «Звук»: что считается выбранным и правки сразу многим.
#include "soundpick.h"
#include "sequence.h"
#include <cstdio>
#include <cstdlib>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace core;
static std::int64_t sec(double s) { return std::int64_t(s * double(kFlicks)); }

int main() {
#ifdef _WIN32
    std::system("chcp 65001 >nul");
#endif
    Project p;
    CHECK(!hasSounds(p) && !mainSound(p));
    const auto track = [&](int n, TrackType type, bool main = false) { Track t; t.id = {2, std::uint64_t(n)}; t.type = int(type); t.order = n; t.main = main; p.put(t); return t.id; };
    const auto clip = [&](int n, const Id &on, double at, Id link = {}, Id group = {}) { Clip c; c.id = {3, std::uint64_t(n)}; c.track = on; c.start = sec(at); c.length = sec(4); c.link = link; c.group = group; p.put(c); return c.id; };
    const Id v = track(1, TrackType::Video, true), a = track(2, TrackType::Audio), b = track(3, TrackType::Audio, true), l = track(4, TrackType::Audio);
    { Track t = *p.get<Track>(l); t.locked = true; p.put(t); }
    const Id film = clip(1, v, 0, {5, 1}), sound = clip(2, a, 0, {5, 1}), song = clip(3, b, 2), late = clip(4, b, 10, {}, {6, 1}), pair = clip(5, a, 10, {}, {6, 1}), kept = clip(6, l, 0), mute = clip(7, v, 20);
    using Ids = std::vector<Id>;
    CHECK(hasSounds(p) && mainSound(p)->id == b);
    CHECK(soundsOf(p, {film, sound}, film) == Ids{sound} && soundsOf(p, {film, sound}, sound) == Ids{sound});     // сцеплённые — это один
    CHECK(soundsOf(p, {late, pair}, pair) == Ids{pair});                                                         // и соединённые
    CHECK((soundsOf(p, {film, sound, song}, song) == Ids{song, sound}));
    CHECK(soundsOf(p, {mute}, mute).empty() && soundsOf(p, {}, {}).empty() && soundsOf(p, {song}, {}) == Ids{song});
    CHECK((soundsOn(p, b) == Ids{song, late}));
    Project q = p;
    CHECK(changeClips(q, {song, kept, film}, [](Clip &c) { c.volume = .5; }) && q.get<Clip>(song)->volume == .5 && q.get<Clip>(kept)->volume == 1 && q.get<Clip>(film)->volume == 1);
    CHECK(!changeClips(q, {song}, [](Clip &c) { c.volume = .5; }));
    Clip c = *p.get<Clip>(song);
    c.fadeOut = sec(1);
    setFadeLength(c, false, sec(10));
    CHECK(c.fadeIn == sec(3) && c.fadeOut == sec(1));
    setFadeLength(c, true, -5);
    CHECK(c.fadeOut == 0);
    const auto solo = [&] { int n = 0; q.each<Track>([&](const Track &t) { n += t.solo ? 1 << (t.id.b - 2) : 0; }); return n; };
    q = p;
    setSolo(q, a, false, false); setSolo(q, b, false, false);
    CHECK(solo() == 3);
    setSolo(q, a, false, false);
    CHECK(solo() == 2);
    setSolo(q, a, true, false);
    CHECK(solo() == 1);
    setSolo(q, b, false, true);
    CHECK(solo() == 0);
    CHECK(duckUnderFirst(q, b) && q.get<Track>(b)->duck.under == a && duckUnderFirst(q, b));
    CHECK(!duckUnderFirst(q, a) || !(q.get<Track>(a)->duck.under == b));                                        // друг под друга нельзя
    CHECK(!duckUnderFirst(q, v));
    std::printf("Вкладка «Звук»: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
