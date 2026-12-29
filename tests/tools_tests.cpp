// Дорожки, маркеры и отрезок для рендера.
#include "montage.h"
#include "speed.h"
#include "tracktools.h"
#include <cmath>
#include <cstdio>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace core;
static std::int64_t sec(double s) { return std::int64_t(std::llround(s * double(kFlicks))); }
static Id T(int n) { return {2, std::uint64_t(n)}; }
static void track(Project &p, int n, TrackType type, bool main = false) { Track t; t.id = T(n); t.type = int(type); t.order = n; t.main = main; t.name = "Дорожка " + std::to_string(n); p.put(t); }
static void clip(Project &p, int n, int on, double start, double length) { Clip c; c.id = {3, std::uint64_t(n)}; c.track = T(on); c.media = {1, 1}; c.start = sec(start); c.length = sec(length); p.put(c); }
static Project base() {
    Project p;
    ProjectSettings s = *p.settings(); s.fpsNum = 25; p.put(s);
    track(p, 1, TrackType::Subs, true); track(p, 2, TrackType::Video); track(p, 3, TrackType::Video, true); track(p, 4, TrackType::Audio, true); track(p, 5, TrackType::Audio);
    Media m; m.id = {1, 1}; m.duration = sec(100); m.path = "ф.mp4"; p.put(m);
    clip(p, 1, 3, 0, 4); clip(p, 2, 3, 4, 4); clip(p, 3, 3, 8, 4); clip(p, 4, 4, 0, 12);
    return p;
}
static std::string order(const Project &p) { std::string s; for (const auto &r : rowsOf(p).rows) s += char('0' + int(r->track->id.b)); return s; }

static void names() {
    Project p = base();
    CHECK(renameTrack(p, T(3), "  Интервью \n") && p.get<Track>(T(3))->name == "Интервью" && !renameTrack(p, T(3), "Интервью"));
    CHECK(renameTrack(p, T(3), "Другое") && renameTrack(p, T(3), "   ") && p.get<Track>(T(3))->name == "Дорожка 3");
    std::string far;
    for (int i = 0; i < 60; ++i) far += "ж";
    CHECK(renameTrack(p, T(3), far) && p.get<Track>(T(3))->name.size() == 80);     // 40 букв по два байта
    CHECK(!renameTrack(p, T(9), "а") && renameTrack(p, T(4), "Дорожка 5"));        // одинаковые имена можно
    Track t = *p.get<Track>(T(3)), back;                                           // своё и данное имя переживают запись
    const Json j = t.json();
    const auto o = readObject(Kind::Track, j);
    CHECK(o && static_cast<const Track &>(*o).given == "Дорожка 3");
}

static void removing() {
    Project p = base();
    CHECK(canRemove(p, T(3)) == Removal::Yes && removeTrack(p, T(3)) && p.get<Track>(T(2))->main && p.table(Kind::Clip).size() == 1);
    CHECK(canRemove(p, T(2)) == Removal::Last && !removeTrack(p, T(2)) && canRemove(p, T(3)) == Removal::Gone);
    CHECK(removeTrack(p, T(1)));                                                   // субтитры можно и последние
    p = base();
    { Track t = *p.get<Track>(T(5)); t.locked = true; t.duck.under = T(4); p.put(t); }
    CHECK(canRemove(p, T(5)) == Removal::Locked && !removeTrack(p, T(5)) && removeTrack(p, T(4)) && !p.get<Track>(T(5))->duck.under && p.get<Track>(T(5))->main);
}

static void moving() {
    Project p = base();
    CHECK(order(p) == "12345" && moveTrack(p, rowsOf(p), T(3), 0) && order(p) == "31245");
    CHECK(moveTrack(p, rowsOf(p), T(1), 3) && order(p) == "32145");
    CHECK(!moveTrack(p, rowsOf(p), T(3), 0) && !moveTrack(p, rowsOf(p), T(3), 1));     // уже там
    CHECK(moveTrack(p, rowsOf(p), T(3), 9) && order(p) == "21345");                    // под звук нельзя: встаёт над ним
    CHECK(moveTrack(p, rowsOf(p), T(5), 0) && order(p) == "21354");                    // звук — не выше остальных
    // Сто перестановок в одно место: порядок не путается
    bool good = true;
    for (int i = 0; i < 200; ++i) { const std::string was = order(p); const Id who = rowsOf(p).rows[2]->track->id; moveTrack(p, rowsOf(p), who, 1); const std::string now = order(p); good = good && now[0] == was[0] && now[1] == was[2] && now[2] == was[1]; }
    CHECK(good);
}

