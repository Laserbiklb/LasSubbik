// Файл проекта, отмена и восстановление: случайные правки, обрыв программы, испорченные файлы, скорость.
#include "files.h"
#include "session.h"
#include "sequence.h"
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>
#include <cstring>
#include <deque>
#include <random>
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#else
#include <csignal>
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace core;
static std::atomic<int> failed = 0, total = 0;
#define CHECK(x) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)

static fs::path root;
static fs::path folder(const char *name) { const fs::path p = root / fromUtf8(name); fs::remove_all(p); fs::create_directories(p); return p; }
static double since(std::chrono::steady_clock::time_point t) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count(); }
static auto tick() { return std::chrono::steady_clock::now(); }

// Очередь потока окна
struct Loop {
    std::mutex m;
    std::deque<std::function<void()>> q;
    Session::Post post() { return [this](std::function<void()> f) { std::lock_guard l(m); q.push_back(std::move(f)); }; }
    void run() {
        for (;;) {
            std::function<void()> f;
            { std::lock_guard l(m); if (q.empty()) return; f = std::move(q.front()); q.pop_front(); }
            f();
        }
    }
    template <class F> bool until(F f, int ms = 20000) {
        for (const auto t = tick(); since(t) < ms; std::this_thread::sleep_for(std::chrono::milliseconds(1))) { run(); if (f()) return true; }
        return false;
    }
};
static Error save(Loop &l, Session &s, const fs::path &p = {}) {
    Error e = Error::Io;
    bool done = false;
    s.save(p, [&](Error x) { e = x; done = true; });
    CHECK(l.until([&] { return done; }));
    return e;
}

// ---------------------------------------------------------------- случайные правки
using Rng = std::mt19937_64;
static Id randomId(Rng &r) { return {r(), r() | 1}; }
static std::string word(Rng &r) {
    static const char *w[] = {"привет", "мир", "кавычки \" и \\", "строка\nдва", "эмодзи 🙂", "", "tab\t", "длинная реплика про монтаж"};
    return w[r() % 8];
}
template <class T> static std::shared_ptr<const T> pick(const Project &p, Rng &r) {
    std::vector<Id> ids;
    p.each<T>([&](const T &o) { ids.push_back(o.id); });
    return ids.empty() ? nullptr : p.get<T>(ids[r() % ids.size()]);
}
static Project edit(Project p, Rng &r) {
    for (int n = 1 + int(r() % 4); n--;) {
        switch (r() % 12) {
        case 0: { Track t; t.id = randomId(r); t.name = word(r); t.order = double(r() % 1000) / 7; p.put(t); break; }
        case 1: { Media m; m.id = randomId(r); m.path = "D:/видео/" + word(r); m.size = std::int64_t(r() >> 2); p.put(m); break; }
        case 2: { Clip c; c.id = randomId(r); c.track = randomId(r); c.start = std::int64_t(r() >> 8); c.speedDen = 1001; c.volume = .1 + .2; p.put(c); break; }
        case 3: case 4: case 5: { Cue c; c.id = randomId(r); c.text = word(r); c.start = std::int64_t(r() >> 9); c.style.set("размер", double(r() % 100) / 3); p.put(c); break; }
        case 6: { Mask m; m.id = randomId(r); m.shape = Json(Json::Array{1, .5, "x", nullptr, true}); p.put(m); break; }
        case 7: { Marker m; m.id = randomId(r); m.name = word(r); p.put(m); break; }
        case 8: if (auto c = pick<Cue>(p, r)) { Cue x = *c; x.text += word(r) + "!"; p.put(x); } break;
        case 9: if (auto c = pick<Cue>(p, r)) p.erase<Cue>(c->id); break;
        case 10: if (auto c = pick<Clip>(p, r)) { Clip x = *c; x.start += kFlicks; p.put(x); } break;
        default: { ProjectSettings s = *p.settings(); s.width = 640 + int(r() % 2000) * 2; p.put(s); }
        }
    }
    return p;
}
// Одно действие пользователя: правка, отмена, повтор, прыжок по истории, правка с дополнением
static void action(Document &d, Rng &r) {
    const auto k = r() % 20;
    if (k < 4) d.undo();
    else if (k < 6) d.redo();
    else if (k == 6) d.goTo(std::size_t(r() % (d.state().steps.size() + 1)));
    else if (k == 7) d.commit(edit(d.project(), r), "Громкость", 5, "volume");
    else d.commit(edit(d.project(), r), "Правка " + std::to_string(r() % 100), std::int64_t(r() % 100000));
}
static bool sameState(const State &a, const State &b) {
    if (a.pos != b.pos || a.steps.size() != b.steps.size() || a.base != b.base || a.id() != b.id() || !same(a.project, b.project)) return false;
    for (std::size_t i = 0; i < a.steps.size(); ++i)
        if (a.steps[i]->serial != b.steps[i]->serial || a.steps[i]->title != b.steps[i]->title || a.steps[i]->time != b.steps[i]->time || a.steps[i]->raw() != b.steps[i]->raw()) return false;
    return true;
}

// То же, но без пути от папки проекта: его дописывает само сохранение (проверяется в files_tests)
static State noRelative(State s) {
    Project p = s.project;
    s.project.each<Media>([&](const Media &m) { if (!m.relative.empty()) { Media n = m; n.relative.clear(); p.put(n); } });
    s.project = p;
    return s;
}
static bool sameSaved(const State &a, const State &b) { return sameState(noRelative(a), noRelative(b)); }

