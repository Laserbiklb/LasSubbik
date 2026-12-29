// «Стереть» в настоящем окне. Нейросеть подставная: дыру красит синим; LAS_LAMA=…/lama_fp32.onnx — стереть настоящей;
// LAS_PAINT=…/propainter и LAS_CLIP=ролик — «Хорошо» настоящей (только со сторожем видеопамяти), LAS_BOX=x,y,x2,y2 — место, доли кадра
#include "app.h"
#include "burnwindow.h"
#include "eraser.h"
#include "mainwindow.h"
#include "painter.h"
#include "theme.h"
#include <QDir>
#include <QPainter>
#include <QElapsedTimer>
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

static void work(MainWindow &w, const QString &dir, const QString &real) {
    Player &pl = w.player();
    const auto now = [&]() -> const Project & { return w.workspace().project(); };
    const auto told = [&](const char *text) { for (const auto &m : w.messages().center().history()) if (QString::fromStdU32String(m.title) == QString::fromUtf8(text)) return true; return false; };
    const auto forget = [&] { const_cast<MessageCenter &>(w.messages().center()).clear(); };
    const auto offer = [&]() -> DownloadAsk * { auto *q = w.library().asking(); return q && q->isVisible() ? q : nullptr; };
    const auto stage = [&]() -> player::Stage & { return pl.stage(); };
    const auto filled = [&] { return until([&] { return stage().stats().exact && !stage().filling() && stage().indexes().fills->able() && !w.hintBar()->shown().startsWith("Стереть"); }); };
    const auto snap = [&](const char *name) { if (shots.isEmpty()) return; QTest::qWait(80); w.grab().save(shots + "/" + QString::fromUtf8(name) + ".png"); };
    const auto blue = [](const QImage &i, double x, double y) { const QColor c = i.pixelColor(int(x * i.width()), int(y * i.height())); return c.blue() > 240 && c.red() < 12 && c.green() < 12; };
    QString answer;
    w.pickFrame = [&](const QString &) { return answer; };

    w.importFiles({dir + "/видео.mp4"});
    CHECK(until([&] { return !w.importing() && !pl.empty() && now().table(Kind::Clip).size() >= 1; }));
    w.setTab(Tab::Clean);
    pl.go(kFlicks, false);
    QTest::qWait(150);
    Id mask;
    {
        Project p = now();
        mask = addMask(p, {MaskForm::Rect, {.25, .7}, {.75, .85}, {}}, 0);
        CHECK(w.workspace().edit(std::move(p), "Маска"));
    }
    w.timeline()->setPicked({mask});
    QTest::qWait(60);

    // Модели нет: предлагается скачать, один раз; место пока размыто
    Segmented *ways = nullptr;
    CHECK(until([&] { for (auto *b : w.findChildren<QWidget *>()) if (auto *z = dynamic_cast<Segmented *>(b); z && z->isVisible() && z->accessibleName() == QString::fromUtf8("Что сделать")) ways = z; return ways; }, 3000));
    if (!ways) return;
    ways->onChange(0);
    CHECK(lookOf(*now().get<Mask>(mask)).way == MaskWay::Erase && lookOf(*now().get<Mask>(mask)).quality == 0);
    CHECK(until([&] { return offer(); }));
    if (auto *q = offer()) { CHECK(q->title() == "Дорисовать место под маской?"); if (!shots.isEmpty()) q->grab(q->body()).save(shots + "/Стереть-скачать.png"); q->close(); }
    QTest::qWait(50);
    pl.go(kFlicks * 3 / 2, false);
    QTest::qWait(500);
    CHECK(!offer());

    // В файл размытие не уходит: сначала вопрос. Отказались — кадра нет
    answer = dir + "/кадр.png";
    w.commands().trigger("save.frame");
    CHECK(until([&] { return offer(); }));
    if (auto *q = offer()) { CHECK(q->rows() == 1); q->close(); }
    QTest::qWait(100);
    CHECK(!QFileInfo::exists(answer));
    // «Хорошо» без «Быстро» не работает: предлагаются обе вместе
    {
        Project p = now();
        changeMask(p, mask, [](MaskLook &l) { l.quality = 1; });
        CHECK(w.workspace().edit(std::move(p), "Качество"));
        w.commands().trigger("save.frame");
        CHECK(until([&] { return offer(); }));
        if (auto *q = offer()) { CHECK(q->rows() == 2); q->close(); }
        QTest::qWait(100);
        CHECK(!QFileInfo::exists(answer));
        w.commands().trigger("undo");
        CHECK(lookOf(*now().get<Mask>(mask)).quality == 0);
    }

    // Нейросеть есть
    std::atomic<int> calls = 0;
    std::atomic<bool> bad = false;
    auto bench = std::make_shared<neuro::Bench>();
    w.fillNet = [&]() -> player::Fills::Net {
        if (!real.isEmpty()) return [&calls, bench, file = fs::path(real.toStdWString())](const std::vector<FillSheet> &in, std::stop_token stop) {
            ++calls;
            QElapsedTimer t;
            t.start();
            neuro::Bench::Done how;
            auto r = neuro::erased(*bench, file, in, stop, &how);
            std::printf("   LaMa: квадратов %d, %lld мс, %s %s\n", int(in.size()), t.elapsed(), how.gpu ? "видеокарта" : "процессор", how.why.c_str());
            return r;
        };
        return [&](const std::vector<FillSheet> &in, std::stop_token) {
            ++calls;
            Sleep(150);
            if (bad) throw std::runtime_error("сломалась");
            std::vector<std::vector<float>> r;
            for (const FillSheet &s : in) { r.push_back(s.rgb); const std::size_t n = s.hole.size(); for (std::size_t i = 0; i < n; ++i) if (s.hole[i] > 0) { r.back()[i] = r.back()[n + i] = 0; r.back()[n * 2 + i] = 1; } }
            return r;
        };
    };
    w.commands().trigger("save.frame");
    CHECK(until([&] { return told("Кадр сохранён: кадр.png"); }, 60000));
    const QImage frame(answer);
    if (real.isEmpty()) CHECK(blue(frame, .5, .77) && blue(frame, .27, .72) && !blue(frame, .4, .6) && !blue(frame, .2, .77));
    if (!shots.isEmpty()) frame.save(shots + "/Стереть-кадр.png");

    // Просмотр: строка внизу, потом готовое
    CHECK(filled());                               // прежний кадр досчитан
    const int before = calls;
    pl.go(kFlicks * 2, false);
    CHECK(until([&] { return w.hintBar()->shown() == "Стереть: считаю этот кадр…"; }));
    CHECK(until([&] { return calls > before; }) && filled());
    snap("Стереть-просмотр");

    // Время рендера считает и «Стереть»
    w.commands().trigger("render");
    CHECK(until([&] { return w.renderWindow(); }));
    if (auto *z = w.renderWindow()) { CHECK(z->time().contains("первая прикидка")); z->close(); }
    QTest::qWait(50);

    // Обложка — тоже со стёртым местом
    forget();
    w.decor().onFrame();
    CHECK(until([&] { return w.hintBar()->shown().startsWith("Кадр"); }, 60000));

    // «Найти вшитые субтитры» закрывает и так
    w.findBurned();
    CHECK(until([&] { return w.burnWindow(); }));
    if (auto *z = w.burnWindow()) { CHECK(z->way()->itemEnabled(0)); z->way()->setCurrent(0); CHECK(z->setup().look.way == MaskWay::Erase && !z->slider()->isVisible()); if (!shots.isEmpty()) { QTest::qWait(80); z->grab(z->body()).save(shots + "/Стереть-вшитые.png"); } z->close(); }
    QTest::qWait(50);
    if (!real.isEmpty()) return;

    // Сорвалась: в просмотре — плашка, в файл — ничего
    bad = true;
    forget();
    pl.go(kFlicks * 5 / 2, false);
    CHECK(until([&] { return told("Не получилось стереть"); }));
    answer = dir + "/второй.png";
    w.commands().trigger("save.frame");
    CHECK(until([&] { return told("Не получилось сохранить кадр"); }) && !QFileInfo::exists(answer));
}

