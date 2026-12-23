// Ключи, скорость клипа и пересчёт таймлайна вслед за ней.
#include "history.h"
#include "speed.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>
#ifdef _WIN32
#include <windows.h>
#endif

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace core;

static Value num(double v) { return {{v}, {}}; }
static bool close(double a, double b, double e = 1e-9) { return std::abs(a - b) <= e; }

static void easings() {
    CHECK(easing(.25, Ease::Linear) == .25 && close(easing(.25, Ease::Smooth), .15625) && close(easing(.5, Ease::In), .125) && close(easing(.5, Ease::Out), .875));
    CHECK(easing(.999, Ease::Hold) == 0 && easing(1, Ease::Hold) == 1);
    for (const Ease e : {Ease::Linear, Ease::Smooth, Ease::In, Ease::Out, Ease::Hold, Ease::Custom}) CHECK(easing(0, e, {.3, 2, .6, -1}) == 0 && easing(1, e, {.3, 2, .6, -1}) == 1 && easing(-3, e) == 0 && easing(3, e) == 1);
    for (double k = 0; k <= 1; k += .05) CHECK(close(easing(k, Ease::Custom, {1 / 3., 1 / 3., 2 / 3., 2 / 3.}), k, 1e-9));
    CHECK(close(easing(.5, Ease::Custom, {.42, 0, .58, 1}), .5, 1e-9) && close(easing(.25, Ease::Custom, {.42, 0, .58, 1}), .12916, 1e-4));   // как ease-in-out в браузерах
    double top = 0;
    for (double k = 0; k <= 1; k += .01) top = std::max(top, easing(k, Ease::Custom, {.34, 1.56, .64, 1}));
    CHECK(top > 1.05 && top < 1.2);                        // перелёт с возвратом
    CHECK(std::isfinite(easing(.5, Ease::Custom, {0, 0, 0, 0})) && std::isfinite(easing(.5, Ease::Custom, {1, 5, 0, -5})));
}

