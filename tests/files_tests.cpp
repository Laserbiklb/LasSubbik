// Файлы: бросок на место таймлайна, папка кадров, переехавшие файлы, архив «Собрать проект».
#include "arrange.h"
#include "filetools.h"
#include "session.h"
#include "tracktools.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <fstream>
#include <iterator>
#include <map>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace core;
static fs::path dir;
static fs::path at_(const char *s) { return (dir / fromUtf8(s)).lexically_normal(); }      // имена в коде — UTF-8
static std::int64_t sec(double s) { return std::int64_t(std::llround(s * double(kFlicks))); }
static NewFile file(MediaType t, double length, bool sound, const char *path) { NewFile f; f.media.type = int(t); f.media.duration = sec(length); f.media.path = path; f.fpsNum = 25; f.fpsDen = 1; f.width = 1920; f.height = 1080; f.sound = sound; return f; }
static void write(const fs::path &p, const std::string &s) { fs::create_directories(p.parent_path()); std::ofstream o(p, std::ios::binary); o.write(s.data(), std::streamsize(s.size())); }
static Media media(int n, const fs::path &p, const std::string &rel = {}) { Media m; m.id = {1, std::uint64_t(n)}; m.path = toUtf8(p); m.relative = rel; std::error_code ec; const auto size = fs::file_size(p, ec); if (!ec) { m.size = std::int64_t(size); m.print = quickPrint(p); } return m; }

static void dropping() {
    const NewFile film = file(MediaType::Video, 4, true, "а.mp4"), quiet = file(MediaType::Video, 2, false, "б.mp4"), song = file(MediaType::Audio, 3, false, "в.mp3"), pic = file(MediaType::Image, 0, false, "г.png");
    const NewFile first[] = {film};
    Added a = addFiles({}, first, 0);
    CHECK(rowsOf(a.project).rows.size() == 2);                 // в новом проекте — только «Видео 1» и «Аудио 1»
    addTrack(a.project, TrackType::Video, "Видео");
    std::vector<Id> video;
    for (const auto &r : rowsOf(a.project).rows) if (r->track->type == 0) video.push_back(r->track->id);
    CHECK(video.size() == 2);
    // Подряд от места броска, на дорожку под мышью; звук — на звуковую в то же время
    const NewFile three[] = {film, quiet, pic, song};
    Added b = addFilesAt(a.project, three, {sec(10.01), video[0]});
    const auto at = [&](std::size_t i) { return *pieceOf(b.project, b.clips[i]); };
    CHECK(b.clips.size() == 4 && b.start == sec(10) && at(0).track == video[0] && at(0).end == sec(14) && at(1).start == sec(14) && at(1).track == video[0] && at(2).start == sec(16) && at(2).end == sec(21) && at(3).start == sec(21));
    int linked = 0;
    b.project.each<Clip>([&](const Clip &c) { linked += c.link && c.link == at(0).link && c.start == sec(10); });
    CHECK(linked == 2 && b.project.get<Track>(at(2).track)->type == int(TrackType::Image) && b.project.get<Clip>(b.clips[2])->size == .5);
    // Занято или другого вида — своя дорожка на том же месте
    const NewFile one[] = {quiet};
    b = addFilesAt(a.project, one, {sec(1), video[1]});
    CHECK(at(0).track == video[0] && at(0).start == sec(1));
    b = addFilesAt(b.project, one, {sec(1), video[1]});
    CHECK(rowsOf(b.project).rows.size() == 4 && at(0).start == sec(1));
    const NewFile sound[] = {song};
    b = addFilesAt(a.project, sound, {sec(6) + 14700 * 7, video[0]});
    CHECK(b.project.get<Track>(at(0).track)->type == int(TrackType::Audio) && at(0).start == sec(6) + 14700 * 7);     // одиночный звук — до отсчёта
    { Track t = *a.project.get<Track>(video[0]); t.locked = true; a.project.put(t); }
    b = addFilesAt(a.project, one, {sec(10), video[0]});
    CHECK(at(0).track == video[1]);
    // Пустой проект: дорожки, размер и частота — по видео
    b = addFilesAt({}, one, {sec(2), {}});
    CHECK(b.project.settings()->fpsNum == 25 && rowsOf(b.project).rows.size() == 2 && at(0).start == sec(2));
    // Размер выбрали рукой раньше: первое видео его не меняет, а частоту — меняет
    { Project q; ProjectSettings s = *q.settings(); s.width = 1080; s.height = 1920; s.sized = true; q.put(s); b = addFilesAt(q, one, {0, {}}); }
    CHECK(b.project.settings()->width == 1080 && b.project.settings()->height == 1920 && b.project.settings()->fpsNum == 25);
}

