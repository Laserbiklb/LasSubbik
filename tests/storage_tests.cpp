// Задачи, скачивание и папки: очередь, обрывы, подмена, нет места, падение посреди скачивания и переноса.
#include "download.h"
#include "sha256.h"
#include "storage.h"
#include "tasklist.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <random>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#endif

// Машина облака бывает втрое медленнее
static int slow() {
#ifdef _WIN32
    return GetEnvironmentVariableW(L"GITHUB_ACTIONS", nullptr, 0) ? 10000 : 1500;
#else
    return 10000;
#endif
}

using namespace core;
static int failed = 0, total = 0;
#define CHECK(x) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)

static fs::path root;
static fs::path folder(const char *n) { const fs::path p = root / fromUtf8(n); fs::remove_all(p); fs::create_directories(p); return p; }
static std::string text(const fs::path &p) { std::string s; readFile(p, s); return s; }
static void put(const fs::path &p, const std::string &s) { fs::create_directories(p.parent_path()); writeFile(p, s); }
static std::string noise(std::size_t n, unsigned seed = 1) {
    std::mt19937 g(seed);
    std::string s(n, 0);
    for (char &c : s) c = char(g());
    return s;
}
static std::string sum(const std::string &s) { Sha256 h; h.add(s.data(), s.size()); return h.hex(); }

// ---------------------------------------------------------------- задачи

static void queue() {
    TaskList l;
    const int a = l.add(TaskGroup::Hand, TaskLane::Gpu, "speech", 0), b = l.add(TaskGroup::Background, TaskLane::Gpu, "fill", 0),
              c = l.add(TaskGroup::Hand, TaskLane::Gpu, "translate", 0), d = l.add(TaskGroup::Download, TaskLane::Download, "download", 0),
              e = l.add(TaskGroup::Download, TaskLane::Download, "download", 0), f = l.add(TaskGroup::Hand, TaskLane::Free, "check", 0);
    CHECK(!l.find(a)->waiting && l.find(b)->waiting && l.find(c)->waiting && !l.find(d)->waiting && l.find(e)->waiting && !l.find(f)->waiting);
    auto at = [&](std::size_t i) { return l.ordered()[i]->id; };
    CHECK(at(0) == a && at(1) == f && at(2) == c && at(3) == d && at(4) == e && at(5) == b);
    const int r = l.add(TaskGroup::Render, TaskLane::Free, "render", 5);
    CHECK(at(0) == r && l.any(TaskGroup::Render));
    CHECK(l.finish(b, 10) == 0);              // ушла из очереди — никого не двигает
    const int b2 = l.add(TaskGroup::Background, TaskLane::Gpu, "fill", 11);
    CHECK(l.finish(a, 20) == c && !l.find(c)->waiting && l.find(c)->started == 20 && l.find(b2)->waiting);
    CHECK(l.finish(c, 30) == b2 && l.finish(d, 30) == e && l.finish(e, 31) == 0 && l.finish(777, 31) == 0);
}

static void timeLeft() {
    TaskList l;
    const int a = l.add(TaskGroup::Hand, TaskLane::Free, "x", 0);
    CHECK(l.find(a)->left(5000) == -1);
    for (int i = 0; i <= 100; ++i) l.progress(a, i / 1000., i * 100);  // 1 % в секунду
    CHECK(std::abs(l.find(a)->left(10000) - 90000) < 1500);
    // Ускорилась вчетверо — через полминуты срок уже новый
    for (int i = 1; i <= 100; ++i) l.progress(a, .1 + i * .004 / 1., 10000 + i * 300);
    CHECK(l.find(a)->left(40000) < 45000);
    CHECK(l.find(a)->samples.size() < 200);
    // Встала — срок растёт, а не обещает прежнее
    CHECK(l.find(a)->left(100000) > l.find(a)->left(40000) * 2);
    l.progress(a, .1, 41000);                 // начала сначала
    CHECK(l.find(a)->left(41000) == -1);
    l.progress(a, -1, 42000);
    CHECK(l.find(a)->left(50000) == -1);
    l.progress(a, 2, 43000);
    CHECK(l.find(a)->part == 1 && l.find(a)->left(43000) == -1);
    auto is = [](std::int64_t ms, int h, int m, int s) { const TimeLeft t = roundLeft(ms); return t.hours == h && t.minutes == m && t.seconds == s; };
    CHECK(is(0, 0, 0, 5) && is(18000, 0, 0, 20) && is(55001, 0, 1, 0) && is(119000, 0, 2, 0) && is(3540000, 0, 59, 0) && is(3600000, 1, 0, 0) && is(4900000, 1, 20, 0) && is(7100000, 2, 0, 0));
    CHECK(percent(-1) == 0 && percent(.43) == 43 && percent(.999) == 99 && percent(1) == 100 && percent(.29) == 29);
}

