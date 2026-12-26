// «Чистка кадра» в окне: новая маска, список, панель, правка мышью, карандаш, углы и сетка, ключи, меню.
#include "app.h"
#include "captionwork.h"
#include "files.h"
#include "mainwindow.h"
#include "keyrules.h"
#include "mask.h"
#include "theme.h"
#include <QDir>
#include <QElapsedTimer>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <cmath>
#include <cstdio>

extern void showCrashes();
static int failed = 0, total = 0;
#define CHECK(x) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)

static QString shots;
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
static QImage engineShot(EngineView &v) {
    auto got = std::make_shared<QImage>();
    auto done = std::make_shared<std::atomic<bool>>(false);
    v.engine().capture(v.hwnd(), [=](int width, int height, std::vector<UINT> dots) { *got = QImage(reinterpret_cast<const uchar *>(dots.data()), width, height, width * 4, QImage::Format_RGB32).copy(); *done = true; });
    CHECK(until([&] { return done->load(); }));
    return *got;
}
static void saveWhole(MainWindow &w, const char *name) {
    if (shots.isEmpty()) return;
    QImage all = w.grab().toImage();
    QPainter p(&all);
    for (EngineView *v : {w.preview(), w.timeline()->view()}) {
        QImage i = engineShot(*v);
        i.setDevicePixelRatio(v->devicePixelRatioF());
        p.drawImage(v->mapTo(&w, QPoint()), i);
    }
    p.end();
    all.save(shots + "/" + name + ".png");
}