// Лист Photoshop: слои на своих местах, каждый на своей дорожке, снизу вверх
static void sheets() {
    const auto layer = [](const char *name, int left, int top, int w, int h, int number = 1) { NewFile f = file(MediaType::Image, 0, false, name); f.width = w; f.height = h; f.sheet = {number, name, 2000, 1000, left, top, .5, false}; return f; };
    NewFile all[] = {layer("фон", 0, 0, 2000, 1000), layer("угол", 0, 0, 200, 100), layer("точка", 1500, 750, 100, 100), layer("другой", 0, 0, 2000, 1000, 2)};
    all[1].sheet.hidden = true;
    const NewFile film[] = {file(MediaType::Video, 20, false, "а.mp4")};
    const Project base = addFiles({}, film, 0).project;
    for (const bool drop : {false, true}) {
        const Added a = drop ? addFilesAt(base, all, {sec(2), {}}) : addFiles(base, all, sec(2));
        CHECK(a.clips.size() == 4);
        if (a.clips.size() != 4) continue;
        const auto clip = [&](int i) { return *a.project.get<Clip>(a.clips[std::size_t(i)]); };
        const auto track = [&](int i) { return *a.project.get<Track>(clip(i).track); };
        for (int i = 0; i < 4; ++i) CHECK(clip(i).start == sec(i < 3 ? 2 : 7) && clip(i).length == sec(5) && clip(i).opacity == .5 && track(i).type == int(TrackType::Image) && track(i).visible == (i != 1));
        CHECK(track(0).order > track(1).order && track(1).order > track(2).order && track(0).name == "фон" && !track(0).given.empty());
        // Лист 2000×1000 в кадре 1920×1080: 0,96 точки на точку, по высоте — посередине
        CHECK(std::abs(clip(0).size - 1) < 1e-9 && clip(0).x == 0 && clip(0).y == 0);
        CHECK(std::abs(clip(1).size - .1) < 1e-9 && std::abs(clip(1).x + 864) < 1e-6 && std::abs(clip(1).y + 432) < 1e-6);
        CHECK(std::abs(clip(2).size - .96 / 10.8) < 1e-9 && std::abs(clip(2).x - 528) < 1e-6 && std::abs(clip(2).y - 288) < 1e-6);
    }
}

static void runs() {
    auto r = frameRun({"кадр_0003.png", "кадр_0001.png", "кадр_0002.png", "заметки.txt", "кадр_0007.png"});
    CHECK(r && r->prefix == "кадр_" && r->suffix == ".png" && r->digits == 4 && r->first == 1 && r->count == 3 && r->name(1) == "кадр_0002.png");
    r = frameRun({"8.jpg", "9.jpg", "10.jpg", "11.jpg"});
    CHECK(r && r->digits == 0 && r->first == 8 && r->count == 4 && r->name(3) == "11.jpg");
    r = frameRun({"a0998.png", "a0999.png", "a1000.png", "a1001.png"});
    CHECK(r && r->digits == 4 && r->count == 4 && r->name(2) == "a1000.png");
    r = frameRun({"v2_sh01.099.TIF", "v2_sh01.100.TIF", "b1.png", "b2.png", "b3.png"});
    CHECK(r && r->prefix == "b" && r->count == 3);                                  // самый длинный ряд
    CHECK(!frameRun({"фото1.png", "фото3.png"}) && !frameRun({"1.mp4", "2.mp4"}) && !frameRun({}) && !frameRun({"01.png"}));
}

