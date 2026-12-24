// Таймлайн без окна: какие клипы на каких дорожках, высота дорожек, масштаб, прокрутка, слежение.
#include "tracks.h"
#include "files.h"
#include "wave.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <algorithm>
#include <random>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace core;
static double ms() { return double(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()) / 1000; }
static bool near_(double a, double b, double e = 1e-6) { return std::abs(a - b) <= e; }

static Id track(Project &p, int n, TrackType type, double order, int height = 0) { Track t; t.id = {2, std::uint64_t(n)}; t.type = int(type); t.order = order; t.height = height; t.name = std::to_string(n); p.put(t); return t.id; }
static Clip clip(Project &p, int n, Id on, Id media, double start, double length) { Clip c; c.id = {3, std::uint64_t(n)}; c.track = on; c.media = media; c.start = std::int64_t(start * kFlicks); c.length = std::int64_t(length * kFlicks); p.put(c); return c; }
static Id file(Project &p, int n, MediaType type, const std::string &path) { Media m; m.id = {1, std::uint64_t(n)}; m.type = int(type); m.path = path; p.put(m); return m.id; }

static bool same(const Rows &a, const Rows &b) {
    if (a.rows.size() != b.rows.size() || a.end != b.end) return false;
    for (std::size_t i = 0; i < a.rows.size(); ++i) {
        const TrackRow &x = *a.rows[i], &y = *b.rows[i];
        if (x.track->id != y.track->id || x.track->name != y.track->name || x.end != y.end || x.bars.size() != y.bars.size()) return false;
        for (std::size_t k = 0; k < x.bars.size(); ++k) {
            const Bar &u = x.bars[k], &v = y.bars[k];
            if (!(u.id == v.id) || u.start != v.start || u.end != v.end || u.look != v.look || u.off != v.off || u.media != v.media || barName(u) != barName(v)) return false;
        }
    }
    return true;
}

static void contents() {
    Project p;
    const Id v = track(p, 1, TrackType::Video, 0), a = track(p, 2, TrackType::Audio, 1), s = track(p, 3, TrackType::Subs, -1), m = track(p, 4, TrackType::Mask, -.5), i = track(p, 5, TrackType::Image, -.7);
    const Id film = file(p, 1, MediaType::Video, "C:/ролики/интервью.mp4"), song = file(p, 2, MediaType::Audio, "C:\\музыка\\песня.mp3"), rec = file(p, 3, MediaType::Audio, dataName("audio/recordings/Запись.wav")), pic = file(p, 4, MediaType::Image, "стрелка.png");
    Clip fast = clip(p, 1, v, film, 0, 4);
    fast.speedNum = 3; fast.speedDen = 2; p.put(fast);
    clip(p, 2, v, film, 6, 2);
    clip(p, 3, a, film, 0, 4); clip(p, 4, a, song, 4, 3); clip(p, 5, a, rec, 9, 1); clip(p, 6, i, pic, 1, 1);
    Cue q; q.id = {4, 1}; q.track = s; q.start = kFlicks; q.end = 2 * kFlicks; q.text = "Сначала\nпроверим"; p.put(q);
    Mask k; k.id = {5, 1}; k.track = m; k.start = 0; k.end = 12 * kFlicks; p.put(k);
    clip(p, 7, {9, 9}, film, 50, 1);                       // дорожки нет — и клипа не видно
    const Rows r = rowsOf(p);
    CHECK(r.rows.size() == 5 && r.end == 12 * kFlicks);
    CHECK(r.rows[0]->track->id == s && r.rows[1]->track->id == i && r.rows[2]->track->id == m && r.rows[3]->track->id == v && r.rows[4]->track->id == a);
    CHECK(barName(r.rows[0]->bars[0]) == "Сначала проверим" && r.rows[0]->bars[0].look == Look::Subs && r.rows[2]->bars[0].look == Look::Mask && r.rows[1]->bars[0].look == Look::Image);
    const TrackRow &video = *r.rows[3], &audio = *r.rows[4];
    CHECK(barName(video.bars[0]) == "интервью.mp4" && barSpeed(video.bars[0]) == "1,5×" && barSpeed(video.bars[1]).empty());
    CHECK(audio.bars[0].look == Look::Voice && audio.bars[1].look == Look::Music && audio.bars[2].look == Look::Record && barName(audio.bars[1]) == "песня.mp3");
    CHECK(video.at(0)->id == Id{3, 1} && video.at(4 * kFlicks - 1)->id == Id{3, 1} && !video.at(4 * kFlicks) && video.at(6 * kFlicks)->id == Id{3, 2} && !video.at(8 * kFlicks) && !video.at(-1));
    CHECK(video.from(5 * kFlicks) == 1 && video.from(3 * kFlicks) == 0 && video.from(9 * kFlicks) == 2);
    CHECK(audio.at(4 * kFlicks)->id == Id{3, 4});           // встык — правый
    Clip back = fast; back.reversed = true; back.speedNum = 1; back.speedDen = 1;
    const auto speed = [](Clip c) { Bar b; b.what = std::make_shared<const Clip>(std::move(c)); return barSpeed(b); };
    CHECK(speed(back) == "1× назад");
    back.reversed = false; back.speedNum = 5; back.speedDen = 4;
    CHECK(speed(back) == "1,25×");
    back.speedNum = 1; back.speedDen = 10;
    CHECK(speed(back) == "0,1×");
    CHECK(rowsOf(Project()).end == 0);
}

