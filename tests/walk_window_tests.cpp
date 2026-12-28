// «Автопрогон действий»: сотни случайных действий подряд в настоящем окне — мышь, команды, вкладки, правка. Глава «Проверки перед релизом».
// Проект после каждого шага цел, отмена всего возвращает начало, сохранение ничего не теряет. Окно невидимое.
// LAS_WALK=зерно — повторить тот же путь; LAS_STEPS=сколько действий.
#include "app.h"
#include "arrange.h"
#include "cueplace.h"
#include "files.h"
#include "lsub.h"
#include "mainwindow.h"
#include "mask.h"
#include "sequence.h"
#include "theme.h"
#include "watch.h"
#include <QDir>
#include <QElapsedTimer>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <cstdio>
#include <random>

extern void showCrashes();
static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
template <class F> static bool until(F f, int ms = 15000) { QElapsedTimer t; t.start(); while (!f()) { if (t.elapsed() > ms) return false; QTest::qWait(5); } return true; }
static bool make(const QString &dir, const QString &args) {
    QProcess p;
    p.setWorkingDirectory(dir);
    p.setProgram(QStringLiteral(LAS_FFMPEG_EXE));
    p.setNativeArguments("-hide_banner -loglevel error -y " + args);
    p.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *a) { a->flags |= CREATE_NO_WINDOW; });
    p.start();
    return p.waitForFinished(60000) && p.exitCode() == 0;
}

using namespace core;

// Что не так с проектом; пусто — цел
static std::string trouble(const Project &p) {
    std::string r;
    std::map<Id, std::vector<std::pair<std::int64_t, std::int64_t>>> rows;
    const auto put = [&](const char *what, const Id &track, std::int64_t from, std::int64_t to) {
        if (!p.get<Track>(track)) r += std::string(what) + " на дорожке, которой нет; ";
        if (from < 0) r += std::string(what) + " раньше нуля; ";
        if (to <= from) r += std::string(what) + " без длины; ";
        rows[track].push_back({from, to});
    };
    p.each<Clip>([&](const Clip &c) {
        put("клип", c.track, c.start, c.start + c.length);
        if (!p.get<Media>(c.media) && !c.inside) r += "клип без файла; ";
        if (c.speedNum <= 0 || c.speedDen <= 0) r += "скорость не число; ";
        if (c.in < 0) r += "начало раньше файла; ";
    });
    p.each<Cue>([&](const Cue &c) { put("реплика", c.track, c.start, c.end); });
    p.each<Mask>([&](const Mask &c) { put("маска", c.track, c.start, c.end); });
    p.each<Drawing>([&](const Drawing &c) { put("рисунок", c.track, c.start, c.end); });
    for (auto &[id, v] : rows) {
        std::sort(v.begin(), v.end());
        for (std::size_t i = 1; i < v.size(); ++i) if (v[i].first < v[i - 1].second) { r += "куски лежат друг на друге; "; break; }
    }
    int video = 0, audio = 0;
    p.each<Track>([&](const Track &t) { video += t.type == int(TrackType::Video); audio += t.type == int(TrackType::Audio); });
    if (p.table(Kind::Clip).size() && (!video || !audio))      // проект из одних субтитров — можно
        r += "пропала последняя дорожка видео или звука; ";
    if (p.settings()->width < 16 || p.settings()->fpsNum <= 0) r += "настройки проекта; ";
    return r;
}