static void keys() {
    const std::int64_t f = kFlicks / 30, n = f / 2;
    Row r;
    r.keys = {{10 * f, num(1), Ease::Linear, {}}, {20 * f, num(3), Ease::Hold, {}}, {30 * f, num(5), Ease::Smooth, {}}, {40 * f, num(-5), Ease::Linear, {}}};
    CHECK(valueAt(r, 0).n[0] == 1 && valueAt(r, 10 * f).n[0] == 1 && close(valueAt(r, 15 * f).n[0], 2) && valueAt(r, 20 * f).n[0] == 3);
    CHECK(valueAt(r, 30 * f - 1).n[0] == 3 && valueAt(r, 30 * f).n[0] == 5 && close(valueAt(r, 35 * f).n[0], 0) && valueAt(r, 400 * f).n[0] == -5);
    CHECK(keyAt(r, 20 * f + n, n) == 1 && keyAt(r, 20 * f + n + 1, n) == -1 && keyAt(r, 20 * f - n, n) == 1 && keyAt(r, 0, n) == -1 && keyAt(r, 40 * f, n) == 3);
    CHECK(segmentAt(r, 10 * f, n) == 0 && segmentAt(r, 25 * f, n) == 1 && segmentAt(r, 40 * f, n) == 2 && segmentAt(r, 5 * f, n) == -1 && segmentAt(r, 45 * f, n) == -1);
    // Поворот — по числам, без кратчайшего пути; цвет — по каналам; слово держится до следующего ключа
    Row turn{Blend::Number, {{0, num(170), Ease::Linear, {}}, {10 * f, num(-170), Ease::Linear, {}}}};
    CHECK(close(valueAt(turn, 5 * f).n[0], 0));
    Row color{Blend::Color, {{0, {{0, 100, 255, 255}, {}}, Ease::Linear, {}}, {10 * f, {{255, 100, 0, 0}, {}}, Ease::Linear, {}}}};
    CHECK(valueAt(color, 2 * f).n == std::vector<double>({51, 100, 204, 204}));
    Row font{Blend::Step, {{0, {{}, "Inter"}, Ease::Linear, {}}, {10 * f, {{}, "Arial"}, Ease::Linear, {}}}};
    CHECK(valueAt(font, 10 * f - 1).word == "Inter" && valueAt(font, 10 * f).word == "Arial");

    // Правила правки
    Keys k;
    Value base = num(1);
    const auto at = [&](std::int64_t i, bool record, bool inside = true) { return Edit{i * f, n, inside, record}; };
    const auto edit = [&](double v, Edit e, Limits l = {}) { change(k, "size", Blend::Number, base, num(v), e, l); };
    edit(2, at(5, false));                                 // ключей нет, записи нет — весь клип
    CHECK(k.empty() && base.n[0] == 2);
    edit(3, at(5, true));                                  // запись — первый ключ
    CHECK(k.find("size")->keys.size() == 1 && base.n[0] == 2 && k.find("size")->keys[0].at == 5 * f);
    edit(5, at(15, true));
    CHECK(k.find("size")->keys.size() == 2 && close(valueAt(*k.find("size"), 10 * f).n[0], 4));
    edit(9, at(15, false));                                // стоим на ключе — правится он
    CHECK(k.find("size")->keys.size() == 2 && k.find("size")->keys[1].value.n[0] == 9 && k.find("size")->keys[0].value.n[0] == 3);
    edit(7, at(10, false));                                // между ключами без записи — всё движение на ту же разницу
    CHECK(k.find("size")->keys[0].value.n[0] == 4 && k.find("size")->keys[1].value.n[0] == 10);
    edit(9, at(10, false), {0, 10.5});                     // предел: один ключ упёрся, другой сдвинут целиком
    CHECK(k.find("size")->keys[0].value.n[0] == 6 && k.find("size")->keys[1].value.n[0] == 10.5);
    edit(8, at(50, true, false));                          // вне клипа ключ не ставится
    CHECK(k.find("size")->keys.size() == 2 && k.find("size")->keys[1].value.n[0] == 8 && k.find("size")->keys[0].value.n[0] == 3.5);
    Keys c;
    Value paint{{1, 2, 3, 4}, {}};
    change(c, "color", Blend::Color, paint, paint, at(0, true));
    change(c, "color", Blend::Color, paint, {{9, 9, 9, 9}, {}}, at(10, true));
    change(c, "color", Blend::Color, paint, {{5, 5, 5, 5}, {}}, at(5, false));     // цвет — во все ключи
    CHECK(c.find("color")->keys[0].value.n[0] == 5 && c.find("color")->keys[1].value.n[3] == 5);

    // Ромб: поставить, убрать; новый ключ внутри отрезка не ломает плавность; последний убран — значение остаётся
    easeAll(k, "size", Ease::Smooth);
    CHECK(!putKey(k, "size", Blend::Number, base, at(5, false)) && !putKey(k, "size", Blend::Number, base, at(5, false, false)) && putKey(k, "size", Blend::Number, base, at(10, false)));
    CHECK(k.find("size")->keys.size() == 3 && k.find("size")->keys[1].ease == Ease::Smooth && close(k.find("size")->keys[1].value.n[0], 5.75));
    CHECK(putKey(k, "turn", Blend::Number, num(30), at(10, false)) && k.frames() == std::vector<std::int64_t>({5 * f, 10 * f, 15 * f}));
    moveKeys(k, 10 * f, 15 * f, n);                        // оба ряда; у «размера» на новом месте остался перенесённый
    CHECK(k.find("size")->keys.size() == 2 && close(k.find("size")->keys[1].value.n[0], 5.75) && k.find("turn")->keys[0].at == 15 * f);
    CHECK(dropKey(k, "size", base, at(5, false)) && !dropKey(k, "size", base, at(5, false)) && base.n[0] == 2);
    CHECK(dropKey(k, "size", base, at(15, false)) && !k.find("size") && close(base.n[0], 5.75) && k.find("turn"));

    // Запись в файл и обратно; испорченное не роняет
    easeAll(k, "turn", Ease::Custom, {.1, 2, .3, -4});
    k.set("font", font);
    Clip clip;
    clip.id = {1, 1};
    clip.keys = k;
    clip.out = 77;
    clip.keepPitch = false;
    Json j;
    CHECK(Json::parse(clip.json().dump(), j));
    const auto back = std::static_pointer_cast<const Clip>(readObject(Kind::Clip, j));
    CHECK(back->keys == k && back->out == 77 && !back->keepPitch && !(Keys() == k));
    CHECK(Json::parse(R"({"a":{"blend":9,"keys":[[5,77,[1]],[5,0,[2]],[1,0,[3]],[7],"x",[9,0,[]]]},"b":3,"c":{"keys":[]}})", j));
    const Keys bad = Keys::parse(j);
    CHECK(bad.names() == std::vector<std::string>{"a"} && bad.find("a")->keys.size() == 2 && bad.find("a")->keys[0].value.n[0] == 3 && bad.find("a")->keys[1].ease == Ease::Linear);
    CHECK(Json::parse(R"({"id":"00000000000000010000000000000001","speedNum":0,"speedDen":-4,"start":5})", j) && insideFile(*std::static_pointer_cast<const Clip>(readObject(Kind::Clip, j)), 9) == 4);
}