static void json() {
    Json j;
    for (const char *s : {"", "{", "[1,", "{\"a\"}", "tru", "\"\\u12\"", "\"\\ud800\"", "1 2", "[1]]", "-", "{\"a\":1,}"}) CHECK(!Json::parse(s, j));
    CHECK(Json::parse(" { \"a\" : [ 1 , -2.5e3 , \"\\ud83d\\ude42\\n\" , null , true ] } ", j));
    CHECK(j["a"].array().size() == 5 && j["a"].array()[1].toDouble() == -2500 && j["a"].array()[2].toString() == "🙂\n");
    CHECK(Json::parse(std::string(100000, '['), j) == false);
    { Json a = j, b; CHECK(a.identical(j) && j.identical(a)); a.set("b", 1); CHECK(!a.identical(j)); Json::parse(a.dump(), b); CHECK(a.identical(b)); b.set("b", 1.0); CHECK(!a.identical(b)); CHECK(Json().identical(Json()) && !Json("1").identical(Json(1)) && Json(.1).identical(Json(.1))); }
    CHECK(Json(INT64_MAX).dump() == "9223372036854775807" && Json(2.0).dump() == "2.0" && Json(.1).dump() == "0.1");
    Rng r(1);
    for (int i = 0; i < 2000; ++i) {
        const double d = std::bit_cast<double>(r());
        if (!std::isfinite(d)) continue;
        CHECK(Json::parse(Json(d).dump(), j) && j.toDouble() == d);
    }
    CHECK(Id::parse(Id{1, 2}.text()) == (Id{1, 2}) && !Id::parse("zz") && Id::make() != Id::make());
}

static void history() {
    Document d(1000);
    Project p = d.project();
    CHECK(!d.commit(p, "Ничего", 1) && !d.canUndo());                 // пустых шагов нет
    ProjectSettings s = *p.settings();
    p.put(s);
    CHECK(!d.commit(p, "То же самое", 1) && !d.canUndo());
    for (int w = 100; w < 110; ++w) { s.width = w; Project q = d.project(); q.put(s); d.preview(q); CHECK(d.project().settings()->width == w && d.state().steps.empty()); }
    CHECK(d.commit(d.project(), "Ширина букв", 2) && d.state().steps.size() == 1);  // жест — один шаг
    CHECK(d.undo() && d.project().settings()->width == 1920 && d.state().id() == 0 && d.redo() && d.project().settings()->width == 109);
    d.preview(Project());
    d.cancelPreview();
    CHECK(d.project().settings()->width == 109);
    // Подряд с одним ключом — один шаг; после отмены или другого шага — новый
    for (int w = 1; w < 5; ++w) { s.width = w; Project q = d.project(); q.put(s); CHECK(d.commit(q, "Колёсико", w, "k")); }
    CHECK(d.state().steps.size() == 2 && d.undo() && d.project().settings()->width == 109);
    s.width = 7; p = d.project(); p.put(s); d.commit(p, "Новый", 9, "k");
    CHECK(d.state().steps.size() == 2 && !d.canRedo());               // новое действие стёрло отменённое

    for (const int limit : {1000, 20}) for (unsigned seed = 1; seed <= 6; ++seed) {
        Document x(limit);
        Rng r(seed);
        std::vector<Project> at{x.project()};
        std::size_t pos = 0;
        for (int i = 0; i < 400; ++i) {
            const auto k = r() % 10;
            if (k < 3) { if (x.undo()) --pos; }
            else if (k < 4) { if (x.redo()) ++pos; }
            else if (x.commit(edit(x.project(), r), "x", i)) {
                at.resize(++pos);
                at.push_back(x.project());
            }
            CHECK(same(x.project(), at[pos]));
        }
        CHECK(x.state().steps.size() <= std::size_t(limit));
        // До самого начала и обратно — ровно те же проекты
        const std::size_t shift = pos - x.state().pos;
        while (x.undo()) CHECK(same(x.project(), at[--pos]));
        CHECK(pos == shift);
        while (x.redo()) CHECK(same(x.project(), at[++pos]));
        CHECK(x.goTo(0) && same(x.project(), at[shift]));
    }
}

static void rate() {
    Rng r(21);
    Project p;
    Media sound;
    sound.id = randomId(r); sound.type = 1; p.put(sound);
    Clip lone;
    lone.id = randomId(r); lone.media = sound.id; lone.start = 12345; lone.length = 777; p.put(lone);
    for (int i = 0; i < 300; ++i) {
        Clip c; c.id = randomId(r); c.start = std::int64_t(r() % (kFlicks * 7200)); c.length = std::int64_t(r() % kFlicks); p.put(c);
        Cue q; q.id = randomId(r); q.start = c.start; q.end = c.start + 5; p.put(q);
        Marker m; m.id = randomId(r); m.time = c.start; p.put(m);
    }
    const std::int64_t rates[][2] = {{15, 1}, {24000, 1001}, {24, 1}, {25, 1}, {30000, 1001}, {30, 1}, {48, 1}, {50, 1}, {60000, 1001}, {60, 1}, {100, 1}, {120, 1}};
    for (const auto &f : rates) {
        const Project n = withFps(p, f[0], f[1]);
        const std::int64_t frame = kFlicks * f[1] / f[0];
        CHECK(kFlicks * f[1] % f[0] == 0 && n.settings()->fpsNum == f[0] && n.settings()->fpsDen == f[1]);
        n.each<Clip>([&](const Clip &c) {
            if (c.id == lone.id) { CHECK(c.start == 12345 && c.length == 777); return; }  // одиночный звук не двигается
            CHECK(c.start % frame == 0 && c.length % frame == 0 && c.length >= frame && std::abs(c.start - p.get<Clip>(c.id)->start) <= frame / 2 + 1);
        });
        n.each<Cue>([&](const Cue &c) { CHECK(c.start % frame == 0 && c.end - c.start == frame); });
        n.each<Marker>([&](const Marker &m) { CHECK(m.time % frame == 0); });
        CHECK(same(withFps(n, f[0], f[1]), n));                       // второй раз ничего не меняется
    }
}

