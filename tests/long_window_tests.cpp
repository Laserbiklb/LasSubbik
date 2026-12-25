// Часовой проект с тысячами кусков: сколько длится каждое движение. Окно невидимое. Только на ПК и по просьбе: window_tests --long
#include "app.h"
#include "files.h"
#include "mainwindow.h"
#include "theme.h"
#include "cueanim.h"
#include "cuestyle.h"
#include <QElapsedTimer>
#include <QScrollBar>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <atomic>
#include <thread>
#include <windows.h>
#include <dbghelp.h>
#include <tlhelp32.h>

extern void showCrashes();
static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
template <class F> static bool until(F f, int ms = 60000) { QElapsedTimer t; t.start(); while (!f()) { if (t.elapsed() > ms) return false; QTest::qWait(5); } return true; }

// Окно занято дольше 60 мс — печатает, чем: стек главного потока в этот миг
class Watch {
public:
    std::atomic<double> since{0};
    Watch() {
        DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &m_main, 0, FALSE, DUPLICATE_SAME_ACCESS);
        SymInitialize(GetCurrentProcess(), nullptr, TRUE);
        m_thread = std::jthread([this](std::stop_token s) { double told = 0; while (!s.stop_requested()) { Sleep(5); const double a = since; if (a > 0 && a != told && engine::nowMs() - a > 60) { told = a; stack(); } } });
    }
    ~Watch() { m_thread = {}; CloseHandle(m_main); }

private:
    // Стек потока. Печатать — только когда он снова идёт: у него может быть замок печати
    static std::vector<DWORD64> walk(HANDLE thread) {
        std::vector<DWORD64> at;
        if (SuspendThread(thread) == DWORD(-1)) return at;
        CONTEXT c{};
        c.ContextFlags = CONTEXT_FULL;
        GetThreadContext(thread, &c);
        STACKFRAME64 f{};
        f.AddrPC = {c.Rip, 0, AddrModeFlat}; f.AddrStack = {c.Rsp, 0, AddrModeFlat}; f.AddrFrame = {c.Rbp, 0, AddrModeFlat};
        for (int n = 0; n < 60 && StackWalk64(IMAGE_FILE_MACHINE_AMD64, GetCurrentProcess(), thread, &f, &c, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr); ++n) at.push_back(f.AddrPC.Offset);
        ResumeThread(thread);
        return at;
    }
    static std::string name(DWORD64 a) {
        alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 256]{};
        auto *s = reinterpret_cast<SYMBOL_INFO *>(buf);
        s->SizeOfStruct = sizeof(SYMBOL_INFO);
        s->MaxNameLen = 255;
        IMAGEHLP_LINE64 l{sizeof l};
        DWORD d = 0;
        return SymFromAddr(GetCurrentProcess(), a, nullptr, s) ? std::string(s->Name) + ":" + std::to_string(SymGetLineFromAddr64(GetCurrentProcess(), a, &d, &l) ? l.LineNumber : 0) : std::string();
    }
    void stack() {
        for (const DWORD64 a : walk(m_main)) if (const std::string n = name(a); !n.empty()) std::printf("      занято: %s\n", n.c_str());
        // Чем в этот миг заняты остальные потоки программы; спящие пропускаются
        const HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        THREADENTRY32 e{sizeof e};
        for (BOOL ok = Thread32First(all, &e); ok; ok = Thread32Next(all, &e)) {
            if (e.th32OwnerProcessID != GetCurrentProcessId() || e.th32ThreadID == GetCurrentThreadId() || e.th32ThreadID == GetThreadId(m_main)) continue;
            const HANDLE t = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, e.th32ThreadID);
            if (!t) continue;
            std::string line;
            int n = 0;
            bool asleep = false;
            for (const DWORD64 a : walk(t)) {
                const std::string x = name(a);
                if (x.empty()) continue;
                if (!n && (x.starts_with("NtWaitForAlert") || x.starts_with("NtWaitForWork") || x.starts_with("NtDelay") || x.starts_with("ZwWaitForAlert") || x.starts_with("ZwWaitForWork") || x.starts_with("ZwDelay"))) { asleep = true; break; }
                if (n++ < 14) line += (line.empty() ? "" : " < ") + x;
            }
            CloseHandle(t);
            if (!asleep && !line.empty()) std::printf("      поток: %s\n", line.c_str());
        }
        CloseHandle(all);
    }
    HANDLE m_main = nullptr;
    std::jthread m_thread;
};
static Watch *watch = nullptr;