static void placement() {
    Clip c;
    c.start = kFlicks;
    c.length = kFlicks;
    CHECK(placementAt(c, 0) == Placement{});
    const auto put = [&](const char *n, std::int64_t at, std::vector<double> v) { Value b = clipValue(c, n); change(c.keys, n, Blend::Number, b, {std::move(v), {}}, {at, 10, true, true}, clipLimits(n)); };
    put("place", 0, {0, 100});
    put("place", kFlicks, {200, -100});
    put("opacity", 0, {5});
    put("left", 0, {.9});
    c.right = .5;
    c.turn = 30;
    const Placement p = placementAt(c, kFlicks * 3 / 2);
    CHECK(close(p.x, 100) && close(p.y, 0) && p.opacity == 1 && p.left == .9 && close(p.right, .09) && p.turn == 30 && p.size == 1);
    setClipValue(c, "place", {{7, 8}, {}});
    setClipValue(c, "place", {{7}, {}});
    CHECK(c.x == 7 && c.y == 8 && clipValue(c, "place").n == std::vector<double>({7, 8}) && clipValue(c, "нет").n.empty());
}

// ---------------------------------------------------------------- скорость

struct World {
    Project p;
    Id video{1, 1}, video2{1, 2}, audio{1, 3}, audio2{1, 4}, subs{1, 5}, image{1, 6}, mask{1, 7}, movie{2, 1}, song{2, 2}, picture{2, 3};
    std::int64_t f;
    std::uint64_t next = 1;
    explicit World(std::int64_t fpsNum = 30, std::int64_t fpsDen = 1) {
        ProjectSettings s;
        s.fpsNum = fpsNum;
        s.fpsDen = fpsDen;
        p.put(s);
        f = Grid(p).time(1);
        const auto track = [&](Id id, TrackType t, double order) { Track x; x.id = id; x.type = int(t); x.order = order; p.put(x); };
        track(subs, TrackType::Subs, 0); track(image, TrackType::Image, 1); track(mask, TrackType::Mask, 2);
        track(video2, TrackType::Video, 3); track(video, TrackType::Video, 4); track(audio, TrackType::Audio, 5); track(audio2, TrackType::Audio, 6);
        const auto media = [&](Id id, MediaType t) { Media x; x.id = id; x.type = int(t); x.duration = 100 * kFlicks; p.put(x); };
        media(movie, MediaType::Video); media(song, MediaType::Audio); media(picture, MediaType::Image);
    }
    std::int64_t t(std::int64_t frame) const { return Grid(p).time(frame); }
    Id clip(Id track, Id media, std::int64_t from, std::int64_t to, std::int64_t in = 0, Id link = {}) {
        Clip c;
        c.id = {3, next++};
        c.track = track; c.media = media; c.link = link; c.start = t(from); c.length = t(to) - t(from); c.in = t(in);
        p.put(c);
        return c.id;
    }
    Id pair(std::int64_t from, std::int64_t to, std::int64_t in = 0) { const Id link{9, next}; const Id v = clip(video, movie, from, to, in, link); clip(audio, movie, from, to, in, link); return v; }
    Id cue(std::int64_t from, std::int64_t to) { Cue c; c.id = {4, next++}; c.track = subs; c.start = t(from); c.end = t(to); p.put(c); return c.id; }
    Id marker(std::int64_t at) { Marker m; m.id = {6, next++}; m.time = t(at); p.put(m); return m.id; }
};
static Clip soundOf(const Project &p, const Id &video) { const Id link = p.get<Clip>(video)->link; Clip r; p.each<Clip>([&](const Clip &c) { if (c.link == link && c.id != video) r = c; }); return r; }
static Pace pace(std::int64_t n, std::int64_t d, bool back = false) { Pace x; x.speed = {n, d}; x.reversed = back; return x; }
static Paced set(const World &w, std::vector<Id> ids, Pace x, PaceRules r = {}) { return setPace(w.p, ids, x, r); }

