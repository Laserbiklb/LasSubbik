// «Прочитать текст в рамке…» в настоящем окне. Нейросеть подставная; --read снимки папка_модели — прочитать и настоящей
#include "app.h"
#include "mainwindow.h"
#include "theme.h"
#include <QClipboard>
#include <QDir>
#include <QElapsedTimer>
#include <QMouseEvent>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <windows.h>
#include <cstdio>

extern void showCrashes();
using namespace core;
static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
static QString shots;
template <class F> static bool until(F f, int ms = 20000) { QElapsedTimer t; t.start(); while (!f()) { if (t.elapsed() > ms) return false; QTest::qWait(5); } return true; }

static void work(MainWindow &w, const QString &dir, const QString &models, const QString &real) {
    Player &pl = w.player();
    const auto now = [&]() -> const Project & { return w.workspace().project(); };
    const auto step = [&] { const auto &x = w.workspace().session().doc.state(); return x.pos ? QString::fromStdString(x.steps[x.pos - 1]->title) : QString(); };
    const auto told = [&](const char *text) { for (const auto &m : w.messages().center().history()) if (QString::fromStdU32String(m.title) == QString::fromUtf8(text)) return true; return false; };
    const auto forget = [&] { const_cast<MessageCenter &>(w.messages().center()).clear(); };
    const auto cues = [&] { std::vector<Cue> r; now().each<Cue>([&](const Cue &c) { r.push_back(c); }); return r; };
    const auto spot = [&](double x, double y) { const Rect f = pl.frameRect(); const double k = w.preview()->devicePixelRatioF(); return QPoint(qRound((f.x + x * f.w) / k), qRound((f.y + y * f.h) / k)); };
    const auto send = [&](QEvent::Type t, QPoint at, Qt::MouseButton b = Qt::LeftButton) {
        QMouseEvent e(t, QPointF(at), w.preview()->mapToGlobal(QPointF(at)), t == QEvent::MouseMove ? Qt::NoButton : b, t == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::MouseButtons(b), {});
        QApplication::sendEvent(w.preview(), &e);
    };
    const auto drag = [&](QPoint a, QPoint b) { send(QEvent::MouseButtonPress, a); for (int i = 1; i <= 5; ++i) send(QEvent::MouseMove, a + (b - a) * i / 5); send(QEvent::MouseButtonRelease, b); };
    const auto idle = [&] { return until([&] { return w.tasks().list().size() == 0; }); };

    w.importFiles({dir + "/видео.mp4"});
    CHECK(until([&] { return !w.importing() && !pl.empty() && now().table(Kind::Clip).size() >= 1; }));
    pl.go(kFlicks, false);
    QTest::qWait(200);

    {   // Дорожку скрыли — читать нечего; в самом конце ролика виден последний кадр
        Project p = now();
        const Project was = p;
        std::vector<Track> all;
        p.each<Track>([&](const Track &t) { all.push_back(t); });
        for (Track t : all) { t.visible = false; p.put(t); }
        w.workspace().edit(p, "Скрыто");
        w.readFrame();
        CHECK(!w.framing() && told("Под курсором времени нет видео."));
        w.workspace().edit(was, "Как было");
        pl.go(projectEnd(now()), false);
        w.readFrame();
        CHECK(w.framing());
        send(QEvent::MouseButtonPress, spot(.5, .5), Qt::RightButton);
        CHECK(!w.framing());
        pl.go(kFlicks, false);
        QTest::qWait(100);
    }
    // Включить можно на любой вкладке; Esc, правая кнопка и карандаш выключают, просто щелчок — нет
    const QString usual = w.hintBar()->shown();
    for (const MenuItem &m : w.subsMenu()) if (m.text == "Прочитать текст в рамке…") { CHECK(m.enabled); if (m.run) m.run(); }
    CHECK(w.framing() && w.hintBar()->shown() == "Обведите рамкой текст на видео — его прочитает нейросеть. Esc — отмена.");
    drag(spot(.5, .5), spot(.5, .5));
    CHECK(w.framing() && w.tasks().list().size() == 0);
    send(QEvent::MouseButtonPress, spot(.5, .5), Qt::RightButton);
    CHECK(!w.framing() && w.hintBar()->shown() == usual);
    w.setTab(Tab::Clean);
    w.readFrame();
    CHECK(w.framing() && w.clean().masks().empty());

    // Модели нет — вопрос с размером
    drag(spot(.1, .1), spot(.4, .3));
    CHECK(!w.framing() && until([&] { return w.library().asking() != nullptr; }) && now().table(Kind::Mask).size() == 0);
    if (auto *a = w.library().asking()) {
        CHECK(a->title() == "Прочитать текст с кадра?");
        QTest::qWait(60);
        if (!shots.isEmpty()) a->grab(a->body()).save(shots + "/Чтение-скачать.png");
        a->no()->click();
    }
    QTest::qWait(60);
    {
        const QString d = models + "/pp-ocrv6";
        QDir().mkpath(d);
        QFile x(d + "/x");
        CHECK(x.open(QIODevice::WriteOnly) && x.write("1") == 1);
        x.close();
        CHECK(writeFile(fromUtf8((d + "/package.json").toStdString()), Json(Json::Object{{"version", w.library().models()[std::size_t(w.library().find("pp-ocrv6"))].version()}, {"files", Json::Array{Json::Object{{"name", "x"}, {"size", 1}}}}}).dump()) == Error::None);
        w.library().refresh();
        CHECK(until([&] { return w.library().item(w.library().find("pp-ocrv6")).state == Library::State::Ready; }));
    }

    // Подставная видит вырезку: слева красное, справа синее
    Dots seen;
    std::atomic<bool> broken{false}, wait{false};
    std::vector<ReadLine> lines{{{0, 0, 100, 40}, "HELLO", .9}, {{0, 45, 90, 85}, "there", .9}};
    w.sight = [&] { neuro::Sight s; s.load = [](neuro::Room &) {}; s.read = [&](neuro::Room &r, const Dots &d, double sure) { while (wait) { r.check(); Sleep(2); } if (broken) throw std::runtime_error("нет"); seen = d; CHECK(sure == .35); return lines; }; return s; };
    forget();
    w.readFrame();
    drag(spot(.4, .1), spot(.6, .3));
    CHECK(until([&] { return cues().size() == 1; }) && idle());
    CHECK(seen.w > 480 && seen.w < 560 && seen.h > 270 && seen.h < 320);       // 128×72 точек увеличены в 4 раза
    const auto dot = [&](double x, double y) { const std::uint8_t *v = &seen.rgb[(std::size_t(y * seen.h) * std::size_t(seen.w) + std::size_t(x * seen.w)) * 3]; return std::array<int, 3>{v[0], v[1], v[2]}; };
    CHECK(dot(.2, .5)[0] > 200 && dot(.2, .5)[2] < 60 && dot(.8, .5)[2] > 200 && dot(.8, .5)[0] < 60 && dot(.45, .5)[0] > 150 && dot(.55, .5)[2] > 150);
    if (cues().size() == 1) {
        const Cue c = cues()[0];
        CHECK(c.text == "HELLO there" && c.start == kFlicks && c.end == 4 * kFlicks && QApplication::clipboard()->text() == "HELLO there");
        // Текст занял верхний левый угол рамки: низ — на 85 точках вырезки, середина — на 50
        const double low = .1 + .2 * 85 / seen.h, mid = .4 + .2 * 50 / seen.w;
        CHECK(std::abs(c.style["offset"].toDouble() - (1 - low) * 1080) < 12 && std::abs(c.style["side"].toDouble() - (mid - .5) * 1920) < 12);
        CHECK(w.timeline()->picked().contains(c.id) && w.tab() == Tab::Subs && step() == "Текст с кадра" && told("Текст прочитан: создан субтитр, текст также скопирован."));
        QTest::qWait(300);
        if (!shots.isEmpty()) w.grab().save(shots + "/Чтение-готово.png");
    }
    w.commands().trigger("undo");
    CHECK(until([&] { return cues().empty(); }));

    // Ничего не нашлось, нейросеть сломалась, остановили, второй раз подряд
    lines.clear();
    w.readFrame();
    drag(spot(.3, .8), spot(.7, .95));
    CHECK(until([&] { return told("В рамке не получилось прочитать текст."); }) && idle() && cues().empty());
    broken = true;
    w.readFrame();
    drag(spot(.3, .8), spot(.7, .95));
    CHECK(until([&] { return told("Нейросеть не запустилась."); }) && idle() && cues().empty());
    broken = false;
    lines = {{{0, 0, 100, 40}, "LATE", .9}};
    wait = true;
    w.readFrame();
    drag(spot(.3, .8), spot(.7, .95));
    CHECK(until([&] { return w.tasks().list().size() == 1; }));
    w.readFrame();
    CHECK(!w.framing() && told("Текст с кадра уже читается."));
    if (w.tasks().list().size()) w.tasks().stop(w.tasks().list().ordered()[0]->id);
    CHECK(idle() && cues().empty());
    wait = false;

    // Клип уменьшен вдвое: рядом с ним под рамкой видео нет, на нём — есть; маска и чужая надпись чтению не мешают
    {
        Project p = now();
        Clip c;
        p.each<Clip>([&](const Clip &x) { if (p.get<Track>(x.track)->type == int(TrackType::Video)) c = x; });
        c.size = .5;
        p.put(c);
        Mask m;
        m.id = Id::make();
        m.track = addTrack(p, TrackType::Mask, "Маски");
        m.end = 5 * kFlicks;
        p.put(m);
        addCue(p, 0, "ЧУЖАЯ НАДПИСЬ");
        CHECK(w.workspace().edit(p, "Вдвое меньше"));
        QTest::qWait(200);
        forget();
        w.readFrame();
        drag(spot(.02, .02), spot(.2, .2));
        CHECK(until([&] { return told("Под рамкой нет видео."); }) && idle() && cues().size() == 1);
        w.readFrame();
        drag(spot(.3, .3), spot(.7, .7));
        CHECK(until([&] { return cues().size() == 2; }) && idle());
        bool clean = !seen.rgb.empty();
        for (std::size_t i = 0; i + 2 < seen.rgb.size(); i += 3) clean = clean && seen.rgb[i + 1] < 60;       // ни белых букв, ни размытия с чёрным
        CHECK(clean);
    }
    if (real.isEmpty()) return;

    w.sight = [real] { return neuro::realSight(real.toStdWString()); };
    w.workspace().edit([&] { Project p = now(); p.each<Clip>([&](const Clip &x) { Clip c = x; c.size = 1; p.put(c); }); return p; }(), "Как было");
    pl.go(9 * kFlicks, false);
    QTest::qWait(300);
    QElapsedTimer t;
    t.start();
    w.readFrame();
    drag(spot(.1, .7), spot(.9, .98));
    CHECK(until([&] { return cues().size() == 3; }) && idle());
    for (const Cue &c : cues()) std::printf("Прочитано за %lld мс: %s\n", t.elapsed(), c.text.c_str());
}

