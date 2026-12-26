// «Стереть» в настоящем окне. Нейросеть подставная: дыру красит синим; LAS_LAMA=…/lama_fp32.onnx — стереть настоящей
#include "app.h"
#include "burnwindow.h"
#include "eraser.h"
#include "mainwindow.h"
#include "theme.h"
#include <QDir>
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
    CHECK(until([&] { for (auto *b : w.findChildren<QWidget *>()) if (auto *z = dynamic_cast<Segmented *>(b); z && z->isVisible() && z->accessibleName() == QString::fromUtf8("Способ")) ways = z; return ways; }, 3000));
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
    if (auto *q = offer()) q->close();
    QTest::qWait(100);
    CHECK(!QFileInfo::exists(answer));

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
        work(w, temp.path(), qEnvironmentVariable("LAS_LAMA"));
        w.hide();
    }
    CHECK(engine.error().empty());
    std::printf("«Стереть», окно: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