static void moved() {
    write(at_("было/видео/а.mp4"), "кино кино кино");
    write(at_("было/проект.lsub"), "x");
    State s;
    s.project.put(media(1, at_("было/видео/а.mp4")));
    s.project = withRelative(s.project, at_("было"));
    CHECK(s.project.get<Media>({1, 1})->relative == toUtf8(fromUtf8("видео") / fromUtf8("а.mp4")) && missingFiles(s.project).empty());
    // Папку перенесли целиком: всё находится само, и в истории тоже
    Document d;
    d.reset(s);
    Project p = s.project;
    p.erase<Media>({1, 1});
    d.commit(p, "Удаление", 1);
    State t = d.state();
    fs::rename(at_("было"), at_("стало"));
    CHECK(missingFiles(s.project).size() == 1);
    CHECK(relink(t, at_("стало")) == 1);
    d.reset(t);
    CHECK(d.undo() && missingFiles(d.project()).empty() && d.project().get<Media>({1, 1})->path == toUtf8(at_("стало/видео/а.mp4")));
    // Другой файл с тем же именем — не он
    State u = s;
    write(at_("чужой/видео/а.mp4"), "другое кино!!!");
    CHECK(relink(u, at_("чужой")) == 0);
    // Просто рядом с проектом, без папки
    write(at_("рядом/а.mp4"), "кино кино кино");
    u = s;
    CHECK(relink(u, at_("рядом")) == 1 && missingFiles(u.project).empty());
}

