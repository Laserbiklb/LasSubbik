// Запись озвучки в проекте: на какую дорожку, докуда, готовый клип; файлы записей и папка данных.
#include "recordplace.h"
#include "sequence.h"
#include "session.h"
#include <cstdio>
#include <deque>
#include <mutex>
#include <thread>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace core;
static fs::path dir;

static Track track(Project &p, int n, bool main = false) { Track t; t.id = {2, std::uint64_t(n)}; t.type = 1; t.order = -n; t.main = main; t.name = "Аудио " + std::to_string(n); p.put(t); return t; }
static void clip(Project &p, int n, int on, double start, double length) { Clip c; c.id = {3, std::uint64_t(n)}; c.track = {2, std::uint64_t(on)}; c.start = std::int64_t(start * kFlicks); c.length = std::int64_t(length * kFlicks); p.put(c); }

static void choosing() {
    Project p;
    CHECK(!recordPlace(p, 0, {}, {}).track && recordPlace(p, 0, {}, {}).name == "Запись 1");
    Track a = track(p, 1, true), b = track(p, 2);
    clip(p, 1, 1, 0, 10); clip(p, 2, 1, 20, 5); clip(p, 3, 2, 40, 1);
    const auto at = [&](double s, Id cur = {}, Id last = {}) { return recordPlace(p, std::int64_t(s * kFlicks), cur, last); };
    CHECK(at(12).track == a.id && at(12).limit == 20 * kFlicks);       // ничего не трогали — основная
    CHECK(at(30).track == a.id && at(30).limit == INT64_MAX);
    CHECK(!at(5).track && at(5).name == "Запись 1");                   // под курсором клип
    CHECK(at(5, {}, b.id).track == b.id && at(5, {}, b.id).limit == 40 * kFlicks);     // тогда — куда писали в прошлый раз
    CHECK(at(10).track == a.id);                                       // встык к концу клипа можно
    CHECK(!at(19.5).track && at(19.5, b.id).track == b.id && at(12, b.id).track == b.id);      // меньше секунды до следующего
    b.muted = true; p.put(b);
    CHECK(!at(5, b.id, b.id).track);
    b.muted = false; b.locked = true; p.put(b);
    CHECK(!at(5, b.id).track);
    b.locked = false; b.name = "Запись 1"; p.put(b);
    CHECK(at(5).name == "Запись 2");

    Media m; m.path = dataName("audio/recordings/a.wav"); m.duration = 3 * kFlicks;
    Voiced v = withRecording(p, at(12), m, 12 * kFlicks, 3 * kFlicks);
    const auto c = v.project.get<Clip>(v.clip);
    CHECK(c && c->track == a.id && c->start == 12 * kFlicks && c->length == 3 * kFlicks && !c->link && c->fadeIn == kFlicks / 100 && c->fadeOut == kFlicks / 100 && v.project.get<Media>(c->media)->path == m.path);
    // Новая — внизу звуковых; место успели занять — тоже новая
    v = withRecording(p, at(5), m, 5 * kFlicks, 3 * kFlicks);
    CHECK(v.project.table(Kind::Track).size() == 3 && v.project.get<Track>(v.track)->name == "Запись 2");
    bool lowest = true;
    v.project.each<Track>([&](const Track &t) { if (t.id != v.track) lowest = lowest && t.order < v.project.get<Track>(v.track)->order; });
    CHECK(lowest);
    RecordPlace late = at(12);
    clip(p, 4, 1, 13, 1);
    CHECK(withRecording(p, late, m, 12 * kFlicks, 3 * kFlicks).track != a.id);
    a.solo = true; p.put(a);                                           // слушают только выбранные — и запись
    v = withRecording(p, at(5), m, 5 * kFlicks, 3 * kFlicks);
    CHECK(v.project.get<Track>(v.track)->solo);
}

