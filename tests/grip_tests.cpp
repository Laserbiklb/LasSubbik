// Громкость мышью на клипе: где линия, точки и уголки, что ловит мышь и что меняет тяга.
#include "levelgrip.h"
#include "fitmark.h"
#include "history.h"
#include "montage.h"
#include "sequence.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace core;
using Hit = LevelHit;
static std::int64_t sec(double s) { return std::int64_t(std::llround(s * double(kFlicks))); }
static bool close(double a, double b, double by = 1e-6) { return std::abs(a - b) < by; }
static const Id kA{1, 1}, kB{1, 2}, kLocked{1, 3};
static const ClipBox kBox{100, 50, 1000, 100};             // клип 10 с: 100 точек в секунде

static Project project() {
    Project p;
    for (int i = 1; i <= 3; ++i) {
        Track t; t.id = {2, std::uint64_t(i)}; t.type = int(TrackType::Audio); t.order = i; t.locked = i == 3; p.put(t);
        Media m; m.id = {3, std::uint64_t(i)}; m.type = 1; m.duration = sec(100); p.put(m);
        Clip c; c.id = {1, std::uint64_t(i)}; c.track = t.id; c.media = m.id; c.start = sec(5); c.length = sec(10); c.in = sec(20); p.put(c);
    }
    return p;
}
static Clip get(const Project &p, const Id &id) { return *p.get<Clip>(id); }
static Project with(Project p, const Clip &c) { p.put(c); return p; }

static void places() {
    CHECK(close(levelY(12, kBox), 50) && close(levelY(20, kBox), 50) && close(levelY(-INFINITY, kBox), 150) && close(levelY(0, kBox), 75, .02));
    for (const double db : {-90., -40., -6., 0., 11.}) CHECK(close(levelAt(levelY(db, kBox), kBox), db));
    CHECK(std::isinf(levelAt(150, kBox)) && close(levelAt(0, kBox), 12));
    Clip c = get(project(), kA);
    c.levels = {{21 * 48000, -6}, {25 * 48000, -20}, {40 * 48000, 0}};       // третья — за краем
    auto d = levelDots(c, kBox);
    CHECK(d.size() == 2 && close(d[0].x, 200) && close(d[1].x, 600) && close(d[0].y, levelY(-6, kBox)));
    CHECK(levelDots(c, {100, 50, 1000, 31}).empty());
    c.speedNum = 2; c.out = sec(40);                       // 20…40 с файла за 10 с
    d = levelDots(c, kBox);
    CHECK(d.size() == 3 && close(d[0].x, 150) && close(d[1].x, 350) && close(d[2].x, 1100));
    c.reversed = true;
    d = levelDots(c, kBox);
    CHECK(d.size() >= 2 && close(d[0].x, 1050, .01) && close(d[1].x, 850, .01));
    CHECK(close(lineDb(c, timeOfSample(c, 25 * 48000)), -20, 1e-3));
    c.volume = 0;
    CHECK(levelDots(c, kBox).empty() && std::isinf(lineDb(c, c.start + sec(1))));
}