// ---------------------------------------------------------------- скачивание

struct FakeHttp : Http {
    std::map<std::string, std::string> files;
    std::mutex m;
    std::map<std::string, int> asked;
    std::atomic<int> now{0}, most{0}, calls{0}, cuts{0}, down{0};  // cuts — сколько раз оборвать посередине, down — связи нет
    std::atomic<std::uint64_t> sent{0};
    bool ranges = true;
    int slow = 0;                             // мс на каждые 16 КБ
    std::function<void(std::uint64_t)> onSent;
    Reply get(const std::string &url, std::uint64_t from, std::uint64_t to, const std::function<bool(const Reply &)> &head, const Sink &sink, std::stop_token stop) override {
        ++calls;
        { std::lock_guard l(m); ++asked[url]; }
        if (down > 0) { --down; return {}; }
        const auto f = files.find(url);
        if (f == files.end()) { const Reply r{404}; head(r); return r; }
        struct Count { std::atomic<int> &n; ~Count() { --n; } } count{now};
        const int n = ++now;
        for (int k = most; n > k && !most.compare_exchange_weak(k, n);) {}
        Reply r{ranges ? 206 : 200, f->second.size()};
        if (!ranges) { from = 0; to = f->second.size(); }
        if (!head(r)) return r;
        const bool cut = cuts > 0 && cuts-- > 0;
        const std::uint64_t end = cut ? from + (to - from) / 2 : to;
        for (std::uint64_t at = from; at < end; at += 16384) {
            if (stop.stop_requested()) { r.cut = true; return r; }
            if (slow) std::this_thread::sleep_for(std::chrono::milliseconds(slow));
            const auto k = std::min<std::uint64_t>(16384, end - at);
            sent += k;
            if (onSent) onSent(sent);
            if (!sink(f->second.data() + at, std::size_t(k))) return r;
        }
        r.cut = cut;
        return r;
    }
};

static FetchOptions quick() {
    FetchOptions o;
    o.waits = {5, 5, 5, 5};
    o.piece = 256 * 1024;
    o.freeSpace = [](const fs::path &) { return 1ull << 40; };
    return o;
}