static void walk(MainWindow &w, Settings &s, const QString &dir, unsigned seed, int steps) {
    std::mt19937 rnd(seed);
    const auto dice = [&](int n) { return int(rnd() % unsigned(n)); };
    const auto now = [&]() -> const Project & { return w.workspace().project(); };
    w.pickFiles = [] { return QStringList(); };
    w.importFiles({dir + "/a.mp4", dir + "/b.mp4", dir + "/m.wav", dir + "/k.png"});
    CHECK(until([&] { return !w.importing() && !w.player().empty(); }));
    QTest::qWait(200);
    const Project first = w.workspace().whole();
    const auto &doc = w.workspace().session().doc;
    const std::size_t from = doc.state().pos;
    std::vector<QString> path;
    const auto mouse = [&](QWidget *v, QPoint a, QPoint b, Qt::KeyboardModifiers k, Qt::MouseButton button) {
        const auto send = [&](QEvent::Type t, QPoint at, Qt::MouseButton which, Qt::MouseButtons held) { QMouseEvent e(t, QPointF(at), v->mapToGlobal(QPointF(at)), which, held, k); QApplication::sendEvent(v, &e); };
        send(QEvent::MouseButtonPress, a, button, button);
        for (int i = 1; i <= 5; ++i) send(QEvent::MouseMove, a + (b - a) * i / 5, Qt::NoButton, button);
        send(QEvent::MouseButtonRelease, b, button, {});
    };
    const auto spot = [&](QWidget *v) { return QPoint(dice(std::max(1, v->width())), dice(std::max(1, v->height()))); };
    static constexpr const char *kCommands[] = {"split", "split", "split", "delete", "delete", "copy", "paste", "paste", "cut", "duplicate", "undo", "undo", "undo", "redo", "redo", "compound", "unpack", "marker", "range.in", "range.out", "range.clear", "magnet", "autokey", "key.add",
                                                "select.all", "play", "play.here", "frame.next", "frame.prev", "go.start", "go.end", "timeline.fit", "clip.mute", "pencil", "cut.tool", "cursor", "full", "panel.left", "panel.right", "panels.back"};
    static constexpr Qt::KeyboardModifiers kHeld[] = {Qt::NoModifier, Qt::NoModifier, Qt::NoModifier, Qt::ControlModifier, Qt::ShiftModifier, Qt::AltModifier, Qt::ControlModifier | Qt::ShiftModifier};
    // Окна с вопросом и меню закрываются: сами по себе они проверены в своих частях
    const auto clear = [&] {
        for (int i = 0; i < 6; ++i) {
            QWidget *o = QApplication::activePopupWidget();
            if (!o) o = QApplication::activeModalWidget();
            if (!o) for (QWidget *x : QApplication::topLevelWidgets()) if (x->isVisible() && dynamic_cast<Dialog *>(x)) { o = x; break; }
            if (!o) return;
            o->close();
            QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
            QTest::qWait(1);
        }
    };
    std::unique_ptr<Watch> watch = qEnvironmentVariableIsSet("LAS_WATCH") ? std::make_unique<Watch>(120) : nullptr;       // чем окно занято дольше 120 мс
    QElapsedTimer clock;
    clock.start();
    double slowest = 0;
    QString slow;
    int done = 0;
    for (; done < steps && clock.elapsed() < 70000; ++done) {
        QString what;
        // Копии копий растут как снежный ком: таких проектов не бывает, возвращаемся назад
        if (now().table(Kind::Track).size() > 60 || now().table(Kind::Clip).size() > 600) { for (int i = 0; i < 40 && doc.state().pos > from; ++i) w.commands().trigger("undo"); QCoreApplication::processEvents(); continue; }
        const double t0 = engine::nowMs();
        if (watch) watch->since = t0;
        const int kind = dice(100);
        if (kind < 40) {
            const char *c = kCommands[dice(int(std::size(kCommands)))];
            what = QStringLiteral("команда ") + QLatin1String(c);
            if (!qstrcmp(c, "undo") && doc.state().pos <= from) continue;          // дальше — до добавления файлов
            w.commands().trigger(QLatin1String(c));
        } else if (kind < 66) {
            QWidget *v = w.timeline()->view();
            const QPoint a = spot(v), b = dice(3) ? a + QPoint(dice(241) - 120, dice(81) - 40) : a;
            const auto k = kHeld[dice(int(std::size(kHeld)))];
            what = QStringLiteral("таймлайн %1,%2 → %3,%4, клавиши %5").arg(a.x()).arg(a.y()).arg(b.x()).arg(b.y()).arg(int(k) >> 25);
            mouse(v, a, b, k, dice(12) ? Qt::LeftButton : Qt::RightButton);
        } else if (kind < 78) {
            QWidget *v = w.preview();
            const QPoint a = spot(v), b = dice(3) ? a + QPoint(dice(161) - 80, dice(121) - 60) : a;
            const auto k = kHeld[dice(int(std::size(kHeld)))];
            what = QStringLiteral("кадр %1,%2 → %3,%4, клавиши %5").arg(a.x()).arg(a.y()).arg(b.x()).arg(b.y()).arg(int(k) >> 25);
            mouse(v, a, b, k, dice(12) ? Qt::LeftButton : Qt::RightButton);
        } else if (kind < 84) {
            QWidget *v = w.timeline()->view();
            const QPoint a = spot(v);
            const auto k = kHeld[dice(int(std::size(kHeld)))];
            what = QStringLiteral("колесо %1").arg(int(k) >> 25);
            QWheelEvent e(QPointF(a), v->mapToGlobal(QPointF(a)), {}, QPoint(0, dice(2) ? 120 : -120), {}, k, Qt::NoScrollPhase, false);
            QApplication::sendEvent(v, &e);
        } else if (kind < 90) {
            const Tab t = Tab(dice(kTabs));
            what = QStringLiteral("вкладка %1").arg(int(t));
            w.setTab(t);
        } else if (kind < 92) {
            what = "«Профи»";
            s.set("pro", !s.value("pro").toBool());
        } else if (kind < 95) {
            what = "реплика";
            Project p = now();
            addCue(p, w.player().cursor(), "Случайная реплика " + std::to_string(done));
            w.workspace().edit(std::move(p), "Реплика");
        } else if (kind < 98) {
            what = "маска";
            Project p = now();
            const double x = dice(60) / 100., y = dice(60) / 100.;
            const Id id = addMask(p, {dice(2) ? MaskForm::Rect : MaskForm::Oval, {x, y}, {x + .3, y + .3}, {}}, w.player().cursor());
            if (id && dice(2)) changeMask(p, id, [](MaskLook &l) { l.way = MaskWay::Color; });
            w.workspace().edit(std::move(p), "Маска");
        } else {
            const std::int64_t to = w.player().end() > 0 ? std::int64_t(rnd()) * 1000 % w.player().end() : 0;
            what = "курсор";
            w.player().go(to, false);
        }
        QCoreApplication::processEvents();
        clear();
        if (watch) watch->since = 0;
        if (const double ms = engine::nowMs() - t0; ms > 250) std::printf("  долго: шаг %d, %.0f мс — %s; клипов %zu, на экране %zu, файлов и составных %zu, дорожек %zu\n", done, ms, qPrintable(what), w.workspace().whole().table(Kind::Clip).size(), now().table(Kind::Clip).size(), w.workspace().whole().table(Kind::Media).size(), w.workspace().whole().table(Kind::Track).size());
        if (const double ms = engine::nowMs() - t0; ms > slowest) { slowest = ms; slow = what; }
        path.push_back(what);
        const std::string bad = trouble(w.workspace().whole());
        ++total;
        if (!bad.empty()) {
            ++failed;
            std::printf("[НЕТ] шаг %d, зерно %u: %s\n", done, seed, bad.c_str());
            const auto rows = [](const char *what, const Project &q) { std::printf("      %s:", what); q.each<Track>([](const Track &t) { std::printf(" [%s вид %d%s%s]", t.name.c_str(), t.type, t.main ? " основная" : "", t.inside ? " внутри" : ""); }); std::printf("\n"); };
            rows("всё", w.workspace().whole());
            rows("на экране", now());
            for (std::size_t i = path.size() > 12 ? path.size() - 12 : 0; i < path.size(); ++i) std::printf("      %zu. %s\n", i, qPrintable(path[i]));
            return;
        }
    }
    if (w.player().playing()) w.player().pause();
    s.set("pro", true);
    // Сохранение и чтение: то же самое
    const Project last = w.workspace().whole();
    const fs::path file = fs::path((dir + "/путь.lsub").toStdWString());
    Meta m;
    m.project = Id::make();
    m.mark = Id::make();
    CHECK(writeProject(file, doc.state(), m) == Error::None);
    Loaded back;
    back = loadProject(file);
    CHECK(back.error == Error::None && same(back.state.project, last));
    if (const QString keep = qEnvironmentVariable("LAS_KEEP"); !keep.isEmpty()) QFile::copy(QString::fromStdWString(file.wstring()), keep);      // в эталоны старых проектов
    // Отменить всё и вернуть всё
    int n = 0;
    const bool kept = doc.state().steps.size() < std::size_t(doc.limit());      // история помнит не больше стольких шагов
    while (doc.state().pos > from && n < 5000) { w.commands().trigger("undo"); ++n; if (n % 50 == 0) QCoreApplication::processEvents(); }
    if (kept) CHECK(doc.state().pos == from && same(w.workspace().whole(), first));
    while (doc.state().pos < doc.state().steps.size() && n < 10000) { w.commands().trigger("redo"); ++n; if (n % 50 == 0) QCoreApplication::processEvents(); }
    CHECK(same(w.workspace().whole(), last) || doc.state().pos == doc.state().steps.size());
    CHECK(trouble(w.workspace().whole()).empty());
    std::printf("  зерно %u: действий %d за %.0f с, шагов отмены %zu, дольше всего %.0f мс — %s\n", seed, done, double(clock.elapsed()) / 1000, doc.state().steps.size() - from, slowest, qPrintable(slow));
}