static QImage engineShot(EngineView &v) {
    auto got = std::make_shared<QImage>();
    auto done = std::make_shared<std::atomic<bool>>(false);
    v.engine().capture(v.hwnd(), [=](int width, int height, std::vector<UINT> dots) { *got = QImage(reinterpret_cast<const uchar *>(dots.data()), width, height, width * 4, QImage::Format_RGB32).copy(); *done = true; });
    CHECK(until([&] { return done->load(); }));
    return *got;
}

// «Хорошо»: куски считаются в фоне. Нейросеть подставная: дыра — своим цветом
static void good(MainWindow &w, const QString &dir) {
    Player &pl = w.player();
    const auto now = [&]() -> const Project & { return w.workspace().project(); };
    const auto told = [&](const char *text) { for (const auto &m : w.messages().center().history()) if (QString::fromStdU32String(m.title) == QString::fromUtf8(text)) return true; return false; };
    const auto snap = [&](const char *name) {
        if (shots.isEmpty()) return;
        QTest::qWait(300);
        QImage all = w.grab().toImage();
        QPainter p(&all);
        for (EngineView *v : {w.preview(), w.timeline()->view()}) { QImage i = engineShot(*v); i.setDevicePixelRatio(v->devicePixelRatioF()); p.drawImage(v->mapTo(&w, QPoint()), i); }
        p.end();
        all.save(shots + "/" + QString::fromUtf8(name) + ".png");
    };
    std::atomic<int> calls = 0;
    std::atomic<bool> bad = false;
    w.paintNet = [&]() -> player::Paints::Net { return [&](const std::vector<Pixels> &in, const std::vector<Hole> &holes, std::stop_token stop) {
        ++calls;
        for (int i = 0; i < 1800 && !stop.stop_requested(); i += 10) Sleep(10);
        if (stop.stop_requested()) throw 1;
        if (bad) throw std::runtime_error("сломалась");
        auto r = in;
        for (std::size_t f = 0; f < r.size(); ++f) for (std::size_t i = 0; i < r[f].data.size(); ++i) if (holes[f][i]) r[f].data[i] = 300u | 300u << 10 | 900u << 20 | 3u << 30;
        return r;
    }; };
    w.fillNet = [] { return [](const std::vector<FillSheet> &in, std::stop_token) { std::vector<std::vector<float>> r; for (const FillSheet &x : in) r.push_back(x.rgb); return r; }; };
    emit w.library().changed();
    w.paints().calm = 300;
    w.importFiles({dir + "/видео.mp4"});
    CHECK(until([&] { return !w.importing() && !pl.empty() && now().table(Kind::Clip).size() >= 1; }));
    w.setTab(Tab::Clean);
    pl.go(kFlicks, false);
    Id mask;
    {
        Project p = now();
        mask = addMask(p, {MaskForm::Rect, {.25, .7}, {.75, .85}, {}}, 0);
        changeMask(p, mask, [](MaskLook &l) { l.way = MaskWay::Erase; });
        Mask m = *p.get<Mask>(mask);
        m.end = 4 * kFlicks;
        p.put(m);
        CHECK(w.workspace().edit(std::move(p), "Маска"));
    }
    w.timeline()->setPicked({mask});
    ComboBox *q = nullptr;
    CHECK(until([&] { q = nullptr; for (auto *b : w.findChildren<QWidget *>()) if (auto *z = dynamic_cast<ComboBox *>(b); z && z->isVisible() && z->accessibleName() == QString::fromUtf8("Качество")) q = z; return q; }, 3000));
    if (!q) return;
    CHECK(q->isEnabled() && q->current() == 0 && q->can(1) && !q->can(2) && calls == 0);
    q->onChange(1);
    CHECK(lookOf(*now().get<Mask>(mask)).quality == 1 && w.workspace().session().doc.canUndo());
    // Полоска серая, потом цветная; внизу — строка со счётом
    CHECK(until([&] { const auto s = w.timeline()->paints(); return s && s->contains(mask) && !s->at(mask)[0].ready; }));
    CHECK(until([&] { const auto l = w.tasks().inStrip(); return !l.isEmpty() && w.tasks().line(l[0]) == "Стереть, осталось участков: 2"; }));
    CHECK(!w.tasks().busy() && !w.tasks().blocks(Leaving::Close));
    snap("Хорошо-считается");
    CHECK(until([&] { return w.tasks().inStrip().isEmpty() && !w.paints().state().left; }) && calls == 2);
    CHECK(until([&] { const auto s = w.timeline()->paints(); return s->at(mask).size() == 1 && s->at(mask)[0].ready; }));
    snap("Хорошо-готово");
    const auto mine = [](const QImage &i, double x, double y) { const QColor c = i.pixelColor(int(x * i.width()), int(y * i.height())); return qAbs(c.red() - 75) < 8 && qAbs(c.green() - 75) < 8 && qAbs(c.blue() - 224) < 8; };
    // «Сохранить кадр…» берёт готовое; после правки считает только свой кусок
    QString answer = dir + "/хорошо.png";
    w.pickFrame = [&](const QString &) { return answer; };
    w.commands().trigger("save.frame");
    CHECK(until([&] { return told("Кадр сохранён: хорошо.png"); }, 60000) && calls == 2);
    { const QImage i(answer); CHECK(mine(i, .5, .77) && !mine(i, .2, .77)); }
    w.paints().calm = 600000;
    { Project p = now(); placeMask(p, mask, "place", {{.5, .5}, {}}, 0); CHECK(w.workspace().edit(std::move(p), "Место")); }
    answer = dir + "/второе.png";
    w.commands().trigger("save.frame");
    CHECK(until([&] { return told("Кадр сохранён: второе.png"); }, 60000) && calls == 3);
    { const QImage i(answer); CHECK(mine(i, .5, .5) && !mine(i, .5, .77)); }
    // Куски — в папке проекта; отмена берёт готовое
    const auto files = [&] { return QDir(QString::fromStdWString((w.workspace().session().dataFolder() / "clean").wstring())).entryList({"*.fill"}).size(); };
    CHECK(files() == 3);
    // «Максимум»: пункт ожил — выбирается, на кадре доработанное; сохранённый кадр его дожидается
    {
        std::atomic<int> best = 0;
        w.bestNet = [&]() -> player::Paints::Best { return [&best](const std::vector<Pixels> &in, const std::vector<Hole> &holes, const std::vector<Pixels> &, std::stop_token) {
            ++best;
            auto r = in;
            for (std::size_t f = 0; f < r.size(); ++f) for (std::size_t i = 0; i < r[f].data.size(); ++i) if (holes[f][i]) r[f].data[i] = 900u | 300u << 10 | 300u << 20 | 3u << 30;
            return r;
        }; };
        emit w.library().changed();
        CHECK(w.paints().best());
        w.timeline()->setPicked({});
        w.timeline()->setPicked({mask});
        q = nullptr;
        CHECK(until([&] { q = nullptr; for (auto *b : w.findChildren<QWidget *>()) if (auto *z = dynamic_cast<ComboBox *>(b); z && z->isVisible() && z->accessibleName() == QString::fromUtf8("Качество") && z->can(2)) q = z; return q; }, 3000));
        if (q) {
            q->onChange(2);
            CHECK(lookOf(*now().get<Mask>(mask)).quality == 2);
            answer = dir + "/третье.png";
            w.commands().trigger("save.frame");
            CHECK(until([&] { return told("Кадр сохранён: третье.png"); }, 60000) && best == 1);
            const QColor c = QImage(answer).pixelColor(QImage(answer).width() / 2, QImage(answer).height() / 2);
            CHECK(qAbs(c.red() - 224) < 8 && qAbs(c.blue() - 75) < 8);
            w.commands().trigger("undo");
            CHECK(lookOf(*now().get<Mask>(mask)).quality == 1);
        }
        w.bestNet = nullptr;
        emit w.library().changed();
        CHECK(!w.paints().best());
        calls = 3;
    }
    w.commands().trigger("undo");
    CHECK(until([&] { return w.paints().needed() && !w.paints().state().left; }) && calls == 3);
    // Рендер оценивает и «Хорошо»
    w.commands().trigger("redo");
    CHECK(until([&] { return w.paints().needed() && w.paints().state().left == 1; }) && w.paints().work(0, 4 * kFlicks) > 0);
    // «Остановить» — до следующей правки
    w.paints().calm = 0;
    pl.go(kFlicks * 3, false);
    { Project p = now(); placeMask(p, mask, "place", {{.5, .3}, {}}, 0); CHECK(w.workspace().edit(std::move(p), "Место")); }
    CHECK(until([&] { return w.paints().state().working && !w.tasks().inStrip().isEmpty(); }));
    w.tasks().askStop(w.tasks().inStrip()[0]);
    CHECK(until([&] { return !w.paints().state().working && w.tasks().inStrip().isEmpty(); }, 3000) && !w.tasks().question() && !w.paints().state().left);
    // Не справилась: говорится один раз, дальше — «Быстро»
    bad = true;
    { Project p = now(); placeMask(p, mask, "place", {{.5, .4}, {}}, 0); CHECK(w.workspace().edit(std::move(p), "Место")); }
    CHECK(until([&] { return told("«Хорошо» на этой видеокарте не работает — считаю «Быстро»"); }) && !w.paints().able());
    CHECK(until([&] { return w.tasks().inStrip().isEmpty(); }));
}

