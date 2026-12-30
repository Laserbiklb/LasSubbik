// «Найти вшитые субтитры» в настоящем окне. Нейросеть подставная: надписи в ролике — белые полосы разной ширины
#include "app.h"
#include "burnwindow.h"
#include "mainwindow.h"
#include "theme.h"
#include <QDir>
#include <QElapsedTimer>
#include <QMouseEvent>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <windows.h>
#include <cstdio>

#include "frametext.h"
#include "tracktools.h"
extern void showCrashes();
using namespace core;
static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
static QString shots;
template <class F> static bool until(F f, int ms = 20000) { QElapsedTimer t; t.start(); while (!f()) { if (t.elapsed() > ms) return false; QTest::qWait(5); } return true; }

static void work(MainWindow &w, const QString &dir, const QString &models) {
    Player &pl = w.player();
    const auto now = [&]() -> const Project & { return w.workspace().project(); };
    const auto step = [&] { const auto &x = w.workspace().session().doc.state(); return x.pos ? QString::fromStdString(x.steps[x.pos - 1]->title) : QString(); };
    const auto told = [&](const char *text) { for (const auto &m : w.messages().center().history()) if (QString::fromStdU32String(m.title) == QString::fromUtf8(text)) return true; return false; };
    const auto forget = [&] { const_cast<MessageCenter &>(w.messages().center()).clear(); };
    const auto cues = [&] { std::vector<Cue> r; now().each<Cue>([&](const Cue &c) { r.push_back(c); }); std::sort(r.begin(), r.end(), [](const Cue &a, const Cue &b) { return a.start < b.start; }); return r; };
    const auto masks = [&] { std::vector<Mask> r; now().each<Mask>([&](const Mask &c) { r.push_back(c); }); std::sort(r.begin(), r.end(), [](const Mask &a, const Mask &b) { return a.start < b.start; }); return r; };
    const auto spot = [&](double x, double y) { const Rect f = pl.frameRect(); const double k = w.preview()->devicePixelRatioF(); return QPoint(qRound((f.x + x * f.w) / k), qRound((f.y + y * f.h) / k)); };
    const auto send = [&](QEvent::Type t, QPoint at, Qt::MouseButton b = Qt::LeftButton) {
        QMouseEvent e(t, QPointF(at), w.preview()->mapToGlobal(QPointF(at)), t == QEvent::MouseMove ? Qt::NoButton : b, t == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::MouseButtons(b), {});
        QApplication::sendEvent(w.preview(), &e);
    };
    const auto drag = [&](QPoint a, QPoint b) { send(QEvent::MouseButtonPress, a); for (int i = 1; i <= 5; ++i) send(QEvent::MouseMove, a + (b - a) * i / 5); send(QEvent::MouseButtonRelease, b); };
    const auto idle = [&] { return until([&] { return w.tasks().list().size() == 0; }); };
    const auto near_ = [](double a, double b) { return std::abs(a - b) < .012; };
    const auto snap = [&](const char *name) {
        if (shots.isEmpty() || !w.burnWindow()) return;
        QTest::qWait(80);
        w.burnWindow()->grab(w.burnWindow()->body()).save(shots + "/" + QString::fromUtf8(name));
    };

    {   // Одна реплика без видео
        Project p;
        addCue(p, 0, "Проба");
        CHECK(w.workspace().edit(p, "Проба") && until([&] { return w.editing(); }));
    }
    w.findBurned();
    CHECK(!w.burnWindow() && told("Сначала добавьте видео."));
    w.commands().trigger("undo");
    w.importFiles({dir + "/видео.mp4"});
    CHECK(until([&] { return !w.importing() && !pl.empty() && now().table(Kind::Clip).size() >= 1; }));
    pl.go(2 * kFlicks, false);
    QTest::qWait(200);

    // Две двери: кнопка в «Чистке кадра» и пункт меню
    w.setTab(Tab::Clean);
    auto *enter = w.findChild<QAbstractButton *>("burned");
    CHECK(enter && enter->isEnabled() && enter->text() == "Убрать вшитый текст");
    if (enter) enter->click();
    CHECK(w.burnWindow());
    if (!w.burnWindow()) return;
    w.burnWindow()->close();
    QTest::qWait(30);
    CHECK(!w.burnWindow() && !w.burnField());
    for (const MenuItem &m : w.subsMenu()) if (m.text == "Найти вшитые субтитры…") { CHECK(m.enabled); if (m.run) m.run(); }
    BurnWindow *b = w.burnWindow();
    CHECK(b);
    if (!b) return;
    CHECK(b->body().width() == 480 && b->title() == "Найти вшитые субтитры" && !b->isModal() && b->where()->current() == 0 && b->way()->current() == 1 && b->way()->itemEnabled(0) && b->number()->value() == 40 && b->cues()->isChecked());
    CHECK(w.burnField() == Part{0, .5, 1, 1} && b->okButton()->isEnabled() && b->slider()->isVisible() && !b->color()->isVisible());
    CHECK(b->note() == "Программа найдёт английский текст в кадре, закроет его и создаст субтитры. Останется нажать «Перевести».");
    snap("Вшитые-размытие.png");
    const int high = b->body().height();
    b->way()->setCurrent(2);
    CHECK(b->color()->isVisible() && !b->slider()->isVisible() && b->body().height() == high);
    b->cues()->click();
    CHECK(b->note() == "Программа найдёт английский текст в кадре и закроет его. Ваши субтитры не изменятся.");
    snap("Вшитые-цвет.png");
    b->cues()->click();
    b->way()->setCurrent(1);
    b->number()->setText("60");
    b->number()->commit();
    CHECK(b->slider()->value() == 59 && b->setup().look.strength == 60);
    b->slider()->setValue(39);
    CHECK(b->number()->value() == 40 && b->setup().look.strength == 40);

    // Где искать
    b->where()->setCurrent(1);
    CHECK(w.burnField() == Part{0, 0, 1, 1});
    drag(spot(.2, .2), spot(.5, .5));              // мышь здесь ничего не рисует и маски не трогает
    CHECK(w.burnField() == Part{0, 0, 1, 1} && masks().empty());
    b->where()->setCurrent(2);
    CHECK(!w.burnField() && !b->okButton()->isEnabled() && w.hintBar()->shown() == "Обведите на видео место, где появляются субтитры. Esc — отмена.");
    drag(spot(.3, .3), spot(.3, .3));
    CHECK(!w.burnField() && !b->okButton()->isEnabled());
    drag(spot(.2, .7), spot(.6, .95));
    const auto field = [&] { return w.burnField().value_or(Part{}); };
    CHECK(near_(field().x0, .2) && near_(field().y0, .7) && near_(field().x1, .6) && near_(field().y1, .95) && b->okButton()->isEnabled() && w.hintBar()->shown() != "Обведите на видео место, где появляются субтитры. Esc — отмена.");
    drag(spot(.6, .7), spot(.8, .6));              // за правый верхний угол
    CHECK(near_(field().x0, .2) && near_(field().y0, .6) && near_(field().x1, .8) && near_(field().y1, .95));
    drag(spot(.5, .8), spot(.9, .8));              // целиком, но не за край кадра
    CHECK(near_(field().x0, .4) && near_(field().x1, 1) && near_(field().y0, .6));
    snap("Вшитые-обвести.png");
    if (!shots.isEmpty()) w.grab().save(shots + "/Вшитые-окно.png");
    QTest::keyClick(b, Qt::Key_Escape);
    CHECK(w.burnWindow() == b && !w.burnField() && !b->okButton()->isEnabled());
    QTest::keyClick(b, Qt::Key_Escape);
    CHECK(!w.burnWindow());
    QTest::qWait(30);
    w.findBurned();                                // выбранное помнится
    b = w.burnWindow();
    CHECK(b && b->where()->current() == 2 && !b->okButton()->isEnabled());
    if (!b) return;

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
    std::atomic<bool> broken{false}, wait{false};
    w.sight = [&] {
        neuro::Sight s;
        s.load = [](neuro::Room &) {};
        s.find = [&](neuro::Room &r, const Dots &d) {
            while (wait) { r.check(); Sleep(2); }
            if (broken) throw std::runtime_error("нет");
            std::vector<float> v(std::size_t(d.w) * std::size_t(d.h));
            for (std::size_t i = 0; i < v.size(); ++i) v[i] = d.rgb[i * 3] > 150 ? 1.f : 0.f;
            return linesIn(v.data(), d.w, d.w, d.h);
        };
        s.said = [](neuro::Room &, const Dots &, const std::vector<Cell> &where, double) {
            std::vector<ReadLine> l;
            for (const Cell &c : where) l.push_back({c, c.w() > 400 ? "I can't do that" : c.w() > 310 ? "Drop the weapon" : "Good night", .9});
            return l;
        };
        return s;
    };
    forget();
    b->where()->setCurrent(0);
    b->okButton()->click();
    CHECK(!w.burnWindow() && until([&] { return masks().size() == 3; }, 40000) && idle());
    const auto m = masks();
    const auto c = cues();
    CHECK(c.size() == 3 && step() == "Найденные вшитые субтитры: 3" && told("Найдено вшитых субтитров: 3."));
    if (m.size() == 3 && c.size() == 3) {
        const std::int64_t f = kFlicks / 25;
        CHECK(m[0].start == 25 * f && m[0].end == 75 * f && m[1].start == 75 * f && m[1].end == 125 * f && m[2].start == 150 * f && m[2].end == 200 * f);
        CHECK(c[0].text == "Drop the weapon" && c[1].text == "I can't do that" && c[2].text == "Good night" && c[1].start == m[1].start && c[1].end == m[1].end && c[0].track == c[2].track && m[0].track == m[1].track);
        const MaskLook l = lookOf(m[0]);
        CHECK(l.way == MaskWay::Blur && l.strength == 40 && l.text == "Drop the weapon" && l.size.x > 200 / 640. && l.size.x < .5 && std::abs(l.middle.y - 318 / 360.) < .01 && l.size.y > 16 / 360. && m[0].keys.empty());
        if (!shots.isEmpty()) { QTest::qWait(400); w.grab().save(shots + "/Вшитые-готово.png"); }
    }
    w.commands().trigger("undo");                  // всё — один шаг
    CHECK(until([&] { return masks().empty() && cues().empty(); }));

    // Обведённое место мимо надписей; отрезок I–O; нейросеть сломалась; остановили; клип изменился, пока искали
    const auto run = [&](int where) { w.findBurned(); if (!w.burnWindow()) return false; w.burnWindow()->where()->setCurrent(where); if (where == 2) drag(spot(.1, .1), spot(.9, .4)); w.burnWindow()->okButton()->click(); return !w.burnWindow(); };
    CHECK(run(2) && until([&] { return told("Вшитых субтитров не нашлось."); }, 40000) && idle() && masks().empty());
    forget();
    broken = true;
    CHECK(run(0) && until([&] { return told("Поиск вшитых субтитров не удался."); }, 40000) && idle() && masks().empty());
    broken = false;
    wait = true;
    forget();
    CHECK(run(0) && until([&] { return w.tasks().list().size() == 1; }));
    w.findBurned();
    CHECK(!w.burnWindow() && told("Вшитые субтитры уже ищутся — дождитесь конца или отмените задачу."));
    if (w.tasks().list().size()) w.tasks().stop(w.tasks().list().ordered()[0]->id);
    CHECK(idle() && until([&] { return told("Поиск вшитых субтитров остановлен"); }) && masks().empty());
    const Project was = now();
    CHECK(run(0));
    {
        Project p = now();
        p.each<Clip>([&](const Clip &x) { Clip k = x; k.x = .2; p.put(k); });
        CHECK(w.workspace().edit(p, "Сдвинут"));
    }
    wait = false;
    CHECK(until([&] { return told("Пока шёл поиск, клипы изменились — надписи не закрыты."); }, 40000) && idle() && masks().empty());
    {
        Project p = was;
        setRangeStart(p, 5 * kFlicks);
        setRangeEnd(p, 9 * kFlicks);
        CHECK(w.workspace().edit(p, "Отрезок"));
        w.findBurned();
        if (w.burnWindow()) { w.burnWindow()->where()->setCurrent(0); w.burnWindow()->cues()->setChecked(false); w.burnWindow()->okButton()->click(); }
        CHECK(until([&] { return masks().size() == 1; }, 40000) && idle() && cues().empty() && masks()[0].start == 6 * kFlicks);
        p = now();
        setRangeStart(p, 60 * kFlicks);
        setRangeEnd(p, 70 * kFlicks);
        w.workspace().edit(p, "Отрезок мимо");
        w.findBurned();
        CHECK(!w.burnWindow() && told("В отрезке для рендера нет видео."));
    }
}

int burnedPart(int argc, char **argv) {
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
        const auto bar = [](const char *w, const char *when) { return QStringLiteral(",drawbox=x=(iw-%1)/2:y=310:w=%1:h=16:color=white:t=fill:enable='%2'").arg(w, when); };
        p.setNativeArguments("-hide_banner -loglevel error -y -f lavfi -i color=0x303848:s=640x360:r=25:d=10 -vf \"null" + bar("200", "between(n,25,74)") + bar("260", "between(n,75,124)") + bar("140", "between(n,150,199)")
                             + "\" -c:v h264_mf -b:v 4M -pix_fmt yuv420p видео.mp4");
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
        work(w, temp.path(), temp.path() + "/модели");
        w.hide();
    }
    CHECK(engine.error().empty());
    std::printf("Вшитые субтитры, окно: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
