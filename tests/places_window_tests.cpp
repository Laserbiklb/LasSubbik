// «Где звучит», «Чей голос», «Высота голоса» и переход места в настоящем окне: плитки, правки, отмена, таймлайн.
#include "app.h"
#include "mainwindow.h"
#include "montage.h"
#include "theme.h"
#include "voicewindow.h"
#include <QDir>
#include <QElapsedTimer>
#include <QPainter>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <windows.h>
#include <cstdio>

extern void showCrashes();
static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
static QString shots;
template <class F> static bool until(F f, int ms = 15000) { QElapsedTimer t; t.start(); while (!f()) { if (t.elapsed() > ms) return false; QTest::qWait(5); } return true; }
// Мышь — событием прямо виджету: QTest двигал бы настоящий курсор
static void slide(QWidget *w, QPoint at, Qt::MouseButtons held = Qt::LeftButton) {
    QMouseEvent e(QEvent::MouseMove, QPointF(at), w->mapToGlobal(QPointF(at)), Qt::NoButton, held, {});
    QApplication::sendEvent(w, &e);
}
// Окно вместе с таймлайном: сам Qt места движка в снимок не берёт
static void whole(MainWindow &w, const char *name) {
    if (shots.isEmpty()) return;
    QTest::qWait(300);
    QImage all = w.grab().toImage();
    QPainter p(&all);
    for (EngineView *v : {w.preview(), w.timeline()->view()}) {
        auto got = std::make_shared<QImage>();
        auto done = std::make_shared<std::atomic<bool>>(false);
        v->engine().capture(v->hwnd(), [=](int width, int height, std::vector<UINT> dots) { *got = QImage(reinterpret_cast<const uchar *>(dots.data()), width, height, width * 4, QImage::Format_RGB32).copy(); *done = true; });
        if (!until([&] { return done->load(); })) return;
        got->setDevicePixelRatio(v->devicePixelRatioF());
        p.drawImage(v->mapTo(&w, QPoint()), *got);
    }
    p.end();
    all.save(shots + "/" + QString::fromUtf8(name) + ".png");
}
static void shot(QWidget &w, const char *name) { QTest::qWait(60); if (!shots.isEmpty()) w.grab().save(shots + "/" + QString::fromUtf8(name) + ".png"); }
static bool make(const QString &dir, const QString &args) {
    QProcess p;
    p.setWorkingDirectory(dir);
    p.setProgram(QStringLiteral(LAS_FFMPEG_EXE));
    p.setNativeArguments("-hide_banner -loglevel error -y " + args);
    p.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *a) { a->flags |= CREATE_NO_WINDOW; });
    p.start();
    return p.waitForFinished(60000) && p.exitCode() == 0;
}