static void timeline() {
    World w;
    const Id a = w.pair(100, 200, 50), b = w.pair(200, 260), early = w.cue(10, 40), over = w.cue(90, 120), in = w.cue(150, 170), late = w.cue(230, 240), m = w.marker(150), distant = w.marker(210);
    const Id song = w.clip(w.audio2, w.song, 220, 400), before = w.clip({1, 4}, w.song, 0, 150);
    Clip keyed = *w.p.get<Clip>(a);
    keyed.keys.set("size", {Blend::Number, {{0, num(1), Ease::Linear, {}}, {w.t(31), num(2), Ease::Linear, {}}, {w.t(100), num(3), Ease::Linear, {}}}});
    w.p.put(keyed);
    Cue ck = *w.p.get<Cue>(in);
    ck.keys.set("size", {Blend::Number, {{0, num(1), Ease::Linear, {}}, {w.t(1), num(2), Ease::Linear, {}}, {w.t(20), num(3), Ease::Linear, {}}}});
    w.p.put(ck);
    const auto at = [&](const Project &p, Id c, std::int64_t from, std::int64_t to) { const auto x = p.get<Cue>(c); return x->start == w.t(from) && x->end == w.t(to); };
    const auto clipAt = [&](const Project &p, Id c, std::int64_t from, std::int64_t to) { const auto x = p.get<Clip>(c); return x->start == w.t(from) && x->start + x->length == w.t(to); };

    // Вдвое быстрее: всё после съезжает, внутри сжимается
    const Paced r = set(w, {a}, pace(2, 1));
    const Project &p = r.project;
    CHECK(clipAt(p, a, 100, 150) && clipAt(p, b, 150, 210) && at(p, early, 10, 40) && at(p, over, 90, 110) && at(p, in, 125, 135) && at(p, late, 180, 190));
    CHECK(p.get<Marker>(m)->time == w.t(125) && p.get<Marker>(distant)->time == w.t(160) && clipAt(p, song, 170, 350) && clipAt(p, before, 0, 150));
    CHECK(p.get<Clip>(a)->in == w.t(50) && p.get<Clip>(a)->out == w.t(150) && insideFile(*p.get<Clip>(a), w.t(110)) == w.t(70));
    const auto rel = [&](const Row *x) { std::vector<std::int64_t> v; for (const auto &k : x->keys) v.push_back(k.at / w.f); return v; };
    CHECK(rel(p.get<Clip>(a)->keys.find("size")) == std::vector<std::int64_t>({0, 16, 50}) && rel(p.get<Cue>(in)->keys.find("size")) == std::vector<std::int64_t>({0, 1, 10}));
    const Clip s = soundOf(p, a);
    CHECK(s.start == w.t(100) && s.length == w.t(50) && s.speedNum == 2 && s.in == w.t(50) && s.out == w.t(150) && s.keepPitch);
    CHECK(soundOf(p, b).start == w.t(150) && r.moved(w.t(150)) == w.t(125) && r.moved(w.t(50)) == w.t(50) && r.moved(w.t(300)) == w.t(250));
    // Назад к 1× — точно как было, даже после 10×
    for (const auto &x : {pace(10, 1), pace(3, 2), pace(37, 100), pace(1, 10), pace(7, 3, true)}) {
        const std::vector<Id> ids{a};
        const Project q = setPace(setPace(w.p, ids, x).project, ids, pace(1, 1)).project;
        const auto c = q.get<Clip>(a);
        CHECK(c->start == keyed.start && c->length == keyed.length && c->in == keyed.in && pieceEnd(*c) == pieceEnd(keyed) && clipAt(q, b, 200, 260));
        const Clip z = soundOf(q, a);
        CHECK(z.start == keyed.start && z.length == keyed.length && z.in == keyed.in && pieceEnd(z) == pieceEnd(keyed));
    }
    // Медленнее: раздвигается, даже если дырки не закрывают; быстрее без «Закрывать дырки» — дальнее стоит
    PaceRules open;
    open.closeGaps = false;
    const Paced slow = set(w, {a}, pace(1, 2), open), gap = set(w, {a}, pace(2, 1), open);
    CHECK(clipAt(slow.project, a, 100, 300) && clipAt(slow.project, b, 300, 360) && at(slow.project, late, 330, 340) && at(slow.project, over, 90, 140));
    CHECK(clipAt(gap.project, a, 100, 150) && clipAt(gap.project, b, 200, 260) && at(gap.project, late, 230, 240) && at(gap.project, in, 125, 135) && clipAt(gap.project, song, 220, 400));
    // Галочка выключена: внутри стоит, позже — сдвиг
    PaceRules apart;
    apart.together = false;
    const Project q = set(w, {a}, pace(2, 1), apart).project;
    CHECK(at(q, over, 90, 120) && at(q, in, 150, 170) && at(q, late, 180, 190) && clipAt(q, b, 150, 210) && q.get<Marker>(m)->time == w.t(150) && q.get<Marker>(distant)->time == w.t(160));
    CHECK(rel(q.get<Clip>(a)->keys.find("size")) == std::vector<std::int64_t>({0, 16, 50}));
    // Запертое не меняется
    World l = w;
    for (Id id : {w.subs, w.audio}) { Track t = *l.p.get<Track>(id); t.locked = true; l.p.put(t); }
    const Project lp = set(l, {a}, pace(2, 1)).project;
    CHECK(at(lp, in, 150, 170) && at(lp, late, 230, 240) && soundOf(lp, a).speedNum == 1 && soundOf(lp, a).length == w.t(100) && soundOf(lp, b).start == w.t(200) && clipAt(lp, b, 150, 210));
    Track lock = *l.p.get<Track>(w.video);
    lock.locked = true;
    l.p.put(lock);
    CHECK(same(set(l, {a}, pace(2, 1)).project, l.p));
    // Отмена возвращает всё
    Project undo = p;
    apply(undo, diff(w.p, p), true);
    CHECK(same(undo, w.p) && !same(p, w.p));
}