static void file() {
    const fs::path dir = folder("файл проекта"), f = dir / fromUtf8("интервью 🙂.lsub");
    Rng r(7);
    Document d;
    Meta m;
    m.project = Id::make(); m.mark = Id::make(); m.path = toUtf8(f); m.app = "2.0.0";
    CHECK(writeProject(f, d.state(), m) == Error::None);
    State saved = d.state();
    for (int i = 0; i < 40; ++i) {
        for (int k = 0; k < 15; ++k) action(d, r);
        Meta n = m;
        n.mark = Id::make();
        CHECK(updateProject(f, saved, m.mark, d.state(), n) == Error::None);
        saved = d.state();
        m = n;
        Loaded l = loadProject(f);
        CHECK(l.error == Error::None && sameState(l.state, d.state()) && l.meta.mark == m.mark && l.meta.project == m.project && l.meta.path == toUtf8(f));
        Document e;                                                   // история из файла отменяется целиком
        e.reset(l.state);
        while (e.undo()) {}
        while (e.redo()) {}
        Document g;
        g.reset(d.state());
        while (g.redo()) {}
        CHECK(same(e.project(), g.project()));
    }
    for (const auto &x : fs::directory_iterator(dir)) CHECK(x.path() == f);  // лишних файлов рядом нет
    {   // Баланс дорожки из прежней версии: у каждого куска эффектом, после правки и записи — не дважды
        const fs::path old = dir / "balance.lsub";
        State z;
        Track lane; lane.id = Id::make(); lane.type = int(TrackType::Audio); lane.balance = -40; z.project.put(lane);
        Clip one, two; one.id = Id::make(); two.id = Id::make(); one.track = two.track = lane.id; one.length = two.length = kFlicks; two.start = 2 * kFlicks;
        z.project.put(one); z.project.put(two);
        CHECK(writeProject(old, z, m) == Error::None);
        const auto side = [](const Project &q, const Id &id) { const auto c = q.get<Clip>(id); return c && c->sounds.size() == 1 && c->sounds[0].type == SoundFx::Balance ? c->sounds[0].v[0] : 0; };
        Loaded a = loadProject(old);
        CHECK(a.error == Error::None && a.state.project.get<Track>(lane.id)->balance == 0 && side(a.state.project, one.id) == -40 && side(a.state.project, two.id) == -40);
        State after = a.state;
        Clip bare = *after.project.get<Clip>(one.id); bare.sounds.clear(); after.project.put(bare);
        Meta next = m; next.mark = Id::make();
        CHECK(updateProject(old, a.state, m.mark, after, next) == Error::None);
        const Loaded b = loadProject(old);
        CHECK(b.error == Error::None && same(b.state.project, after.project) && side(b.state.project, two.id) == -40 && b.state.project.get<Clip>(one.id)->sounds.empty());
        std::error_code gone; fs::remove(old, gone);
    }
    {   // Отмена в проекте из 2.0.3: баланс остаётся у кусков, а дорожке не возвращается
        const fs::path old = dir / "undo.lsub";
        State z;
        Track lane; lane.id = Id::make(); lane.type = int(TrackType::Audio); lane.balance = 50; z.project.put(lane);
        Clip one; one.id = Id::make(); one.track = lane.id; one.length = kFlicks; z.project.put(one);
        Document w;
        w.reset(z);
        { Project q = w.project(); Clip c = one; c.volume = .5; q.put(c); w.commit(q, "Громкость", 1); }
        { Project q = w.project(); Track t = lane; t.volume = .25; q.put(t); w.commit(q, "Дорожка", 2); }
        CHECK(writeProject(old, w.state(), m) == Error::None);
        Loaded a = loadProject(old);
        Document e;
        e.reset(a.state);
        const auto fine = [&](double volume, double whole) {
            const auto c = e.project().get<Clip>(one.id);
            const auto t = e.project().get<Track>(lane.id);
            return c && t && c->volume == volume && t->volume == whole && t->balance == 0 && c->sounds.size() == 1 && c->sounds[0].type == SoundFx::Balance && c->sounds[0].v[0] == 50;
        };
        CHECK(fine(.5, .25));
        CHECK(e.undo() && fine(.5, 1) && e.undo() && fine(1, 1) && e.redo() && e.redo() && fine(.5, .25));
        std::error_code gone; fs::remove(old, gone);
    }
    {   // Дорожка вотермарки, появившаяся при открытии, записывается: порядок дорожек остаётся за человеком
        const fs::path old = dir / "mark.lsub";
        State z;
        ProjectSettings s = *z.project.settings(); Json mark{Json::Object()}; mark.set("on", true); mark.set("text", "я"); s.mark = mark; z.project.put(s);
        Track subs; subs.id = Id::make(); subs.type = int(TrackType::Subs); subs.order = 5; z.project.put(subs);
        CHECK(writeProject(old, z, m) == Error::None);
        const Loaded a = loadProject(old);
        CHECK(a.state.project.get<Track>(kMarkTrack) && a.state.project.get<Track>(kMarkTrack)->order < 5);
        State after = a.state;
        subs.order = -100; after.project.put(subs);
        Meta next = m; next.mark = Id::make();
        CHECK(updateProject(old, a.state, m.mark, after, next) == Error::None);
        const Loaded b = loadProject(old);
        CHECK(b.state.project.get<Track>(kMarkTrack) && b.state.project.get<Track>(kMarkTrack)->order > b.state.project.get<Track>(subs.id)->order);
        std::error_code gone; fs::remove(old, gone);
    }
    // Чужая метка — в файл пишется всё
    Meta n = m;
    n.mark = Id::make();
    CHECK(updateProject(f, State(), Id::make(), d.state(), n) == Error::None && sameState(loadProject(f).state, d.state()));
    m = n;

    // Кончилось место: прошлая версия цела
    Document big;
    big.reset(d.state());
    {
        Project p = big.project();
        for (int i = 0; i < 2000; ++i) { Cue c; c.id = randomId(r); c.text = std::string(900, 'a'); p.put(c); }
        big.commit(p, "Много", 1);
    }
    n.mark = Id::make();
    test::maxPages = 1;
    CHECK(updateProject(f, d.state(), m.mark, big.state(), n) == Error::NoSpace);
    CHECK(writeProject(f, big.state(), n) == Error::NoSpace);
    test::maxPages = 0;
    CHECK(sameState(loadProject(f).state, d.state()));
    for (const auto &x : fs::directory_iterator(dir)) CHECK(x.path() == f);
    CHECK(writeProject(dir / "нет такой" / "a.lsub", d.state(), m) == Error::NotFound);

    // Испорченные и чужие файлы
    std::string bytes;
    CHECK(readFile(f, bytes) == Error::None && bytes.size() > 8192);
    const fs::path bad = dir / "bad.lsub";
    CHECK(loadProject(bad).error == Error::NotFound);
    auto put = [&](const std::string &s) { fs::remove(bad); writeFile(bad, s); };
    put(""); CHECK(loadProject(bad).error == Error::NotProject);
    put("просто текст"); CHECK(loadProject(bad).error == Error::NotProject);
    put(std::string(100000, 'x')); CHECK(loadProject(bad).error == Error::NotProject);
    std::string v = bytes;
    v[63] = char(kFormat + 1);                                        // user_version в заголовке SQLite
    put(v); CHECK(loadProject(bad).error == Error::Newer);
    int caught = 0;
    for (int i = 0; i < 60; ++i) {                                    // порча в любом месте не роняет программу
        std::string x = bytes;
        if (i % 2) x.resize(std::size_t(r() % x.size()));
        else for (int k = 0; k < 200; ++k) x[100 + std::size_t(r() % (x.size() - 100))] = char(r());
        put(x);
        Loaded l = loadProject(bad);
        if (l.error != Error::None) ++caught;
        else { Document e; e.reset(l.state); while (e.undo()) {} }
    }
    CHECK(caught > 45);
    fs::remove(bad);

    CHECK(findDataFolder(f, m.project).empty());
    CHECK(markDataFolder(dir / fromUtf8("другое имя"), m.project) == Error::None && findDataFolder(f, m.project) == dir / fromUtf8("другое имя"));
    CHECK(findDataFolder(f, Id::make()).empty());
    const Id fresh = Id::make();
    CHECK(renumberProject(f, fresh) == Error::None);
    Meta seen;
    CHECK(readMeta(f, seen) == Error::None && seen.project == fresh);
    CHECK(isCloudOrNetwork("C:/Users/x/OneDrive/a.lsub") == isCloudOrNetwork("C:/Users/x/Dropbox/a.lsub") && !isCloudOrNetwork(f));
}

