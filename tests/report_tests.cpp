// Журнал и отчёт: дни, предел размера, личное не попадает, строки не теряются при падении.
#include "crash.h"
#include "json.h"
#include "recovery.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>

using namespace core;
static int failed = 0, total = 0;
#define CHECK(x) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)

static fs::path root;
static fs::path folder(const char *n) { const fs::path p = root / fromUtf8(n); fs::remove_all(p); fs::create_directories(p); return p; }
static std::string text(const fs::path &p) { std::string s; readFile(p, s); return s; }
static bool has(const std::string &s, std::string_view w) { return s.find(w) != std::string::npos; }

static void days() {
    const fs::path f = folder("журнал");
    std::int64_t now = 1798000000000;                          // декабрь 2026
    Log::Options o;
    o.clock = [&] { return now; };
    writeFile(f / fromUtf8("заметки.txt"), "чужой файл");
    {
        Log l(f, o);
        for (int d = 0; d < 12; ++d, now += 86400000) { l.write(LogLevel::Info, "day.test", {{"n", d}, {"k", 1.5}, {"how", "fast"}}); CHECK(l.drain(5000)); }
    }
    const auto all = Log::files(f);
    CHECK(all.size() == 7);                                    // последние 7 дней
    CHECK(fs::exists(f / fromUtf8("заметки.txt")));                      // чужое не трогаем
    CHECK(!all.empty() && toUtf8(all.back().filename()) == Log::day(now - 86400000) + ".txt");
    CHECK(!all.empty() && has(text(all.back()), " i day.test n=11 k=1.50 how=fast\n"));
    // Второй запуск в тот же день дописывает
    now -= 86400000;
    { Log l(f, o); l.write(LogLevel::Error, "again"); }
    CHECK(has(text(all.back()), "n=11") && has(text(all.back()), " E again\n"));
}

static void size() {
    const fs::path f = folder("размер");
    Log::Options o;
    o.maxBytes = 10000;
    std::int64_t now = 1798000000000;
    o.clock = [&] { return now; };
    { Log l(f, o); for (int i = 0; i < 1000; ++i) l.write(LogLevel::Info, "line", {{"i", i}}); }
    const auto all = Log::files(f);
    CHECK(all.size() == 2);                                    // нынешний и «прошлый»
    for (const auto &p : all) CHECK(fs::file_size(p) <= 10000);
    CHECK(all.size() == 2 && toUtf8(all[0].filename()).ends_with(".old.txt") && has(text(all[1]), "i=999\n"));
}

static void privacy() {
    Log::hide("vasya");
    struct { const char *in, *no; } bad[] = {
        {"Cannot open C:\\Users\\Иван Петров\\Видео\\моя свадьба.mp4: denied", "свадьба"},
        {"Cannot open C:/Users/ivan/My Videos/wedding.mp4", "wedding"},
        {"file:///D:/clips/secret%20one.mov failed", "secret"},
        {"share \\\\server\\home\\private.txt", "private"},
        {"open /home/ivan/film.mkv", "film"},
        {"GET https://api.deepl.com/v2?auth_key=abc", "auth_key"},
        {"key 3f2a9c81-77de-4b21-9a01-1d2e3f4a5b6c:fx used", "3f2a9c81"},
        {"token gsk_9sKd83hfKs93hfKs83hfKss8 rejected", "gsk_9"},
        {"text \"Hello my dear friend\" too long", "dear"},
        {"слово «секрет» внутри", "секрет"},
        {"user VASYA logged", "VASYA"},
    };
    for (const auto &b : bad) { const std::string s = Log::clean(b.in); CHECK(!has(s, b.no)); if (has(s, b.no)) std::printf("    %s\n", s.c_str()); }
    CHECK(Log::clean("QPainter::begin: Paint device returned engine == 0, type: 1") == "QPainter::begin: Paint device returned engine == 0, type: 1");
    CHECK(Log::clean("Can't do 5/7 or a/b") == "Can't do 5/7 or a/b");
    CHECK(Log::clean("x C:\\a b\nnext line") == "x <path>\nnext line");
    // Любой мусор — без падений
    std::mt19937 r(5);
    for (int i = 0; i < 20000; ++i) { std::string s; for (int n = int(r() % 40); n--;) s += "C:\\/'\"\xC2\xAB\xBB\xD0" "ab1- \n"[r() % 16]; Log::clean(s); }
}