static void collisions() {
    // Видео поверх другого: вокруг ничего; длиннее и не помещается — на дорожку выше
    World w;
    const Id base = w.pair(0, 300), top = w.clip(w.video2, w.movie, 100, 150), next = w.clip(w.video2, w.movie, 160, 200), c = w.cue(120, 140);
    CHECK(onlyItself(w.p, std::vector<Id>{top}) && onlyItself(w.p, std::vector<Id>{base}) && !onlyItself(w.p, std::vector<Id>{base, top, next}));
    const Paced fast = set(w, {top}, pace(2, 1));
    CHECK(fast.project.get<Clip>(top)->length == w.t(25) && fast.project.get<Clip>(next)->start == w.t(160) && fast.project.get<Cue>(c)->start == w.t(120) && fast.moved(w.t(200)) == w.t(200) && fast.moved(w.t(120)) == w.t(110));
    const Project slow = set(w, {top}, pace(1, 2)).project;
    const auto t = slow.get<Clip>(top);
    CHECK(t->length == w.t(100) && t->track != w.video2 && slow.get<Track>(t->track)->type == int(TrackType::Video) && slow.get<Track>(t->track)->order < 3 && slow.get<Track>(t->track)->order > 2 && slow.get<Track>(t->track)->name == "Видео 3");
    CHECK(slow.get<Clip>(next)->track == w.video2 && slow.get<Clip>(base)->track == w.video);
    // Выключенная дорожка с видео не мешает пересчёту
    World h = w;
    Track off = *h.p.get<Track>(w.video2);
    off.visible = false;
    h.p.put(off);
    CHECK(!onlyItself(h.p, std::vector<Id>{base}) && set(h, {base}, pace(2, 1)).project.get<Cue>(c)->start == w.t(60));
    // Много реплик подряд в 10×: короче кадра не бывает, лишние уходят выше, ничего не пересекается
    World d;
    const Id a = d.pair(0, 300);
    for (int i = 0; i < 300; i += 3) d.cue(i, i + 3);
    const Project q = set(d, {a}, pace(10, 1)).project;
    std::map<Id, std::vector<std::pair<std::int64_t, std::int64_t>>> on;
    q.each<Cue>([&](const Cue &x) { on[x.track].push_back({x.start, x.end}); CHECK(x.end - x.start >= d.f && x.start % d.f == 0); });
    std::size_t cues = 0;
    for (auto &[id, v] : on) {
        std::sort(v.begin(), v.end());
        cues += v.size();
        CHECK(q.get<Track>(id)->type == int(TrackType::Subs));
        for (std::size_t i = 1; i < v.size(); ++i) CHECK(v[i].first >= v[i - 1].second);
    }
    CHECK(cues == 100 && on.size() >= 4 && on.size() <= 6);
}

