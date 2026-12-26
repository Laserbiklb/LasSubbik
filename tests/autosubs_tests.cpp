// Автосубтитры: что распознаётся, слова в реплики, вставка.
#include "autosubs.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace core;
static std::int64_t ms(double s) { return std::int64_t(std::llround(s * double(kFlicks / 1000))); }
static std::int64_t sec(double s) { return ms(s * 1000); }
static const Id V{2, 1}, A1{2, 2}, A2{2, 3}, S1{2, 4}, F{3, 1}, G{3, 2}, K{1, 1}, Ka{1, 2}, B{1, 3}, Ba{1, 4}, M{1, 5};

// Видео со звуком 0–10 (с 20-й секунды файла) и 10–14 вдвое быстрее; музыка из звукового файла
static Project project() {
    Project p;
    ProjectSettings s; s.fpsNum = 25; p.put(s);
    const auto track = [&](const Id &id, TrackType t, const char *name, double order, bool main) { Track x; x.id = id; x.type = int(t); x.name = name; x.order = order; x.main = main; p.put(x); };
    track(S1, TrackType::Subs, "Субтитры 1", -1, true); track(V, TrackType::Video, "Видео 1", 0, true); track(A1, TrackType::Audio, "Аудио 1", 1, true); track(A2, TrackType::Audio, "Аудио 2", 2, false);
    for (const Id &id : {F, G}) { Media m; m.id = id; m.path = id == F ? "a.mp4" : "m.mp3"; m.print = id == F ? "aa" : "mm"; m.type = id == F ? 0 : 1; m.duration = sec(100); p.put(m); }
    const auto clip = [&](const Id &id, const Id &on, const Id &file, double at, double length, double in, int link, int speed) { Clip c; c.id = id; c.track = on; c.media = file; c.start = sec(at); c.length = sec(length); c.in = sec(in); if (speed > 1) { c.speedNum = speed; c.out = sec(in + length * speed); } if (link) c.link = {4, std::uint64_t(link)}; p.put(c); };
    clip(K, V, F, 0, 10, 20, 1, 1); clip(Ka, A1, F, 0, 10, 20, 1, 1); clip(B, V, F, 10, 4, 50, 2, 2); clip(Ba, A1, F, 10, 4, 50, 2, 2); clip(M, A2, G, 0, 14, 0, 0, 1);
    return p;
}
template <class T, class F2> static Project with(Project p, const Id &id, F2 f) { T x = *p.get<T>(id); f(x); p.put(x); return p; }