int walkPart(int argc, char **argv) {
    showCrashes();
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    qInstallMessageHandler([](QtMsgType, const QMessageLogContext &, const QString &m) { std::printf("Qt: %s\n", qPrintable(m)); });
    App app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    QTranslator tr;
    prepareApp(app, tr);
    QTemporaryDir temp;
    CHECK(make(temp.path(), "-f lavfi -i testsrc2=s=640x360:r=25 -f lavfi -i sine=f=300:r=48000 -t 8 -c:v libopenh264 -b:v 1M -c:a aac a.mp4") && make(temp.path(), "-f lavfi -i testsrc=s=480x360:r=30 -f lavfi -i sine=f=500:r=44100 -t 5 -c:v libopenh264 -b:v 1M -c:a aac b.mp4")
          && make(temp.path(), "-f lavfi -i sine=f=200:r=48000 -t 12 m.wav") && make(temp.path(), "-f lavfi -i testsrc=s=300x200 -frames:v 1 k.png"));
    const QByteArray own = qgetenv("LAS_WALK");
    std::vector<unsigned> seeds;
    if (!own.isEmpty()) for (const QByteArray &x : own.split(',')) seeds.push_back(x.toUInt());
    else seeds = {1};
    const int steps = qEnvironmentVariableIsSet("LAS_STEPS") ? qEnvironmentVariableIntValue("LAS_STEPS") : 400;
    engine::Engine engine;
    engine.setFont(theme::fontFiles());
    for (const unsigned seed : seeds) {
        const QString own_ = temp.path() + "/" + QString::number(seed);
        Settings s(own_ + "/set");
        s.set("serviceFolder", own_ + "/кэш");
        s.set("modelsFolder", own_ + "/модели");
        s.set("windowsNotify", false);
        MainWindow w(engine, s, own_ + "/set-data");
        w.open();
        w.resize(1366, 768);
        QTest::qWait(100);
        walk(w, s, temp.path(), seed, steps);
        w.hide();
    }
    CHECK(engine.error().empty());
    std::printf("Автопрогон действий: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
