// «Оформление» в окне: карандаш, фигуры, ластик, рисунок, картинка и водяной знак мышью на видео, обложка.
#include "app.h"
#include "captiondrag.h"
#include "files.h"
#include "mainwindow.h"
#include "markplace.h"
#include "captionwork.h"
#include "picturelook.h"
#include "smallpic.h"
#include "theme.h"
#include <QDir>
#include <QElapsedTimer>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <cmath>
#include <cstdio>

extern void showCrashes();
// Строки «Движения по точкам»: что уже движется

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
    const auto drawings = [&] { std::vector<std::shared_ptr<const Drawing>> r; now().each<Drawing>([&](const Drawing &d) { r.push_back(now().get<Drawing>(d.id)); }); return r; };
    const auto strokes = [&] { std::size_t n = 0; for (const auto &d : drawings()) n += d->strokes->size(); return n; };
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

    // Пустой проект карандаш не пускает
    fire("pencil");
    CHECK(!w.pencil());
    w.importFiles({dir + "/видео.mp4"});
    CHECK(until([&] { return !w.importing() && now().table(Kind::Clip).size() == 2; }));
    w.setTab(Tab::Decor);
    pl.go(kFlicks, false);
    QTest::qWait(150);
    DecorTab &tab = w.decor();
    CHECK(tab.rows().empty() && tab.drawButton()->isEnabled());
    // Ластик без рисунков не включается
    tab.drawButton()->click();
    CHECK(w.pencil() && w.penBar()->isVisible() && w.hintBar()->shown().startsWith("Ctrl+Z") && !w.penBar()->binButton()->isEnabled());
    w.penBar()->eraserButton()->click();
    CHECK(!w.penBar()->eraser() && toasts().contains("Стирать пока нечего: рисунков нет."));
    saveWhole(w, "Оформление-карандаш");

    // Штрих: видно сразу, шаг один, рисунок выбран
    const auto step0 = doc.state().pos;
    send(QEvent::MouseButtonPress, spot(.2, .3));
    for (int i = 1; i <= 20; ++i) send(QEvent::MouseMove, spot(.2 + .01 * i, .3 + .05 * std::sin(i / 3.)));
    CHECK(doc.state().pos == step0 && drawings().empty());
    send(QEvent::MouseButtonRelease, spot(.4, .3));
    QTest::qWait(30);
    CHECK(doc.state().pos == step0 + 1 && title() == "Штрих" && drawings().size() == 1 && drawings()[0]->name == "Рисунок 1" && drawings()[0]->start == kFlicks);
    CHECK(w.timeline()->picked().contains(drawings()[0]->id) && tab.what() == DecorTab::What::Drawing && tab.rows().size() == 1 && w.penBar()->binButton()->isEnabled());
    CHECK(w.hintBar()->shown().startsWith("Рисунок создан"));
    CHECK((*drawings()[0]->strokes)[0].dots.size() > 10 && std::abs((*drawings()[0]->strokes)[0].dots[0].x - .2) < .003);
    // Фигуры — в тот же рисунок; Shift — квадрат; щелчок ничего не рисует
    w.penBar()->shape(Pen::Rect)->click();
    drag(spot(.5, .2), spot(.7, .3), Qt::ShiftModifier);
    CHECK(title() == "Фигура" && drawings().size() == 1 && strokes() == 2);
    if (strokes() == 2) {
        const Canvas c(now());
        const InkBox b = inkBox({(*drawings()[0]->strokes)[1]}, c);
        CHECK(std::abs((b.right - b.left) - (b.bottom - b.top)) < 2);
    }
    const auto step1 = doc.state().pos;
    drag(spot(.5, .5), spot(.5, .5));
    CHECK(doc.state().pos == step1);
    w.penBar()->shape(Pen::Arrow)->click();
    drag(spot(.2, .8), spot(.4, .6));
    CHECK(strokes() == 4);
    QTest::qWait(100);
    saveWhole(w, "Оформление-рисунок");
    fire("undo");
    CHECK(strokes() == 2 && w.pencil());
    // Начатое снимает Esc, карандаш остаётся; следующий Esc его выключает
    send(QEvent::MouseButtonPress, spot(.2, .8));
    send(QEvent::MouseMove, spot(.4, .7));
    CHECK(w.cancelMouse() && strokes() == 2 && w.pencil());
    send(QEvent::MouseButtonRelease, spot(.4, .7));
    CHECK(strokes() == 2);
    // Ластик: круг у мыши, стирает только под собой
    w.penBar()->eraserButton()->click();
    CHECK(w.penBar()->eraser() && w.hintBar()->shown().startsWith("Водите по рисунку"));
    over(spot(.3, .5));
    CHECK(grips() && grips()->ring);
    saveWhole(w, "Оформление-ластик");
    drag(spot(.3, .1), spot(.3, .5));
    CHECK(title() == "Ластик" && strokes() == 3);
    over(spot(.9, .9));
    // Запустили — карандаш выключился, видео идёт
    pl.toggle(false);
    CHECK(until([&] { return pl.playing(); }) && !w.pencil() && !w.penBar()->isVisible());
    pl.pause();
    pl.go(kFlicks, false);
    QTest::qWait(60);

    // Без карандаша: рисунок берётся, переносится, растёт за угол
    w.timeline()->setPicked({});
    const Id ink = drawings()[0]->id;
    const auto box = [&] { return inkBox(*now().get<Drawing>(ink)->strokes, Canvas(now())); };
    const auto at = [&](double x, double y) { const auto z = now().settings(); return spot(x / z->width, y / z->height); };
    InkBox b = box();
    const QPoint mid = at((b.left + b.right) / 2, (b.top + b.bottom) / 2);
    over(mid);
    CHECK(w.preview()->cursor().shape() == Qt::SizeAllCursor);
    drag(mid, mid + QPoint(40, 30));
    const InkBox moved = box();
    CHECK(title() == "Перенос рисунка" && moved.left > b.left + 10 && std::abs((moved.right - moved.left) - (b.right - b.left)) < 1 && w.timeline()->picked() == Picked{ink});
    CHECK(grips() && grips()->squares.size() == 1);
    drag(at(moved.right, moved.bottom), at(moved.right, moved.bottom) + QPoint(60, 45));
    const InkBox big = box();
    CHECK(title() == "Размер рисунка" && big.right - big.left > moved.right - moved.left + 5 && std::abs(big.left - moved.left) < 6);
    // Запертую дорожку мышь не замечает
    {
        Project p = now();
        Track t = *p.get<Track>(p.get<Drawing>(ink)->track);
        t.locked = true;
        p.put(t);
        w.workspace().edit(p, "Замок");
        w.timeline()->setPicked({});
        const InkBox was = box();
        drag(at((was.left + was.right) / 2, (was.top + was.bottom) / 2), mid + QPoint(5, 5));
        CHECK(box().left == was.left);
        fire("undo");
    }

    // Водяной знак: включили — фокус в тексте; берётся мышью
    tab.markRow()->toggle()->click();
    CHECK(tab.what() == DecorTab::What::Mark && markOf(now()).on && title() == "Вотермарка вкл.");
    CHECK(tab.mark()->text() && tab.mark()->text()->hasFocus());
    tab.mark()->text()->clear();
    QTest::keyClicks(tab.mark()->text(), "@laserbik");
    CHECK(tab.mark()->fonts != nullptr);               // «Шрифт» знака открывается
    w.commands().refuse("save");                       // Ctrl+S: набранное записано, курсор остался в поле
    CHECK(markOf(now()).text == "@laserbik" && tab.mark()->text()->hasFocus());
    emit tab.mark()->text()->editingFinished();
    CHECK(markOf(now()).text == "@laserbik" && title() == "Вотермарка: текст");
    CHECK(until([&] { return w.hintBar()->shown().startsWith("Тяните вотермарку"); }));      // после сообщения об отмене
    QTest::qWait(60);
    const auto markBox = [&] { const auto m = letters::markAt(now(), markOf(now()), pl.place(), pl.end(), *letters::systemFonts()); return m ? letters::captionBox(*m, now().settings()->width, now().settings()->height, *letters::systemFonts()) : FrameBox(); };
    FrameBox m = markBox();
    CHECK(m.w > 0 && grips() && grips()->handles);
    saveWhole(w, "Оформление-знак");
    const CueStyle was = markOf(now()).style;
    drag(at(m.cx, m.cy), at(m.cx, m.cy) + QPoint(-60, -50));
    CHECK(title() == "Вотермарка: место" && markOf(now()).style.side < was.side && markOf(now()).style.offset > was.offset);
    m = markBox();
    drag(at(m.x[2], m.y[2]) + QPoint(3, 3), at(m.x[2], m.y[2]) + QPoint(43, 20));
    CHECK(title() == "Вотермарка: размер" && markOf(now()).style.size > was.size + 2);
    // Углы и сетка знака: правая кнопка, полоска сверху, тяга, «Вернуть ровную»
    {
        const auto look = [&] { const auto k = letters::markAt(now(), markOf(now()), pl.place(), pl.end(), *letters::systemFonts()); return letters::Form(letters::lay(k->text, k->style, now().settings()->width, now().settings()->height, *letters::systemFonts()), k->style); };
        const auto menu = [&](QPoint where) -> Menu * {
            send(QEvent::MouseButtonPress, where, Qt::RightButton);
            send(QEvent::MouseButtonRelease, where, Qt::RightButton);
            QContextMenuEvent e(QContextMenuEvent::Mouse, where, w.preview()->mapToGlobal(where));
            QApplication::sendEvent(w.preview(), &e);
            QTest::qWait(30);
            for (Menu *x : w.findChildren<Menu *>()) if (x->isVisible()) return x;
            return nullptr;
        };
        const auto pick = [&](QPoint where, const QString &text, bool can = true) {
            Menu *x = menu(where);
            if (!x) return false;
            int at_ = -1;
            for (int i = 0; i < int(x->items().size()); ++i) if (x->items()[i].text == text) at_ = i;
            const bool ok = at_ >= 0 && x->items()[at_].enabled == can;
            const auto run = ok && can ? x->items()[at_].run : std::function<void()>();
            x->close();
            QTest::qWait(30);
            if (run) run();
            QTest::qWait(60);
            return ok;
        };
        const auto here = [&] { const auto q = look().on({.5, .5}); return at(q.x, q.y); };
        const CueStyle flat = markOf(now()).style;
        w.timeline()->setPicked({});
        CHECK(pick(here(), "Убрать перспективу", false) && pick(here(), "Убрать изгиб", false));
        CHECK(pick(here(), "Перспектива"));
        CHECK(w.forming() == Forming::Corners && w.formBar() && w.formBar()->isVisible() && w.formBar()->text() == "Тяните углы" && !w.formBar()->flat()->isEnabled() && w.timeline()->picked().empty());
        CHECK(grips() && grips()->corners && w.hintBar()->shown().startsWith("Тяните углы, чтобы"));
        const auto c = look().corners();
        const QPoint one = at(c[1].x, c[1].y) + QPoint(4, -4);
        over(one);
        CHECK(w.preview()->cursor().shape() == Qt::CrossCursor);
        drag(one, one + QPoint(-30, -40));
        const auto c1 = look().corners();
        CHECK(title() == "Перспектива" && look().leans() && (at(c1[1].x, c1[1].y) - at(c[1].x, c[1].y) - QPoint(-30, -40)).manhattanLength() <= 3 && (at(c1[3].x, c1[3].y) - at(c[3].x, c[3].y)).manhattanLength() <= 1);
        CHECK(w.formBar()->flat()->isEnabled());
        saveWhole(w, "Оформление-знак-углы");
        drag(here(), here() + QPoint(-10, -10));               // тело переносит, режим остаётся
        CHECK(title() == "Вотермарка: место" && w.forming() == Forming::Corners && look().leans());
        CHECK(pick(here(), "Изогнуть"));
        CHECK(w.forming() == Forming::Mesh && grips() && grips()->pins.size() == 16 && !grips()->handles);
        const auto pins = look().pins();
        const QPoint pin = at(pins[3].x, pins[3].y);
        drag(pin, pin + QPoint(10, -20));
        CHECK(title() == "Деформация" && look().bent() && (at(look().pins()[3].x, look().pins()[3].y) - pin - QPoint(10, -20)).manhattanLength() <= 3);
        saveWhole(w, "Оформление-знак-сетка");
        const auto between = look().on({.5, .5});              // Alt+щелчок — новые линии, правый щелчок по их точке — убрать
        send(QEvent::MouseButtonPress, at(between.x, between.y), Qt::LeftButton, Qt::AltModifier);
        send(QEvent::MouseButtonRelease, at(between.x, between.y), Qt::LeftButton, Qt::AltModifier);
        QTest::qWait(30);
        CHECK(look().pins().size() == 49 && grips() && grips()->pins.size() == 49);
        const auto mid_ = look().pins()[24];
        menu(at(mid_.x, mid_.y));
        CHECK(look().pins().size() == 16);
        w.formBar()->flat()->click();
        QTest::qWait(30);
        CHECK(title() == "Убрать изгиб" && !look().bent() && look().leans() && w.forming() == Forming::Mesh);
        // Курсор был в поле «Текст» — Enter всё равно заканчивает правку
        w.formBar()->done()->click();
        CHECK(w.forming() == Forming::None && !w.formBar()->isVisible());
        tab.mark()->text()->setFocus();
        CHECK(pick(here(), "Перспектива") && w.forming() == Forming::Corners && !tab.mark()->text()->hasFocus());
        { core::Key k; k.vk = VK_RETURN; CHECK(w.keyFilter().handle(k, false) && w.forming() == Forming::None); }
        CHECK(pick(here(), "Убрать перспективу") && title() == "Убрать перспективу" && !look().leans() && markOf(now()).style.size == flat.size);
        // Другая вкладка и «Из угла в угол» режим заканчивают
        w.setForming(kMark, Forming::Corners);
        CHECK(w.forming() == Forming::Corners);
        w.setTab(Tab::Subs);
        CHECK(until([&] { return w.forming() == Forming::None; }));
        w.setTab(Tab::Decor);
        tab.choose(DecorTab::What::Mark);
        QTest::qWait(60);
        w.setForming(kMark, Forming::Mesh);
        Project p = now();
        WaterMark x = markOf(p);
        x.corners = true;
        setMark(p, x);
        w.workspace().edit(p, "Углы");
        CHECK(until([&] { return w.forming() == Forming::None; }));
        fire("undo");
        over(QPoint(20, 20));
    }

    // Файл Photoshop без слоёв: Windows его не читает, мелкую картинку делаем сами
    {
        const QString file = dir + "/ровный.psd";
        QByteArray d("8BPS\0\1\0\0\0\0\0\0\0\3\0\0\0\x28\0\0\0\x50\0\x08\0\3", 26);
        d += QByteArray(12, '\0') + QByteArray(2, '\0');       // цвета, сведения, слои — пусто; без сжатия
        for (const int v : {200, 40, 90}) d += QByteArray(80 * 40, static_cast<char>(v));
        { QFile f(file); CHECK(f.open(QIODevice::WriteOnly)); f.write(d); }
        const QImage whole = SmallPictures::read(core::fs::path(file.toStdWString()), 1000), little = SmallPictures::read(core::fs::path(file.toStdWString()), 20);
        CHECK(whole.size() == QSize(80, 40) && whole.pixelColor(40, 20) == QColor(200, 40, 90));
        CHECK(little.size() == QSize(20, 10) && little.pixelColor(10, 5) == QColor(200, 40, 90));
    }
    // «Из угла в угол»: место не двигается
    {
        Project p = now();
        WaterMark x = markOf(p);
        x.corners = true;
        setMark(p, x);
        w.workspace().edit(p, "Углы");
        m = markBox();
        const auto pos = doc.state().pos;
        drag(at(m.cx, m.cy), at(m.cx, m.cy) + QPoint(-60, -50));
        CHECK(doc.state().pos == pos);
        fire("undo");
    }

    // Картинка: добавлена, выбрана, двигается; видео в «Оформлении» мышь не берёт
    w.importFiles({dir + "/картинка.png"});
    CHECK(until([&] { return !w.importing() && tab.rows().size() == 2; }));
    Id pic;
    now().each<Clip>([&](const Clip &c) { if (now().get<Media>(c.media)->type == int(MediaType::Image)) pic = c.id; });
    pl.go(kFlicks + kFlicks / 5, false);
    for (int i = 0; i < int(tab.rows().size()); ++i) if (tab.rows()[std::size_t(i)].id == pic) { QTest::mouseClick(tab.list(), Qt::LeftButton, {}, tab.list()->rowRect(i).center()); break; }
    CHECK(tab.what() == DecorTab::What::Clips && until([&] { return grips() && grips()->handles; }));
    const auto place = [&] { return placementAt(*now().get<Clip>(pic), pl.place()); };
    const Placement p0 = place();
    if (grips()) drag(at(grips()->box.cx, grips()->box.cy), at(grips()->box.cx, grips()->box.cy) + QPoint(50, -20));
    CHECK(title() == "Место картинки" && !(place() == p0));
    QTest::qWait(200);
    saveWhole(w, "Оформление-картинка");

    // Обводка картинки — на видео: слева от неё цвет меняется; «Появление» играет на паузе
    if (grips()) {
        const auto edge = grips()->box;
        Project q = now();
        Clip c = *q.get<Clip>(pic);
        CueStyle l = pictureStyle();
        l.outline.on = true; l.outline.width = 40; l.outline.color = "#ff00ff"; l.in = int(Enter::Fade); l.inMs = 1500;
        setLook(c, l);
        q.put(c);
        const auto dot = [&] { const QImage i = engineShot(*w.preview()); const QPointF z = QPointF(at((edge.x[0] + edge.x[3]) / 2, (edge.y[0] + edge.y[3]) / 2)) * w.preview()->devicePixelRatioF(); return i.pixelColor(int(z.x()) - 4, int(z.y())); };
        const auto pink = [](const QColor &x) { return x.red() > 180 && x.green() < 90 && x.blue() > 180; };
        CHECK(!pink(dot()));
        const bool early = pl.place() - c.start < 2 * kFlicks;
        if (early) pl.go(std::min(c.start + 2 * kFlicks, c.start + c.length - kFlicks / 5), false);
        w.workspace().edit(q, "Обводка");
        CHECK(until([&] { return pink(dot()); }));
        saveWhole(w, "Оформление-обводка");
        letters::Demo d{kIn, 0, 600, false, {pic}};
        w.pro().pictures->onDemo(now(), d);
        CHECK(!pink(dot()));                               // начало появления: ещё не видно
        CHECK(until([&] { return pink(dot()); }, 8000));
        fire("undo");
        CHECK(until([&] { return !pink(dot()); }));
        pl.go(kFlicks + kFlicks / 5, false);
    }
    // Панель картинки, рамка на видео и перенос; точка обводки видна на кадре
    {
        ProPicture *all = w.pro().pictures;
        CHECK(w.pro().onPictures() && w.pro().images() == std::vector<Id>{pic} && until([&] { return grips() && grips()->handles; }));
        CHECK(all->control<Button>("Заменить"));
        const Placement before = place();
        if (grips()) drag(at(grips()->box.cx, grips()->box.cy), at(grips()->box.cx, grips()->box.cy) + QPoint(-30, 10));
        CHECK(title() == "Место картинки" && !(place() == before));
        fire("undo");
        CHECK(place() == before);
        // Вторая картинка выделена вместе с ней: тянут одну — едут обе; щелчок без тяги оставляет одну
        {
            Project two = now();
            Track lane = *two.get<Track>(two.get<Clip>(pic)->track);
            lane.id = {2, 7701}; lane.order += .25; two.put(lane);
            Clip mate = *two.get<Clip>(pic);
            mate.id = {3, 7701}; mate.track = lane.id; mate.x += 40; mate.keys = {}; two.put(mate);
            CHECK(w.workspace().edit(two, "Вторая"));
            w.timeline()->setPicked({pic, mate.id});
            CHECK(until([&] { return grips() && !grips()->more.empty(); }));
            const auto mine = place();
            const double other = now().get<Clip>(mate.id)->x;
            const QPoint c = at(grips()->more[0].cx, grips()->more[0].cy);
            drag(c, c + QPoint(-30, 10));
            CHECK(w.timeline()->picked().size() == 2 && place().x < mine.x && now().get<Clip>(mate.id)->x < other && std::abs((place().x - mine.x) - (now().get<Clip>(mate.id)->x - other)) < .01);
            fire("undo");
            CHECK(place() == mine);
            send(QEvent::MouseButtonPress, c);
            send(QEvent::MouseButtonRelease, c);
            CHECK(until([&] { return w.timeline()->picked().size() == 1; }));
            fire("undo");
            w.timeline()->setPicked({pic});
            QTest::qWait(30);
        }
        all->openSection("fx:stroke0", true);
        const std::int64_t here = pl.place(), later = here + kFlicks;
        Project q = now();
        restyleLook(q, {pic}, {here}, [](CueStyle &s) { s.outline = {true, 1, "#ff00ff", {}}; });
        toggleKey(q, pic, "look.outline.width", here);
        restyleLook(q, {pic}, {later, true}, [](CueStyle &s) { s.outline.width = 40; });
        CHECK(w.workspace().edit(q, "Ключи обводки"));
        const auto edge = grips()->box;
        const auto dot = [&] { const QImage i = engineShot(*w.preview()); const QPointF z = (QPointF(at((edge.x[0] + edge.x[3]) / 2, (edge.y[0] + edge.y[3]) / 2)) - QPointF(5, 0)) * w.preview()->devicePixelRatioF(); return i.pixelColor(int(z.x()), int(z.y())); };
        const auto pink = [](const QColor &x) { return x.red() > 180 && x.green() < 90 && x.blue() > 180; };
        QTest::qWait(200);
        CHECK(!pink(dot()));
        pl.go(later, false);
        CHECK(until([&] { return pink(dot()); }));
        CHECK(std::abs(all->control<NumberField>("Обводка")->value() - 40) < .1);
        CHECK(movingRows(now(), pic).size() == 1);
        saveWhole(w, "Профи-картинка");
        fire("undo");
        pl.go(here, false);
        all->openSection("fx:stroke0", false);
        // Ctrl + угол: перспектива сразу, без режима
        if (grips()) {
            const auto g = grips()->box;
            const auto steps = w.workspace().session().doc.state().pos;
            const QPoint from = at(g.x[1], g.y[1]);
            drag(from, from + QPoint(-40, 25), Qt::ControlModifier);
            CHECK(title() == "Перспектива" && letters::pictureLeans(now(), pic) && w.forming() == Forming::None);
            while (w.workspace().session().doc.state().pos > steps) fire("undo");
            CHECK(!letters::pictureLeans(now(), pic));
        }
        // Углы: ручки по углам, угол идёт за мышью, картинка ложится туда же; сетка: точка, линия с Alt, «Вернуть ровную»
        const auto shape = [&](const QString &text, bool run = true) { for (const MenuItem &m : w.formItem(pic).sub()) if (m.text == text) { if (run && m.enabled) m.run(); return m.enabled; } return false; };
        const auto level = *now().get<Clip>(pic);
        CHECK(shape("Перспектива"));
        CHECK(w.forming() == Forming::Corners && until([&] { return grips() && grips()->corners; }));
        if (grips()) {
            const auto g = grips()->box;
            const QPoint from = at(g.x[1], g.y[1]), to = from + QPoint(-60, 40);
            drag(from, to);
            CHECK(title() == "Перспектива" && letters::pictureLeans(now(), pic));
            const auto n = grips()->box;
            CHECK((at(n.x[1], n.y[1]) - to).manhattanLength() <= 4 && (at(n.x[0], n.y[0]) - at(g.x[0], g.y[0])).manhattanLength() <= 2);
            const Placement still = place();
            drag(at(n.cx, n.cy), at(n.cx, n.cy) + QPoint(20, 0));      // внутри — перенос, форма та же
            CHECK(title() == "Место картинки" && !(place() == still) && w.forming() == Forming::Corners);
            fire("undo");
            QTest::qWait(150);
            saveWhole(w, "Профи-картинка-углы");
        }
        CHECK(shape("Изогнуть"));
        CHECK(w.forming() == Forming::Mesh && until([&] { return grips() && grips()->pins.size() == 16; }));
        if (grips() && grips()->pins.size() == 16) {
            const Spot pin = grips()->pins[5];
            drag(at(pin.x, pin.y), at(pin.x, pin.y) + QPoint(15, 25));
            CHECK(letters::pictureBent(now(), pic) && (at(grips()->pins[5].x, grips()->pins[5].y) - at(pin.x, pin.y) - QPoint(15, 25)).manhattanLength() <= 4);
            QTest::qWait(150);
            saveWhole(w, "Профи-картинка-сетка");
        }
        w.setForming({}, Forming::None);
        CHECK(shape("Убрать изгиб") && shape("Убрать перспективу") && !shape("Убрать изгиб", false));
        CHECK(!letters::pictureBent(now(), pic) && !letters::pictureLeans(now(), pic));
        while (!(now().get<Clip>(pic)->look.dump() == level.look.dump()) || title() != "Место картинки") { fire("undo"); if (!w.workspace().session().doc.canUndo()) break; }
        all->openSection("place", false);
        // Надпись там же, где картинка: видно и берётся мышью то, чья дорожка выше
        {
            const Project kept = now();
            const double mine = now().get<Track>(now().get<Clip>(pic)->track)->order;
            Id cue;
            const auto stack = [&](double order) {
                Project z = kept;
                Track t; t.id = Id::make(); t.type = int(TrackType::Subs); t.order = order; z.put(t);
                Cue c; c.id = cue = Id::make(); c.track = t.id; c.start = 0; c.end = 4 * kFlicks; c.text = "Надпись";
                CueStyle s; s.edge = CueStyle::Center; s.offset = -place().y; s.side = place().x; s.box = true; s.boxOpacity = 100; s.boxColor = "#ffffff"; s.color = "#ffffff"; s.outline.on = s.shadow = false; s.boxPad = 40;
                c.style = toJson(s);
                z.put(c);
                CHECK(w.workspace().edit(z, "Надпись"));
                w.timeline()->setPicked({});
                QTest::qWait(60);
            };
            const auto sees = frameBox(*now().settings(), place(), 1.6);
            const auto white = [&] { const QImage i = engineShot(*w.preview()); const QPointF z = QPointF(at(sees.cx, sees.cy)) * w.preview()->devicePixelRatioF(); const QColor c = i.pixelColor(int(z.x()), int(z.y())); return c.red() > 240 && c.green() > 240 && c.blue() > 240; };
            stack(mine - .5);
            CHECK(until([&] { return white(); }));
            drag(at(sees.cx, sees.cy), at(sees.cx, sees.cy));
            CHECK(w.timeline()->picked().contains(pic) && !w.timeline()->picked().contains(cue));       // здесь берут картинки, даже под надписью
            w.setTab(Tab::Subs);
            w.timeline()->setPicked({});
            QTest::qWait(60);
            drag(at(sees.cx, sees.cy), at(sees.cx, sees.cy));
            CHECK(w.timeline()->picked().contains(cue) && !w.timeline()->picked().contains(pic));       // а на «Субтитрах» — надписи
            w.setTab(Tab::Decor);
            fire("undo");
            stack(mine + .5);
            CHECK(until([&] { return !white(); }));
            drag(at(sees.cx, sees.cy), at(sees.cx, sees.cy));
            CHECK(w.timeline()->picked().contains(pic) && !w.timeline()->picked().contains(cue));
            saveWhole(w, "Профи-надпись-под-картинкой");
            // Слева картинка прозрачная: там щелчок достаётся надписи под ней, справа — самой картинке
            {
                QImage half(400, 250, QImage::Format_ARGB32);
                half.fill(Qt::transparent);
                { QPainter brush_(&half); brush_.fillRect(200, 0, 200, 250, QColor(20, 90, 160)); }
                CHECK(half.save(dir + "/дыра.png"));
                Project z = now();
                Media hole; hole.id = Id::make(); hole.type = int(MediaType::Image); hole.path = (dir + "/дыра.png").toStdString(); z.put(hole);
                Clip c = *z.get<Clip>(pic); c.media = hole.id; z.put(c);
                CHECK(w.workspace().edit(z, "Дыра"));
                w.timeline()->setPicked({});
                const auto pick = [&](int by) { w.timeline()->setPicked({}); drag(at(sees.cx, sees.cy) + QPoint(by, 0), at(sees.cx, sees.cy) + QPoint(by, 0)); return w.timeline()->picked(); };
                CHECK(until([&] { return !pick(-25).contains(pic); }, 5000));
                CHECK(until([&] { return pick(25).contains(pic); }, 5000));
                fire("undo");
            }
            fire("undo");
            w.timeline()->setPicked({pic});
        }
        w.setTab(Tab::Decor);
        CHECK(until([&] { return tab.what() == DecorTab::What::Clips; }));
    }
    // Размер кадра проекта: картинка той же величины, одним шагом отмены
    {
        const auto before = *now().get<Clip>(pic);
        w.resizeFrame(1080, 1920);
        CHECK(until([&] { return now().settings()->width == 1080; }) && title() == "Размер кадра проекта");
        const auto c = now().get<Clip>(pic);
        // 640×360, картинка 400×250: ширина во весь кадр была 576 из 360 → 1728 единиц
        CHECK(std::abs(c->size - before.size * 1.6) < .001);
        fire("undo");
        CHECK(now().settings()->width == 640 && now().get<Clip>(pic)->size == before.size);
    }

    // «Убрать фон»: у пёстрой картинки не выходит, у ровной — выходит, и её можно вернуть
    w.pro().pictures->onCut();
    CHECK(until([&] { return toasts().contains("Фон не одноцветный"); }) && title() == "Место картинки");
    // Пёстрый: программа ждёт щелчок или рамку. Мимо картинки — ждёт дальше; Esc — отмена
    CHECK(until([&] { return w.framing(); }) && w.hintBar()->shown().startsWith("Обведите предмет рамкой"));
    CHECK(w.cancelMouse() && !w.framing());
    {
        std::vector<std::vector<neuro::FormPoint>> asked;
        std::mutex lock;
        std::atomic<int> mode = 0;                         // 1 — не видит, 2 — сломалась
        w.formNet = [&]() -> neuro::FormNet { return [&](const std::vector<float> &x, const std::vector<neuro::FormPoint> &q, std::stop_token) {
            { std::lock_guard g(lock); asked.push_back(q); }
            CHECK(x.size() == 3u * 1024 * 1024);
            if (mode == 2) throw neuro::Trouble(neuro::Trouble::Failed, "нарочно");
            std::vector<float> v(std::size_t(neuro::kFormMask) * neuro::kFormMask, -6.f);
            if (!mode) for (int j = 20; j < 236; ++j) for (int i = 20; i < 236; ++i) v[std::size_t(j) * neuro::kFormMask + std::size_t(i)] = 6;
            return v;
        }; };
        const auto start = [&] { w.pro().pictures->onCut(); return until([&] { return w.framing(); }); };
        const auto point = [&](double x, double y) { return at(x, y); };
        CHECK(start());
        const FrameBox sees = frameBox(*now().settings(), placementAt(*now().get<Clip>(pic), pl.place()), 1.6);
        drag(point(2, 2), point(2, 2));                    // мимо
        CHECK(w.framing() && asked.empty());
        drag(point(sees.cx + 30, sees.cy - 10), point(sees.cx + 30, sees.cy - 10));
        CHECK(until([&] { return title() == "Убрать фон"; }) && !w.framing());
        CHECK(asked.size() == 1 || asked.size() == 2);
        CHECK(!asked.empty() && asked[0].size() == 1 && asked[0][0].kind == 1 && std::abs(asked[0][0].at.x - (.5 + 30 / sees.w)) < .01 && std::abs(asked[0][0].at.y - (.5 - 10 / sees.h)) < .01);
        const auto cut = now().get<Media>(now().get<Clip>(pic)->media);
        CHECK(cut && cut->source);
        if (cut) { const QImage r(QString::fromStdWString(realPath(cut->path).wstring())); CHECK(!r.isNull() && qAlpha(r.pixel(1, 1)) == 0 && qAlpha(r.pixel(r.width() / 2, r.height() / 2)) == 255); }
        QTest::qWait(200);
        saveWhole(w, "Оформление-вырезан-предмет");
        fire("undo");
        // Рамкой; предмета нет; нейросеть сломалась
        asked.clear();
        mode = 1;
        CHECK(start());
        drag(point(sees.cx - sees.w / 4, sees.cy - sees.h / 4), point(sees.cx + sees.w / 4, sees.cy + sees.h / 4));
        CHECK(until([&] { return toasts().contains("Предмет не найден"); }) && title() == "Место картинки" && asked[0].size() == 2 && asked[0][0].kind == 2 && std::abs(asked[0][0].at.x - .25) < .02 && std::abs(asked[0][1].at.y - .75) < .02);
        mode = 2;
        CHECK(start());
        drag(point(sees.cx, sees.cy), point(sees.cx, sees.cy));
        CHECK(until([&] { return toasts().contains("Фон убрать не вышло"); }) && title() == "Место картинки");
        w.formNet = nullptr;
    }
    {
        QImage i(300, 200, QImage::Format_RGB32);
        i.fill(Qt::white);
        QPainter q(&i);
        q.fillRect(100, 50, 100, 100, QColor(200, 30, 40));
        q.end();
        CHECK(i.save(dir + "/знак.png"));
        w.importFiles({dir + "/знак.png"});
        CHECK(until([&] { return !w.importing() && tab.rows().size() == 3; }));
        Id sign;
        now().each<Clip>([&](const Clip &c) { if (now().get<Media>(c.media)->path.ends_with("знак.png")) sign = c.id; });
        w.timeline()->setPicked({sign});
        pl.go(now().get<Clip>(sign)->start + kFlicks / 5, false);
        const auto button = [&](const char *text) { for (QAbstractButton *b : w.findChildren<QAbstractButton *>()) if (b->isVisible() && b->text() == text) return b; return static_cast<QAbstractButton *>(nullptr); };
        CHECK(button("Убрать фон") && button("Убрать фон")->isEnabled());
        if (button("Убрать фон")) button("Убрать фон")->click();
        CHECK(until([&] { return title() == "Убрать фон"; }) && button("Вернуть фон"));
        const auto cut = now().get<Media>(now().get<Clip>(sign)->media);
        CHECK(cut && cut->source && cut->path == dataName("cut/2/знак.png"));
        if (cut) { const QImage r(QString::fromStdWString(realPath(cut->path).wstring())); CHECK(r.size() == QSize(300, 200) && qAlpha(r.pixel(5, 5)) == 0 && r.pixelColor(150, 100) == QColor(200, 30, 40)); }
        QTest::qWait(300);
        CHECK(pl.missing().empty());
        saveWhole(w, "Оформление-без-фона");
        // Файл переписали снаружи — фон вернулся сам, с объяснением
        i.fill(Qt::black);
        CHECK(i.save(dir + "/знак.png"));
        w.checkCuts();
        CHECK(until([&] { return title() == "Картинка изменилась"; }) && !now().get<Media>(now().get<Clip>(sign)->media)->source && toasts().contains("Картинка изменилась — уберите фон заново."));
        fire("undo");
        if (button("Вернуть фон")) button("Вернуть фон")->click();
        CHECK(title() == "Вернуть фон" && button("Убрать фон"));
        fire("undo");
        fire("undo");
        fire("undo");
        CHECK(tab.rows().size() == 2);
        w.timeline()->setPicked({pic});
    }

    // Обложка: кадр под курсором — файлом в папку данных
    tab.coverRow()->click();
    CHECK(tab.what() == DecorTab::What::Cover);
    tab.onFrame();
    CHECK(until([&] { return title() == "Обложка"; }, 30000));
    const auto file = now().get<Media>(coverOf(now()).media);
    CHECK(coverOf(now()).on && !coverOf(now()).own && file && file->path == dataName("cover_frame_1.png"));
    if (file) { const QImage i(QString::fromStdWString(realPath(file->path).wstring())); const auto z = now().settings(); CHECK(i.size() == QSize(z->width, z->height)); }
    CHECK(until([&] { return file && !tab.pictures().get(*file, 48).isNull(); }) && tab.coverRow()->state() == "кадр из ролика");
    QTest::qWait(300);
    saveWhole(w, "Оформление-обложка");
    w.pickCover = [&] { return dir + "/картинка.png"; };
    tab.onOwn();
    CHECK(until([&] { return coverOf(now()).own; }) && tab.coverRow()->state() == "своя картинка");
    // ChatGPT: кадр без надписей, картинка из буфера ложится обложкой
    QString site;
    w.openUrl = [&](const QString &u) { site = u; };
    tab.onChat();
    CHECK(until([&] { return w.coverWindow() != nullptr; }, 30000));
    if (CoverWindow *c = w.coverWindow()) {
        QString text;
        c->putImage = [](const QImage &) { return true; };
        c->putText = [&](const QString &t) { text = t; };
        QImage drawn(320, 180, QImage::Format_RGB32);
        drawn.fill(Qt::red);
        c->takeImage = [drawn] { return drawn; };
        c->button(0)->click();
        c->button(1)->click();
        CHECK(site == "https://chatgpt.com/" && text.contains("Соотношение сторон как у кадра: 16:9 ("));
        c->button(2)->click();
        CHECK(until([&] { return !w.coverWindow(); }) && title() == "Обложка");
        const auto g = now().get<Media>(coverOf(now()).media);
        CHECK(g && g->path == dataName("cover_gpt_1.png"));
    }
    // Нет видео под курсором
    pl.go(pl.end() - 1, false);
    const auto pos = doc.state().pos;
    if (pl.place() > 4 * kFlicks) { tab.onFrame(); CHECK(toasts().contains("В этом месте таймлайна нет видео") && doc.state().pos == pos); }
    // Всё снимается отменой
    while (doc.canUndo()) w.commands().trigger("undo");
    CHECK(drawings().empty() && !markOf(now()).on && !coverOf(now()).on && !now().table(Kind::Media).size());
    (void)s;
}

int decorPart(int argc, char **argv) {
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
    CHECK(make(dir, "-f lavfi -i testsrc2=s=400x250 -frames:v 1 картинка.png"));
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
    std::printf("«Оформление» в окне: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