static void hits() {
    Clip c = get(project(), kA);
    const double y0 = levelY(0, kBox);
    const auto at = [&](double x, double y) { return levelHit(c, kBox, x, y, 6).what; };
    CHECK(at(500, y0) == Hit::Line && at(500, y0 + 3.9) == Hit::Line && at(500, y0 + 4.5) == Hit::None && at(500, 140) == Hit::None);
    CHECK(at(103, y0) == Hit::None && at(1097, y0) == Hit::None);                    // край подрезки главнее линии
    CHECK(at(110, y0) == Hit::Line && !fadeSeen(c, false) && !fadeSeen(c, true));      // обычные 10 мс — не переход
    c.fadeIn = sec(2); c.fadeOut = sec(3);
    CHECK(at(300, y0) == Hit::In && at(800, 52) == Hit::Out && at(300, 145) == Hit::In && at(110, y0) == Hit::None);      // край перехода — на любой высоте
    CHECK(levelHit(c, kBox, 300, 100, 6, false).what == Hit::In && levelHit(c, kBox, 500, y0, 6, false).what == Hit::None);      // линия спрятана — переход всё равно тянется
    c.fadeInShape = c.fadeOutShape = Fade::Even;
    CHECK(close(seenY(c, c.start, kBox), 150) && close(seenY(c, c.start + sec(1), kBox), 150 - (150 - y0) / 2) && close(seenY(c, c.start + sec(5), kBox), y0) && close(seenY(c, c.start + c.length, kBox), 150));
    CHECK(at(200, 150 - (150 - y0) / 2) == Hit::Line && at(200, y0) == Hit::None);      // линия поднимается вместе со входом
    const auto half = [&](Fade f) { c.fadeInShape = f; return fadePart(c, c.start + sec(1)); };
    CHECK(close(half(Fade::Even), .5) && half(Fade::Smooth) > .7 && close(half(Fade::Fast), .75) && close(half(Fade::Slow), .25));
    {
        Clip n = get(project(), kA);
        putFade(n, false, Fade::Slow);
        CHECK(fadeSeen(n, false) && !fadeSeen(n, true) && n.fadeIn == sec(1) && n.fadeInShape == Fade::Slow);
        putFade(n, false, Fade::Even);
        CHECK(n.fadeIn == sec(1) && n.fadeInShape == Fade::Even);
        dropFade(n, false);
        CHECK(!fadeSeen(n, false) && n.fadeInShape == Fade::Smooth);
    }
    CHECK(levelHit(c, {100, 50, 40, 100}, 110, 55, 6).what == Hit::None && levelHit(c, {100, 50, 1000, 30}, 500, 58, 6).what == Hit::None);
    c.levels = {{22 * 48000, 12}, {25 * 48000, -20}, {25 * 48000 + 960, -40}};
    CHECK(levelHit(c, kBox, 301, 53, 6).index == 0 && at(301, 53) == Hit::Point);    // точка главнее уголка
    CHECK(levelHit(c, kBox, 599, levelY(-20, kBox), 6).index == 1 && levelHit(c, kBox, 602, levelY(-40, kBox), 6).index == 2);
    c.levels = {{25 * 48000, 0}, {25 * 48000 + 4800, -60}};                          // крутой отрезок: ловится рядом с линией, а не под ней
    CHECK(at(605, levelY(lineDb(c, sec(10.05)), kBox)) == Hit::Line);
}

static void lines() {
    const Project p = project();
    const auto place = [](double db) { return sliderPlace(db); };
    {   // Без точек — громкость; вместе с другим выделенным, запертый не меняется
        Clip b = get(p, kB); b.volume = gainOf(-10);
        const Project q = with(p, b);
        LevelDrag d(q, kA, {Hit::Line}, {kA, kB, kLocked}, sec(9), false);
        d.to({0, place(-6) - place(0)});
        CHECK(d.step() == LevelDrag::Step::Volume && close(decibels(get(d.now(), kA).volume), -6) && close(decibels(get(d.now(), kB).volume), -16) && get(d.now(), kLocked).volume == 1 && close(d.db(), -6));
        d.to({0, -1});
        CHECK(get(d.now(), kA).volume == 0 && get(d.now(), kB).volume == 0 && std::isinf(d.db()));
        d.to({0, place(3) - place(0)});                    // вернулись в той же тяге — от начала
        CHECK(close(decibels(get(d.now(), kA).volume), 3) && close(decibels(get(d.now(), kB).volume), -7));
        d.to({0, 1});
        CHECK(close(decibels(get(d.now(), kA).volume), 12));
        CHECK(get(LevelDrag(q, kA, {Hit::Line}, {kB}, sec(9), false).to({0, .1}), kB).volume == b.volume);   // взялись за невыделенный
    }
    {   // Молчащий поднимается один
        Clip a = get(p, kA); a.volume = 0;
        LevelDrag d(with(p, a), kA, {Hit::Line}, {kA, kB}, sec(9), false);
        d.to({0, place(-20)});
        CHECK(close(decibels(get(d.now(), kA).volume), -20) && get(d.now(), kB).volume == 1);
        a.levels = {{21 * 48000, -5}};
        LevelDrag e(with(p, a), kA, {Hit::Line}, {}, sec(9), false);
        e.to({0, place(-20)});
        CHECK(close(e.db(), -20) && e.step() == LevelDrag::Step::Volume && get(e.now(), kA).levels[0].db == -5);
    }
    Clip c = get(p, kA);
    c.levels = {{22 * 48000, -10}, {25 * 48000, -10}, {28 * 48000, -INFINITY}};
    const Project q = with(p, c);
    const auto drag = [&](double at, double up, bool whole) { return get(LevelDrag(q, kA, {Hit::Line}, {kA, kB}, sec(at), whole).to({0, up}), kA); };
    const double up = place(-4) - place(-10);
    Clip r = drag(8.5, up, false);                         // между первой и второй
    CHECK(close(r.levels[0].db, -4) && close(r.levels[1].db, -4) && std::isinf(r.levels[2].db) && r.volume == 1);
    r = drag(5.5, up, false);                              // до первой — только она
    CHECK(close(r.levels[0].db, -4) && r.levels[1].db == -10);
    r = drag(14.5, .3, false);                             // после последней: стояла на −∞
    CHECK(std::isfinite(r.levels[2].db) && close(sliderPlace(r.levels[2].db), .3) && r.levels[1].db == -10);
    r = drag(8.5, up, true);                               // с Ctrl — вся кривая
    CHECK(close(decibels(r.volume), 6) && r.levels[0].db == -10);
}