static void hearing() {
    const Project p = project();
    const ToHear all = toHear(p);
    CHECK(all.clips.size() == 2 && !all.backwards && all.clips[0].way == std::vector{Ka} && all.clips[1].way == std::vector{Ba});     // музыка и само видео — нет
    if (all.clips.size() != 2) return;
    CHECK(all.clips[0].from == 0 && all.clips[0].to == sec(10) && all.clips[0].inFile(sec(3)) == sec(23));
    CHECK(all.clips[1].inFile(sec(12)) == sec(54) && all.clips[1].outside(sec(54)) == sec(12));       // вдвое быстрее
    const ToHear part = toHear(p, Range{sec(4), sec(11)});
    CHECK(part.clips.size() == 2 && part.clips[0].from == sec(4) && part.clips[0].to == sec(10) && part.clips[1].to == sec(11));
    CHECK(toHear(p, Range{sec(20), sec(30)}).clips.empty());
    CHECK(toHear(with<Clip>(p, Ka, [](Clip &c) { c.off = true; })).clips.size() == 2);                // выключенный — тоже
    CHECK(toHear(with<Track>(p, A1, [](Track &t) { t.muted = true; })).clips.size() == 2);
    const ToHear back = toHear(with<Clip>(p, Ka, [](Clip &c) { c.reversed = true; }));
    CHECK(back.clips.size() == 1 && back.backwards);

    const HeardClip was = part.clips[0];
    CHECK(unchanged(p, was));
    CHECK(unchanged(with<Clip>(p, Ka, [](Clip &c) { c.volume = .5; c.off = true; }), was));           // громкость речь не меняет
    CHECK(unchanged(with<Media>(p, F, [](Media &m) { m.path = "другое место/a.mp4"; }), was));        // тот же файл переехал
    CHECK(!unchanged(with<Media>(p, F, [](Media &m) { m.path = "b.mp4"; m.print = "bb"; }), was));
    CHECK(!unchanged(with<Clip>(p, Ka, [](Clip &c) { c.start += sec(1); }), was));
    CHECK(!unchanged(with<Clip>(p, Ka, [](Clip &c) { c.in += sec(1); }), was));
    CHECK(!unchanged(with<Clip>(p, Ka, [](Clip &c) { c.length -= sec(1); }), was));
    CHECK(!unchanged(with<Clip>(p, Ka, [](Clip &c) { c.speedNum = 2; }), was));
    { Project q = p; q.erase<Clip>(Ka); CHECK(!unchanged(q, was)); }

    // Внутри составного: время и скорость — внешние, видно только то, что в нём не подрезано
    const Compounded c = compound(p, {B}, "Составной");
    CHECK(bool(c.clip));
    const ToHear in = toHear(c.project);
    CHECK(in.clips.size() == 2 && in.clips[1].way.size() == 2 && in.clips[1].way.back() == Ba && in.clips[1].from == sec(10) && in.clips[1].inFile(sec(12)) == sec(54));
    const Id sound = c.clip;
    if (in.clips.size() != 2) return;
    const Project cut = with<Clip>(c.project, sound, [](Clip &x) { x.length = sec(1); });
    CHECK(toHear(cut).clips.back().to == sec(11) && !unchanged(cut, in.clips[1]) && unchanged(cut, in.clips[0]));
    const Project fast = with<Clip>(c.project, sound, [](Clip &x) { x.speedNum = 2; x.out = x.in + x.length; x.length /= 2; });
    CHECK(toHear(fast).clips.back().clip.speedNum == 4 && toHear(fast).clips.back().inFile(sec(11)) == sec(54));
}

static std::vector<HeardWord> said(std::initializer_list<const char *> words, double step = 300, double length = 250, double at = 0) {
    std::vector<HeardWord> r;
    for (const char *w : words) { r.push_back({ms(at), ms(at + length), w}); at += step; }
    return r;
}
static void cues() {
    const auto all = [](const std::vector<HeardWord> &w, double to = 100000) { return cuesFrom(w, 0, ms(to)); };
    CHECK(all({}).empty());
    {   // Конец предложения; короткая реплика держится 0,7 с, но не дольше начала следующей
        const auto r = all(said({"Hello.", "How", "are", "you?"}));
        CHECK(r.size() == 2 && r[0] == HeardCue{0, ms(300), "Hello."} && r[1] == HeardCue{ms(300), ms(1300), "How are you?"});
        const auto one = all(said({"Hi!"}));
        CHECK(one.size() == 1 && one[0].to == ms(700));
    }
    {   // Пауза: 699 мс — ещё та же реплика, 700 — новая
        CHECK(all({{0, ms(300), "one"}, {ms(999), ms(1300), "two"}}).size() == 1);
        CHECK(all({{0, ms(300), "one"}, {ms(1000), ms(1300), "two"}}).size() == 2);
    }
    {   // 84 знака вместе с пробелами, русские буквы — тоже по одному знаку
        const std::string w20(20, 'a'), w21 = w20 + "b";
        std::vector<HeardWord> v;
        for (int i = 0; i < 4; ++i) v.push_back({ms(i * 300), ms(i * 300 + 250), i ? w20 : w21});
        CHECK(all(v).size() == 1);                 // 21 + 3 · 20 + 3 = 84
        v[1].text = w21;
        CHECK(all(v).size() == 2);
        std::string ru; for (int i = 0; i < 20; ++i) ru += "я";
        for (HeardWord &x : v) x.text = ru;
        CHECK(all(v).size() == 1);
    }
    {   // Не поместилось по времени: режется по запятой, если она не раньше середины
        const auto late = all(said({"a", "b", "c", "d,", "e", "f"}, 1200, 1100));
        CHECK(late.size() == 2 && late[0].text == "a b c d," && late[1].text == "e f");
        const auto early = all(said({"a", "b,", "c", "d", "e", "f"}, 1200, 1100));
        CHECK(early.size() == 2 && early[0].text == "a b, c d e" && early[1].text == "f");
        const auto last = all(said({"a", "b", "c", "d", "e,", "f"}, 1200, 1100));
        CHECK(last.size() == 2 && last[0].text == "a b c d e," && last[1].text == "f");
    }
    {   // Края клипа
        const auto r = cuesFrom(said({"One.", "Two."}, 1000, 400, 500), ms(500), ms(1700));
        CHECK(r.size() == 2 && r[0].from == ms(500) && r[1].from == ms(1500) && r[1].to == ms(1700));
        const auto edge = cuesFrom({{ms(1950), ms(2010), "x"}}, 0, ms(2000));
        CHECK(edge.size() == 1 && edge[0].from == ms(1900) && edge[0].to == ms(2000));
    }
    const auto j = joined({{ms(1000), ms(3000), "b"}, {0, ms(1500), "a"}, {ms(1050), ms(2000), "c"}});
    CHECK(j.size() == 2 && j[0].text == "a" && j[0].to == ms(1000) && j[1].text == "c");        // от «b» осталось 50 мс
}