static void work(MainWindow &w, Settings &s, const QString &dir) {
    using namespace core;
    Player &pl = w.player();
    const auto now = [&]() -> const Project & { return w.workspace().project(); };
    const auto &doc = w.workspace().session().doc;
    const auto title = [&] { const auto &x = doc.state(); return x.pos ? QString::fromStdString(x.steps[x.pos - 1]->title) : QString(); };
    const auto masks = [&] { std::vector<std::shared_ptr<const Mask>> r; now().each<Mask>([&](const Mask &d) { r.push_back(now().get<Mask>(d.id)); }); return r; };
    const auto toasts = [&] { QStringList r; for (const auto &m : w.messages().center().history()) r << QString::fromStdU32String(m.title); return r; };
    // Точка кадра в долях — в окне просмотра
    const auto spot = [&](double x, double y) { const Rect f = pl.frameRect(); const double k = w.preview()->devicePixelRatioF(); return QPoint(qRound((f.x + x * f.w) / k), qRound((f.y + y * f.h) / k)); };
    const auto send = [&](QEvent::Type t, QPoint at, Qt::MouseButton b = Qt::LeftButton, Qt::KeyboardModifiers k = {}) {
        QMouseEvent e(t, QPointF(at), w.preview()->mapToGlobal(QPointF(at)), t == QEvent::MouseMove ? Qt::NoButton : b, t == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::MouseButtons(b), k);
        QApplication::sendEvent(w.preview(), &e);
    };
    const auto over = [&](QPoint at) { QMouseEvent e(QEvent::MouseMove, QPointF(at), w.preview()->mapToGlobal(QPointF(at)), Qt::NoButton, Qt::NoButton, {}); QApplication::sendEvent(w.preview(), &e); };
    const auto drag = [&](QPoint a, QPoint b, Qt::KeyboardModifiers k = {}) { send(QEvent::MouseButtonPress, a, Qt::LeftButton, k); for (int i = 1; i <= 10; ++i) send(QEvent::MouseMove, a + (b - a) * i / 10, Qt::LeftButton, k); send(QEvent::MouseButtonRelease, b, Qt::LeftButton, k); QTest::qWait(20); };
    const auto grips = [&] { return std::get<engine::PreviewScene>(w.preview()->scene()).grips; };
    const auto fire = [&](const char *id) { w.commands().trigger(QString::fromLatin1(id)); QTest::qWait(20); };

    const auto key = [&](unsigned vk, bool alt = false) { Key k; k.vk = int(vk); k.alt = alt; return w.keys().first(k, false); };
    const auto button = [&](const char *text) -> QAbstractButton * {
        for (auto *b : w.findChildren<QAbstractButton *>()) if (b->isVisible() && b->text() == QString::fromUtf8(text)) return b;
        return nullptr;
    };
    const auto push = [&](const char *text) { auto *b = button(text); CHECK(b && b->isEnabled()); if (b) b->click(); QTest::qWait(20); };
    const auto field = [&](const char *name, double v) {
        for (auto *x : w.findChildren<QWidget *>()) if (auto *f = dynamic_cast<NumberField *>(x); f && f->isVisible() && f->accessibleName() == QString::fromUtf8(name)) { f->setFocus(); f->setText(QString::number(v)); QTest::keyClick(f, Qt::Key_Return); QTest::qWait(20); return; }
        CHECK(!"поле есть");
    };
    w.setTab(Tab::Clean);
    CleanTab &tab = w.clean();
    // Пустой проект: сначала видео
    tab.shapeButton(MaskForm::Rect)->click();
    CHECK(!tab.drawing() && toasts().contains("Сначала добавьте видео."));
    w.importFiles({dir + "/видео.mp4"});
    CHECK(until([&] { return !w.importing() && now().table(Kind::Clip).size() == 2; }));
    w.setTab(Tab::Clean);
    pl.go(kFlicks, false);
    QTest::qWait(150);
    CHECK(tab.list()->rows().empty() && w.hintBar()->shown().startsWith("Выберите фигуру"));
    const auto step0 = doc.state().pos;

    // Рисование: панель объясняет, Esc и второе нажатие отменяют, щелчок ничего не создаёт
    tab.shapeButton(MaskForm::Rect)->click();
    CHECK(tab.drawing() == MaskForm::Rect && button("Отмена"));
    over(spot(.5, .5));
    CHECK(w.preview()->cursor().shape() == Qt::CrossCursor);
    CHECK(w.cancelMouse() && !tab.drawing());
    tab.shapeButton(MaskForm::Rect)->click();
    tab.shapeButton(MaskForm::Rect)->click();
    CHECK(!tab.drawing());
    tab.shapeButton(MaskForm::Rect)->click();
    drag(spot(.5, .5), spot(.5, .5));
    CHECK(tab.drawing() && masks().empty());
    send(QEvent::MouseButtonPress, spot(.3, .3));
    send(QEvent::MouseMove, spot(.5, .5));
    CHECK(grips() && grips()->draft.closed && grips()->draft.line.size() == 4);
    QTest::qWait(60);
    saveWhole(w, "Чистка-рисование");
    send(QEvent::MouseButtonRelease, spot(.5, .5));
    QTest::qWait(30);
    CHECK(doc.state().pos == step0 + 1 && title() == "Новая маска" && masks().size() == 1 && !tab.drawing());
    if (masks().empty()) return;
    const Id one = masks()[0]->id;
    const auto look = [&](const Id &id) { return lookOf(*now().get<Mask>(id)); };
    const auto box = [&](const Id &id) { return maskBox(*now().get<Mask>(id), look(id), pl.place(), now().settings()->width, now().settings()->height); };
    const auto at = [&](double x, double y) { const auto z = now().settings(); return spot(x / z->width, y / z->height); };
    CHECK(std::abs(look(one).middle.x - .4) < .004 && std::abs(look(one).size.y - .2) < .006 && look(one).way == MaskWay::Blur && masks()[0]->start == kFlicks);
    CHECK(w.timeline()->picked() == Picked{one} && w.hintBar()->shown().startsWith("Маска создана"));
    CHECK(tab.list()->rows().size() == 1 && tab.list()->rows()[0].name == "Размытие" && grips() && grips()->handles);
    CHECK(until([&] { return tab.smalls() == 1; }));
    saveWhole(w, "Чистка-маска");

    // Контур: точки, Backspace, Enter; двойной щелчок
    tab.shapeButton(MaskForm::Poly)->click();
    CHECK(w.hintBar()->shown().startsWith("Точка — щелчок") || until([&] { return w.hintBar()->shown().startsWith("Точка — щелчок"); }));
    const auto tap = [&](QPoint p) { send(QEvent::MouseButtonPress, p); send(QEvent::MouseButtonRelease, p); };
    tap(spot(.6, .6)); tap(spot(.8, .6)); tap(spot(.8, .85)); tap(spot(.9, .9));
    CHECK(key(VK_BACK));
    over(spot(.65, .8));
    CHECK(grips() && grips()->draft.dots.size() == 3 && grips()->draft.next);
    QTest::qWait(60);
    saveWhole(w, "Чистка-контур");
    CHECK(key(VK_RETURN) && masks().size() == 2 && title() == "Новая маска");
    Id poly;
    for (const auto &m : masks()) if (!(m->id == one)) poly = m->id;
    if (!poly) return;
    CHECK(look(poly).form == MaskForm::Poly && look(poly).points.size() == 3);
    // Две точки — ничего не создано
    tab.shapeButton(MaskForm::Poly)->click();
    tap(spot(.1, .1)); tap(spot(.2, .1));
    CHECK(key(VK_RETURN) && masks().size() == 2 && !tab.drawing());

    // Выбор мышью, перенос, размер, поворот, перспектива
    const auto middle = [&](const Id &id) { const MaskBox b = box(id); return at(b.cx, b.cy); };
    tap(middle(one));
    CHECK(w.timeline()->picked() == Picked{one});
    const MaskBox b0 = box(one);
    over(middle(one));
    CHECK(w.preview()->cursor().shape() == Qt::SizeAllCursor);
    drag(middle(one), middle(one) + QPoint(40, 20));
    CHECK(title() == "Перенос маски" && box(one).cx > b0.cx + 5 && std::abs(box(one).w - b0.w) < .01);
    const MaskBox b1 = box(one);
    drag(at(b1.at[2].x, b1.at[2].y), at(b1.at[2].x, b1.at[2].y) + QPoint(30, 20));
    CHECK(title() == "Размер маски" && box(one).w > b1.w + 5 && std::abs(box(one).at[0].x - b1.at[0].x) < .5);
    {
        const MaskBox b = box(one);
        const QPoint top = at((b.at[0].x + b.at[1].x) / 2, b.at[0].y) - QPoint(0, 26);
        drag(top, top + QPoint(60, 20));
        CHECK(title() == "Поворот маски" && std::abs(box(one).turn) > 5);
        fire("undo");
    }
    {
        const MaskBox b = box(one);
        const QPoint c = at(b.at[1].x, b.at[1].y);
        drag(c, c + QPoint(20, -15), Qt::ControlModifier);
        CHECK(title() == "Перспектива маски" && look(one).corners);
        fire("undo");
        CHECK(!look(one).corners);
    }
    // Esc возвращает
    send(QEvent::MouseButtonPress, middle(one));
    send(QEvent::MouseMove, middle(one) + QPoint(30, 0));
    const auto held = doc.state().pos;
    CHECK(w.cancelMouse() && doc.state().pos == held);
    send(QEvent::MouseButtonRelease, middle(one));
    // Alt + стрелки: зажатая — один шаг
    CHECK(key(VK_RIGHT, true) && title() == "Перенос маски");
    // Панель
    field("Сила", 60);
    CHECK(look(one).strength == 60 && title() == "Сила размытия");
    field("Мягкий край", 12);
    CHECK(look(one).soft == 12 && title() == "Мягкий край");
    {
        Segmented *ways = nullptr;
        for (auto *x : w.findChildren<QWidget *>()) if (auto *g = dynamic_cast<Segmented *>(x); g && g->isVisible() && g->accessibleName() == "Способ") ways = g;
        CHECK(ways != nullptr);
        if (ways) ways->onChange(2);
        QTest::qWait(20);
        CHECK(look(one).way == MaskWay::Color && title() == "Чем закрыть" && button("Взять с видео"));
        const auto pos = doc.state().pos;
        push("Взять с видео");
        tap(spot(.05, .05));
        CHECK(until([&] { return doc.state().pos == pos + 1; }) && title() == "Цвет маски" && look(one).color != "#000000");
    }
    QTest::qWait(60);
    saveWhole(w, "Чистка-цвет");
    // Несколько масок: сила обеим
    tab.list()->onPick(poly, true);
    CHECK(tab.masks().size() == 2);
    field("Мягкий край", 5);
    CHECK(look(one).soft == 5 && look(poly).soft == 5);
    QTest::qWait(60);
    saveWhole(w, "Чистка-две");
    tab.list()->onPick(one, false);

    // Карандаш: след, правая кнопка стирает, вне маски — плашка
    push("Карандаш");
    CHECK(w.maskPen() == CleanTab::Pen::Pencil && button("Карандаш"));
    over(middle(one));
    CHECK(w.preview()->cursor().shape() == Qt::BlankCursor && grips() && grips()->brush);
    const QPoint side = middle(one) + QPoint(60, 0);
    send(QEvent::MouseButtonPress, middle(one));
    for (int i = 1; i <= 8; ++i) send(QEvent::MouseMove, middle(one) + (side - middle(one)) * i / 8);
    CHECK(grips() && grips()->brush && grips()->brush->trail.size() > 2);
    QTest::qWait(60);
    saveWhole(w, "Чистка-карандаш");
    send(QEvent::MouseButtonRelease, side);
    CHECK(title() == "Карандаш маски" && look(one).strokes.size() == 1 && !look(one).strokes[0].cut);
    send(QEvent::MouseButtonPress, middle(one), Qt::RightButton);
    { QMouseEvent e(QEvent::MouseMove, QPointF(middle(one) + QPoint(20, 0)), w.preview()->mapToGlobal(QPointF(middle(one) + QPoint(20, 0))), Qt::NoButton, Qt::RightButton, {}); QApplication::sendEvent(w.preview(), &e); }
    send(QEvent::MouseButtonRelease, middle(one) + QPoint(20, 0), Qt::RightButton);
    CHECK(title() == "Ластик маски" && look(one).strokes.size() == 2 && look(one).strokes[1].cut);
    CHECK(w.cancelMouse() && w.maskPen() == CleanTab::Pen::None);

    // Сетка: точка тянется, Alt+щелчок добавляет линии, Enter закрывает
    w.timeline()->setPicked(w.timeline()->unit(poly));
    if (!button("Сетка")) push("Углы и поворот");
    push("Сетка");
    CHECK(w.maskPull() == CleanTab::Pull::Mesh && grips() && grips()->pins.size() == 16 && w.formBar() && w.formBar()->isVisible());
    QTest::qWait(60);
    saveWhole(w, "Чистка-сетка");
    if (grips() && grips()->pins.size() == 16) {
        const Spot pin = grips()->pins[5];
        drag(at(pin.x, pin.y), at(pin.x, pin.y) + QPoint(8, 6));
        CHECK(title() == "Деформация маски" && look(poly).mesh.bent());
        const MaskBox b = box(poly);
        send(QEvent::MouseButtonPress, at(b.at[0].x + b.w * .45, b.at[0].y + b.h * .55), Qt::LeftButton, Qt::AltModifier);
        send(QEvent::MouseButtonRelease, at(b.at[0].x + b.w * .45, b.at[0].y + b.h * .55));
        CHECK(title() == "Сетка маски: новая линия" && look(poly).mesh.cols() == 7);
    }
    CHECK(key(VK_RETURN) && w.maskPull() == CleanTab::Pull::None && !w.formBar()->isVisible());
    push("Вернуть ровную");
    CHECK(look(poly).mesh == Mesh() && title() == "Ровная форма");
    field("Поворот", 30);
    CHECK(std::abs(box(poly).turn - 30) < .01 && title() == "Поворот маски");

    // Ключи: «Профи» выключен — раздела нет, у маски с ключами он есть
    CHECK(!button("Ключ здесь"));
    s.set("pro", true);
    QTest::qWait(30);
    if (!button("Ключ здесь")) push("Ключи");
    push("Ключ здесь");
    CHECK(!now().get<Mask>(poly)->keys.empty() && title() == "Ключ");
    pl.go(kFlicks * 2, false);
    QTest::qWait(60);
    drag(middle(poly), middle(poly) + QPoint(-50, -30));
    CHECK(keyFrames(now(), *now().get<Mask>(poly)).size() == 2);
    QTest::qWait(60);
    saveWhole(w, "Чистка-ключи");
    s.set("pro", false);
    QTest::qWait(30);
    CHECK(button("Ключ здесь"));
    push("Убрать все");
    CHECK(now().get<Mask>(poly)->keys.empty() && title() == "Убрать все ключи");

    // Меню на видео: дублировать — над оригиналом на то же время; удалить
    CHECK(pl.frameMouse.menu(QPointF(middle(poly)) * w.preview()->devicePixelRatioF(), w.preview()->mapToGlobal(middle(poly))));
    QTest::qWait(60);
    Menu *menu = nullptr;
    for (auto *m : w.findChildren<Menu *>()) if (m->isVisible()) menu = m;
    CHECK(menu != nullptr);
    if (menu) {
        QStringList names;
        for (const MenuItem &i : menu->items()) if (!i.line) names << i.text;
        CHECK(names == QStringList({"Чем закрыть", "Привязать к маске", "Прочитать текст в рамке…", "Тянуть сетку", "Дублировать", "Удалить"}));
        for (const MenuItem &i : menu->items()) if (i.text == "Дублировать") { const auto run = i.run; menu->close(); run(); break; }
    }
    CHECK(masks().size() == 3 && title() == "Дублирование");
    fire("delete");
    CHECK(masks().size() == 2);
    // Другая вкладка маски не трогает
    w.setTab(Tab::Subs);
    CHECK(!grips() || (!grips()->handles && grips()->more.empty()));
    w.setTab(Tab::Clean);
    while (doc.canUndo()) w.commands().trigger("undo");
    CHECK(masks().empty() && tab.list()->rows().empty());
}

int cleanPart(int argc, char **argv) {
    showCrashes();
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    qInstallMessageHandler([](QtMsgType, const QMessageLogContext &, const QString &m) { std::printf("Qt: %s\n", qPrintable(m)); });
    App app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    if (argc > 2) { shots = QString::fromLocal8Bit(argv[2]); QDir().mkpath(shots); }
    QTranslator tr;
    prepareApp(app, tr);
    QTemporaryDir temp;
    const QString dir = temp.path();
    CHECK(make(dir, "-f lavfi -i testsrc2=s=640x360:r=25 -f lavfi -i sine=440:r=48000 -t 4 -c:v libopenh264 -g 25 -b:v 2M -c:a aac видео.mp4"));
    engine::Engine engine;
    engine.setFont(theme::fontFiles());
    {
        Settings s(dir + "/set");
        s.set("serviceFolder", dir + "/кэш");
        MainWindow w(engine, s, dir + "/set-data");
        w.open();
        w.resize(1366, 768);
        QTest::qWait(150);
        work(w, s, dir);
        w.hide();
    }
    CHECK(engine.error().empty());
    std::printf("«Чистка кадра» в окне: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