// Правка по шагам даёт то же, что счёт заново; нетронутые дорожки не копируются
static void editing() {
    std::mt19937 g(5);
    Project p;
    std::vector<Id> tracks, files;
    for (int i = 0; i < 6; ++i) tracks.push_back(track(p, i + 1, i < 3 ? TrackType::Video : TrackType::Audio, i));
    for (int i = 0; i < 3; ++i) files.push_back(file(p, i + 1, i == 2 ? MediaType::Audio : MediaType::Video, "ф" + std::to_string(i) + ".mp4"));
    for (int i = 0; i < 400; ++i) clip(p, i, tracks[g() % 6], files[g() % 3], double(g() % 5000) / 10, 1 + double(g() % 30) / 10);
    Rows r = rowsOf(p);
    bool good = true;
    for (int step = 0; step < 400; ++step) {
        Project was = p;
        const int what = int(g() % 9), n = what == 8 ? 200 : 1 + int(g() % 3);
        for (int i = 0; i < n; ++i) {
            const Id id{3, g() % 420};
            if (what < 4 || what == 8) clip(p, int(id.b), tracks[g() % 6], files[g() % 3], double(g() % 5000) / 10, 1);
            else if (what == 4) p.erase<Clip>(id);
            else if (what == 5) { if (const auto t = p.get<Track>(tracks[g() % 6])) { Track x = *t; x.order = double(g() % 100); x.name = "имя" + std::to_string(step); p.put(x); } }
            else if (what == 6) { const Id t = tracks[g() % 6]; if (p.get<Track>(t)) p.erase<Track>(t); else track(p, int(t.b), t.b < 4 ? TrackType::Video : TrackType::Audio, double(g() % 100)); }
            else if (const auto m = p.get<Media>(files[g() % 3])) { Media x = *m; x.path = "новый" + std::to_string(step); p.put(x); }
        }
        const Rows next = rowsOf(p, was, r);
        if (!same(next, rowsOf(p))) { good = false; std::printf("  шаг %d, правка %d\n", step, what); break; }
        r = next;
    }
    CHECK(good);
    Project was = p;
    for (int i = 0; i < 6; ++i) if (!p.get<Track>(tracks[std::size_t(i)])) track(p, i + 1, i < 3 ? TrackType::Video : TrackType::Audio, i);
    r = rowsOf(p); was = p;
    clip(p, 1000, tracks[0], files[0], 900, 1);
    const Rows one = rowsOf(p, was, r);
    int kept = 0;
    for (const auto &x : one.rows) for (const auto &y : r.rows) kept += x == y;
    CHECK(kept == 5 && one.end == 901 * kFlicks);
}