// Одно движение много раз подряд, как рука: шаг каждые 16 мс. Печатает, сколько окно занято на шаг и как часто рисует видеокарта
struct Pace { double usual = 0, slow = 0, worst = 0; };
static Pace measure(MainWindow &w, const char *what, int steps, const std::function<void(int)> &step, double limit = 16) {
    EngineView *v = w.timeline()->view();
    std::vector<double> took;
    const double from = engine::nowMs();
    for (int i = 0; i < steps; ++i) {
        const double a = engine::nowMs();
        if (watch) watch->since = a;
        step(i);
        QCoreApplication::processEvents();
        if (watch) watch->since = 0;
        const double spent = engine::nowMs() - a;
        took.push_back(spent);
        if (spent < 16) Sleep(DWORD(16 - spent));
    }
    const auto drawn = v->engine().frames(v->hwnd(), from, engine::nowMs());
    std::vector<double> gaps;
    for (std::size_t i = 1; i < drawn.size(); ++i) gaps.push_back(drawn[i].time - drawn[i - 1].time);
    std::sort(took.begin(), took.end());
    std::sort(gaps.begin(), gaps.end());
    const auto at = [](const std::vector<double> &x, double part) { return x.empty() ? 0. : x[std::min(x.size() - 1, std::size_t(double(x.size()) * part))]; };
    const Pace r{at(took, .5), at(took, .95), took.empty() ? 0 : took.back()};
    std::printf("  %-44s обычно %5.1f мс, 95 %% — до %5.1f, хуже всего %5.1f; кадров %zu, между ними %4.1f / %5.1f мс\n", what, r.usual, r.slow, r.worst, drawn.size(), at(gaps, .5), at(gaps, .95));
    ++total;
    if (r.slow > limit) { ++failed; std::printf("[НЕТ] %s: 95 %% шагов должны укладываться в %.0f мс\n", what, limit); }
    return r;
}
static double once(const char *what, const std::function<void()> &f, double limit) {
    const double a = engine::nowMs();
    f();
    QCoreApplication::processEvents();
    const double ms = engine::nowMs() - a;
    std::printf("  %-44s %5.1f мс\n", what, ms);
    ++total;
    if (ms > limit) { ++failed; std::printf("[НЕТ] %s: должно быть не дольше %.0f мс\n", what, limit); }
    return ms;
}