// Сохранили, перенесли папку, открыли: ролик находится, отмена и пометка «сохранено» на месте
static void session() {
    std::mutex lock;
    std::deque<std::function<void()>> queue;
    const auto post = [&](std::function<void()> f) { std::lock_guard l(lock); queue.push_back(std::move(f)); };
    const auto save = [&](Session &s, const fs::path &to) {
        bool done = false;
        Error r = Error::Io;
        s.save(to, [&](Error e) { r = e; done = true; });
        for (int i = 0; i < 2000 && !done; ++i) {
            std::function<void()> f;
            { std::lock_guard l(lock); if (!queue.empty()) { f = std::move(queue.front()); queue.pop_front(); } }
            if (f) f(); else std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return r;
    };
    const fs::path was = at_("дом"), now = at_("дача"), file = was / fromUtf8("фильм.lsub");
    write(was / fromUtf8("видео/а.mp4"), "кино кино кино");
    {
        Session s(dir / "data", "2.0.0", 1000, post);
        Project p = s.doc.project();
        p.put(media(1, was / fromUtf8("видео/а.mp4")));
        s.doc.commit(p, "Добавление", 1);
        CHECK(save(s, file) == Error::None && !s.dirty());
        Marker m;
        m.id = {5, 5};
        p.put(m);
        s.doc.commit(p, "Маркер", 2);
        CHECK(save(s, {}) == Error::None && !s.dirty());          // второй раз пишется только разница
        CHECK(s.doc.project().get<Media>({1, 1})->path == toUtf8(was / fromUtf8("видео/а.mp4")));
        s.close();
    }
    fs::rename(was, now);
    Loaded l = loadProject(now / fromUtf8("фильм.lsub"));
    CHECK(l.error == Error::None && !l.state.project.get<Media>({1, 1})->relative.empty() && missingFiles(l.state.project).size() == 1);
    CHECK(relink(l.state, now) == 1 && missingFiles(l.state.project).empty());
    Session s(dir / "data", "2.0.0", 1000, post);
    std::string owner;
    CHECK(s.open(now / fromUtf8("фильм.lsub"), std::move(l), false, owner) == Error::None && !s.dirty());
    CHECK(s.doc.undo() && s.doc.undo() && !s.doc.project().get<Media>({1, 1}) && s.doc.redo() && s.doc.project().get<Media>({1, 1})->path == toUtf8((now / fromUtf8("видео/а.mp4")).lexically_normal()));
    CHECK(save(s, {}) == Error::None && loadProject(now / fromUtf8("фильм.lsub")).error == Error::None);
    s.close();
}

// Разбор архива по описанию формата: независимо от того, кто его писал
static std::map<std::string, std::string> unpack(const fs::path &p) {
    std::ifstream f(p, std::ios::binary);
    const std::string z((std::istreambuf_iterator<char>(f)), {});
    const auto le = [&](std::size_t at, int n) { std::uint64_t v = 0; for (int i = 0; i < n; ++i) v |= std::uint64_t(static_cast<unsigned char>(z.at(at + std::size_t(i)))) << (8 * i); return v; };
    std::map<std::string, std::string> r;
    const std::size_t end = z.size() - 22;
    if (le(end, 4) != 0x06054b50 || le(end - 20, 4) != 0x07064b50) return r;
    const std::size_t big = std::size_t(le(end - 12, 8));
    if (le(big, 4) != 0x06064b50) return r;
    std::size_t at = std::size_t(le(big + 48, 8));
    for (std::uint64_t i = 0, n = le(big + 32, 8); i < n; ++i) {
        const std::size_t name = std::size_t(le(at + 28, 2)), extra = at + 46 + name;
        const std::uint64_t size = le(extra + 4, 8), where = le(extra + 20, 8);
        const std::string key = z.substr(at + 46, name);
        const std::size_t data = std::size_t(where) + 30 + std::size_t(le(std::size_t(where) + 26, 2) + le(std::size_t(where) + 28, 2));
        const std::string body = z.substr(data, std::size_t(size));
        if (le(std::size_t(where), 4) == 0x04034b50 && crc32(0, body.data(), body.size()) == le(at + 16, 4) && le(data + size + 8, 8) == size) r[key] = body;
        at = extra + std::size_t(le(at + 30, 2));
    }
    return r;
}

static void packing(const fs::path &keep) {
    write(at_("p/один/клип.mp4"), std::string(3'000'000, 'a') + "конец");
    write(at_("p/два/КЛИП.mp4"), "второй");
    write(at_("p/проба — данные/audio/recordings/Запись.wav"), "голос");
    State s;
    s.project.put(media(1, at_("p/один/клип.mp4")));
    s.project.put(media(2, at_("p/два/КЛИП.mp4")));
    s.project.put(media(3, at_("p/нет.mp4")));
    { Media m; m.id = {1, 4}; m.path = dataName("audio/recordings/Запись.wav"); s.project.put(m); }
    const PackPlan plan = packPlan(s, "проба", at_("p/проба — данные"));
    CHECK(plan.items.size() == 3 && plan.missing == std::vector<std::string>{"нет.mp4"} && plan.size == 3'000'000 + std::strlen("конец") + std::strlen("второй") + std::strlen("голос"));
    CHECK(plan.state.project.get<Media>({1, 1})->relative.rfind("Файлы/", 0) == 0 && (plan.state.project.get<Media>({1, 1})->relative.find(" (2)") != std::string::npos) != (plan.state.project.get<Media>({1, 2})->relative.find(" (2)") != std::string::npos));     // «клип» и «КЛИП» в Windows — одно имя
    ZipWriter z;
    const fs::path to = at_("проба.zip");
    CHECK(z.create(to) == Error::None);
    std::uint64_t done = 0;
    for (const PackItem &i : plan.items) CHECK(z.add(i.name, i.from, {}, [&](std::uint64_t n) { done += n; }) == Error::None);
    CHECK(z.addData("проба.lsub", "проект") == Error::None && z.addData("пусто.txt", "") == Error::None && z.finish() == Error::None && done == plan.size);
    const auto r = unpack(to);
    CHECK(r.size() == 5 && r.at("проба.lsub") == "проект" && r.at("пусто.txt").empty() && r.at(plan.state.project.get<Media>({1, 2})->relative) == "второй");
    bool voice = false;
    for (const auto &[name, body] : r) { CHECK(safeName(name)); voice = voice || (body == "голос" && name.find("/audio/recordings/") != std::string::npos); }
    CHECK(voice);
    if (!keep.empty()) fs::copy_file(to, keep, fs::copy_options::overwrite_existing);
    // Распаковали в другом месте — файлы находятся рядом
    for (const auto &[name, body] : r) write(at_("новое") / fromUtf8(name), body);
    fs::remove_all(dir / "p");
    State there = plan.state;
    CHECK(relink(there, at_("новое")) == 2 && missingFiles(there.project).size() == 2);      // не было с самого начала и запись: её папка — у открытого проекта
    ZipWriter bad;
    CHECK(bad.create(at_("б.zip")) == Error::None && bad.add("x", at_("нету")) == Error::NotFound);
    CHECK(crc32(0, "123456789", 9) == 0xcbf43926 && crc32(crc32(0, "1234", 4), "56789", 5) == 0xcbf43926);
    for (const char *name : {"../a", "/a", "a/../b", "C:/a", "a\\b", "", "a//b", "a/.", "b. ", "x."}) CHECK(!safeName(name));
    CHECK(safeName("Файлы/видео (2).mp4") && safeName("a/b/c") && safeName("..a"));
}

int main(int argc, char **argv) {
#ifdef _WIN32
    std::system("chcp 65001 >nul");
#endif
    dir = fs::temp_directory_path() / ("lassubbik-files-" + std::to_string(Id::make().a % 1000000));
    fs::create_directories(dir);
    dropping(); sheets(); runs(); moved(); session(); packing(argc > 1 ? fs::path(argv[1]) : fs::path());
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("Файлы: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