static void heights() {
    Project p;
    for (int i = 0; i < 4; ++i) track(p, i + 1, TrackType::Video, i);
    const auto at = [&](int h) { return lanes(rowsOf(p), h); };
    auto l = at(195);                                      // 48 и 49: пустой полоски снизу нет
    CHECK(l.size() == 4 && l[0].h == 48 && l[3].h == 49 && lanesHeight(l) == 195 && l[1].y == 48);
    CHECK(at(1000)[0].h == 54 && lanesHeight(at(1000)) == 216 && at(40)[0].h == 22 && lanesHeight(at(40)) == 88);
    CHECK(laneAt(l, 0) == 0 && laneAt(l, 47) == 0 && laneAt(l, 48) == 1 && laneAt(l, 194) == 3 && laneAt(l, 195) == -1 && laneAt(l, -1) == -1);
    track(p, 2, TrackType::Video, 1, 100);
    l = at(195);
    CHECK(l[1].h == 100 && l[0].h == 31 && l[2].h == 32 && l[3].h == 32);
    track(p, 2, TrackType::Video, 1, 900); track(p, 3, TrackType::Video, 2, 3);
    l = at(195);
    CHECK(l[1].h == 240 && l[2].h == 16 && l[0].h == 22 && laneAt(l, 299) == 3 && laneAt(l, 300) == -1);
    CHECK(lanes(Rows{}, 100).empty() && lanesHeight({}) == 0 && laneAt({}, 5) == -1);
}

static void views() {
    const double w = 1154;
    CHECK(near_(fitView(100, w).scale, w * .96 / 100) && fitView(0, w) == TimeView{} && near_(fitView(.001, w).scale, 48000));
    CHECK(lowestScale(60, w) == 1 && lowestScale(36000, w) < .04);
    // Точка под мышью не сдвигается при приближении
    TimeView v{20, 30};
    for (const double px : {0., 300., 1100.}) for (const double s : {31., 500., 48000.}) CHECK(near_(zoomView(v, s, px, 100, w).at(px), v.at(px), 1e-9));
    CHECK(zoomView(v, 1e9, 10, 100, w).scale == 48000 && zoomView(v, .001, 10, 100, w).scale == 1 && zoomView(v, 1, 10, 100, w).start == 0);
    CHECK(boundView({-5, 30}, 100, w).start == 0 && near_(boundView({500, 30}, 100, w).x(100), w / 2) && boundView({3, 30}, 10, w).start == 0);
    // Слежение: до середины вид стоит, дальше линия посередине, у конца — край
    v = {0, 100};
    CHECK(followView(v, 3, 60, w) == v && near_(followView(v, 20, 60, w).x(20), w / 2) && near_(followView(v, 58, 60, w).x(60), w));
    CHECK(near_(followView({30, 100}, 2, 60, w).start, 0) && near_(followView({30, 100}, 40.9, 60, w).x(40.9), w / 2));
    CHECK(followView({0, 5}, 50, 60, w) == TimeView{0, 5});       // весь ролик виден — ничего не двигается
    double before = 0;
    bool even = true;
    for (double t = 0; t <= 60; t += .01) { const double s = followView(v, t, 60, w).start; even = even && s >= before && s - before < .0101; before = s; }
    CHECK(even);                                           // едет ровно, без рывков
    // Плавный переход держит точку под мышью
    const TimeView a{20, 30}, b = zoomView(a, 300, 400, 100, w);
    for (double k = 0; k <= 1; k += .1) CHECK(near_(between(a, b, k).at(400), a.at(400), 1e-6));
    CHECK(between(a, b, 0) == a && between(a, b, 1) == b && near_(between({0, 50}, {10, 50}, .3).start, 3));
    for (const double s : {1., 20., 48000.}) CHECK(near_(sliderToScale(scaleToSlider(s, 1), 1), s, s * 1e-9));
    CHECK(scaleToSlider(1, 1) == 0 && scaleToSlider(48000, 1) == 1);
}