static void dots() {
    const Project p = project();
    Clip c = get(p, kA);
    c.levels = {{21 * 48000, 0}, {25 * 48000, -10}, {28 * 48000, 0}};
    const Project q = with(p, c);
    LevelDrag d(q, kA, {Hit::Point, 1}, {kA, kB}, sec(10), false);
    Clip r = get(d.to({sec(1), 0}), kA);
    CHECK(r.levels[1].at == 26 * 48000 && r.levels[1].db == -10 && d.step() == LevelDrag::Step::Curve && !d.caught());
    r = get(d.to({sec(50), 1}), kA);
    CHECK(r.levels[1].at == 28 * 48000 - 1 && close(r.levels[1].db, 12));             // до соседней
    r = get(d.to({sec(-50), -1}), kA);
    CHECK(r.levels[1].at == 21 * 48000 + 1 && std::isinf(r.levels[1].db));
    r = get(d.to({sec(1), .05, true}), kA);
    CHECK(r.levels[1].at == 25 * 48000 && r.levels[1].db > -10);                      // Shift
    const Magnet m(q, {}, sec(11.02));
    r = get(d.to({sec(1), 0, false, &m, sec(.1)}), kA);
    CHECK(d.caught() == sec(11.02) && std::abs(timeOfSample(r, r.levels[1].at) - sec(11.02)) <= kFlicks / 48000);
    LevelDrag last(q, kA, {Hit::Point, 2}, {}, sec(13), false);
    CHECK(get(last.to({sec(50), 0}), kA).levels[2].at == 30 * 48000);                 // до края клипа
    c.reversed = true; c.out = sec(30);
    LevelDrag back(with(p, c), kA, {Hit::Point, 1}, {}, sec(10), false);
    CHECK(get(back.to({sec(1), 0}), kA).levels[1].at == 24 * 48000);
}

static void corners() {
    Project p = project();
    Clip a = get(p, kA), b = get(p, kB);
    a.fadeIn = a.fadeOut = sec(1);
    b.length = sec(2); b.fadeOut = sec(.5);
    p.put(a); p.put(b);
    LevelDrag d(p, kA, {Hit::In}, {kA, kB, kLocked}, sec(6), false);
    d.to({sec(2), 0});
    CHECK(d.length() == sec(3) && get(d.now(), kA).fadeIn == sec(3) && get(d.now(), kB).fadeIn == sec(1.5) && get(d.now(), kLocked).fadeIn == 0 && d.step() == LevelDrag::Step::In);
    d.to({sec(50), 0});
    CHECK(get(d.now(), kA).fadeIn == sec(9) && get(d.now(), kA).fadeOut == sec(1));
    d.to({sec(-50), 0});
    CHECK(get(d.now(), kA).fadeIn == 0 && get(d.now(), kB).fadeIn == 0);
    LevelDrag e(p, kA, {Hit::Out}, {}, sec(14), false);
    e.to({sec(-1) - 5000, 0});
    CHECK(e.length() % (kFlicks / 48000) == 0 && std::abs(e.length() - sec(2)) < kFlicks / 20000 && get(e.now(), kB).fadeOut == sec(.5));
}