static void heights() {
    Project p = base();
    setTrackHeight(p, T(2), 100);
    CHECK(lanes(rowsOf(p), 250)[1].h == 100);
    setTrackHeight(p, T(2), 5); setTrackHeight(p, T(3), 999);
    CHECK(p.get<Track>(T(2))->height == 16 && p.get<Track>(T(3))->height == 240);
    setTrackHeight(p, T(2), 0);
    CHECK(p.get<Track>(T(2))->height == 0);
    p = base();
    const Rows r = rowsOf(p);
    const auto l = lanes(r, 200);
    stepHeights(p, l, r, 8);
    CHECK(p.get<Track>(T(1))->height == 48 && lanes(rowsOf(p), 200)[4].h == 48);
}

static void markers() {
    Project p = base();
    const Id a = addMarker(p, sec(1.01)), b = addMarker(p, sec(3));
    CHECK(p.get<Marker>(a)->time == sec(1) && addMarker(p, sec(1)) == a && p.table(Kind::Marker).size() == 2);
    CHECK(markerAt(p, sec(.9), sec(1.2)) == a && !markerAt(p, sec(1.5), sec(2)) && markerAt(p, sec(0), sec(5)) == b);
}

static void ranges() {
    Project p = base();
    CHECK(!hasRange(p) && !rangeOf(p));
    setRangeStart(p, sec(2.01));
    CHECK(rangeOf(p)->from == sec(2) && rangeOf(p)->to == sec(12));
    setRangeEnd(p, sec(6));
    CHECK(rangeOf(p)->to == sec(6));
    setRangeStart(p, sec(7));                                                      // позже конца — конец снят
    CHECK(rangeOf(p)->from == sec(7) && rangeOf(p)->to == sec(12));
    setRangeEnd(p, sec(3));
    CHECK(rangeOf(p)->from == 0 && rangeOf(p)->to == sec(3));
    setRangeEnd(p, sec(.08));
    CHECK(hasRange(p) && !rangeOf(p));
    clearRange(p);
    CHECK(!hasRange(p));
    // Едет вместе с роликом: удаление, сдвиг, скорость, другая частота кадров
    setRangeStart(p, sec(5)); setRangeEnd(p, sec(10));
    p.erase<Clip>({3, 4});                                     // второе видео над всеми держало бы дырку открытой
    Project q = erase(p, {{3, 1}}, {}).project;
    CHECK(rangeOf(q)->from == sec(1) && rangeOf(q)->to == sec(6));
    q = erase(p, {{3, 2}}, {}).project;                                            // начало было внутри вырезанного
    CHECK(rangeOf(q)->from == sec(4) && rangeOf(q)->to == sec(6));
    Ripple r(p, rowsOf(p), {3, 1}, false, 0);
    r.to(sec(2), 0);
    CHECK(rangeOf(r.drop())->from == sec(7) && rangeOf(r.drop())->to == sec(12));
    const Id one{3, 1};
    q = setPace(p, std::span(&one, 1), {{2, 1}}).project;
    CHECK(rangeOf(q)->from == sec(3) && rangeOf(q)->to == sec(8));
    setRangeStart(p, sec(5.04));
    q = withFps(p, 10, 1);
    CHECK(rangeOf(q)->from == sec(5) && rangeOf(q)->to == sec(10));
    const auto o = readObject(Kind::Settings, p.settings()->json());
    CHECK(o && static_cast<const ProjectSettings &>(*o).rangeOut == sec(10));
}

int main() {
#ifdef _WIN32
    std::system("chcp 65001 >nul");
#endif
    names(); removing(); moving(); heights(); markers(); ranges();
    std::printf("Дорожки, маркеры, отрезок: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