static void several() {
    World w;
    const Id a = w.pair(0, 100), b = w.pair(100, 200), c = w.pair(200, 300), s = w.cue(250, 260);
    const Paced r = set(w, {c, a}, pace(2, 1));
    const auto start = [&](Id x) { return r.project.get<Clip>(x)->start / w.f; };
    CHECK(start(a) == 0 && start(b) == 50 && start(c) == 150 && r.project.get<Clip>(c)->length == w.t(50) && r.project.get<Clip>(b)->length == w.t(100) && r.project.get<Cue>(s)->start == w.t(175));
    CHECK(r.moved(w.t(250)) == w.t(175) && soundOf(r.project, c).start == w.t(150));
    // Пересекаются — одна группа: остальное считается один раз, по нижнему
    World g;
    const Id low = g.pair(0, 200), top = g.clip(g.video2, g.movie, 50, 100), after = g.pair(200, 300), cue = g.cue(100, 120);
    const Project p = set(g, {low, top}, pace(2, 1)).project;
    CHECK(p.get<Clip>(low)->length == g.t(100) && p.get<Clip>(top)->start == g.t(25) && p.get<Clip>(top)->length == g.t(25) && p.get<Clip>(after)->start == g.t(100) && p.get<Cue>(cue)->start == g.t(50));
}

static void sound() {
    // Звук сцеплён, но выходит за края видео и сдвинут в файле: после любой скорости он на том же месте относительно картинки
    for (const auto &fps : {std::pair<int, int>{30, 1}, {24000, 1001}, {25, 1}, {60000, 1001}})
        for (const auto &x : {pace(1, 10), pace(1, 2), pace(3, 2), pace(10, 1), pace(1, 1, true), pace(3, 2, true)}) {
            World w(fps.first, fps.second);
            const Id v = w.pair(100, 200, 50);
            Clip a = soundOf(w.p, v);
            a.start = w.t(80); a.length = w.t(210) - a.start; a.in = w.t(33);        // сдвиг на 3 кадра
            w.p.put(a);
            const Project p = set(w, {v}, x).project;
            const Clip c = *p.get<Clip>(v), s = soundOf(p, v);
            const std::int64_t off = insideFile(s, c.start) - insideFile(c, c.start);
            CHECK(std::abs(off - w.t(3)) <= 2 && s.start >= 0 && s.start % w.f == 0 && s.speedNum == c.speedNum && s.reversed == x.reversed);
            // Края — не дальше полукадра от точного места
            const double k = x.speed.value(), left = double(w.t(x.reversed ? 10 : 20)) / k, exact = std::max(0., double(c.start) - left);
            CHECK(std::abs(double(s.start) - exact) <= double(w.f) * .51 + std::abs(left * (double(c.length) / (double(w.t(100)) / k) - 1)));
        }
    // Звук шёл с другой скоростью: остаётся весь свой кусок
    World w;
    const Id v = w.pair(0, 100);
    Clip a = soundOf(w.p, v);
    a.speedNum = 2; a.length = w.t(50);
    w.p.put(a);
    const Clip s = soundOf(set(w, {v}, pace(4, 1)).project, v);
    CHECK(s.speedNum == 4 && s.length == w.t(25) && pieceEnd(s) - s.in == w.t(100));
}

