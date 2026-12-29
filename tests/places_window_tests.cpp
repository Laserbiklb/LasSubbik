// «Где звучит», «Чей голос», «Высота голоса» и переход места в настоящем окне: плитки, правки, отмена, таймлайн.
#include "app.h"
#include "files.h"
#include "mainwindow.h"
#include "montage.h"
#include "scenewindow.h"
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
    CHECK(box("Где звучит") && box("Где звучит")->isEnabled() && box("Где звучит")->shown() == "Как есть" && box("Изменить голос") && box("Изменить голос")->shown() == "Свой");
    // Плитки: «Как у дорожки» нет — у дорожки ничего не выбрано; «Как в сцене…» серая
    PlacePopup *p = open("Где звучит");
    CHECK(p && p->isVisible() && p->tiles().size() == 19 && !p->tile("Как у дорожки") && p->tile("Как в сцене…") && p->tile("Как в сцене…")->isEnabled() && p->tile("Как есть")->on());
    if (!p) return;
    CHECK(tab.hint() == "Наведите — услышите, щёлкните — поставите" && !p->slider(0)->isEnabled() && !p->slider(1)->isVisible());
    // Навели — проект не меняется
    p->tile("Радио")->onOver(true);
    QTest::qWait(30);
    CHECK(now().get<Clip>(a)->place.kind == Place::Auto && step() == "Голос");
    p->tile("Радио")->onOver(false);
    press(p, "Церковь");
    CHECK(now().get<Clip>(a)->place == PlaceUse{Place::Church, 100, 15, 30, nullptr} && step() == "Где звучит" && box("Где звучит")->shown() == "Церковь");
    CHECK(p->tile("Церковь")->on() && p->slider(1)->isVisible() && p->field(1)->accessibleName() == "Далеко");
    shot(*p, "Места-церковь");
    p->field(1)->onChange(70);
    p->field(0)->onChange(80);
    QTest::qWait(30);
    CHECK(now().get<Clip>(a)->place == PlaceUse{Place::Church, 80, 15, 70, nullptr});
    press(p, "Рация");
    CHECK(now().get<Clip>(a)->place == PlaceUse{Place::Walkie, 100, 15, 30, nullptr} && p->field(1)->accessibleName() == "Помехи");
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
    CHECK(now().get<Clip>(a)->voice.kind == Whose::Robot && step() == "Изменить голос" && box("Изменить голос")->shown() == "Робот");
    if (!shots.isEmpty()) p->grab().save(shots + "/Голоса.png");
    shut();
    whole(w, "Окно");
    CHECK(!tab.placePopup() && now().get<Clip>(a)->place.kind == Place::Wall);

    // «Высота голоса»
    p = open("Изменить голос");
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
        CHECK(now().get<Clip>(a)->voice.changed && now().get<Clip>(a)->voice.tune.pitch == -6.5 && v->setBox()->shown() == "Монстр, изменён" && box("Изменить голос")->shown() == "Монстр, изменён");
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
    CHECK(box("Где звучит") && !box("Где звучит")->isEnabled() && !box("Изменить голос")->isEnabled());
}