// «Хорошо» настоящей нейросетью: ролик и место — какие дали
static void real(MainWindow &w, const QString &folder) {
    Player &pl = w.player();
    const auto now = [&]() -> const Project & { return w.workspace().project(); };
    auto bench = std::make_shared<neuro::Bench>();
    w.paintNet = [&]() -> player::Paints::Net { return [bench, folder = fs::path(folder.toStdWString())](const std::vector<Pixels> &in, const std::vector<Hole> &holes, std::stop_token stop) {
        QElapsedTimer t;
        t.start();
        try {
            auto r = neuro::painted(*bench, folder, in, holes, stop);
            std::printf("   кусок: кадров %d, %d × %d, %lld мс\n", int(in.size()), in[0].w, in[0].h, t.elapsed());
            return r;
        } catch (const std::exception &e) { std::printf("   кусок: кадров %d, %d × %d, не вышло: %s\n", int(in.size()), in[0].w, in[0].h, e.what()); throw; }
    }; };
    w.fillNet = [] { return [](const std::vector<FillSheet> &in, std::stop_token) { std::vector<std::vector<float>> r; for (const FillSheet &x : in) r.push_back(x.rgb); return r; }; };
    emit w.library().changed();
    w.paints().calm = 100;
    w.importFiles({qEnvironmentVariable("LAS_CLIP")});
    CHECK(until([&] { return !w.importing() && !pl.empty() && now().table(Kind::Clip).size() >= 1; }));
    const QStringList b = qEnvironmentVariable("LAS_BOX", "0.2,0.8,0.8,0.95").split(',');
    Project p = now();
    const Id mask = addMask(p, {MaskForm::Rect, {b[0].toDouble(), b[1].toDouble()}, {b[2].toDouble(), b[3].toDouble()}, {}}, 0);
    changeMask(p, mask, [](MaskLook &l) { l.way = MaskWay::Erase; l.quality = 1; });
    Mask m = *p.get<Mask>(mask);
    p.each<Clip>([&](const Clip &c) { m.end = std::max(m.end, c.start + c.length); });
    m.start = 0;
    p.put(m);
    QElapsedTimer t;
    t.start();
    CHECK(w.workspace().edit(std::move(p), "Маска"));
    CHECK(until([&] { return w.paints().needed() && !w.paints().state().left; }, 240000) && w.paints().able());
    std::printf("   всё: %lld мс\n", t.elapsed());
    w.pickFrame = [&](const QString &) { return shots + "/настоящая.png"; };
    pl.go(m.end / 2, false);
    w.commands().trigger("save.frame");
    CHECK(until([&] { return QFileInfo::exists(shots + "/настоящая.png"); }, 60000));
    QTest::qWait(300);
}

int erasePart(int argc, char **argv) {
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
        p.setNativeArguments("-hide_banner -loglevel error -y -f lavfi -i testsrc2=s=640x360:r=25:d=4 -c:v libopenh264 -b:v 4M видео.mp4");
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
        if (!qEnvironmentVariableIsSet("LAS_PAINT")) work(w, temp.path(), qEnvironmentVariable("LAS_LAMA"));
        w.hide();
    }
    if (!qEnvironmentVariableIsSet("LAS_LAMA")) {
        Settings s(temp.path() + "/set2");
        s.set("serviceFolder", temp.path() + "/кэш2");
        s.set("modelsFolder", temp.path() + "/модели");
        s.set("windowsNotify", false);
        MainWindow w(engine, s, temp.path() + "/set2-data");
        w.open();
        w.resize(1366, 768);
        QTest::qWait(150);
        if (const QString net = qEnvironmentVariable("LAS_PAINT"); net.isEmpty()) good(w, temp.path()); else real(w, net);
        w.hide();
    }
    CHECK(engine.error().empty());
    std::printf("«Стереть», окно: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