static void limits() {
    World w;
    const Id a = w.clip(w.video, w.movie, 0, 100), tiny = w.clip(w.video, w.movie, 200, 202), shorty = w.clip(w.video, w.movie, 300, 310);
    const auto len = [&](Id c, Speed s) { return lengthAt(w.p, *w.p.get<Clip>(c), s) / w.f; };
    CHECK(len(a, {50, 1}) == 10 && len(a, {1, 50}) == 1000 && len(a, {3, 2}) == 67 && len(a, {-1, 5}) == 100);
    Speed s{10, 1};
    CHECK(lengthAt(w.p, *w.p.get<Clip>(shorty), s) == w.t(3) && s == Speed{10, 3});   // не короче 0,1 с
    s = {2, 1};
    CHECK(lengthAt(w.p, *w.p.get<Clip>(tiny), s) == w.t(2) && s == Speed{1, 1});       // уже короче — быстрее некуда
    s = {1, 2};
    CHECK(lengthAt(w.p, *w.p.get<Clip>(tiny), s) == w.t(4) && s == Speed{1, 2});
    const auto by = [&](Id c, std::int64_t frames) { return speedFor(w.p, *w.p.get<Clip>(c), w.t(frames)); };
    CHECK(by(a, 67) == Speed{100, 67} && by(a, 1) == Speed{10, 1} && by(a, 5000) == Speed{1, 10} && by(a, 100) == Speed{1, 1} && by(shorty, 1) == Speed{10, 3});
    std::mt19937 r(3);
    for (const auto &fps : {std::pair<int, int>{30, 1}, {24000, 1001}, {60000, 1001}}) {
        World q(fps.first, fps.second);
        const Id c = q.clip(q.video, q.movie, 17, 17 + 523);
        for (int i = 0; i < 300; ++i) {                    // длина → скорость → та же длина
            const std::int64_t frames = 53 + r() % 5000;
            Speed x = speedFor(q.p, *q.p.get<Clip>(c), q.t(frames));
            CHECK(lengthAt(q.p, *q.p.get<Clip>(c), x) == q.t(17 + frames) - q.t(17));
        }
    }
}

static FrameIndex index(int fpsNum, int fpsDen, int count, bool uneven = false) {
    std::vector<Packet> k;
    std::int64_t t = 0;
    for (int i = 0; i < count; ++i) { const std::int64_t d = uneven ? fpsDen * (1 + i * 7 % 3) : fpsDen; k.push_back({t, t, d, i % 30 == 0, false}); t += d; }
    return FrameIndex::build(k, 1, fpsNum, 0);
}