// «Подогнать под сцену»: видео с эхом и озвучка. Отделяет голос подставной: голос — quiet от всего звука
static void scene(MainWindow &w, const QString &dir, const QString &models) {
    using namespace core;
    const auto now = [&]() -> const Project & { return w.workspace().project(); };
    const auto step = [&] { const auto &x = w.workspace().session().doc.state(); return x.pos ? QString::fromStdString(x.steps[x.pos - 1]->title) : QString(); };
    TimelinePanel &t = *w.timeline();
    SoundTab &tab = w.sound();
    const auto pick = [&](const Id &id) { t.setPicked({}); t.setPicked({id}); QTest::qWait(60); };
    const auto open = [&] {
        if (auto *b = tab.control<ComboBox>("Где звучит")) QTest::mouseClick(b, Qt::LeftButton);
        QTest::qWait(40);
        if (auto *p = tab.placePopup()) if (auto *x = p->tile("Как в сцене…")) QTest::mouseClick(x, Qt::LeftButton);
        QTest::qWait(40);
        return w.sceneWindow();
    };
    std::atomic<int> calls{0};
    std::atomic<float> part{.9f};
    w.splitter = [&]() -> MainWindow::VoiceTool {
        return [&](std::int64_t length, const sound::SplitRead &read, const sound::SplitWrite &write, const std::function<void(double)> &say, std::stop_token, MainWindow::VoiceMade &) {
            ++calls;
            std::vector<float> s(std::size_t(length) * 2);
            if (!read(0, s.data(), int(length))) return false;
            for (float &x : s) x *= part;
            say(1);
            return write(s.data(), int(length));
        };
    };
    Id voice;
    now().each<Clip>([&](const Clip &c) { if (!voice || c.start < now().get<Clip>(voice)->start) voice = c.id; });
    { Project p = now(); Track x = *p.get<Track>(p.get<Clip>(voice)->track); x.locked = false; p.put(x); changeClips(p, {voice}, [](Clip &c) { c.place = {}; c.voice = {}; }); w.workspace().edit(p, "Начало"); }
    pick(voice);
    CHECK(!open());                                        // видео нет — сказано, окна нет
    bool told = false;
    for (const auto &m : w.messages().center().history()) told = told || QString::fromStdU32String(m.title) == "Нет видео со звуком";
    CHECK(told);
    w.importFiles({dir + "/сцена.mp4"});
    Id film;
    CHECK(until([&] { film = {}; now().each<Clip>([&](const Clip &c) { if (c.link) if (const auto x = now().get<Track>(c.track); x->type == int(TrackType::Audio)) film = c.id; }); return bool(film) && w.tasks().list().size() == 0; }));
    QTest::qWait(150);
    pick(voice);
    // Модели ещё нет: меряется как есть, рядом предложено скачать
    SceneWindow *s = open();
    CHECK(s && s->isVisible());
    if (!s) return;
    CHECK(until([&] { return s->applyButton()->isEnabled(); }) && calls == 0 && s->needButton()->isVisible() && s->needButton()->text() == "Скачать, 81 МБ" && s->range().startsWith("сцена.mp4, "));
    std::printf("  без модели: %s\n", s->result().toUtf8().data());
    shot(*s, "Сцена-без-модели");
    {
        const QString d = models + "/bandit-v2";
        QDir().mkpath(d);
        QFile x(d + "/x");
        CHECK(x.open(QIODevice::WriteOnly) && x.write("1") == 1);
        CHECK(writeFile(fromUtf8((d + "/package.json").toStdString()), Json(Json::Object{{"version", w.library().models()[std::size_t(w.library().find("bandit-v2"))].version()}, {"files", Json::Array{Json::Object{{"name", "x"}, {"size", 1}}}}}).dump()) == Error::None);
        w.library().refresh();
    }
    CHECK(until([&] { return calls == 1 && s->applyButton()->isEnabled() && !s->needButton()->isVisible(); }));
    std::printf("  с моделью: %s\n", s->result().toUtf8().data());
    CHECK(s->result().contains(", ") && s->about().startsWith("Выберите кусок"));
    shot(*s, "Сцена");
    // Отрезок двигают: голос уже отделён, второй раз он не отделяется
    const auto from = s->from(), to = s->to();
    SceneStrip *z = s->strip();
    const auto at = [&](double x) { return QPoint(qRound(x * z->width()), 20); };
    QTest::mousePress(z, Qt::LeftButton, Qt::NoModifier, at(z->to()) - QPoint(2, 0));
    slide(z, at(z->to()) + QPoint(20, 0));
    QTest::mouseRelease(z, Qt::LeftButton, Qt::NoModifier, at(z->to()));
    CHECK(s->from() == from && s->to() > to);
    CHECK(until([&] { return s->applyButton()->isEnabled(); }) && calls == 1);
    // Музыка громче голоса — честно сказано
    part = .25f;
    w.player().go(3 * kFlicks, false);
    QTest::mouseClick(s->hereButton(), Qt::LeftButton);
    CHECK(until([&] { return calls == 2 && s->applyButton()->isEnabled() && s->about().startsWith("Музыка здесь громче"); }));
    CHECK(s->from() <= 3 * kFlicks && s->to() > 3 * kFlicks);
    shot(*s, "Сцена-музыка");
    // Послушать: играет, «Было» и «Стало» меняются на ходу, проект прежний
    QTest::mouseClick(s->playButton(), Qt::LeftButton);
    CHECK(until([&] { return w.player().playing(); }, 3000));
    s->which()->setCurrent(0);
    if (s->which()->onChange) s->which()->onChange(0);
    QTest::qWait(60);
    CHECK(w.player().playing() && now().get<Clip>(voice)->place.kind == Place::Auto);
    QTest::mouseClick(s->playButton(), Qt::LeftButton);
    CHECK(until([&] { return !w.player().playing(); }, 3000));
    QTest::mouseClick(s->applyButton(), Qt::LeftButton);
    QTest::qWait(60);
    CHECK(!w.sceneWindow() && now().get<Clip>(voice)->place.kind == Place::Scene && now().get<Clip>(voice)->place.scene && now().get<Clip>(voice)->place.scene->name == "сцена.mp4" && step() == "Где звучит");
    CHECK(tab.control<ComboBox>("Где звучит")->shown() == "Как в сцене");
    // Открыли снова — тот же кусок; озвучку удалили — окно закрылось
    const auto was = now().get<Clip>(voice)->place.scene;
    s = open();
    CHECK(s && s->from() == was->from && s->to() == was->to);
    { Project p = now(); p.erase<Clip>(voice); w.workspace().edit(p, "Удалить"); }
    CHECK(until([&] { return !w.sceneWindow(); }, 3000));
}

