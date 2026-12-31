// «Чистка кадра» в окне: новая маска, список, панель, правка мышью, карандаш, углы и сетка, ключи, меню.
#include "app.h"
#include "captionwork.h"
#include "files.h"
#include "mainwindow.h"
#include "keyrules.h"
#include "mask.h"
#include "lead.h"
#include "drawing.h"
#include "decor.h"
#include "theme.h"
#include <QDir>
#include <QElapsedTimer>
#include <QProcess>
#include <QScrollArea>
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

static void work(MainWindow &w, Settings &, const QString &dir) {
    using namespace core;
    Player &pl = w.player();
    const auto now = [&]() -> const Project & { return w.workspace().project(); };
    const auto &doc = w.workspace().session().doc;
    const auto title = [&] { const auto &x = doc.state(); return x.pos ? QString::fromStdString(x.steps[x.pos - 1]->title) : QString(); };
    const auto masks = [&] { std::vector<std::shared_ptr<const Mask>> r; now().each<Mask>([&](const Mask &d) { r.push_back(now().get<Mask>(d.id)); }); return r; };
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
    CHECK(!tab.shapeButton(MaskForm::Rect)->isEnabled());
    tab.shapeButton(MaskForm::Rect)->click();
    CHECK(!tab.drawing());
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
        for (auto *x : w.findChildren<QWidget *>()) if (auto *g = dynamic_cast<Segmented *>(x); g && g->isVisible() && g->accessibleName() == "Что сделать") ways = g;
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
    {   // штрих виден сразу, ещё до того как отпустили; в проекте его пока нет
        const auto live = w.penShown().get<Mask>(one);
        CHECK(grips() && grips()->brush && grips()->brush->trail.empty() && live && lookOf(*live).strokes.size() == 1 && look(one).strokes.empty());
    }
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
    const auto shape = [&](const QString &text) {             // «Форма» — в меню по правой кнопке
        const QPoint on = middle(poly);
        if (!pl.frameMouse.menu(QPointF(on) * w.preview()->devicePixelRatioF(), w.preview()->mapToGlobal(on))) return false;
        QTest::qWait(60);
        Menu *m = nullptr;
        for (auto *x : w.findChildren<Menu *>()) if (x->isVisible()) m = x;
        if (!m) return false;
        std::function<void()> run;
        for (const MenuItem &i : m->items()) if (i.text == "Форма") for (const MenuItem &z : i.sub()) if (z.text == text && z.enabled) run = z.run;
        m->close();
        QTest::qWait(30);
        if (run) run();
        return bool(run);
    };
    CHECK(!button("Сетка") && shape("Изогнуть"));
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
        CHECK(grips() && grips()->knots.size() == grips()->pins.size() && grips()->knots[0] && !grips()->knots[1]);
        // Угол — за рамку; двойной щелчок — новая точка
        const Spot corner = grips()->pins[0];
        drag(at(corner.x, corner.y), at(corner.x, corner.y) - QPoint(30, 22));
        CHECK(spills(look(poly).mesh) && look(poly).mesh.point(0).x < -.02 && title() == "Деформация маски");
        const Spot free = onMask(box(poly), look(poly).mesh, .75, .8);
        send(QEvent::MouseButtonPress, at(free.x, free.y), Qt::LeftButton);
        send(QEvent::MouseButtonRelease, at(free.x, free.y));
        send(QEvent::MouseButtonDblClick, at(free.x, free.y), Qt::LeftButton);
        send(QEvent::MouseButtonRelease, at(free.x, free.y));
        CHECK(look(poly).mesh.cols() == 10 && title() == "Сетка маски: новая линия" && !w.previewFull());
        saveWhole(w, "Чистка-сетка-за-рамкой");
        // Прямо по мелкой ручке — тоже новая точка, по узлу — ничего
        for (const bool knot : {false, true}) {
            const auto marks = grips();
            const std::size_t i = std::size_t((knot ? 3 : 1) * (look(poly).mesh.cols() + 1));        // внутри листа: на его краю щелчок мог бы пройти мимо
            CHECK(i < marks->pins.size() && bool(marks->knots[i]) == knot);
            if (i >= marks->pins.size()) break;
            const Spot q = marks->pins[i];
            const Mesh was = look(poly).mesh;
            for (const auto e : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease, QEvent::MouseButtonDblClick, QEvent::MouseButtonRelease}) send(e, at(q.x, q.y), Qt::LeftButton);
            CHECK(knot ? look(poly).mesh == was : look(poly).mesh.off.size() > was.off.size());
        }
    }
    CHECK(key(VK_RETURN) && w.maskPull() == CleanTab::Pull::None && !w.formBar()->isVisible());
    CHECK(shape("Сделать ровной"));
    CHECK(look(poly).mesh == Mesh() && title() == "Ровная форма");
    CHECK(!button("Поворот") && !button("Движение по точкам"));      // поворот — ручкой на видео, точки — на таймлайне

    fire("key.add");
    CHECK(!now().get<Mask>(poly)->keys.empty() && title() == "Точка движения");
    pl.go(kFlicks * 2, false);
    QTest::qWait(60);
    drag(middle(poly), middle(poly) + QPoint(-20, -10));
    CHECK(keyFrames(now(), *now().get<Mask>(poly)).size() == 1);       // запись ключей выключена — сдвинулся тот, что есть
    fire("autokey");
    drag(middle(poly), middle(poly) + QPoint(-30, -20));
    fire("autokey");
    CHECK(keyFrames(now(), *now().get<Mask>(poly)).size() == 2);
    QTest::qWait(60);
    saveWhole(w, "Чистка-ключи");
    {   // «Убрать все точки» — в меню ромбика
        TimelinePanel &tl = *w.timeline();
        const auto m = now().get<Mask>(poly);
        int row = -1;
        for (int i = 0; i < int(tl.rows().rows.size()); ++i) if (tl.rows().rows[std::size_t(i)]->track->id == m->track) row = i;
        const Lane lane = tl.lanes()[std::size_t(qMax(0, row))];
        const auto items = tl.keyMenu(QPointF(tl.shown().x(double(m->start + keyFrames(now(), *m)[0]) / double(kFlicks)), 24 + lane.y + lane.h - 8));
        CHECK(!items.isEmpty() && items.last().text == "Убрать все точки");
        if (!items.isEmpty()) items.last().run();
    }
    CHECK(now().get<Mask>(poly)->keys.empty() && title() == "Убрать все точки");

    {   // Настройки маски — другой: без формы и вместе с ней
        Id other;
        now().each<Mask>([&](const Mask &m) { if (!(m.id == poly)) other = m.id; });
        CHECK(other && w.timeline()->presets(poly).size() == 2 && !w.timeline()->presets(other)[1].enabled);
        { Project x = now(); changeMask(x, poly, [](MaskLook &l) { l.way = MaskWay::Color; l.color = "#12ab34"; l.soft = 9; }); w.workspace().edit(std::move(x), "Проба"); }
        w.timeline()->presets(poly)[0].run();
        const MaskLook from = look(poly), was = look(other);
        const Spot centre = was.middle;
        for (const int answer : {0, 2, 1}) {                   // «Отмена», «Только настройки», «Вместе с формой»
            const auto steps = title();
            w.timeline()->presets(other)[1].run();
            QTest::qWait(60);
            Question *q = nullptr;
            for (QWidget *x : w.findChildren<QWidget *>()) if (auto *k = dynamic_cast<Question *>(x); k && k->isVisible()) q = k;
            CHECK(q && q->title() == "Поменять и форму маски?" && q->buttons().size() == 3);
            if (!q) break;
            if (!answer) { if (!shots.isEmpty()) q->grab().save(shots + "/маска_форма.png"); }
            q->buttons()[answer]->click();
            QTest::qWait(60);
            const MaskLook n = look(other);
            if (!answer) CHECK(n == was && title() == steps);
            else CHECK(n.way == MaskWay::Color && n.color == "#12ab34" && n.soft == 9 && n.middle == centre && sameShape(n, from) == (answer == 1) && title() == "Вставить настройки");
            if (answer == 2) CHECK(n.form == was.form && n.size == was.size && n.points == was.points);
        }
        fire("undo"); fire("undo"); fire("undo");
        CHECK(look(other) == was);
    }

    // Меню на видео: дублировать — над оригиналом на то же время; удалить
    CHECK(pl.frameMouse.menu(QPointF(middle(poly)) * w.preview()->devicePixelRatioF(), w.preview()->mapToGlobal(middle(poly))));
    QTest::qWait(60);
    Menu *menu = nullptr;
    for (auto *m : w.findChildren<Menu *>()) if (m->isVisible()) menu = m;
    CHECK(menu != nullptr);
    if (menu) {
        QStringList names;
        for (const MenuItem &i : menu->items()) if (!i.line) names << i.text;
        CHECK(names == QStringList({"Чем закрыть", "Ехать за маской", "Прочитать текст в рамке…", "Форма", "Скопировать настройки", "Вставить настройки", "Дублировать", "На весь ролик", "Удалить"}));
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

// «Привязать к маске»: меню, панели, перенос привязанного мышью
static void attach(MainWindow &w, Settings &) {
    using namespace core;
    Player &pl = w.player();
    const auto now = [&]() -> const Project & { return w.workspace().project(); };
    const auto &doc = w.workspace().session().doc;
    const auto title = [&] { const auto &x = doc.state(); return x.pos ? QString::fromStdString(x.steps[x.pos - 1]->title) : QString(); };
    const auto step = [&](const QString &name, const std::function<void(Project &)> &f) { Project p = now(); f(p); w.workspace().edit(std::move(p), name); QTest::qWait(20); };
    const auto at = [&](const Spot &q) { const Rect f = pl.frameRect(); const auto z = now().settings(); const double k = w.preview()->devicePixelRatioF(); return QPoint(qRound((f.x + q.x / z->width * f.w) / k), qRound((f.y + q.y / z->height * f.h) / k)); };
    const auto dots = [&](double screen) { return screen * w.preview()->devicePixelRatioF() * now().settings()->width / pl.frameRect().w; };
    const auto send = [&](QEvent::Type t, QPoint p) {
        QMouseEvent e(t, QPointF(p), w.preview()->mapToGlobal(QPointF(p)), t == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, t == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::MouseButtons(Qt::LeftButton), {});
        QApplication::sendEvent(w.preview(), &e);
    };
    const auto drag = [&](QPoint a, QPoint b) { send(QEvent::MouseButtonPress, a); for (int i = 1; i <= 10; ++i) send(QEvent::MouseMove, a + (b - a) * i / 10); send(QEvent::MouseButtonRelease, b); QTest::qWait(30); };
    const auto item = [](const QList<MenuItem> &l, const char *text) { for (const MenuItem &i : l) if (i.text.startsWith(QString::fromUtf8(text)) && i.enabled) return i; std::printf("нет пункта: %s\n", text); return MenuItem(); };
    const auto run = [&](const MenuItem &i) { CHECK(i.run); if (i.run) i.run(); QTest::qWait(30); };
    const auto button = [&](const char *text) -> QAbstractButton * { for (auto *b : w.findChildren<QAbstractButton *>()) if (b->isVisible() && b->text() == QString::fromUtf8(text)) return b; return nullptr; };
    const auto grips = [&] { return std::get<engine::PreviewScene>(w.preview()->scene()).grips; };

    CHECK(now().table(Kind::Clip).size() || (w.commands().trigger("redo"), now().table(Kind::Clip).size()));
    pl.go(kFlicks, false);
    // Без масок ехать не за кем
    const double W = now().settings()->width, H = now().settings()->height;
    Id cue, ink, mask, second;
    step("Готовим", [&](Project &p) {
        Cue c; c.id = cue = Id::make(); c.track = addTrack(p, TrackType::Subs, "Субтитры", true); c.end = 4 * kFlicks; c.text = "Едет за маской"; p.put(c);
        ink = addStrokes(p, {{"#ff0000", 12, false, false, 0, {{.2, .3, 1}, {.3, .35, 1}}}}, {}, kFlicks).drawing;
    });
    w.setTab(Tab::Subs);
    w.timeline()->setPicked({cue});
    QList<MenuItem> sub = w.bindMenu().sub();
    CHECK(sub.size() == 2 && !sub[1].enabled && sub[1].text == "Нет масок, за которыми можно ехать");
    step("Маски", [&](Project &p) {
        mask = addMask(p, {MaskForm::Rect, {.4, .4}, {.6, .6}, {}}, 0);
        second = addMask(p, {MaskForm::Rect, {.7, .2}, {.8, .3}, {}}, 0);
        for (const Id &id : {mask, second}) { Mask m = *p.get<Mask>(id); m.start = 0; m.end = 4 * kFlicks; p.put(m); }
        changeMask(p, second, [](MaskLook &l) { l.way = MaskWay::Color; });
        placeMask(p, mask, "place", {{.5, .5}, {}}, 0, true);
        placeMask(p, mask, "place", {{.6, .4}, {}}, 2 * kFlicks, true);
        placeMask(p, mask, "size", {{.2, .2}, {}}, 0, true);
        placeMask(p, mask, "size", {{.3, .3}, {}}, 2 * kFlicks, true);
        placeMask(p, mask, "turn", {{0}, {}}, 0, true);
        placeMask(p, mask, "turn", {{20}, {}}, 2 * kFlicks, true);
    });
    // Меню: список масок, привязка с кадра под курсором, повторный выбор ничего не сбрасывает
    pl.go(0, false);
    sub = w.bindMenu().sub();
    CHECK(sub.size() == 3 && sub[0].text == "Маски" && !sub[0].enabled);
    run(item(sub, "Размытие, 00:00"));
    CHECK(title() == "Ехать за маской" && bindOf(now(), cue).mask == mask && w.hintBar()->shown().startsWith("Готово: теперь объект"));
    sub = w.bindMenu().sub();
    CHECK(item(sub, "Размытие").checked && item(sub, "Место").checked && item(sub, "Перспективу").checked && item(sub, "Не ехать за маской").run);
    const auto pos = doc.state().pos;
    run(item(sub, "Размытие"));
    CHECK(doc.state().pos == pos);
    // Рамка видна там, куда увела маска; мышь тянет там же
    pl.go(2 * kFlicks, false);
    QTest::qWait(60);
    const auto shown = [&] { for (auto &x : letters::shownAt(now(), letters::cuesAt(now(), pl.place()), pl.place(), *letters::systemFonts())) if (x.cue->id == cue) return letters::captionBox(x, int(W), int(H), *letters::systemFonts()); return FrameBox(); };
    const FrameBox a = shown();
    CHECK(std::abs(a.turn - 20) < .1);
    drag(at({a.cx, a.cy}), at({a.cx, a.cy}) + QPoint(40, -24));
    const FrameBox b = shown();
    CHECK(title() == "Перенос текста" || title().startsWith("Перенос"));
    CHECK(std::abs(b.cx - a.cx - dots(40)) < 2 && std::abs(b.cy - a.cy + dots(24)) < 2 && std::abs(b.turn - 20) < .1);
    CHECK(grips() && grips()->handles && std::abs(grips()->box.cx - b.cx) < 1 && !grips()->lineX);
    QTest::qWait(80);
    saveWhole(w, "Привязка-надпись");
    // Строка «Ехать за маской»
    w.setTab(Tab::Subs);
    QTest::qWait(30);
    BindBox *box = w.look()->binding();
    CHECK(box && box->isVisible() && box->full() && box->mask()->shown() == "Размытие, 00:00" && box->part(1)->isChecked());
    if (box) {
        for (QWidget *x = box->parentWidget(); x; x = x->parentWidget()) if (auto *area = qobject_cast<QScrollArea *>(x)) area->ensureWidgetVisible(box);
        box->part(1)->click();
        QTest::qWait(30);
        CHECK(title() == "Повторять за маской" && !bindOf(now(), cue).turn && std::abs(shown().turn) < .1);
        box = w.look()->binding();
        box->calm()->onChange(2);
        QTest::qWait(30);
        CHECK(title() == "Сглаживание дрожания" && bindOf(now(), cue).calm == 50 && w.look()->binding()->calm()->shown() == "Сгладить средне");
        QTest::qWait(80);
        saveWhole(w, "Привязка-профи");
        for (const MenuItem &m : w.look()->binding()->mask()->more()) if (m.text == "Нет") { const auto go = m.run; go(); break; }
        QTest::qWait(30);
        CHECK(title() == "Не ехать за маской" && !bindOf(now(), cue) && !w.look()->binding()->full());
        w.commands().trigger("undo");
        QTest::qWait(30);
    }
    // «Чистка кадра»: «Прицепить» и список
    w.setTab(Tab::Clean);
    CleanTab &tab = w.clean();
    tab.list()->onPick(mask, false);
    QTest::qWait(30);
    if (!button("Добавить")) if (auto *k = button("Едут за этой маской")) { k->click(); QTest::qWait(30); }
    CHECK(button("Добавить") && button("Добавить")->isEnabled() && tab.riders() && tab.riders()->ids() == std::vector<Id>{cue});
    QList<MenuItem> more = tab.attachMenu();
    CHECK(!item(more, "Рисунок").text.isEmpty() && !item(more, "Цвет").text.isEmpty() && more.size() == 2);
    run(item(more, "Рисунок"));
    run(item(tab.attachMenu(), "Цвет"));
    CHECK(tab.riders()->ids().size() == 3 && !tab.attachMenu()[0].enabled && bindOf(now(), second).mask == mask);
    QTest::qWait(80);
    saveWhole(w, "Привязка-чистка");
    // Вторая маска едет за первой: рамка и перенос — где видно; за ней первую уже не привязать, а остальных можно пересадить
    tab.list()->onPick(second, false);
    QTest::qWait(30);
    CHECK(tab.attachMenu().size() == 2 && item(tab.attachMenu(), "Рисунок").run && item(tab.attachMenu(), "Едет").run);
    if (const auto g = grips()) {
        const Spot c{g->box.cx, g->box.cy};
        const MaskBox own = maskBox(*now().get<Mask>(second), lookOf(*now().get<Mask>(second)), pl.place(), W, H);
        CHECK(std::hypot(own.cx - c.x, own.cy - c.y) < 1);     // привязана на этом же кадре — ещё на своём месте
    }
    pl.go(0, false);
    QTest::qWait(60);
    if (const auto g = grips(); g && g->handles) {
        const Spot c{g->box.cx, g->box.cy};
        const MaskBox own = maskBox(*now().get<Mask>(second), lookOf(*now().get<Mask>(second)), pl.place(), W, H);
        CHECK(std::hypot(own.cx - c.x, own.cy - c.y) > 10);
        drag(at(c), at(c) + QPoint(30, 18));
        CHECK(title() == "Перенос маски" && grips() && std::abs(grips()->box.cx - c.x - dots(30)) < 2 && std::abs(grips()->box.cy - c.y - dots(18)) < 2);
    } else CHECK(!"рамка второй маски есть");
    pl.go(2 * kFlicks, false);
    // Рисунок: «Привязка» в «Оформлении», рамка вокруг видимого
    w.setTab(Tab::Decor);
    w.timeline()->setPicked({ink});
    QTest::qWait(60);
    if (auto *c = w.decor().control<ComboBox>("Ехать за маской")) {
        CHECK(c->isEnabled() && c->shown() == "Размытие, 00:00" && c->more && c->more().size() == 3 && !c->more()[0].checked);
        run(c->more()[0]);
        CHECK(title() == "Не ехать за маской" && !bindOf(now(), ink));
        w.commands().trigger("undo");
    } else CHECK(!"список привязки рисунка есть");
    // Водяной знак: «За предметом», строка «За маской»; отцепить — «Стоит на месте»
    step("Знак", [&](Project &p) { WaterMark m = markOf(p); m.on = true; m.text = "Мой канал"; setMark(p, m); });
    w.decor().choose(DecorTab::What::Mark);
    QTest::qWait(30);
    if (auto *c = w.decor().mark()->control<ComboBox>("Где")) {
        CHECK(c->more && c->more().size() == 1 && c->more()[0].enabled && !c->more()[0].checked);
        run(c->more()[0]);
        QTest::qWait(60);
        CHECK(title() == "Вотермарка: за маской" && bindOf(now(), kMark));
        auto *behind = w.decor().mark()->control<ComboBox>("За маской");
        CHECK(behind && behind->shown().contains("00:00") && w.decor().mark()->control<ComboBox>("Где")->shown() == "За предметом");
        QTest::qWait(80);
        saveWhole(w, "Привязка-знак");
        w.decor().mark()->control<ComboBox>("Где")->onChange(0);
        QTest::qWait(60);
        CHECK(!bindOf(now(), kMark) && !w.decor().mark()->control<ComboBox>("За маской"));
    } else CHECK(!"список «Где» есть");
    // Маску удалили — остальные стоят как не привязанные, отмена возвращает
    w.setTab(Tab::Subs);
    step("Удалить", [&](Project &p) { p.erase<Mask>(mask); });
    w.timeline()->setPicked({cue});
    CHECK(led(now()).empty() && !item(w.bindMenu().sub(), "Цвет").text.isEmpty());
    w.commands().trigger("undo");
    CHECK(led(now()).contains(cue));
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
        w.importFiles({dir + "/видео.mp4"});
        CHECK(until([&] { return !w.importing() && w.workspace().project().table(core::Kind::Clip).size() == 2; }));
        attach(w, s);
        w.hide();
    }
    CHECK(engine.error().empty());
    std::printf("«Чистка кадра» в окне: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