static void session() {
    const fs::path dir = folder("сеанс"), data = dir / "data", f = dir / fromUtf8("проект.lsub");
    Loop l;
    std::string who;
    Rng r(3);
    {
        Session s(data, "2.0.0", 1000, l.post());
        CHECK(s.empty() && !s.dirty() && findPending(data).empty());
        const Id id = s.id();
        for (int i = 0; i < 30; ++i) action(s.doc, r);
        CHECK(s.drain(5000) && s.dirty() && findPending(data).size() == 1);  // первое же действие на диске
        fs::create_directories(s.dataFolder() / "voice");
        writeFile(s.dataFolder() / "voice" / "a.wav", "звук");
        CHECK(save(l, s, f) == Error::None && !s.dirty() && s.id() == id && s.name() == "проект");
        for (int i = 0; i < 200 && fs::exists(data / id.text() / "voice"); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));    // прежняя убирается чуть позже
        CHECK(fs::exists(dataFolderFor(f) / "voice" / "a.wav") && !fs::exists(data / id.text() / "voice"));
        CHECK(s.drain(5000) && findPending(data).empty() && !fs::exists(Journal::nearPath(f)));
        // Отмена к сохранённому — снова «сохранено»
        const auto pos = s.doc.state().pos;
        ProjectSettings ps = *s.doc.project().settings();
        ps.height = 333;
        Project p = s.doc.project();
        p.put(ps);
        s.doc.commit(p, "Размер", 1);
        CHECK(s.dirty() && s.doc.undo() && !s.dirty() && s.doc.state().pos == pos && s.doc.redo() && s.dirty());
        CHECK(s.drain(5000) && fs::exists(Journal::nearPath(f)));
        // Второй раз тот же проект не открыть
        Session other(dir / "data2", "2.0.0", 1000, l.post());
        CHECK(other.open(f, loadProject(f), false, who) == Error::Busy);
#ifdef _WIN32
        CHECK(who.find(", ") != who.npos);
#endif
        CHECK(other.open(f, loadProject(f), true, who) == Error::None && other.readOnly());
        CHECK(save(l, other) == Error::Busy);                         // только для чтения: чужое не перезаписать
        // «Сохранить как»: новый номер, прежний файл цел
        const State was = loadProject(f).state;
        CHECK(save(l, s, dir / "copy.lsub") == Error::None && s.id() != id && !s.dirty() && s.drain(5000) && !fs::exists(Journal::nearPath(f)));
        CHECK(sameState(loadProject(f).state, was) && fs::exists(dir / fromUtf8("copy — данные") / "voice" / "a.wav") && fs::exists(dataFolderFor(f) / "voice" / "a.wav"));
        CHECK(sameSaved(loadProject(dir / "copy.lsub").state, s.doc.state()));
        // Правки во время записи: сохранилось то, что было при нажатии, остальное — несохранённое
        for (int i = 0; i < 20; ++i) {
            int done = 0;
            for (int k = 0; k < 5; ++k) action(s.doc, r);
            const State at = s.doc.state();
            s.save({}, [&](Error e) { CHECK(e == Error::None); if (++done == 1) CHECK(sameSaved(loadProject(dir / "copy.lsub").state, at)); });
            for (int k = 0; k < 5; ++k) action(s.doc, r);
            if (i % 3 == 0) s.save({}, [&](Error e) { CHECK(e == Error::None); ++done; }); else ++done;
            for (int k = 0; k < 3; ++k) action(s.doc, r);
            CHECK(l.until([&] { return done == 2 && !s.saving(); }) && s.drain(5000));
            Pending p2;
            const bool have = findPendingFor(data, dir / "copy.lsub", p2);
            if (have) CHECK(sameSaved(recover(p2, 1000).state, s.doc.state()));
            else CHECK(!s.dirty());
        }
        s.close();
        CHECK(s.empty() && findPending(data).empty() && !fs::exists(Journal::nearPath(dir / "copy.lsub")) && !fs::exists(dir / "copy.lsub-lock"));
    }