static void work(MainWindow &w, const QString &dir) {
    using namespace core;
    const auto now = [&]() -> const Project & { return w.workspace().project(); };
    const auto step = [&] { const auto &x = w.workspace().session().doc.state(); return x.pos ? QString::fromStdString(x.steps[x.pos - 1]->title) : QString(); };
    const auto undo = [&] { w.commands().trigger("undo"); QTest::qWait(30); };
    TimelinePanel &t = *w.timeline();
    SoundTab &tab = w.sound();
    const auto box = [&](const char *name) { return tab.control<ComboBox>(QString::fromUtf8(name)); };
    const auto open = [&](const char *name) { if (auto *b = box(name)) QTest::mouseClick(b, Qt::LeftButton); QTest::qWait(40); return tab.placePopup(); };
    const auto shut = [&] { if (auto *p = tab.placePopup()) p->close(); QTest::qWait(30); };
    const auto press = [&](PlacePopup *p, const char *name) { auto *x = p ? p->tile(QString::fromUtf8(name)) : nullptr; CHECK(x != nullptr); if (x) QTest::mouseClick(x, Qt::LeftButton); QTest::qWait(30); };

    w.importFiles({dir + "/голос.wav"});
    CHECK(until([&] { return soundsOn(now(), mainSound(now()) ? mainSound(now())->id : Id{}).size() == 1; }));
    w.setTab(Tab::Sound);
    const Id track = mainSound(now())->id, a = soundsOn(now(), track)[0];
    { Project p = now(); changeClips(p, {a}, [](Clip &c) { c.content = SoundKind::Voice; }); w.workspace().edit(p, "Голос"); }
    // После добавления файла выделение встаёт само: ждём его и выбираем заново
    CHECK(until([&] { return w.tasks().list().size() == 0 && now().get<Clip>(a)->content == SoundKind::Voice; }));
    QTest::qWait(150);
    t.setPicked({});
    t.setPicked({a});
    QTest::qWait(60);
    CHECK(box("Где звучит") && box("Где звучит")->isEnabled() && box("Где звучит")->shown() == "Как есть" && box("Чей голос") && box("Чей голос")->shown() == "Свой");
    // Плитки: «Как у дорожки» нет — у дорожки ничего не выбрано; «Как в сцене…» серая
    PlacePopup *p = open("Где звучит");
    CHECK(p && p->isVisible() && p->tiles().size() == 19 && !p->tile("Как у дорожки") && p->tile("Как в сцене…") && !p->tile("Как в сцене…")->isEnabled() && p->tile("Как есть")->on());
    if (!p) return;
    CHECK(tab.hint() == "Наведите — услышите, щёлкните — поставите" && !p->slider(0)->isEnabled() && !p->slider(1)->isVisible());
    // Навели — проект не меняется
    p->tile("Радио")->onOver(true);
    QTest::qWait(30);
    CHECK(now().get<Clip>(a)->place.kind == Place::Auto && step() == "Голос");
    p->tile("Радио")->onOver(false);
    press(p, "Церковь");
    CHECK(now().get<Clip>(a)->place == PlaceUse{Place::Church, 100, 15, 30} && step() == "Где звучит" && box("Где звучит")->shown() == "Церковь");
    CHECK(p->tile("Церковь")->on() && p->slider(1)->isVisible() && p->field(1)->accessibleName() == "Далеко");
    shot(*p, "Места-церковь");
    p->field(1)->onChange(70);
    p->field(0)->onChange(80);
    QTest::qWait(30);
    CHECK(now().get<Clip>(a)->place == PlaceUse{Place::Church, 80, 15, 70});
    press(p, "Рация");
    CHECK(now().get<Clip>(a)->place == PlaceUse{Place::Walkie, 100, 15, 30} && p->field(1)->accessibleName() == "Помехи");
    press(p, "За стеной");
    CHECK(!p->slider(1)->isVisible());
    if (!shots.isEmpty()) p->grab().save(shots + "/Места.png");
    undo();
    CHECK(now().get<Clip>(a)->place.kind == Place::Walkie && p->tile("Рация")->on());
    press(p, "За стеной");
    // Голоса — вторая вкладка того же окошка
    p->tabs()->setCurrent(1);
    if (p->tabs()->onChange) p->tabs()->onChange(1);
    QTest::qWait(30);
    CHECK(p->tiles().size() == 12 && p->tile("Свой")->on() && p->tune()->isVisible());
    press(p, "Робот");
    CHECK(now().get<Clip>(a)->voice.kind == Whose::Robot && step() == "Чей голос" && box("Чей голос")->shown() == "Робот");
    if (!shots.isEmpty()) p->grab().save(shots + "/Голоса.png");
    shut();
    whole(w, "Окно");
    CHECK(!tab.placePopup() && now().get<Clip>(a)->place.kind == Place::Wall);

    // «Высота голоса»
    p = open("Чей голос");
    CHECK(p && p->tabs()->current() == 1);
    press(p, "Монстр");
    if (p) QTest::mouseClick(p->tune(), Qt::LeftButton);
    QTest::qWait(60);
    VoiceWindow *v = nullptr;
    for (QWidget *x : w.findChildren<QWidget *>()) if (auto *y = dynamic_cast<VoiceWindow *>(x)) v = y;
    CHECK(v != nullptr);
    if (v) {
        CHECK(v->setBox()->shown() == "Монстр" && v->field("Выше или ниже")->value() == -7 && !v->keepSwitch()->isChecked() && v->onSwitch()->isChecked());
        shot(*v, "Высота-голоса");
        v->field("Выше или ниже")->onChange(-6.5);
        QTest::qWait(30);
        CHECK(now().get<Clip>(a)->voice.changed && now().get<Clip>(a)->voice.tune.pitch == -6.5 && v->setBox()->shown() == "Монстр, изменён" && box("Чей голос")->shown() == "Монстр, изменён");
        undo();
        CHECK(v->field("Выше или ниже")->value() == -7 && v->setBox()->shown() == "Монстр");
        QTest::mouseClick(v->onSwitch(), Qt::LeftButton);
        QTest::qWait(30);
        CHECK(!now().get<Clip>(a)->voice.on && !alters(now().get<Clip>(a)->voice));
        QTest::mouseClick(v->onSwitch(), Qt::LeftButton);
        // Свой набор
        v->field("Покачивание")->onChange(20);
        const auto menu = v->setsMenu();
        CHECK(menu.size() == 2 && !menu[1].enabled);
        menu[0].run();
        QTest::qWait(30);
        CHECK(v->nameDialog() != nullptr);
        if (auto *n = v->nameDialog()) { n->field()->setText("Мой"); n->okButton()->click(); }
        QTest::qWait(30);
        const int own = int(v->setBox()->items().indexOf("Мой"));
        CHECK(own == 11);
        if (own > 0) v->setBox()->onChange(own);
        QTest::qWait(30);
        CHECK(now().get<Clip>(a)->voice.kind == Whose::Own && now().get<Clip>(a)->voice.tune.sway == 20 && v->setBox()->shown() == "Мой" && v->setsMenu()[1].enabled);
        v->close();
    }
    { Project q = now(); changeClips(q, {a}, [](Clip &c) { c.voice = {}; }); w.workspace().edit(q, "Свой"); }

    // Дорожка: место слышно у кусков без своего, у куска появляется «Как у дорожки»
    tab.onPick({SoundPick::Track, {}, track});
    QTest::qWait(40);
    p = open("Где звучит");
    CHECK(p && !p->tile("Как у дорожки"));
    press(p, "Зал");
    shut();
    CHECK(now().get<Track>(track)->place.kind == Place::Hall);
    t.setPicked({});
    t.setPicked({a});
    QTest::qWait(40);
    p = open("Где звучит");
    CHECK(p && p->tiles().size() == 20 && p->tile("Как у дорожки"));
    press(p, "Как у дорожки");
    shut();
    CHECK(now().get<Clip>(a)->place.kind == Place::Auto && box("Где звучит")->shown() == "Как у дорожки");

    // Стык: разрезали, места разные
    { Project q = now(); Track x = *q.get<Track>(track); x.place = {}; q.put(x); cutPiece(q, a, 5 * kFlicks); w.workspace().edit(q, "Разрез"); }
    const Id b = soundsOn(now(), track)[1];
    { Project q = now(); changeClips(q, {a}, [](Clip &c) { c.place.kind = Place::Wall; c.voice.kind = Whose::Robot; }); changeClips(q, {b}, [](Clip &c) { c.place.kind = Place::Church; c.placeJoint = 0; }); w.workspace().edit(q, "Места"); q = withJoint(now(), a, 2 * kFlicks); w.workspace().edit(q, "Длина"); }
    QTest::qWait(60);
    CHECK(jointAt(now(), a) && jointAt(now(), a)->length == 2 * kFlicks);
    std::size_t row = 0;
    for (std::size_t i = 0; i < t.rows().rows.size(); ++i) if (t.rows().rows[i]->track->id == track) row = i;
    const Lane lane = t.lanes()[row];
    const auto at = [&](double s) { return QPoint(qRound(t.shown().x(s)), 24 + lane.y + lane.h / 2); };
    QWidget &view = *t.view();
    whole(w, "Стык");
    QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, at(5));
    QTest::qWait(40);
    CHECK(tab.pick().what == SoundPick::Joint && tab.pick().track == a && tab.title() == "Переход места");
    { auto *l = tab.right()->findChild<QWidget *>("joint"); CHECK(l && dynamic_cast<Label *>(l) && dynamic_cast<Label *>(l)->text() == QStringLiteral("За стеной \u2192 Церковь")); }
    whole(w, "Стык-выбран");
    slide(&view, at(5.5), Qt::NoButton);
    CHECK(view.toolTip().startsWith("За стеной ") && view.toolTip().contains(" %, Церковь ") && view.cursor().shape() == Qt::PointingHandCursor);
    // Тянут правый край: второй едет так же; отпустили — один шаг
    QTest::mousePress(&view, Qt::LeftButton, Qt::NoModifier, at(6));
    for (double s = 6; s > 5.45; s -= .05) slide(&view, at(s));
    QTest::mouseRelease(&view, Qt::LeftButton, Qt::NoModifier, at(5.5));
    QTest::qWait(40);
    CHECK(jointAt(now(), a) && std::abs(jointAt(now(), a)->length - kFlicks) <= kFlicks / 10 && step() == "Длина перехода места");
    if (auto *f = tab.control<NumberField>("Длина")) { f->onChange(.4); QTest::qWait(30); CHECK(jointAt(now(), a)->length == kFlicks * 4 / 10); } else CHECK(false);
    // Delete — резко; ромбик остаётся и тянется обратно
    t.eraseMarked();
    QTest::qWait(40);
    CHECK(jointAt(now(), a) && jointAt(now(), a)->length == 0 && soundsOn(now(), track).size() == 2);
    whole(w, "Стык-резко");
    QTest::mousePress(&view, Qt::LeftButton, Qt::NoModifier, at(5));
    QTest::mouseRelease(&view, Qt::LeftButton, Qt::NoModifier, at(5));
    const QPoint side = at(5) + QPoint(5, 0);
    QTest::mousePress(&view, Qt::LeftButton, Qt::NoModifier, side);
    for (int d = 0; d <= 60; d += 6) slide(&view, side + QPoint(d, 0));
    QTest::mouseRelease(&view, Qt::LeftButton, Qt::NoModifier, side + QPoint(60, 0));
    QTest::qWait(40);
    CHECK(jointAt(now(), a)->length > 0);
    // Щелчок по куску — снова кусок
    QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, at(2));
    QTest::qWait(40);
    CHECK(tab.pick().what == SoundPick::Clips && tab.pick().clips == std::vector<Id>{a});
    // Заперта — строки серые
    { Project q = now(); Track x = *q.get<Track>(track); x.locked = true; q.put(x); w.workspace().edit(q, "Замок"); }
    QTest::qWait(40);
    CHECK(box("Где звучит") && !box("Где звучит")->isEnabled() && !box("Чей голос")->isEnabled());
}

int placesPart(int argc, char **argv) {
    showCrashes();
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    qInstallMessageHandler([](QtMsgType, const QMessageLogContext &, const QString &m) { std::printf("Qt: %s\n", qPrintable(m)); });
    App app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    if (argc > 2) { shots = QString::fromLocal8Bit(argv[2]); QDir().mkpath(shots); }
    QTranslator tr;
    prepareApp(app, tr);
    QTemporaryDir temp;
    CHECK(make(temp.path(), "-f lavfi -i \"aevalsrc='0.3*sin(2*PI*180*t)*gt(sin(2*PI*0.7*t),-0.4)':d=12:s=48000\" голос.wav"));
    engine::Engine engine;
    engine.setFont(theme::fontFiles());
    {
        Settings s(temp.path() + "/set");
        s.set("serviceFolder", temp.path() + "/кэш");
        s.set("windowsNotify", false);
        MainWindow w(engine, s, temp.path() + "/set-data");
        w.open();
        w.resize(1366, 768);
        QTest::qWait(150);
        work(w, temp.path());
        w.hide();
    }
    CHECK(engine.error().empty());
    std::printf("Места и голоса в окне: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