static void frames() {
    std::mt19937 r(1);
    for (const auto &fps : {std::pair<int, int>{30, 1}, {24000, 1001}, {30000, 1001}, {60, 1}})
        for (const auto &x : {pace(1, 10), pace(1, 2), pace(1, 1), pace(3, 2), pace(10, 1), pace(1, 1, true), pace(1, 10, true), pace(3, 2, true), pace(10, 1, true)}) {
            World w(fps.first, fps.second);
            const Id v = w.clip(w.video, w.movie, 7, 307, 40);
            const Project p = set(w, {v}, x).project;
            const Clip c = *p.get<Clip>(v);
            const Grid g(p);
            const FrameIndex same = index(fps.first, fps.second, 600);
            bool ok = true, held = true;
            const std::int64_t first = g.nearest(c.start), n = g.nearest(c.start + c.length) - first;
            std::int64_t shown = -1, since = 0;
            for (std::int64_t i = 0; i < n; ++i) {
                // Точная дробь: вперёд — целая часть, назад — последний кадр строго раньше
                const std::int64_t num = i * c.speedNum, den = c.speedDen;
                const std::int64_t want = x.reversed ? 340 - num / den - 1 : 40 + num / den;
                const int got = shownFrame(c, same, g.time(first + i));
                ok &= got == want;
                if (got != want) std::printf("      кадр %lld: %d вместо %lld\n", static_cast<long long>(i), got, static_cast<long long>(want));
                if (got != shown) { shown = got; since = i; }
                held &= firstShown(c, same, g, g.time(first + i)) == (x.speed.value() < 1 ? g.time(first + since) : g.time(first + i));
            }
            CHECK(ok);
            CHECK(held);
        }
    // Неровные кадры телефона: сверка с простым перебором
    const FrameIndex uneven = index(60, 1, 400, true);
    for (int i = 0; i < 500; ++i) {
        Clip c;
        c.start = std::int64_t(r() % 100) * kFlicks / 30;
        c.length = std::int64_t(1 + r() % 300) * kFlicks / 30;
        c.in = std::int64_t(r() % 1000) * kFlicks / 1000;
        c.speedNum = 1 + r() % 30;
        c.speedDen = 1 + r() % 10;
        c.reversed = r() % 2;
        const std::int64_t t = c.start + std::int64_t(r() % (c.length / 1000)) * 1000, f = insideFile(c, t), slack = kFlicks / 120 < kFlicks / 1000 ? kFlicks / 120 : kFlicks / 1000;
        int want = 0;
        for (int k = 0; k < uneven.size(); ++k) if (c.reversed ? uneven.time(k) + slack < f : uneven.time(k) - slack <= f) want = k;
        CHECK(shownFrame(c, uneven, t) == want);
    }
}

static void fps() {
    World w;
    const Id a = w.clip(w.video, w.movie, 30, 90);
    Clip c = *w.p.get<Clip>(a);
    c.keys.set("size", {Blend::Number, {{0, num(1), Ease::Linear, {}}, {w.t(1), num(2), Ease::Linear, {}}, {w.t(2), num(3), Ease::Linear, {}}, {w.t(30), num(4), Ease::Linear, {}}}});
    w.p.put(c);
    const Project p = withFps(w.p, 10, 1);                  // три ключа рядом — на трёх кадрах подряд
    std::vector<std::int64_t> v;
    for (const auto &k : p.get<Clip>(a)->keys.find("size")->keys) v.push_back(k.at * 10 / kFlicks);
    CHECK(v == std::vector<std::int64_t>({0, 1, 2, 10}));
    // Маска с ключом на каждом кадре при ускорении: на кадре — ближайший, лишних нет
    Mask m;
    m.id = {7, 1};
    m.track = w.mask;
    m.start = w.t(30);
    m.end = w.t(90);
    Row row;
    for (int i = 0; i < 60; ++i) row.keys.push_back({w.t(i), num(i), Ease::Linear, {}});
    m.keys.set("shape", row);
    w.p.put(m);
    const Project q = set(w, {a}, pace(3, 1)).project;
    const auto r = q.get<Mask>(m.id);
    CHECK(r->start == w.t(30) && r->end == w.t(50) && r->keys.find("shape")->keys.size() == 21);
    bool ok = true;
    for (std::size_t i = 0; i < 20; ++i) ok &= r->keys.find("shape")->keys[i].at == w.t(std::int64_t(i)) && r->keys.find("shape")->keys[i].value.n[0] == double(i * 3);
    CHECK(ok);
}

static void big() {
    World w;
    std::vector<Id> ids;
    for (int i = 0; i < 1000; ++i) ids.push_back(w.pair(i * 100, i * 100 + 100));
    for (int i = 0; i < 20000; ++i) w.cue(i * 5, i * 5 + 5);
    const auto t = std::chrono::steady_clock::now();
    const Project p = set(w, {ids[3]}, pace(3, 2)).project;
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
    CHECK(p.get<Clip>(ids[4])->start == w.t(367));
    std::printf("  1000 клипов со звуком и 20 000 реплик: пересчёт за %.0f мс\n", ms);
#ifdef NDEBUG
    CHECK(ms < 300);
#endif
}

int main() {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif
    easings();
    keys();
    placement();
    timeline();
    collisions();
    several();
    sound();
    limits();
    frames();
    fps();
    big();
    std::printf("Ключи и скорость: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