static void placing() {
    const Project p = project();
    const std::vector<HeardCue> cues{{ms(1010), ms(1990), "Hi"}, {ms(1990), ms(2100), "there"}};
    const auto lanes = [](const Project &q) { int n = 0; q.each<Track>([&](const Track &t) { n += t.type == int(TrackType::Subs); }); return n; };
    const auto lane = [](const Project &q, const char *text) { Track r; q.each<Cue>([&](const Cue &c) { if (c.text == text) r = *q.get<Track>(c.track); }); return r; };
    const PlacedCues a = placeHeard(p, cues, "Автосубтитры");
    CHECK(a.cues == 2 && lanes(a.project) == 1 && lane(a.project, "Hi").id == S1);
    std::vector<Cue> v;
    a.project.each<Cue>([&](const Cue &c) { v.push_back(c); });
    std::sort(v.begin(), v.end(), [](const Cue &x, const Cue &y) { return x.start < y.start; });
    CHECK(v.size() == 2 && v[0].start == ms(1000) && v[0].end == ms(2000) && v[1].start == ms(2000) && v[1].end == ms(2120) && v[0].original.empty() && v[0].style.isNull());
    // Готовые реплики не трогаются: вторые встают на свою дорожку, третьи — на свою
    const PlacedCues b = placeHeard(a.project, {{0, ms(900), "second"}}, "Автосубтитры");
    CHECK(lanes(b.project) == 2 && lane(b.project, "second").name == "Автосубтитры" && lane(b.project, "Hi").id == S1);
    const PlacedCues c = placeHeard(b.project, {{0, ms(900), "third"}}, "Автосубтитры");
    CHECK(lanes(c.project) == 3 && lane(c.project, "third").name == "Автосубтитры 2");
    CHECK(lane(placeHeard(with<Track>(p, S1, [](Track &t) { t.locked = true; }), cues, "Автосубтитры").project, "Hi").name == "Автосубтитры");
    CHECK(lane(placeHeard(with<Track>(p, S1, [](Track &t) { t.visible = false; }), cues, "Автосубтитры").project, "Hi").name == "Автосубтитры");
    { Project q = p; q.erase<Track>(S1); const PlacedCues d = placeHeard(q, cues, "Автосубтитры"); CHECK(lane(d.project, "Hi").main && lane(d.project, "Hi").name == "Субтитры 1"); }
    CHECK(!placeHeard(p, {}, "Автосубтитры").cues);
    {   // Частые кадры проекта: реплика короче кадра растёт до кадра и не наезжает на следующую
        Project q = p;
        ProjectSettings s = *q.settings(); s.fpsNum = 5; q.put(s);
        const PlacedCues d = placeHeard(q, {{ms(0), ms(100), "a"}, {ms(100), ms(200), "b"}}, "Автосубтитры");
        std::vector<Cue> w;
        d.project.each<Cue>([&](const Cue &x) { w.push_back(x); });
        std::sort(w.begin(), w.end(), [](const Cue &x, const Cue &y) { return x.start < y.start; });
        CHECK(w.size() == 2 && w[0].end - w[0].start == ms(200) && w[1].start >= w[0].end && w[1].end > w[1].start);
    }
}

int main() {
    hearing();
    cues();
    placing();
    std::printf("Автосубтитры: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