// Волна: на любом уровне то же, что счёт в лоб
static void waves() {
    std::mt19937 g(3);
    std::uniform_real_distribution<float> d(-1.2f, 1.2f);
    const int n = 100003;
    std::vector<float> s(std::size_t(n) * 2);
    for (float &x : s) x = d(g) * .3f;
    s[2 * 70000] = 5; s[2 * 70001 + 1] = -5;               // громче 0 дБ — до края
    for (const int first : {256, 1}) {
        Wave w(n, first);
        const int part = first * 37;
        for (int at = 0; at < n; at += part) w.put(at, s.data() + at * 2, std::min(part, n - at));
        CHECK(w.levels() > 4 && w.count(w.levels() - 1) == 1 && w.step(1) == first * 4);
        CHECK(w.over(0, n, w.levels() - 1) == Peak{-32767, 32767});
        bool good = true;
        for (int i = 0; i < 300; ++i) {
            const int l = int(g() % unsigned(w.levels())), step = int(w.step(l)), a = int(g() % unsigned(n)) / step * step, b = std::min<int>(n, a + step * int(1 + g() % 5));
            float lo = 1, hi = -1;
            for (int k = a * 2; k < b * 2; ++k) { lo = std::min(lo, std::clamp(s[std::size_t(k)], -1.f, 1.f)); hi = std::max(hi, std::clamp(s[std::size_t(k)], -1.f, 1.f)); }
            const Peak p = w.over(a, b, l);
            good = good && p.lo == std::int16_t(std::lround(lo * 32767)) && p.hi == std::int16_t(std::lround(hi * 32767));
        }
        CHECK(good);
        CHECK(w.levelFor(first) == 0 && w.levelFor(first * 4) == 1 && w.levelFor(first * 63.) == 2 && w.levelFor(1e12) == w.levels() - 1);
        w.setReady(n);
        Wave back;
        CHECK(Wave::load(w.save(), back) && back.peaks() == w.peaks() && back.samples() == n && back.ready() == n && back.first() == first);
        std::string bad = w.save();
        bad.pop_back();
        CHECK(!Wave::load(bad, back) && !Wave::load("LASVOLN1", back) && !Wave::load("", back));
    }
    CHECK(Wave(0, 256).over(0, 10, 0) == Peak{} && Wave(10, 256).over(-5, 0, 0) == Peak{});
    const double t = ms();
    Wave hour(std::int64_t(48000) * 3600, 256);
    std::printf("  волна на час: %.1f МБ, место под неё %.1f мс\n", double(hour.peaks().size() * sizeof(Peak)) / 1e6, ms() - t);
    CHECK(hour.peaks().size() * sizeof(Peak) < 4'000'000);
}

static void speed() {
    Project p;
    const Id s = track(p, 1, TrackType::Subs, 0), v = track(p, 2, TrackType::Video, 1), film = file(p, 1, MediaType::Video, "a.mp4");
    for (int i = 0; i < 30000; ++i) { Cue q; q.id = {4, std::uint64_t(i) * 7919 % 30011}; q.track = s; q.start = std::int64_t(i) * kFlicks; q.end = q.start + kFlicks / 2; q.text = "Реплика"; p.put(q); }
    for (int i = 0; i < 3000; ++i) clip(p, i, v, film, i * 10, 9);
    double t = ms();
    const Rows r = rowsOf(p);
    const double whole = ms() - t;
    const Project was = p;
    clip(p, 5, v, film, 50.5, 9);
    t = ms();
    const Rows next = rowsOf(p, was, r);
    const double one = ms() - t;
    long long found = 0;
    t = ms();
    for (int i = 0; i < 100000; ++i) found += r.rows[0]->at(std::int64_t(i * 7 % 30000) * kFlicks) != nullptr;
    const double find = (ms() - t) / 100;                  // мкс на один поиск
    std::printf("  33 000 клипов: всё заново %.1f мс, одна правка %.2f мс, поиск под мышью %.2f мкс\n", whole, one, find);
    CHECK(found == 100000 && next.rows.size() == 2 && whole < 150 && one < 15 && find < 20);
}

int main() {
#ifdef _WIN32
    std::system("chcp 65001 >nul");
#endif
    contents(); editing(); heights(); views(); waves(); speed();
    std::printf("Таймлайн: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