static void tail() {
    const fs::path f = folder("хвост");
    auto t = std::make_unique<LogTail>();
    {
        Log l(f);
        l.setTail(t.get());
        for (int i = 0; i < 5000; ++i) l.write(LogLevel::Info, "step", {{"i", i}});
        CHECK(l.drain(5000));
    }
    CHECK(t->lost().empty() && t->put == t->written);
    // Программа упала раньше, чем поток дописал
    const std::string lost = "10:00:00.000 i last=1\n";
    const auto p = t->put.load();
    for (std::size_t i = 0; i < lost.size(); ++i) t->data[(p + i) % LogTail::kSize] = lost[i];
    t->put = p + lost.size();
    CHECK(t->lost() == lost);
    t->written = 0;                                            // не записано больше, чем помещается: целые строки с конца
    CHECK(t->lost().size() <= LogTail::kSize && t->lost().ends_with(lost) && t->lost()[2] == ':');
}

static void speed() {
    const fs::path f = folder("скорость");
    Log l(f);
    setLog(&l);
    double worst = 0;
    const auto t = std::chrono::steady_clock::now();
    for (int i = 0; i < 10000; ++i) {
        const auto a = std::chrono::steady_clock::now();
        note("speed", {{"i", i}, {"ms", 1.25}});
        worst = std::max(worst, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count());
    }
    const double all = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
    CHECK(l.drain(5000));
    setLog(nullptr);
    note("nowhere");                                           // без журнала — ничего
    std::printf("Строка журнала: %.4f мс, худшая %.2f мс\n", all / 10000, worst);
    CHECK(all / 10000 < .1);
}

static void hang() {
    HangWatch w;
    std::int64_t t = 0;
    std::uint64_t beat = 1;
    using E = HangWatch::Event;
    const auto run = [&](int sec, bool alive) { E last = E::None; for (int i = 0; i < sec; ++i) { t += 1000; if (alive) ++beat; if (const E e = w.tick(t, beat); e != E::None) last = e; } return last; };
    CHECK(run(100, true) == E::None);
    CHECK(run(29, false) == E::None && run(1, false) == E::Hung && w.hung());
    CHECK(run(100, false) == E::None);                         // второй раз не говорит
    CHECK(run(1, true) == E::Revived && !w.hung());
    CHECK(run(30, false) == E::Hung);
    w.wait();                                                  // «Подождать» — через минуту
    CHECK(run(59, false) == E::None && run(1, false) == E::Hung);
    CHECK(run(1, true) == E::Revived && run(29, false) == E::None && run(1, false) == E::Hung);
    // Компьютер спал 8 часов: сторож тоже не работал
    HangWatch s;
    s.tick(0, 5);
    s.tick(1000, 5);
    CHECK(s.tick(8 * 3600 * 1000, 5) == E::None && !s.hung());
    CHECK(isCrash(0xC0000005, false) && isCrash(0xC0000409, false) && isCrash(0x80000003, false) && isCrash(0xE06D7363, false) && isCrash(1, true));
    for (std::uint32_t c : {0u, 1u, 0x40010004u, 0xC000013Au, 0xFFFFFFFFu, kExitRestart}) CHECK(!isCrash(c, false));
}

static std::string wide(const std::string &s) { std::string r; for (const char16_t c : fromUtf8(s).u16string()) { r += char(c & 255); r += char(c >> 8); } return r; }