int longPart(int argc, char **argv) {
    showCrashes();
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    App app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    QTranslator tr;
    prepareApp(app, tr);
    QTemporaryDir temp;
    const QString dir = temp.path();
    QProcess p;
    p.setWorkingDirectory(dir);
    p.setProgram(QStringLiteral(LAS_FFMPEG_EXE));
    p.setNativeArguments("-hide_banner -loglevel error -y -f lavfi -i testsrc2=s=640x360:r=25 -f lavfi -i sine=440:r=48000 -t 300 -c:v libopenh264 -g 25 -b:v 1M -c:a aac видео.mp4 ");
    p.start();
    CHECK(p.waitForFinished(120000) && p.exitCode() == 0);
    p.setNativeArguments("-hide_banner -loglevel error -y -f lavfi -i sine=600:r=48000 -t 300 музыка.wav");
    p.start();
    CHECK(p.waitForFinished(60000) && p.exitCode() == 0);
    Watch seen;
    watch = &seen;
    engine::Engine engine;
    engine.setFont(theme::fontFiles());
    Settings s(dir + "/set");
    s.set("serviceFolder", dir + "/кэш");
    s.set("pro", true);
    MainWindow w(engine, s, dir + "/set-data");
    w.open();
    w.resize(1366, 768);
    w.importFiles({dir + "/видео.mp4", dir + "/музыка.wav"});
    CHECK(until([&] { return !w.importing() && w.editing() && w.workspace().project().table(core::Kind::Clip).size() == 3; }));
    TimelinePanel &t = *w.timeline();
    EngineView *v = t.view();
    const auto now = [&]() -> const core::Project & { return w.workspace().project(); };
    const auto sec = [](double x) { return std::int64_t(std::llround(x * double(core::kFlicks))); };
    // Час: 1800 кусков видео со звуком, второе видео, музыка, озвучка, 2400 реплик, 600 масок
    core::Project q = now();
    core::Id film, song, v1, a1;
    q.each<core::Media>([&](const core::Media &m) { (m.type == 0 ? film : song) = m.id; });
    q.each<core::Track>([&](const core::Track &x) { if (x.main) (x.type == 0 ? v1 : a1) = x.id; });
    std::vector<core::Id> old, spare;
    q.each<core::Clip>([&](const core::Clip &c) { old.push_back(c.id); });
    q.each<core::Track>([&](const core::Track &x) { if (!x.main) spare.push_back(x.id); });
    for (const core::Id &id : old) q.erase<core::Clip>(id);
    for (const core::Id &id : spare) q.erase<core::Track>(id);
    const core::Id v2 = core::addTrack(q, core::TrackType::Video, "Видео 2"), a2 = core::addTrack(q, core::TrackType::Audio, "Музыка"), a3 = core::addTrack(q, core::TrackType::Audio, "Озвучка"),
                   subs = core::addTrack(q, core::TrackType::Subs, "Субтитры", true), masks = core::addTrack(q, core::TrackType::Mask, "Маски", true);
    int n = 0;
    const auto put = [&](const core::Id &on, const core::Id &of, double at, double length, double in, core::Id link = {}) { core::Clip c; c.id = {70, std::uint64_t(++n)}; c.track = on; c.media = of; c.start = sec(at); c.length = sec(length); c.in = sec(in); c.link = link; q.put(c); return c.id; };
    core::Id middle, first;
    for (int i = 0; i < 1800; ++i) { const core::Id link{71, std::uint64_t(i + 1)}; const core::Id id = put(v1, film, i * 2, 2, i % 140 * 2, link); put(a1, film, i * 2, 2, i % 140 * 2, link); if (i == 5) first = id; if (i == 900) middle = id; }
    for (int i = 0; i < 600; ++i) put(v2, film, i * 6 + 1, 3, i % 90 * 3);
    for (int i = 0; i < 360; ++i) put(a2, song, i * 10, 10, i % 28 * 10);
    for (int i = 0; i < 1200; ++i) put(a3, song, i * 3 + .5, 2, i % 140 * 2);
    for (int i = 0; i < 2400; ++i) { core::Cue c; c.id = {72, std::uint64_t(i + 1)}; c.track = subs; c.start = sec(i * 1.5); c.end = sec(i * 1.5 + 1.3); c.text = "Обычная реплика ролика " + std::to_string(i); q.put(c); }
    for (int i = 0; i < 600; ++i) { core::Mask m; m.id = {73, std::uint64_t(i + 1)}; m.track = masks; m.start = sec(i * 6); m.end = sec(i * 6 + 4); q.put(m); }
    std::printf("Часовой проект: кусков %zu, реплик %zu, масок %zu\n", q.table(core::Kind::Clip).size(), q.table(core::Kind::Cue).size(), q.table(core::Kind::Mask).size());
    once("Поставить всё одной правкой", [&] { w.workspace().edit(q, "Час"); }, 250);
    const auto wheel = [&](int turn, Qt::KeyboardModifiers m) { const QPointF p(400, 60); QWheelEvent e(p, v->mapToGlobal(p), {}, QPoint(0, turn), {}, m, Qt::NoScrollPhase, false); QApplication::sendEvent(v, &e); };
    const auto quiet = [&](int ms = 60000) { until([&] { return w.player().strips()->stats().quiet; }, ms); QTest::qWait(300); };
    s.set("magnet", true);
    t.fitAll();
    QTest::qWait(400);
    // Первый раз миниатюры и волны ещё считаются — это и есть самый тяжёлый случай
    measure(w, "Прокрутка, пока считаются миниатюры", 120, [&](int i) { t.setView({1000 + i * 4., 12}); });
    quiet();
    t.setView({1700, 12});
    quiet();
    measure(w, "Прокрутка, 12 точек в секунде", 180, [&](int i) { t.setView({1700 + i * 2., 12}); });
    measure(w, "Прокрутка, весь час на экране", 120, [&](int i) { t.setView({double(i % 2), .35}); });
    t.setView({1700, 5});
    measure(w, "Масштаб колесом", 120, [&](int i) { wheel(i / 20 % 2 ? 120 : -120, Qt::ControlModifier); });
    QTest::qWait(300);
    // Перенос: один кусок и сразу все
    Qt::KeyboardModifiers held;
    const auto usual = std::exchange(t.heldKeys, [&] { return held; });
    const auto row = [&](const core::Id &track) { for (int i = 0; i < int(t.rows().rows.size()); ++i) if (t.rows().rows[std::size_t(i)]->track->id == track) return i; return 0; };
    const auto at = [&](double seconds, const core::Id &track) { const core::Lane l = t.lanes()[std::size_t(row(track))]; return QPoint(int(std::lround(t.shown().x(seconds))), 24 + l.y + l.h / 2); };
    const auto move = [&](QPoint a) { QMouseEvent e(QEvent::MouseMove, QPointF(a), v->mapToGlobal(QPointF(a)), Qt::NoButton, Qt::LeftButton, {}); QApplication::sendEvent(v, &e); };
    const std::size_t pos = w.workspace().session().doc.state().pos;
    const auto back = [&] { while (w.workspace().session().doc.state().pos > pos) w.commands().trigger("undo"); QTest::qWait(100); };
    t.setView({1790, 40});
    t.setPicked({});
    quiet();
    const QPoint from = at(1801, v1);
    QTest::mousePress(v, Qt::LeftButton, {}, from);
    measure(w, "Перенос куска видео со звуком", 150, [&](int i) { move(from + QPoint(i % 100, 0)); });
    once("  отпустить", [&] { QTest::mouseRelease(v, Qt::LeftButton, {}, from + QPoint(49, 0)); }, 100);
    back();
    const QPoint edge = at(1802, v1) - QPoint(3, 0);
    QTest::mousePress(v, Qt::LeftButton, {}, edge);
    measure(w, "Подрезка края", 100, [&](int i) { move(edge - QPoint(i % 60, 0)); });
    once("  отпустить", [&] { QTest::mouseRelease(v, Qt::LeftButton, {}, edge - QPoint(39, 0)); }, 100);
    back();
    once("Выделить всё", [&] { t.pickAll(); }, 100);
    const QPoint grab = at(1801, v1);
    QTest::mousePress(v, Qt::LeftButton, {}, grab);
    measure(w, "Перенос всего часа сразу", 100, [&](int i) { move(grab + QPoint(5 + i % 80, 0)); }, 33);
    once("  отпустить", [&] { QTest::mouseRelease(v, Qt::LeftButton, {}, grab + QPoint(24, 0)); }, 250);
    back();
    t.setPicked({});
    t.heldKeys = usual;
    // Разрез, удаление со сдвигом, отмена
    w.player().go(sec(1800.8), false);
    QTest::qWait(300);
    once("Разрезать по курсору", [&] { w.commands().trigger("split"); }, 100);
    CHECK(w.workspace().session().doc.state().pos == pos + 1);
    once("Отменить", [&] { w.commands().trigger("undo"); }, 100);
    t.setPicked(t.unit(first));
    once("Удалить кусок в начале, всё подъезжает", [&] { w.commands().trigger("delete"); }, 250);
    CHECK(w.workspace().session().doc.state().pos == pos + 1);
    once("Отменить", [&] { w.commands().trigger("undo"); }, 250);
    // Список реплик: прокрутка и правка одной
    w.setTab(Tab::Subs);
    QTest::qWait(500);
    auto *bar = w.cueList()->verticalScrollBar();
    CHECK(w.cueList()->count() == 2400 && bar->maximum() > 50000);
    measure(w, "Список реплик: прокрутка", 150, [&](int i) { bar->setValue(i * 400); });
    core::Id line = w.cueList()->idAt(1200);
    once("Правка одной реплики", [&] { core::Project z = now(); core::Cue c = *z.get<core::Cue>(line); c.text = "Другой текст"; z.put(c); w.workspace().edit(z, "Текст"); }, 33);
    w.commands().trigger("undo");
    // Вкладка «Звук»: выбор куска, громкость ползунком
    w.setTab(Tab::Sound);
    std::vector<core::Id> voices;
    now().each<core::Clip>([&](const core::Clip &c) { if (c.track == a3) voices.push_back(c.id); });
    measure(w, "«Звук»: выбирать куски подряд", 60, [&](int i) { t.setPicked({voices[std::size_t(i * 7)]}); });
    // Воспроизведение: таймлайн едет за линией
    w.setTab(Tab::Subs);
    t.setPicked({});
    w.player().go(sec(1700), false);
    t.setView({1690, 60});
    QTest::qWait(500);
    w.player().toggle(false);
    CHECK(until([&] { return w.player().playing(); }));
    QTest::qWait(500);
    const auto told = [&] { const auto x = w.player().stage().stats(); std::printf("    показано кадров %d, опоздало %d, мельче в %d, рисование %.1f мс, из копии %d\n", x.shown, x.late, x.less, x.spent, x.light); w.player().stage().clearStats(); };
    measure(w, "Воспроизведение", 300, [](int) {});
    told();
    w.player().stop();
    // То же без субтитров и без таймлайна: видно, чьё это время
    const auto play = [&](const char *what) {
        w.player().go(sec(1700), false);
        QTest::qWait(500);
        w.player().toggle(false);
        CHECK(until([&] { return w.player().playing(); }));
        QTest::qWait(500);
        measure(w, what, 200, [](int) {});
        told();
        w.player().stop();
    };
    { core::Project z = now(); core::Track x = *z.get<core::Track>(subs); x.visible = false; z.put(x); w.workspace().edit(z, "Скрыть"); }
    play("Воспроизведение без субтитров");
    w.commands().trigger("undo");
    play("Воспроизведение ещё раз");
    // 4K, и на каждом кадре две надписи: появление по буквам, сияние, внутренняя тень, выпуклость, изгиб
    {
        p.setNativeArguments("-hide_banner -loglevel error -y -f lavfi -i testsrc2=s=3840x2160:r=30 -t 12 -c:v libopenh264 -g 30 -b:v 30M большое.mp4");
        p.start();
        CHECK(p.waitForFinished(120000) && p.exitCode() == 0);
        const core::Project hour = now();
        core::Project z = hour;
        core::ProjectSettings size = *z.settings();
        size.width = 3840;
        size.height = 2160;
        z.put(size);
        core::Media big = *z.get<core::Media>(film);
        big.id = {74, 1};
        big.path = (dir + "/большое.mp4").toStdString();
        big.duration = sec(12);
        z.put(big);
        std::vector<core::Id> all;
        z.each<core::Clip>([&](const core::Clip &c) { all.push_back(c.id); });
        for (const core::Id &id : all) z.erase<core::Clip>(id);
        all.clear();
        z.each<core::Cue>([&](const core::Cue &c) { all.push_back(c.id); });
        for (const core::Id &id : all) z.erase<core::Cue>(id);
        { core::Clip c; c.id = {74, 2}; c.track = v1; c.media = big.id; c.length = sec(12); z.put(c); }
        core::CueStyle look;
        look.glow = look.innerShadow = look.bevel = look.shadow = true;
        look.shadowBlur = 8;
        look.in = int(core::Enter::Drop);
        look.out = 2;
        look.bend = 1;
        for (int i = 0; i < 24; ++i) {
            core::Cue c;
            c.id = {75, std::uint64_t(i + 1)};
            c.track = subs;
            c.start = sec(i / 2 * 1.);
            c.end = c.start + sec(.95);
            c.text = "Надпись со всеми эффектами " + std::to_string(i);
            core::CueStyle own = look;
            own.offset = i % 2 ? 60 : 500;
            c.style = core::toJson(own);
            z.put(c);
        }
        w.workspace().edit(z, "4K");
        QTest::qWait(1500);
        const auto show = [&](const char *what) {
            w.player().go(0, false);
            CHECK(until([&] { return w.player().stage().stats().exact; }));
            QTest::qWait(500);
            w.player().stage().clearStats();
            w.player().toggle(false);
            CHECK(until([&] { return w.player().playing(); }));
            measure(w, what, 600, [](int) {});
            const auto x = w.player().stage().stats();
            told();
            CHECK(x.shown > 200 && x.late <= 3 && x.less == 1);
            w.player().stop();
        };
        show("4K, две надписи со всеми эффектами");
        w.commands().trigger("undo");
        QTest::qWait(300);
        CHECK(now().table(core::Kind::Cue).size() == 2400);
    }
    // Файл проекта
    const QString file = dir + "/час.lsub";
    w.workspace().pickSave = [&](const QString &) { return file; };
    once("Сохранить (окно не ждёт диска)", [&] { w.commands().trigger("save"); }, 50);
    CHECK(until([&] { return QFile::exists(file) && !w.workspace().session().saving(); }));
    CHECK(until([&] { return QImage(w.workspace().frameFile(file)).width() >= 428; }));      // кадр для карточки
    w.hide();
    CHECK(engine.error().empty());
    std::printf("Часовой проект: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