// Вручную, настоящая модель: LAS_BANDIT — папка с ней, LAS_SCENE — видео, LAS_VOICE — озвучка
static void realScene(MainWindow &w, const QString &models) {
    using namespace core;
    QDir().mkpath(models + "/bandit-v2");
    Json::Array files;
    for (const char *n : {"bandit_v2_speech.onnx", "README.md"}) {
        const QString from = qEnvironmentVariable("LAS_BANDIT") + "/" + n;
        CHECK(QFile::copy(from, models + "/bandit-v2/" + n));
        files.push_back(Json::Object{{"name", n}, {"size", std::int64_t(QFileInfo(from).size())}});
    }
    CHECK(writeFile(fromUtf8((models + "/bandit-v2/package.json").toStdString()), Json(Json::Object{{"version", w.library().models()[std::size_t(w.library().find("bandit-v2"))].version()}, {"files", files}}).dump()) == Error::None);
    w.library().refresh();
    w.importFiles({qEnvironmentVariable("LAS_VOICE")});
    CHECK(until([&] { return hasSounds(w.workspace().project()) && w.tasks().list().size() == 0; }));
    Id voice;
    w.workspace().project().each<Clip>([&](const Clip &c) { voice = c.id; });
    w.importFiles({qEnvironmentVariable("LAS_SCENE")});
    CHECK(until([&] { int n = 0; w.workspace().project().each<Clip>([&](const Clip &) { ++n; }); return n >= 3 && w.tasks().list().size() == 0; }));
    w.player().go(4 * kFlicks, false);
    QElapsedTimer t;
    t.start();
    w.fitScene({SoundPick::Clips, {voice}, {}});
    SceneWindow *s = w.sceneWindow();
    CHECK(s && until([&] { return s->applyButton()->isEnabled() || !s->result().contains(u'\u2026'); }, 80000));
    if (!s) return;
    std::printf("  %s; %s; %.1f с; «%s»\n", s->range().toUtf8().data(), s->result().toUtf8().data(), double(t.elapsed()) / 1000, s->about().left(24).toUtf8().data());
    t.restart();
    if (s->onSpan) s->onSpan();
    QTest::qWait(1);
    CHECK(until([&] { return s->applyButton()->isEnabled(); }));
    s->applyButton()->click();                             // ещё меряется: применится, как только будет готово
    CHECK(until([&] { return !w.sceneWindow(); }));
    if (const auto z = w.workspace().project().get<Clip>(voice)->place.scene) std::printf("  эхо %.2f с, доля %.2f, усиление %+.1f дБ, полосы %+.0f %+.0f %+.0f %+.0f %+.0f %+.0f %+.0f %+.0f\n", z->room, z->wet, z->gain, z->tone[0], z->tone[1], z->tone[2], z->tone[3], z->tone[4], z->tone[5], z->tone[6], z->tone[7]);
    else CHECK(false);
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
    CHECK(make(temp.path(), "-f lavfi -i testsrc=s=320x180:r=25:d=10 -f lavfi -i \"aevalsrc='0.1*(sin(2*PI*230*t)+0.4*sin(2*PI*690*t)+0.2*sin(2*PI*1600*t))*gt(sin(2*PI*0.8*t),-0.3)':d=10:s=48000,aecho=0.8:0.7:60|130|210:0.5|0.35|0.2\" -c:v libopenh264 -b:v 500k -pix_fmt yuv420p -c:a aac сцена.mp4"));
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
        if (!qEnvironmentVariable("LAS_SCENE").isEmpty()) realScene(w, temp.path() + "/модели");
        else work(w, temp.path()), scene(w, temp.path(), temp.path() + "/модели");
        w.hide();
    }
    CHECK(engine.error().empty());
    std::printf("Места и голоса в окне: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