struct Post {                                                          // «поток окна»
    std::mutex m;
    std::deque<std::function<void()>> q;
    void operator()(std::function<void()> f) { std::lock_guard g(m); q.push_back(std::move(f)); }
    template <class F> bool until(F f) { for (int i = 0; i < 4000; ++i) { std::function<void()> x; { std::lock_guard g(m); if (!q.empty()) { x = std::move(q.front()); q.pop_front(); } } if (x) x(); else if (f()) return true; else std::this_thread::sleep_for(std::chrono::milliseconds(1)); } return f(); }
};

static void files() {
    CHECK(realPath("C:/a b.wav") == fromUtf8("C:/a b.wav"));
    setDataFolder(dir / "x");
    CHECK(realPath(dataName("audio/я.wav")) == dir / "x" / "audio" / fromUtf8("я.wav"));
    const fs::path data = dir / "data";
    Post post;
    Session s(data, "2.0.0", 100, [&](std::function<void()> f) { post(std::move(f)); });
    const auto put = [&](const char *name) {
        const fs::path f = recordingsFolder(s.dataFolder());
        fs::create_directories(f);
        writeFile(f / name, "звук");
        Project p = s.doc.project();
        Media m; m.id = Id::make(); m.type = 1; m.path = dataName(std::string("audio/recordings/") + name); p.put(m);
        s.doc.commit(p, "Запись", nowMs());
    };
    // Запись началась в новом проекте, правок ещё не было, программа упала: работа находится
    s.guard();
    auto work = findPending(data);
    CHECK(work.size() == 1 && work[0].id == s.id());
    put("a.wav"); put("b.wav");
    CHECK(recordingsIn(s.doc.state()).size() == 2 && recordingsIn(s.saved()).empty());
    const fs::path before = s.dataFolder(), project = dir / fromUtf8("ролик.lsub");
    bool done = false;
    s.save(project, [&](Error e) { done = e == Error::None; });
    CHECK(post.until([&] { return done; }) && s.dataFolder() != before && fs::exists(recordingsFolder(s.dataFolder()) / "a.wav"));
    CHECK(post.until([&] { return !fs::exists(before / "audio"); }));   // прежняя папка убралась
    setDataFolder(s.dataFolder());
    CHECK(fs::exists(realPath(dataName("audio/recordings/b.wav"))));   // путь в проекте тот же
    CHECK(recordingsIn(s.saved()).size() == 2);
    // Отменённое остаётся: его держит история
    put("c.wav");
    s.doc.undo();
    writeFile(recordingsFolder(s.dataFolder()) / fromUtf8("лишняя.wav"), "x");
    writeFile(recordingsFolder(s.dataFolder()) / fromUtf8("сбой.wav"), "x");
    writeFile(recordingsFolder(s.dataFolder()) / fromUtf8("сбой.wav.json"), "{}");
    sweepRecordings(s.dataFolder(), recordingsIn(s.doc.state()), nowMs() - 60000);
    const auto there = [&](const char *n) { return fs::exists(recordingsFolder(s.dataFolder()) / fromUtf8(n)); };
    CHECK(there("лишняя.wav"));                                        // записано после снимка — не трогаем
    sweepRecordings(s.dataFolder(), recordingsIn(s.doc.state()), nowMs() + 1000);
    CHECK(there("a.wav") && there("b.wav") && there("c.wav") && !there("лишняя.wav") && there("сбой.wav"));
    sweepRecordings(s.dataFolder(), recordingsIn(s.saved()), nowMs() + 1000);
    CHECK(there("a.wav") && !there("c.wav"));
    const std::string name = recordingName(nowMs(), dir);
    CHECK(name.starts_with("Запись 20") && name.ends_with(".wav") && name.size() == std::string("Запись 2026-12-24 15-04-05.wav").size());
    writeFile(dir / fromUtf8(name), "x");
    CHECK(recordingName(nowMs(), dir) != name);
}

int main() {
    dir = fs::temp_directory_path() / ("lassubbik-voice-" + Id::make().text().substr(0, 8));
    fs::create_directories(dir);
    choosing(); files();
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("Запись в проекте: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
