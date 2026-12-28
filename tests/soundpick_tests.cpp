// Вкладка «Звук»: что считается выбранным и правки сразу многим.
#include "soundpick.h"
#include "sequence.h"
#include <chrono>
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
    {   // Выделено всё в большом проекте: время растёт вместе с числом клипов, а не с его квадратом
        Project big = p;
        Picked all;
        const Clip seen = *p.get<Clip>(film), loud = *p.get<Clip>(sound);
        for (std::uint64_t i = 0; i < 4000; ++i) for (const bool heard : {false, true}) { Clip k = heard ? loud : seen; k.id = {77, i * 2 + heard + 1}; k.link = {78, i + 1}; k.start += std::int64_t(i) * kFlicks; big.put(k); if (!heard) all.insert(k.id); }
        const auto began = std::chrono::steady_clock::now();
        const auto got = soundsOf(big, all, {});
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
        std::printf("  звук четырёх тысяч видео: %.0f мс\n", ms);
        CHECK(got.size() == 4000 && got[0] == (Id{77, 2}) && got[3999] == (Id{77, 8000}) && ms < 1000);
    }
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
    // «Что в звуке»: по файлу, пока не выбрали сами
    {
        Project k;
        const auto media = [&](int n, MediaType type, double length, const char *path = "a.wav") { Media m; m.id = {1, std::uint64_t(n)}; m.type = int(type); m.path = path; m.duration = sec(length); k.put(m); return m.id; };
        const auto lane = [&](int n) { Track t; t.id = {2, std::uint64_t(n)}; t.type = int(TrackType::Audio); t.order = n; k.put(t); return t.id; };
        const auto piece = [&](int n, const Id &on, const Id &of, double at, double length) { Clip x; x.id = {3, std::uint64_t(n)}; x.track = on; x.media = of; x.start = sec(at); x.length = sec(length); k.put(x); return x.id; };
        const Id one = lane(1), two = lane(2), empty = lane(3);
        const Id film_ = media(1, MediaType::Video, 60), talk = media(2, MediaType::Audio, 60), tune = media(3, MediaType::Audio, 60), step = media(4, MediaType::Audio, 9.9), mic = media(5, MediaType::Audio, 5, ":data/audio/recordings/Запись.wav"), nest = media(6, MediaType::Compound, 60);
        const Id a1 = piece(1, one, film_, 0, 8), b1 = piece(2, one, talk, 10, 5), c1 = piece(3, two, tune, 0, 3), d1 = piece(4, two, step, 20, 9), e1 = piece(5, two, mic, 40, 5), f1 = piece(6, two, nest, 50, 1);
        const ShareOf none, heard = [&](const Media &m, int) -> std::optional<double> { return m.id == talk ? .6 : m.id == tune ? .1 : 0; };
        const auto of = [&](const Id &id, const ShareOf &s) { return contentOf(k, *k.get<Clip>(id), s); };
        using K = SoundKind;
        CHECK(of(a1, heard) == K::Mix && of(f1, heard) == K::Mix && of(b1, heard) == K::Voice && of(c1, heard) == K::Music && of(d1, heard) == K::Sounds && of(e1, none) == K::Voice);
        CHECK(of(b1, none) == K::Music);                       // ещё не слушали — по длине файла, а не куска
        CHECK(contentOf(k, {c1, d1}, heard) == std::nullopt && contentOf(k, {b1, e1}, heard) == K::Voice && !contentOf(k, std::vector<Id>{}, heard));
        CHECK(trackContent(k, one, heard) == K::Mix && trackContent(k, two, heard) == K::Sounds && trackContent(k, empty, heard) == K::Sounds);
        CHECK(unheard(k).size() == 3);                         // видео, запись и составной слушать незачем
        CHECK(changeClips(k, {b1, c1}, [](Clip &x) { x.content = SoundKind::Sounds; }) && of(b1, heard) == K::Sounds && unheard(k).size() == 1);
        CHECK(!changeClips(k, {b1}, [](Clip &x) { x.content = SoundKind::Sounds; }));
        // «Тише под речь» — сначала под ту дорожку, где голос
        changeClips(k, {b1, a1}, [](Clip &x) { x.content = SoundKind::Voice; });
        const Id four = lane(4);
        { Track t = *k.get<Track>(two); t.order = 0; k.put(t); }
        CHECK(duckUnderFirst(k, four, heard) && k.get<Track>(four)->duck.under == one);
    }
    std::printf("Вкладка «Звук»: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