int readPart(int argc, char **argv) {
    showCrashes();
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    qInstallMessageHandler([](QtMsgType, const QMessageLogContext &, const QString &m) { std::printf("Qt: %s\n", qPrintable(m)); });
    App app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    if (argc > 2) { shots = QString::fromLocal8Bit(argv[2]); QDir().mkpath(shots); }
    QTranslator tr;
    prepareApp(app, tr);
    QTemporaryDir temp;
    {
        QProcess p;
        p.setWorkingDirectory(temp.path());
        p.setProgram(QStringLiteral(LAS_FFMPEG_EXE));
        p.setNativeArguments("-hide_banner -loglevel error -y -f lavfi -i color=red:s=320x360:r=25:d=12 -f lavfi -i color=blue:s=320x360:r=25:d=12 -filter_complex \"[0][1]hstack,drawtext=fontfile='C\\:/Windows/Fonts/arialbd.ttf':text='Drop the weapon':fontsize=34:fontcolor=white:borderw=3:x=(w-tw)/2:y=300:enable='gte(t,8)'\" -c:v libopenh264 -b:v 2M -pix_fmt yuv420p видео.mp4");
        p.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *a) { a->flags |= CREATE_NO_WINDOW; });
        p.start();
        CHECK(p.waitForFinished(60000) && p.exitCode() == 0);
    }
    engine::Engine engine;
    engine.setFont(theme::fontFiles());
    {
        Settings s(temp.path() + "/set");
        s.set("serviceFolder", temp.path() + "/кэш");
        s.set("modelsFolder", temp.path() + "/модели");
        s.set("windowsNotify", false);
        MainWindow w(engine, s, temp.path() + "/set-data");
        w.open();
        w.resize(1366, 768);
        QTest::qWait(150);
        work(w, temp.path(), temp.path() + "/модели", argc > 3 ? QString::fromLocal8Bit(argv[3]) : QString());
        w.hide();
    }
    CHECK(engine.error().empty());
    std::printf("Чтение в рамке, окно: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