static void scrub() {
    const std::string zero(6, '\0');
    std::string d;
    const auto both = [&](const std::string &s) { d += s + zero; d += wide(s) + zero; if (d.size() % 2) d += '\0'; };
    both("C:\\Users\\vasya\\Videos\\wedding.mp4");
    both("C:\\Users\\vasya\\AppData\\LasSubbik2\\Qt6Core.dll");
    both("D:\\Мои видео\\Свадьба Анны.lsub");
    both("\\\\server\\share\\private.txt");
    both("gsk_1234567890abcdef");
    both("Привет, это реплика");
    both("GROQ=zzztop77");
    // Начало пути затёрто другими данными
    d += std::string("\x13\0\0\0\0\0\0\0", 8) + wide("wedding.") + std::string("\x01\0s\0\0\0", 6);
    d += wide("ntdll.dll") + zero;
    const std::string regs("\x33\0\x2b\0\x2b\0\x53\0\x2b\0\x2b\0", 12);  // регистры cs, ds, es, fs, gs, ss
    d += regs + zero;
    d += std::string("\x01\x02\x03\xFF", 4) + "MDMP plain words stay";
    const std::size_t n = d.size();
    std::string raw = d;
    scrubDump(d, {"gsk_1234567890abcdef", "zzztop77"});
    CHECK(d.size() == n);
    for (const char *w : {"vasya", "wedding", "Videos", "Мои", "Свадьба", "private", "share", "gsk_", "Привет", "реплика", "zzztop77"}) { CHECK(has(raw, w) && has(raw, wide(w))); CHECK(!has(d, w) && !has(d, wide(w))); if (has(d, w) || has(d, wide(w))) std::printf("    осталось: %s\n", w); }
    CHECK(has(d, "\\Qt6Core.dll") && has(d, wide("\\Qt6Core.dll")) && has(d, "MDMP plain words stay"));
    CHECK(has(d, wide("ntdll.dll")) && has(d, regs));
    // Скорость и любой мусор
    std::mt19937_64 r(7);
    std::string big(32u << 20, 0);
    for (std::size_t i = 0; i + 8 <= big.size(); i += 8) { const auto v = r(); std::memcpy(&big[i], &v, 8); }
    const auto t = std::chrono::steady_clock::now();
    scrubDump(big, {"gsk_1234567890abcdef", "zzztop77"});
    std::printf("Чистка дампа 32 МБ: %.0f мс\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count());
    CHECK(big.size() == 32u << 20);
}

static void settings() {
    const std::string s = settingsForReport(R"({"language":"ru","undoSteps":1000,"groqKey":"gsk_abc","projectFolder":"D:/Видео","recent":[{"path":"D:/a.lsub"}],
        "contact":"@ivan","panels":{"right":300,"title":"Свадьба Анны"},"D:/secret.lsub":{"zoom":2},"list":["fit","C:/x y"],"deepl":"1234-5678 abc"})");
    for (const char *w : {"gsk_", "D:/", "a.lsub", "ivan", "Свадьба", "secret", "C:/", "1234"}) CHECK(!has(s, w));
    CHECK(has(s, "\"language\":\"ru\"") && has(s, "1000") && has(s, "\"right\":300") && has(s, "\"fit\""));
    CHECK(settingsForReport("{broken").empty());
    // Ключи сервисов не уходят даже зашифрованными, свои слова и промты — тоже
    const std::string k = settingsForReport("{\"serviceKeys\":{\"groq\":\"" + std::string(300, 'A') + "\"},\"dictionary\":[\"свадьба\"],\"prompts\":{\"cover\":\"Мой тайный промт\"},\"audioOut\":{\"id\":\"{0.0.0}.{abc}\",\"name\":\"Наушники Анны\"}}");
    for (const char *w : {"AAAA", "свадьба", "тайный", "Анны", "{abc}"}) CHECK(!has(k, w));
}

static void collect() {
    const fs::path f = folder("сбор"), data = f / "Data", out = reportsFolder(data) / "1";
    fs::create_directories(data / "log");
    { Log l(data / "log"); l.write(LogLevel::Info, "hello"); }
    CrashWhere w;
    w.kind = "crash"; w.app = "2.0.0"; w.action = "file.save"; w.code = 0xC0000005; w.time = 5;
    w.data = data; w.settings = f / "settings.json"; w.project = f / fromUtf8("Моя свадьба.lsub");
    w.id = Id{1, 2}.text();
    writeFile(w.settings, "{\"language\":\"ru\"}");
    writeFile(w.project, "проект");
    writeFile(Journal::nearPath(w.project), "правки");
    fs::create_directories(Journal::dataPath(data, Id{1, 2}).parent_path());
    writeFile(Journal::dataPath(data, Id{1, 2}), "запас");
    writeFile(f / "a.dmp", "MDMP C:\\Users\\ivan\\x.txt");
    CHECK(collectCase(out, w, f / "a.dmp", {}) == Error::None);
    CHECK(text(out / "files/crash.dmp").starts_with("MDMP") && !has(text(out / "files/crash.dmp"), "ivan"));
    CHECK(text(out / fromUtf8("files/project/Моя свадьба.lsub")) == "проект" && text(out / fromUtf8("files/project/Моя свадьба.lsub-recovery")) == "правки");
    CHECK(text(out / "files/project/project.lsub-recovery") == "запас" && has(text(out / "files/settings.json"), "ru"));
    CHECK(!Log::files(out / "files").empty());
    CrashWhere r;
    CHECK(readCase(out, r) && r.kind == "crash" && r.code == 0xC0000005 && r.project == w.project && r.id == w.id && r.data == data && r.action == "file.save");
    CHECK(!readCase(f, r));
    // Нет ни проекта, ни дампа, ни журнала — отчёт всё равно есть
    CrashWhere e;
    e.kind = "crash"; e.data = f / fromUtf8("нет"); e.settings = f / fromUtf8("нет.json");
    CHECK(collectCase(f / fromUtf8("пусто"), e, {}, {}) == Error::None && readCase(f / fromUtf8("пусто"), r));
}

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    root = fs::temp_directory_path() / ("report_tests-" + std::to_string(nowMs()));
    for (auto f : {days, size, privacy, tail, speed, hang, scrub, settings, collect}) f();
    std::error_code ec;
    fs::remove_all(root, ec);
    std::printf("Журнал и отчёт: проверок %d, не прошло %d\n", total, failed);
    return failed != 0;
}