#ifdef _WIN32
    {   // Файл занят другой программой
        Session s(data, "2.0.0", 1000, l.post());
        CHECK(s.open(f, loadProject(f), false, who) == Error::None);
        while (!s.dirty()) action(s.doc, r);
        const HANDLE h = CreateFileW(f.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        const Error e = save(l, s);
        CHECK(e == Error::Busy || e == Error::ReadOnly);
        CHECK(s.dirty() && s.drain(3000));
        Pending p;
        CHECK(findPending(data).size() <= 1);
        CloseHandle(h);
        CHECK(findPendingFor(data, f, p) && sameState(recover(p, 1000).state, s.doc.state()));
        // Файл только для чтения
        SetFileAttributesW(f.c_str(), FILE_ATTRIBUTE_READONLY);
        CHECK(save(l, s) == Error::ReadOnly && s.dirty());
        SetFileAttributesW(f.c_str(), FILE_ATTRIBUTE_NORMAL);
        CHECK(save(l, s) == Error::None && !s.dirty());
        s.close();
    }
    {   // Рядом с проектом писать нельзя: журнал уходит в папку данных полной копией
        Session s(data, "2.0.0", 1000, l.post());
        CHECK(s.open(f, loadProject(f), false, who) == Error::None);
        fs::create_directories(Journal::nearPath(f) / "x");           // папка на месте журнала
        action(s.doc, r); while (!s.dirty()) action(s.doc, r);
        CHECK(s.drain(3000));
        Pending p;
        CHECK(findPendingFor(data, f, p) && p.journal == Journal::dataPath(data, s.id()) && sameState(recover(p, 1000).state, s.doc.state()));
        fs::remove_all(Journal::nearPath(f));
        s.close();
        CHECK(findPending(data).empty());
    }
#endif
    {   // «Сохранить как…»: номер проекта новый, а документ на экране тот же — готовое распознавание встанет в него
        Session s(dir / "data9", "2.0.0", 1000, l.post());
        s.create();
        const Id doc = s.opened();
        action(s.doc, r); while (!s.dirty()) action(s.doc, r);
        CHECK(save(l, s, dir / "раз.lsub") == Error::None);
        const Id first = s.id();
        CHECK(s.opened() == doc);
        const Error again = save(l, s, dir / "два.lsub");
        CHECK(again == Error::None);
        if (again != Error::None) std::printf("  «Сохранить как…» ответило %d, код системы %d\n", int(again), int(lastSystemError()));
        CHECK(s.opened() == doc && s.id() != first);
        s.close();
        s.create();
        CHECK(s.opened() != doc);
        s.close();
    }
    {   // И в папку данных нельзя: сообщение, потом «снова пишется»
        const fs::path no = dir / "нельзя";
        writeFile(no, "файл вместо папки");
        Session s(no, "2.0.0", 1000, l.post());
        std::vector<Error> got;
        s.onTrouble = [&](Error e) { got.push_back(e); };
        while (!s.dirty()) action(s.doc, r);
        CHECK(l.until([&] { return got.size() == 1; }) && got[0] != Error::None);
        fs::remove(no);
        CHECK(l.until([&] { return got.size() == 2; }, 13000) && got.back() == Error::None && findPending(no).size() == 1);
        s.close();
    }
}

// Журнал оборван в любом месте (отключили свет): возвращается одно из прошлых состояний, а не мусор
static void torn() {
    const fs::path dir = folder("обрыв");
    Loop l;
    Rng r(11);
    std::vector<State> at;
    Id id;
    {
        Session s(dir / "data", "2.0.0", 1000, l.post());
        at.push_back(s.doc.state());
        for (int i = 0; i < 80; ++i) { action(s.doc, r); at.push_back(s.doc.state()); }
        CHECK(s.drain(5000));
        id = s.id();
    }                                                                 // программы не стало, журнал остался
    {
        const auto list = findPending(dir / "data");
        CHECK(list.size() == 1 && list[0].project.empty() && !list[0].otherVersion);
        Pending p = list.at(0);
        std::string text;
        readFile(p.journal, text);
        p.journal = dir / "cut";
        std::size_t last = 0;
        for (int i = 0; i <= 60; ++i) {
            const std::size_t n = text.size() * std::size_t(i) / 60;
            std::string t = text.substr(0, n);
            if (i % 3 == 1 && n > 400) t[n - 100] = char(t[n - 100] ^ 1);
            writeFile(p.journal, t);
            const Recovered x = recover(p, 1000);
            if (n < 300) continue;
            std::size_t k = 0;
            while (k < at.size() && !sameState(at[k], x.state)) ++k;
            CHECK(k < at.size());
            if (i % 3 != 1) { CHECK(k + 1 >= last); last = k; }
        }
        CHECK(sameState(recover(list[0], 1000).state, at.back()));
        // Восстановили — работа продолжается и снова под защитой
        Session b(dir / "data", "2.0.0", 1000, l.post());
        std::string who;
        CHECK(b.openRecovered(list[0], recover(list[0], 1000), who) == Error::None && b.dirty() && b.id() == id && sameState(b.doc.state(), at.back()));
        for (int i = 0; i < 20; ++i) action(b.doc, r);
        CHECK(b.drain(5000));
        const auto again = findPending(dir / "data");
        CHECK(again.size() == 1 && sameState(recover(again.at(0), 1000).state, b.doc.state()));
        discard(dir / "data", again.at(0));
    }
    CHECK(findPending(dir / "data").empty());
}