static void sums() {
    CHECK(sum("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(sum("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(sum("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    const std::string s = noise(3000001);
    const fs::path f = folder("сумма") / fromUtf8("файл.bin");
    put(f, s);
    std::string a;
    std::uint64_t n = 0;
    CHECK(sha256File(f, a, [&](std::uint64_t k) { n += k; return true; }) == Error::None && a == sum(s) && n == s.size());
    CHECK(sha256File(f, a, [](std::uint64_t) { return false; }) == Error::None && a.empty());
    CHECK(sha256File(root / "no", a) == Error::NotFound);
}

static void fetching() {
    const fs::path d = folder("скачать");
    const std::string s = noise(3 * 1024 * 1024 + 12345);
    const RemoteFile f{"m.onnx", s.size(), sum(s), {"a", "b", "c"}};
    const fs::path t = d / fromUtf8("модель") / "m.onnx";
    const FetchOptions o = quick();
    auto clean = [&] { fs::remove_all(d); };
    auto fine = [&] { return text(t) == s && !fs::exists(t.parent_path() / "m.onnx.part") && !fs::exists(t.parent_path() / "m.onnx.part.json"); };

    {   // Несколько потоков, ход не идёт назад и доходит до конца
        FakeHttp h;
        h.files["a"] = s;
        h.slow = 1;
        std::atomic<std::uint64_t> have{0};
        std::atomic<bool> checked{false};
        const auto r = fetchFile(h, f, t, o, {}, [&](std::uint64_t n, bool c) { if (c) checked = true; else have = std::max(have.load(), n); });
        CHECK(r.what == Fetch::Done && fine() && have == s.size() && checked && h.most == 4 && h.sent == s.size());
    }
    clean();
    {   // Обрывы посреди куска: докачивается, лишнего не берём
        FakeHttp h;
        h.files["a"] = s;
        h.cuts = 9;
        CHECK(fetchFile(h, f, t, o, {}).what == Fetch::Done && fine() && h.sent < s.size() + 16384 * 20 && !h.asked.count("b"));
    }
    clean();
    {   // Связь пропала ненадолго
        FakeHttp h;
        h.files["a"] = s;
        h.down = 7;
        CHECK(fetchFile(h, f, t, o, {}).what == Fetch::Done && fine());
    }
    clean();
    {   // Связи нет совсем: каждый адрес пробуют, скачанное раньше остаётся
        FakeHttp h;
        h.down = 1 << 30;
        CHECK(fetchFile(h, f, t, o, {}).what == Fetch::Offline && h.asked.size() == 3 && h.asked["a"] == 20 && !fs::exists(t));
    }
    clean();
    {   // Файла нет — сразу к запасному, без ожидания
        FakeHttp h;
        h.files["c"] = s;
        FetchOptions w = o;
        w.waits = {60000};
        const auto begin = nowMs();
        CHECK(fetchFile(h, f, t, w, {}).what == Fetch::Done && fine() && nowMs() - begin < 5000);
        FakeHttp none;
        clean();
        const auto r = fetchFile(none, f, t, w, {});
        CHECK(r.what == Fetch::Refused && r.code == 404);
    }
    clean();
    {   // Под тем же адресом файл другого размера — берётся запасной
        FakeHttp h;
        h.files["a"] = noise(5000);
        h.files["b"] = s;
        CHECK(fetchFile(h, f, t, o, {}).what == Fetch::Done && fine());
    }
    clean();
    {   // Подмена: размер тот же, содержимое чужое
        FakeHttp h;
        h.files["a"] = noise(s.size(), 7);
        h.files["b"] = s;
        CHECK(fetchFile(h, f, t, o, {}).what == Fetch::Done && fine() && h.asked["a"] && h.asked["b"]);
        clean();
        FakeHttp bad;
        for (const char *u : {"a", "b", "c"}) bad.files[u] = noise(s.size(), 7);
        CHECK(fetchFile(bad, f, t, o, {}).what == Fetch::BadSum && !fs::exists(t) && partSize(t) == 0);
        CHECK(bad.sent <= 2 * s.size());      // заново — один раз
    }
    clean();
    {   // Сервер не умеет отдавать кусками
        FakeHttp h;
        h.files["a"] = s;
        h.ranges = false;
        CHECK(fetchFile(h, f, t, o, {}).what == Fetch::Done && fine() && h.sent < s.size() * 2);
    }
    clean();
    {   // «Остановить»: быстро; потом — с того же места
        FakeHttp h;
        h.files["a"] = s;
        h.slow = 2;
        std::stop_source stop;
        std::atomic<std::int64_t> at{0};
        h.onSent = [&](std::uint64_t n) { if (n > s.size() / 2 && !stop.stop_requested()) { at = nowMs(); stop.request_stop(); } };
        CHECK(fetchFile(h, f, t, o, stop.get_token()).what == Fetch::Stopped && nowMs() - at < 1000 && !fs::exists(t));
        const std::uint64_t have = partSize(t);
        CHECK(have > s.size() / 3 && have < s.size());
        FakeHttp g;
        g.files["b"] = s;
        CHECK(fetchFile(g, f, t, o, {}).what == Fetch::Done && fine() && g.sent <= s.size() - have + 16384 * 16);
        // Остановка во время ожидания связи
        clean();
        FakeHttp off;
        off.down = 1 << 30;
        FetchOptions w = o;
        w.waits = {60000};
        std::stop_source s2;
        std::thread th([&] { std::this_thread::sleep_for(std::chrono::milliseconds(100)); s2.request_stop(); });
        const auto begin = nowMs();
        CHECK(fetchFile(off, f, t, w, s2.get_token()).what == Fetch::Stopped && nowMs() - begin < slow());
        th.join();
    }
    clean();
    {   // Недокачанное от другой версии файла не подмешивается; испорченная запись — тоже
        FakeHttp h;
        h.files["a"] = s;
        put(t.parent_path() / "m.onnx.part", noise(1000000, 3));
        put(t.parent_path() / "m.onnx.part.json", "{\"sha256\":\"другая\",\"size\":" + std::to_string(s.size()) + ",\"pieces\":[{\"to\":" + std::to_string(s.size()) + ",\"have\":1000000}]}");
        CHECK(fetchFile(h, f, t, o, {}).what == Fetch::Done && fine());
        put(t.parent_path() / "m.onnx.part", "x");
        put(t.parent_path() / "m.onnx.part.json", "{\"sha25");
        CHECK(partSize(t) == 0);
    }
    clean();
    {   // Мало места: говорим сколько нужно, ничего не качаем
        FakeHttp h;
        h.files["a"] = s;
        FetchOptions w = o;
        w.freeSpace = [&](const fs::path &) { return (1ull << 30) + 1000; };
        const auto r = fetchFile(h, f, t, w, {});
        CHECK(r.what == Fetch::NoSpace && r.need == s.size() + (1ull << 30) && r.free == (1ull << 30) + 1000 && h.calls == 0);
        CHECK(freeSpace(d / "нет" / "такой") > 0);
    }
}

// Программа упала посреди скачивания: второй процесс обрывается без прощания
static int crashFetch(const fs::path &d) {
    const std::string s = noise(3 * 1024 * 1024 + 12345);
    FakeHttp h;
    h.files["a"] = s;
    h.slow = 120;                              // запись о скачанном — раз в 3 с
    h.onSent = [&](std::uint64_t n) { if (n > s.size() * 3 / 4) std::_Exit(7); };
    fetchFile(h, {"m", s.size(), sum(s), {"a"}}, d / "m", quick(), {});
    return 1;
}
// Без окна: проверки не должны ничего показывать на экране
static int launch(const std::string &line) {
#ifdef _WIN32
    std::wstring c = fs::path(line).wstring();
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, c.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return -1;
    DWORD r = 0;
    WaitForSingleObject(pi.hProcess, 60000);
    GetExitCodeProcess(pi.hProcess, &r);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return int(r);
#else
    return std::system(line.c_str()) >> 8;
#endif
}
static int again(const char *me, const std::string &args) { return launch("\"" + std::string(me) + "\" " + args); }

static void fetchCrash(const char *me) {
    const fs::path d = root / "crash";
    fs::create_directories(d);
    CHECK(again(me, "--fetch \"" + d.string() + "\"") == 7);
    const std::string s = noise(3 * 1024 * 1024 + 12345);
    const std::uint64_t have = partSize(d / "m");
    CHECK(have > 0);
    FakeHttp h;
    h.files["a"] = s;
    CHECK(fetchFile(h, {"m", s.size(), sum(s), {"a"}}, d / "m", quick(), {}).what == Fetch::Done && text(d / "m") == s && h.sent <= s.size() - have + 16384 * 16);
}

// ---------------------------------------------------------------- папки

static void places() {
    const fs::path d = folder("места");
    const fs::path cache = d / fromUtf8(kCacheName);
    CHECK(ownFolder(d, kCacheName) == cache && ownFolder(cache, kCacheName) == cache && ownFolder(cache / "", kCacheName) == cache);
    fs::create_directories(cache / "x");
    fs::create_directories(d / "prog" / "sub");
    CHECK(insideOf(cache / "x", cache) && insideOf(cache, cache) && !insideOf(d, cache) && !insideOf(d / fromUtf8("LasSubbik 2 Кэш 2"), cache));
    CHECK(checkPlace(cache / "x", {cache}, d / "prog") == PlaceBad::Inside && checkPlace(cache, {cache}, d / "prog") == PlaceBad::None);
    CHECK(checkPlace(d / "prog" / "sub", {}, d / "prog") == PlaceBad::Program && checkPlace(d, {cache}, d / "prog") == PlaceBad::None);
    CHECK(checkPlace(d / fromUtf8("нет такой"), {}, {}) == PlaceBad::NoWrite);
#ifdef _WIN32
    CHECK(insideOf(fs::path(cache.wstring() + L"\\X"), fs::path(cache)) && checkPlace(L"\\\\server\\share", {}, {}) == PlaceBad::Network);
#endif
}

static void cache() {
    const fs::path d = folder("кэш"), f = d / fromUtf8(kCacheName);
    const Cache c(f);
    CHECK(c.list().empty() && c.clearAll());
    c.opened("p1", "интервью", 5);
    CHECK(!fs::exists(f));                    // без нужды папку не заводим
    put(c.project("p1", "интервью", 100) / "thumbs" / "a.bin", std::string(1000, 'a'));
    put(c.project("p2", "влог 12", 300) / "a.bin", std::string(2000, 'a'));
    put(c.project("p3", "урок", 200) / "a.bin", std::string(3000, 'a'));
    put(f / fromUtf8("мои фото") / "1.jpg", "чужое");
    put(d / "рядом.txt", "чужое");
    CHECK(c.project("../x", "", 1).empty() && !c.clear("..") && !c.clear("") && !c.clear("a/b"));
    auto l = c.list();
    CHECK(l.size() == 3 && l[0].key == "p2" && l[1].key == "p3" && l[2].name == "интервью" && l[2].size >= 1000 && l[2].size < 1200);
    c.opened("p1", "интервью 2", 400);
    CHECK(c.list()[0].name == "интервью 2");
    // Предел: уходит самый давний, но не открытый
    CHECK(c.trim(1 << 20, "p3", 0) == 0);
    CHECK(c.trim(4300, "p3", 0) == 1 && c.list().size() == 2 && !fs::exists(f / "p2"));
    CHECK(c.trim(100, "p3", 0) == 1 && c.list().size() == 1 && c.list()[0].key == "p3");
    CHECK(c.trim(1 << 20, "", 10, [] { return 5; }) == 1 && c.list().empty());
    CHECK(text(f / fromUtf8("мои фото") / "1.jpg") == "чужое");
    put(c.project("p4", "ещё", 1) / "a", "1");
    CHECK(c.clearAll() && c.list().empty() && text(f / fromUtf8("мои фото") / "1.jpg") == "чужое" && fs::exists(d / "рядом.txt"));
    fs::remove_all(f / fromUtf8("мои фото"));
    put(c.project("p4", "ещё", 1) / "a", "1");
    CHECK(c.clearAll() && !fs::exists(f));
#ifdef _WIN32
    // Внутри — ссылка на чужую папку: чужое цело
    put(root / "foreign.txt", "важное");
    const fs::path p = c.project("p5", "со ссылкой", 1);
    const fs::path ln = root / "ln";
    fs::remove_all(ln);
    launch("cmd /c mklink /J \"" + ln.string() + "\" \"" + root.string() + "\"");
    fs::rename(ln, p / "link");
    CHECK(fs::exists(p / "link" / "foreign.txt"));
    c.clear("p5");
    CHECK(text(root / "foreign.txt") == "важное" && fs::exists(d));
    fs::remove(p / "link");
#endif
}

static std::map<std::string, std::string> tree(const fs::path &p) {
    std::map<std::string, std::string> r;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(p, ec), end; !ec && it != end; it.increment(ec)) if (it->is_regular_file()) r[toUtf8(it->path().lexically_relative(p).generic_u8string())] = text(it->path());
    return r;
}
static void models(const fs::path &m) {
    put(m / "lama" / "lama.onnx", noise(2500000, 5));
    put(m / "lama" / "package.json", "{}");
    put(m / "hy" / "x.gguf.part", noise(1200000, 6));
    put(m / "Fonts" / "Inter.ttf", noise(20000, 8));
}

static void moving() {
    const fs::path d = folder("перенос"), from = d / "a" / fromUtf8(kModelsName), to = d / "b" / fromUtf8(kModelsName), log = d / "data" / "move.log";
    auto reset = [&] { for (const char *x : {"a", "b", "data"}) fs::remove_all(d / x); models(from); put(d / "a" / "чужое.txt", "1"); put(d / "b" / "чужое.txt", "2"); };
    auto others = [&] { return text(d / "a" / "чужое.txt") == "1" && text(d / "b" / "чужое.txt") == "2"; };
    reset();
    const auto was = tree(from);
    for (const bool links : {true, false}) {
        reset();
        FolderMove::Options o;
        o.links = links;
        o.reserve = 0;
        int commits = 0;
        std::uint64_t last = 0, all = 0;
        const auto r = FolderMove::run(from, to, log, [&] { ++commits; return tree(to) == was && tree(from) == was; }, o, {}, [&](std::uint64_t a, std::uint64_t b) { CHECK(a >= last); last = a; all = b; });
        CHECK(r.result == FolderMove::Result::Done && commits == 1 && tree(to) == was && !fs::exists(from) && !fs::exists(log) && last == all && all > 3000000 && others());
        // На новом месте уже что-то есть: одинаковое не копируется, модель заменяется, шрифт — второй
        reset();
        put(to / "lama" / "lama.onnx", "старая");
        put(to / "Fonts" / "Inter.ttf", "другой шрифт");
        put(to / "sam" / "s.onnx", "sam");
        put(to / "lama" / "package.json", "{}");
        CHECK(FolderMove::run(from, to, log, [&] { return text(to / "lama" / "lama.onnx") == "старая"; }, o, {}).result == FolderMove::Result::Done);
        auto want = was;
        want["Fonts/Inter (2).ttf"] = was.at("Fonts/Inter.ttf");
        want["Fonts/Inter.ttf"] = "другой шрифт";
        want["sam/s.onnx"] = "sam";
        CHECK(tree(to) == want && !fs::exists(from) && !fs::exists(log));
        // Остановка и отказ записать путь: всё на старом месте, на новом — что было
        for (const char *where : {"file", "logged", "switch", "commit"}) {
            reset();
            put(to / "lama" / "lama.onnx", "старая");
            const auto before = tree(to);
            std::stop_source stop;
            FolderMove::Options q = o;
            q.step = [&](const char *s) { if (std::string(s) == where) stop.request_stop(); };
            const auto e = FolderMove::run(from, to, log, [&] { return std::string(where) != "commit"; }, q, stop.get_token());
            CHECK(e.result == (std::string(where) == "commit" ? FolderMove::Result::Failed : FolderMove::Result::Stopped));
            CHECK(tree(from) == was && tree(to) == before && !fs::exists(log) && others());
        }
    }
    reset();
    FolderMove::Options o;
    o.links = false;
    o.freeSpace = [](const fs::path &) { return std::uint64_t(1000); };
    const auto r = FolderMove::run(from, to, log, [] { return true; }, o, {});
    CHECK(r.result == FolderMove::Result::NoSpace && r.free == 1000 && r.need > (1ull << 30) && tree(from) == was && !fs::exists(to) && !fs::exists(log));
}

// Обрыв программы на каждом шаге переноса
static int crashMove(const fs::path &d, const std::string &where, int n, bool links) {
    FolderMove::Options o;
    o.links = links;
    o.reserve = 0;
    o.step = [&](const char *s) { if (s == where && --n == 0) std::_Exit(7); };
    FolderMove::run(d / "a", d / "b", d / "move.log", [&] { return writeFile(d / "path.txt", "b") == Error::None; }, o, {});
    return 1;
}
static void moveCrash(const char *me) {
    struct Case { const char *where; int n; bool links; };
    std::vector<Case> cases;
    for (const bool links : {true, false}) for (const auto &[w, n] : std::initializer_list<std::pair<const char *, int>>{{"logged", 1}, {"logged", 3}, {"file", 2}, {"file", 4}, {"switch", 1}, {"committed", 1}}) cases.push_back({w, n, links});
    for (const int n : {1, 2, 3}) cases.push_back({"part", n, false});
    std::vector<std::thread> t;
    std::mutex lock;
    for (std::size_t i = 0; i < cases.size(); ++i) t.emplace_back([&, i] {
        const Case &c = cases[i];
        const fs::path d = root / ("mc" + std::to_string(i));
        models(d / "a");
        put(d / "b" / "lama" / "lama.onnx", "old");
        put(d / "path.txt", "a");
        const auto was = tree(d / "a"), before = tree(d / "b");
        const int code = again(me, "--move \"" + d.string() + "\" " + c.where + " " + std::to_string(c.n) + (c.links ? " 1" : " 0"));
        const bool moved = text(d / "path.txt") == "b";
        FolderMove::recover(d / "move.log", d / text(d / "path.txt"));
        FolderMove::recover(d / "move.log", d / text(d / "path.txt"));  // второй раз — ничего
        std::lock_guard l(lock);
        CHECK(code == 7 && moved == (std::string(c.where) == "committed"));
        CHECK(!fs::exists(d / "move.log"));
        if (moved) CHECK(tree(d / "b") == was && !fs::exists(d / "a"));
        else CHECK(tree(d / "a") == was && tree(d / "b") == before);
    });
    for (auto &x : t) x.join();
    // Прежний файл занят: сотрётся в следующий раз
#ifdef _WIN32
    const fs::path d = folder("занят");
    models(d / "a");
    const HANDLE f = CreateFileW((d / "a" / "lama" / "lama.onnx").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    FolderMove::Options o;
    o.reserve = 0;
    o.links = false;
    CHECK(FolderMove::run(d / "a", d / "b", d / "move.log", [] { return true; }, o, {}).result == FolderMove::Result::Done);
    CHECK(fs::exists(d / "a" / "lama" / "lama.onnx") && fs::exists(d / "move.log"));
    CloseHandle(f);
    FolderMove::recover(d / "move.log", d / "b");
    CHECK(!fs::exists(d / "a") && !fs::exists(d / "move.log") && fs::exists(d / "b" / "lama" / "lama.onnx"));
#endif
}

int main(int argc, char **argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc == 3 && std::string(argv[1]) == "--fetch") return crashFetch(argv[2]);
    if (argc == 6 && std::string(argv[1]) == "--move") return crashMove(argv[2], argv[3], std::atoi(argv[4]), argv[5][0] == '1');
    root = fs::canonical(fs::temp_directory_path()) / (  // путь бывает сокращён: RUNNER~1
        "storage_tests-" + std::to_string(nowMs()));
    fs::create_directories(root);
    for (auto f : {queue, timeLeft, sums, fetching, places, cache, moving}) f();
    fetchCrash(argv[0]);
    moveCrash(argv[0]);
    std::error_code ec;
    fs::remove_all(root, ec);
    std::printf("Задачи, скачивание, папки: проверок %d, не прошло %d\n", total, failed);
    return failed != 0;
}