// Пометка «ждёт измерения»: ставится новым, копируется, снимается, когда человек меняет звук сам
static void marks() {
    NewFile f, g;
    f.media.type = int(MediaType::Video); f.media.duration = sec(4); f.media.path = "a.mp4"; f.fpsNum = 25; f.sound = true;
    g.media.type = int(MediaType::Audio); g.media.duration = sec(3); g.media.path = "b.mp3";
    const NewFile both[] = {f, g};
    const Project before = project();
    const Id one{9, 1};
    Project p = withFitMark(addFiles(before, both, 0).project, before, one);
    std::vector<Clip> marked;
    const auto scan = [&](const Project &x) { marked.clear(); x.each<Clip>([&](const Clip &c) { if (c.fit) marked.push_back(c); }); return marked.size(); };
    CHECK(scan(p) == 2 && marked[0].fit == one && !p.get<Clip>(kA)->fit);
    auto w = fitWaiting(p);
    CHECK(w.imports.size() == 1 && w.media[one].size() == 2);
    const Clip song = marked[0].media == marked[1].media ? marked[0] : *std::find_if(marked.begin(), marked.end(), [&](const Clip &c) { return p.get<Media>(c.media)->path == "b.mp3"; });
    Project q = p;
    CHECK(cutPiece(q, song.id, song.start + sec(1), nullptr) == Cut::Done && scan(q) == 3);
    // Сдвинули — ждёт; сам сделал тише — уже нет
    Clip c = song; c.start += sec(20);
    CHECK(scan(withoutTouched(p, with(p, c))) == 2);
    c.volume = .5;
    CHECK(scan(withoutTouched(p, with(p, c))) == 1);
    FitSound z{.7, {}};
    addSound(z.sounds, SoundFx::Limiter);
    const Id film = p.get<Media>(marked[0].media)->path == "a.mp4" ? marked[0].media : marked[1].media;
    Project r = withFit(p, one, {{song.media, z}, {film, std::nullopt}});
    CHECK(scan(r) == 0 && r.get<Clip>(song.id)->volume == .7 && r.get<Clip>(song.id)->sounds.size() == 1);
    r = withFit(p, one, {{song.media, z}});                // второй файл пропал: ждёт дальше
    CHECK(scan(r) == 1);
    Track t = *p.get<Track>(song.track); t.locked = true; q = p; q.put(t);
    r = withFit(q, one, {{song.media, z}});                // заперта: громкость прежняя, и больше не ждёт
    CHECK(r.get<Clip>(song.id)->volume == 1 && !r.get<Clip>(song.id)->fit);

    // Отмена возвращает прежнюю громкость, но не пометку; «Повторить» — шаг как был
    Document doc;
    State s; s.project = p; doc.reset(s);
    r = withFit(p, one, {{song.media, z}});
    const Project back = withoutFit(p, one);
    CHECK(scan(back) == 0 && doc.commit(r, "Громкость к −14", 1, {}, &back) && doc.undo());
    CHECK(doc.project().get<Clip>(song.id)->volume == 1 && !doc.project().get<Clip>(song.id)->fit && scan(doc.project()) == 1);
    CHECK(doc.redo() && same(doc.project(), r));
}

static void anything() {
    std::mt19937 g(7);
    const auto f = [&](double a, double b) { return std::uniform_real_distribution<>(a, b)(g); };
    int bad = 0;
    for (int n = 0; n < 20000; ++n) {
        Project p = project();
        Clip c = get(p, kA);
        c.volume = g() % 6 ? gainOf(f(-60, 12)) : 0;
        c.reversed = g() % 2;
        if (g() % 2) { c.speedNum = 1 + g() % 5; c.speedDen = 1 + g() % 5; c.out = c.in + c.length * c.speedNum / c.speedDen; }
        std::int64_t at = 19 * 48000;
        for (int i = int(g() % 5); i; --i) c.levels.push_back({at += 1 + g() % 200000, g() % 5 ? f(-50, 20) : -INFINITY, Ease(g() % 5)});
        c.fadeIn = sec(f(0, 12)); c.fadeOut = sec(f(0, 12));
        p.put(c);
        const double x = f(100, 1100), y = f(50, 150);
        const Hit h = levelHit(c, kBox, x, y, 6);
        const std::int64_t t = c.start + std::int64_t((x - 100) / 1000 * double(c.length));
        const Hit use = h.what ? h : Hit{g() % 2 ? Hit::Line : Hit::In, -1};
        LevelDrag d(p, kA, use, {kA, kB}, t, g() % 2);
        const Clip r = get(d.to({sec(f(-12, 12)), f(-1, 1)}), kA);
        bool good = !std::isnan(r.volume) && r.volume >= 0 && r.volume <= gainOf(12.001) && r.levels.size() == c.levels.size() && !std::isnan(d.db()) && r.fadeIn >= 0 && r.fadeOut >= 0;
        for (std::size_t i = 0; i < r.levels.size(); ++i) good = good && !std::isnan(r.levels[i].db) && (!i || r.levels[i].at > r.levels[i - 1].at);
        if (d.step() == LevelDrag::Step::In || d.step() == LevelDrag::Step::Out) good = good && r.fadeIn + r.fadeOut <= r.length;
        if (d.step() == LevelDrag::Step::Volume) good = good && r.levels == c.levels;
        if (!good && !bad) std::printf("  №%d: шаг %d, громкость %g, дБ %g, вход %lld, выход %lld, длина %lld\n", n, int(d.step()), r.volume, d.db(), (long long)r.fadeIn, (long long)r.fadeOut, (long long)r.length);
        bad += !good;
    }
    CHECK(!bad);
}

int main() {
#ifdef _WIN32
    std::system("chcp 65001 >nul");
#endif
    places(); hits(); lines(); dots(); corners(); marks(); anything();
    std::printf("Громкость мышью: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