// ---------------------------------------------------------------- программу убивают
constexpr int kActions = 100000;
static int child(const fs::path &dir, unsigned seed) {
    Loop l;
    Session s(dir / "data", "2.0.0", 1000, l.post());
    AppendFile log;
    if (log.create(dir / "log") != Error::None) return 2;
    Rng r(seed), t(seed + 99);
    const fs::path f = dir / "p.lsub";
    for (int i = 1; i < kActions; ++i) {
        action(s.doc, r);
        if (t() % 8 == 0) s.save(s.file().empty() ? f : fs::path(), nullptr);
        if (t() % 4 == 0) { s.drain(10000); const std::int32_t n = i; log.append({reinterpret_cast<const char *>(&n), 4}); }
        l.run();
    }
    return 0;
}

static void killOne(const fs::path &self, unsigned seed) {
    const fs::path dir = folder(("сбой " + std::to_string(seed)).c_str());
    std::mt19937 rnd(seed);
    const int ms = 60 + int(rnd() % 500);
#ifdef _WIN32
    std::wstring cmd = L"\"" + self.wstring() + L"\" --child \"" + dir.wstring() + L"\" " + std::to_wstring(seed);
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) { CHECK(!"запуск"); return; }
    Sleep(DWORD(ms));
    TerminateProcess(pi.hProcess, 9);
    WaitForSingleObject(pi.hProcess, 10000);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
#else
    (void)self;
    const pid_t pid = fork();
    if (!pid) _exit(child(dir, seed));
    usleep(useconds_t(ms) * 1000);
    kill(pid, SIGKILL);
    waitpid(pid, nullptr, 0);
#endif
    std::string log;
    readFile(dir / "log", log);
    std::int32_t confirmed = 0;
    for (std::size_t i = 0; i + 4 <= log.size(); i += 4) std::memcpy(&confirmed, log.data() + i, 4);

    // Что вернётся: журнал, а если его нет — сам файл
    const auto list = findPending(dir / "data");
    State got;
    const fs::path f = dir / "p.lsub";
    if (!list.empty()) {
        const Recovered x = recover(list[0], 1000);
        CHECK(x.error == Error::None);
        got = x.state;
    } else if (fs::exists(f)) {
        const Loaded x = loadProject(f);
        CHECK(x.error == Error::None);
        got = x.state;
    }
    // То же самое без сбоя: совпасть должно с состоянием не раньше последнего подтверждённого действия
    Document d;
    Rng r(seed);
    bool found = confirmed == 0 && sameSaved(d.state(), got);
    int i = 1;
    for (; i <= confirmed + 400 && !found; ++i) { action(d, r); if (i >= confirmed && d.state().id() == got.id() && sameSaved(d.state(), got)) found = true; }
    if (!found) std::printf("  сбой %u: подтверждено %d, журналов %zu, файл %d\n", seed, confirmed, list.size(), int(fs::exists(f)));
    CHECK(found);
}

static void speed() {
    const fs::path dir = folder("скорость"), f = dir / "big.lsub";
    Rng r(5);
    Project p;
    for (int i = 0; i < 10000; ++i) { Clip c; c.id = randomId(r); c.track = {0, 7}; c.start = i * kFlicks; c.length = kFlicks; p.put(c); }
    for (int i = 0; i < 20000; ++i) { Cue c; c.id = randomId(r); c.track = {0, 8}; c.text = "Реплика номер " + std::to_string(i) + ": обычная длинная фраза из ролика"; c.style.set("size", 48); p.put(c); }
    Loop l;
    Session s(dir / "data", "2.0.0", 1000, l.post());
    s.doc.commit(p, "Импорт", 1);
    for (int i = 0; i < 1000; ++i) { Cue c = *pick<Cue>(i % 100 ? s.doc.project() : p, r); c.text += "."; Project q = s.doc.project(); q.put(c); s.doc.commit(q, "Текст", i); }
    CHECK(s.doc.state().steps.size() == 1000);
    const Id id = pick<Cue>(p, r)->id;
    // Лучшее из трёх: рядом идут другие проверки, и один замер мог попасть на занятый процессор
    double edit = 1e9, undo = 1e9, press = 1e9, write = 1e9, open = 1e9;
    auto t = tick();
    for (int turn = 0; turn < 3; ++turn) {
        t = tick();
        for (int i = 0; i < 100; ++i) { Project q = s.doc.project(); Cue c = *q.get<Cue>(id); c.text += "!"; q.put(c); s.doc.commit(q, "Текст", i); }
        edit = std::min(edit, since(t) / 100);
        t = tick();
        for (int i = 0; i < 100; ++i) s.doc.undo();
        undo = std::min(undo, since(t) / 100);
        for (int i = 0; i < 100; ++i) s.doc.redo();
    }
    CHECK(save(l, s, f) == Error::None);
    for (int turn = 0; turn < 3; ++turn) {
        { Cue c = *s.doc.project().get<Cue>(id); c.text = "новое " + std::to_string(turn); Project q = s.doc.project(); q.put(c); s.doc.commit(q, "Текст", 1); }
        bool done = false;
        t = tick();
        s.save({}, [&](Error) { done = true; });
        press = std::min(press, since(t));
        l.until([&] { return done; });
        write = std::min(write, since(t));
        t = tick();
        const Loaded x = loadProject(f);
        open = std::min(open, since(t));
        CHECK(sameState(x.state, s.doc.state()));
    }
    std::printf("Большой проект (10 000 клипов, 20 000 реплик, 1000 шагов, %.1f МБ):\n  правка %.2f мс, отмена %.2f мс, Ctrl+S держит окно %.2f мс, запись в фоне %.0f мс, чтение %.0f мс\n",
                double(fs::file_size(f)) / 1e6, edit, undo, press, write, open);
#ifdef NDEBUG
    CHECK(edit < 4 && undo < 2 && press < 8 && open < 1500);
#endif
    s.close();
}

// Куда встают файлы, сетка кадров, что видно и слышно
static void sequence() {
    for (const auto &f : {std::pair<std::int64_t, std::int64_t>{30, 1}, {24000, 1001}, {30000, 1001}, {60000, 1001}, {25, 1}, {120, 1}}) {
        const Grid g(f.first, f.second);
        bool ok = true;
        for (std::int64_t i = 0; i < 500000; i += 1 + i / 50) {  // больше часа
            const std::int64_t t = g.time(i);
            ok &= g.frame(t) == i && g.nearest(t) == i && (!i || g.frame(t - 1) == i - 1) && g.frame(t + 1) == i;
        }
        CHECK(ok);
    }
    const auto pair = [](std::int64_t n, std::int64_t d) { return std::pair(n, d); };
    const auto fps = [](std::int64_t n, std::int64_t d) { std::int64_t a, b; standardFps(n, d, a, b); return std::pair(a, b); };
    CHECK(fps(2987, 100) == pair(30000, 1001) && fps(30, 1) == pair(30, 1));
    CHECK(fps(23976, 1000) == pair(24000, 1001) && fps(165, 1) == pair(120, 1) && fps(0, 0) == pair(30, 1));

    const auto file = [](MediaType t, const char *path, double sec, int w = 0, int h = 0, bool sound = false) {
        NewFile f;
        f.media.type = int(t);
        f.media.path = path;
        f.media.duration = std::int64_t(sec * double(kFlicks));
        f.width = w; f.height = h; f.fpsNum = 2987; f.fpsDen = 100; f.sound = sound;
        return f;
    };
    const auto trackOf = [](const Project &p, const Id &clip) { return *p.get<Track>(p.get<Clip>(clip)->track); };
    // Два видео: подряд, звук сцеплен, первое задаёт кадр и частоту
    const std::vector<NewFile> two{file(MediaType::Video, "a", 10.01, 1081, 1920, true), file(MediaType::Video, "b", 5, 640, 480)};
    const Added a = addFiles({}, two, 0);
    const Project &p = a.project;
    CHECK(p.settings()->width == 1082 && p.settings()->height == 1920 && p.settings()->fpsNum == 30000);
    CHECK(p.table(Kind::Track).size() == 2 && p.table(Kind::Clip).size() == 3 && p.table(Kind::Media).size() == 2 && a.clips.size() == 2);
    const auto c0 = p.get<Clip>(a.clips[0]), c1 = p.get<Clip>(a.clips[1]);
    const Grid g(p);
    CHECK(c0->start == 0 && c1->start == c0->length && g.snap(c0->length) == c0->length && g.snap(c1->start + c1->length) == c1->start + c1->length);
    CHECK(trackOf(p, a.clips[0]).name == "Видео 1" && trackOf(p, a.clips[1]).name == "Видео 1" && trackOf(p, a.clips[0]).main);
    std::vector<Track> t;
    p.each<Track>([&](const Track &x) { t.push_back(x); });
    std::sort(t.begin(), t.end(), [](const Track &x, const Track &y) { return x.order < y.order; });
    CHECK(t.size() == 2 && t[0].name == "Видео 1" && t[1].name == "Аудио 1");
    const auto s = soundsIn(p, 0, kFlicks);
    CHECK(s.size() == 1 && s[0].clip->link == c0->link && c0->link && s[0].clip->length == c0->length && !c1->link);
    CHECK(soundsIn(p, c1->start, c1->start + 1).empty());
    CHECK(layersAt(p, c1->start - 1).front().clip->id == a.clips[0] && layersAt(p, c1->start).front().clip->id == a.clips[1] && layersAt(p, c1->start).front().at == 0);
    CHECK(projectEnd(p) == c1->start + c1->length && layersAt(p, projectEnd(p)).empty());
    // Второе добавление: кадр и частота прежние; звук занял свободную, потом новую дорожку; тот же файл — та же запись
    const std::vector<NewFile> more{file(MediaType::Audio, "m", 3), file(MediaType::Audio, "n", 2), file(MediaType::Image, "i", 0, 4000, 3000), file(MediaType::Image, "j", 0, 100, 100), file(MediaType::Video, "b", 5, 640, 480)};
    const Added b = addFiles(p, more, 2 * kFlicks);
    CHECK(b.project.settings()->width == 1082 && b.project.table(Kind::Media).size() == 6 && b.clips.size() == 5);
    CHECK(b.project.get<Clip>(b.clips[0])->start == projectEnd(p));
    CHECK(trackOf(b.project, b.clips[1]).name == "Аудио 2" && b.project.get<Clip>(b.clips[2])->start == b.project.get<Clip>(b.clips[1])->start + 3 * kFlicks);
    const auto i0 = b.project.get<Clip>(b.clips[3]), i1 = b.project.get<Clip>(b.clips[4]);
    CHECK(trackOf(b.project, i0->id).type == int(TrackType::Image) && std::abs(double(i0->length) / double(kFlicks) - 5) < .04 && i1->start == i0->start + i0->length);
    CHECK(i0->size == .5 && std::abs(i1->size - 100 / 1082.) < 1e-9);
    const auto l = layersAt(b.project, i0->start);
    CHECK(l.size() == 2 && l[0].media->type == int(MediaType::Video) && l[1].clip->id == i0->id);  // картинка поверх видео
    // Картинка у конца видео короче, за концом — целых пять секунд
    const double end = double(projectEnd(p)) / double(kFlicks);
    const auto only = [&](double at) { const std::vector<NewFile> f{file(MediaType::Image, "i", 0, 10, 10)}; const Added r = addFiles(p, f, std::int64_t(at * double(kFlicks))); return double(r.project.get<Clip>(r.clips[0])->length) / double(kFlicks); };
    CHECK(std::abs(only(end - 2) - 2) < .05 && std::abs(only(end - .5) - 5) < .05);
    // Запертые дорожки пропускаются, выключенные не видны и не слышны
    Project q = p;
    for (Track x : t) { x.locked = x.name == "Видео 1" || x.name == "Аудио 1"; q.put(x); }
    const Added d = addFiles(q, two, 0);
    CHECK(trackOf(d.project, d.clips[0]).name == "Видео 2");
    for (Track x : t) { x.visible = false; x.muted = true; q.put(x); }
    CHECK(layersAt(q, 0).empty() && soundsIn(q, 0, kFlicks).empty());
    // Сдвиг, скорость и ход назад
    Clip c;
    c.start = kFlicks; c.length = 2 * kFlicks; c.in = 5 * kFlicks;
    CHECK(insideFile(c, 2 * kFlicks) == 6 * kFlicks);
    c.speedNum = 3; c.speedDen = 2;
    CHECK(insideFile(c, 2 * kFlicks) == 5 * kFlicks + kFlicks * 3 / 2);
    c.reversed = true;
    CHECK(insideFile(c, kFlicks) == 8 * kFlicks);
}

// Антивирус держит только что записанный файл: чуть подождать, а не терять работу
static void busy() {
#ifdef _WIN32
    const fs::path dir = folder("занято");
    const auto hold = [](const fs::path &p, int ms) {
        const HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        CHECK(h != INVALID_HANDLE_VALUE);
        return std::thread([h, ms] { Sleep(DWORD(ms)); CloseHandle(h); });
    };
    std::string text;
    CHECK(writeFile(dir / "a.txt", "раз") == Error::None);
    { auto t = hold(dir / "a.txt", 60); CHECK(writeFile(dir / "a.txt", "два") == Error::None); t.join(); }
    { auto t = hold(dir / "a.txt", 60); CHECK(readFile(dir / "a.txt", text) == Error::None && text == "два"); t.join(); }
    { auto t = hold(dir / "a.txt", 1500); const auto from = tick(); CHECK(writeFile(dir / "a.txt", "три") != Error::None && since(from) < 1000); t.join(); }      // надолго — отказ, но скоро
    SetFileAttributesW((dir / "a.txt").c_str(), FILE_ATTRIBUTE_READONLY);
    { const auto from = tick(); CHECK(writeFile(dir / "a.txt",  "три") != Error::None && since(from) < (GetEnvironmentVariableW(L"GITHUB_ACTIONS", nullptr, 0) ? 1500 : 300)); }     // «только чтение» ждать незачем: ожидание занятого — 310 мс
    SetFileAttributesW((dir / "a.txt").c_str(), FILE_ATTRIBUTE_NORMAL);
#endif
}

// Список несохранённого читают, пока программа только заводит журнал: запись о нём не должна пропасть
static void looking() {
    const fs::path data = folder("looking");
    std::atomic<bool> stop = false;
    std::vector<std::thread> eyes;
    for (int i = 0; i < 3; ++i) eyes.emplace_back([&] { while (!stop) findPending(data); });
    int lost = 0;
    constexpr int kTimes = 60;
    for (int i = 0; i < kTimes; ++i) {
        Loop l;
        Session s(data, "2.0.0", 100, l.post());
        s.doc.commit(withFps(s.doc.project(), 25, 1), "fps", 5);
        CHECK(s.drain(10000));
        Pending mine;
        bool there = false;
        for (const Pending &p : findPending(data)) if (p.id == s.id()) { there = true; mine = p; }
        lost += !there;
        s.close();
    }
    stop = true;
    for (auto &t : eyes) t.join();
    if (lost) std::printf("Потеряно записей о несохранённом: %d из %d\n", lost, kTimes);
    CHECK(lost == 0);
    // Давняя запись без журнала — лишняя, её убирают; свежую не трогают
    fs::create_directories(data / "recovery");
    const auto stub = [&](const char *n, int hours) {
        const fs::path p = data / "recovery" / n;
        Json j{Json::Object()};
        j.set("journal", toUtf8(data / "нет такого" / "project.lsub-recovery"));
        CHECK(writeFile(p, j.dump()) == Error::None);
        fs::last_write_time(p, fs::file_time_type::clock::now() - std::chrono::hours(hours));
        return p;
    };
    const fs::path fresh = stub("a.json", 0), old = stub("b.json", 2);
    // Только что записанный файл может миг держать антивирус: тогда запись уходит в следующий раз
    for (int i = 0; i < 40 && fs::exists(old); ++i) { CHECK(findPending(data).empty()); if (fs::exists(old)) std::this_thread::sleep_for(std::chrono::milliseconds(50)); }
    CHECK(findPending(data).empty() && fs::exists(fresh) && !fs::exists(old));
}

int main(int argc, char **argv) {
#ifdef _WIN32
    int n = 0;
    wchar_t **w = CommandLineToArgvW(GetCommandLineW(), &n);
    if (n == 4 && std::wstring(w[1]) == L"--child") return child(w[2], unsigned(std::wcstoul(w[3], nullptr, 10)));
    const fs::path self = w[0];
    const auto pid = GetCurrentProcessId();


#else
    const fs::path self = argv[0];
    const auto pid = getpid();

#endif
    root = fs::temp_directory_path() / ("lassubbik-test-" + std::to_string(pid));
    fs::create_directories(root);
    // Замеры — отдельно, остальное одновременно
    const bool only = argc == 2 && !std::strcmp(argv[1], "--speed");
    if (!only) {
        std::vector<std::thread> t;
        std::atomic<unsigned> seed = 1;
        for (void (*f)() : {json, history, rate, file, session, torn, sequence, busy, looking}) t.emplace_back(f);
        for (int i = 0; i < 4; ++i) t.emplace_back([&] { for (unsigned s; (s = seed++) <= 60;) killOne(self, s); });
        for (auto &x : t) x.join();
    }
    speed();
    std::error_code ec;
    fs::remove_all(root, ec);
    std::printf("Проект: проверок %d, не прошло %d\n", int(total), int(failed));
    return failed ? 1 : 0;
}
