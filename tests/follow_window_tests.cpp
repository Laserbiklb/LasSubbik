// «По объекту», «Точки» и слежение «По форме» в настоящем окне. Нейросеть подставная: предмет — всё красное;
// LAS_EDGETAM=…/edgetam — искать настоящей. «За предметом» и «За поверхностью» — пёстрая карточка, LAS_TAPNEXT=…/tapnext
#include "app.h"
#include "follower.h"
#include "formline.h"
#include "keyrules.h"
#include "mainwindow.h"
#include "surface.h"
#include "theme.h"
#include <QDir>
#include <QElapsedTimer>
#include <QPainter>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <atomic>
#include <cmath>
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
    const auto &doc = w.workspace().session().doc;
    const auto title = [&] { const auto &x = doc.state(); return x.pos ? QString::fromStdString(x.steps[x.pos - 1]->title) : QString(); };
    const auto told = [&](const char *text) { for (const auto &m : w.messages().center().history()) if (QString::fromStdU32String(m.title).startsWith(QString::fromUtf8(text))) return true; return false; };
    const auto forget = [&] { const_cast<MessageCenter &>(w.messages().center()).clear(); };
    const auto offer = [&]() -> DownloadAsk * { auto *q = w.library().asking(); return q && q->isVisible() ? q : nullptr; };
    const auto masks = [&] { std::vector<Id> r; now().each<Mask>([&](const Mask &d) { r.push_back(d.id); }); return r; };
    const auto spot = [&](double x, double y) { const Rect f = pl.frameRect(); const double k = w.preview()->devicePixelRatioF(); return QPoint(qRound((f.x + x * f.w) / k), qRound((f.y + y * f.h) / k)); };
    const auto send = [&](QEvent::Type t, QPoint at, Qt::KeyboardModifiers k = {}) {
        QMouseEvent e(t, QPointF(at), w.preview()->mapToGlobal(QPointF(at)), t == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, t == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, k);
        QApplication::sendEvent(w.preview(), &e);
    };
    const auto click = [&](double x, double y, Qt::KeyboardModifiers k = {}) { send(QEvent::MouseButtonPress, spot(x, y), k); send(QEvent::MouseButtonRelease, spot(x, y), k); QTest::qWait(20); };
    const auto drag = [&](QPoint a, QPoint b) { send(QEvent::MouseButtonPress, a); for (int i = 1; i <= 10; ++i) send(QEvent::MouseMove, a + (b - a) * i / 10); send(QEvent::MouseButtonRelease, b); QTest::qWait(20); };
    const auto button = [&](const char *text) -> QAbstractButton * { for (auto *b : w.findChildren<QAbstractButton *>()) if (b->isVisible() && b->text() == QString::fromUtf8(text)) return b; return nullptr; };
    const auto push = [&](const char *text) { auto *b = button(text); CHECK(b && b->isEnabled()); if (b) b->click(); QTest::qWait(20); };
    const auto grips = [&] { return std::get<engine::PreviewScene>(w.preview()->scene()).grips; };
    const auto snap = [&](const char *name) {
        if (shots.isEmpty()) return;
        QTest::qWait(80);
        QImage all = w.grab().toImage();
        QPainter p(&all);
        for (EngineView *v : {w.preview(), w.timeline()->view()}) {
            auto got = std::make_shared<QImage>();
            auto done = std::make_shared<std::atomic<bool>>(false);
            v->engine().capture(v->hwnd(), [=](int width, int height, std::vector<UINT> dots) { *got = QImage(reinterpret_cast<const uchar *>(dots.data()), width, height, width * 4, QImage::Format_RGB32).copy(); *done = true; });
            CHECK(until([&] { return done->load(); }));
            got->setDevicePixelRatio(v->devicePixelRatioF());
            p.drawImage(v->mapTo(&w, QPoint()), *got);
        }
        p.end();
        all.save(shots + "/" + QString::fromUtf8(name) + ".png");
    };
    // Где предмет на самом деле: середина, доли кадра
    const auto truth = [](double t) { return Spot{(140 + 80 * t) / 640, 160. / 360}; };
    const auto placeOf = [&](const Id &id, double t) { const auto m = now().get<Mask>(id); const MaskBox b = maskBox(*m, lookAt(*m, std::int64_t(t * kFlicks)), std::int64_t(t * kFlicks), 1, 1); return b; };
    const auto good = [&](const Id &id, double t) { const MaskBox b = placeOf(id, t); return std::abs(b.cx - truth(t).x) < .012 && std::abs(b.cy - truth(t).y) < .02 && std::abs(b.w - .125) < .02; };

    CleanTab &tab = w.clean();
    w.setTab(Tab::Clean);
    tab.objectButton()->click();
    CHECK(!tab.drawing() && told("Сначала добавьте видео"));
    w.importFiles({dir + "/видео.mp4"});
    CHECK(until([&] { return !w.importing() && !pl.empty() && now().table(Kind::Clip).size() >= 1; }));
    w.setTab(Tab::Clean);
    pl.go(kFlicks, false);
    QTest::qWait(150);

    // Модели нет: рамкой остаётся прямоугольник, щелчком — ничего
    tab.objectButton()->click();
    CHECK(tab.byObject() && w.hintBar()->shown().startsWith("Предмет — щелчок"));
    snap("По-объекту");
    tab.objectButton()->click();
    CHECK(!tab.drawing());
    tab.objectButton()->click();
    click(truth(1).x, truth(1).y);
    CHECK(until([&] { return offer(); }) && !tab.drawing() && masks().empty());
    if (auto *q = offer()) { CHECK(q->title() == "Скачать нейросеть для слежения?"); if (!shots.isEmpty()) q->grab(q->body()).save(shots + "/Слежение-скачать.png"); q->close(); }
    QTest::qWait(50);
    CHECK(masks().empty() && !told("Нейросеть не скачана"));
    tab.objectButton()->click();
    drag(spot(truth(1).x - .1, .25), spot(truth(1).x + .1, .65));
    CHECK(until([&] { return offer(); }) && masks().size() == 1);
    if (auto *q = offer()) q->close();
    CHECK(until([&] { return told("Нейросеть не скачана — оставил прямоугольник."); }, 2000));
    w.commands().trigger("undo");
    CHECK(masks().empty());
    forget();

    // Нейросеть есть
    std::atomic<int> calls = 0, wait = 0;
    std::atomic<bool> blind = false, broken = false;
    std::vector<neuro::FormPoint> asked;
    std::mutex lock;
    auto bench = std::make_shared<neuro::Bench>();
    w.formNet = [&]() -> neuro::FormNet {
        if (!real.isEmpty()) return [m = std::make_shared<neuro::FormMemory>(bench, std::filesystem::path(real.toStdWString()))](const std::vector<float> &x, const std::vector<neuro::FormPoint> &p, std::stop_token s) { return m->step(x, p, s); };
        return [&](const std::vector<float> &x, const std::vector<neuro::FormPoint> &p, std::stop_token stop) {
            ++calls;
            { std::lock_guard g(lock); if (!p.empty()) asked = p; }
            for (int i = 0; i < wait && !stop.stop_requested(); ++i) Sleep(1);
            if (stop.stop_requested()) throw neuro::Stopped{};
            if (broken) throw neuro::Trouble(neuro::Trouble::Failed, "нарочно");
            std::vector<float> v(std::size_t(neuro::kFormMask) * neuro::kFormMask);
            bool any = false;
            for (std::size_t j = 0; j < 256; ++j) for (std::size_t i = 0; i < 256; ++i) {
                const std::size_t at = (j * 4 + 2) * 1024 + i * 4 + 2;
                const bool red = x[at] > 1.2f && x[1024 * 1024 + at] < -.5f;
                v[j * 256 + i] = red ? 6.f : -6.f;
                any = any || red;
            }
            return any && !blind ? v : std::vector<float>{};
        };
    };

    // Щелчком: маска появляется, когда форма найдена
    const auto step0 = doc.state().pos;
    wait = 300;
    tab.objectButton()->click();
    click(truth(1).x, truth(1).y);
    if (real.isEmpty()) { CHECK(until([&] { return calls > 0; }) && masks().empty() && w.hintBar()->shown().startsWith("Нейросеть ищет форму")); }
    CHECK(until([&] { return masks().size() == 1; }, 60000));
    if (masks().empty()) { for (const auto &m : w.messages().center().history()) std::printf("  - %s / %s\n", qPrintable(QString::fromStdU32String(m.title)), qPrintable(QString::fromStdU32String(m.text))); return; }
    wait = 0;
    CHECK(doc.state().pos == step0 + 1 && title() == "Новая маска" && good(masks()[0], 1) && w.hintBar()->shown().startsWith("Маска создана"));
    CHECK(until([&] { return grips() && !grips()->draft.line.empty(); }, 1000) && until([&] { return grips() && grips()->draft.line.empty(); }, 2000));
    snap("По-объекту-щелчок");
    w.commands().trigger("undo");
    if (real.isEmpty()) {
        blind = true;
        tab.objectButton()->click();
        click(.8, .8);
        CHECK(until([&] { return told("Нейросеть не нашла предмет в этом месте"); }) && masks().empty());
        blind = false;
        // Другое нажатие отменяет поиск молча
        forget();
        wait = 400;
        tab.objectButton()->click();
        click(truth(1).x, truth(1).y);
        tab.shapeButton(MaskForm::Oval)->click();
        QTest::qWait(600);
        CHECK(masks().empty() && w.messages().center().history().empty());
        w.cancelMouse();
        // Рамкой: сначала прямоугольник, потом форма; изменили — остаётся как есть
        tab.objectButton()->click();
        drag(spot(truth(1).x - .1, .25), spot(truth(1).x + .1, .65));
        CHECK(masks().size() == 1 && lookOf(*now().get<Mask>(masks()[0])).form == MaskForm::Rect);
        { Project p = now(); placeMask(p, masks()[0], "place", {{.5, .5}, {}}, kFlicks); CHECK(w.workspace().edit(std::move(p), "Правка")); }
        CHECK(until([&] { return told("Маску изменили, пока нейросеть искала форму"); }) && lookOf(*now().get<Mask>(masks()[0])).form == MaskForm::Rect);
        w.commands().trigger("undo");
        w.commands().trigger("undo");
        wait = 0;
    }
    tab.objectButton()->click();
    drag(spot(truth(1).x - .1, .25), spot(truth(1).x + .1, .65));
    CHECK(until([&] { return title() == "Форма маски"; }, 60000) && good(masks()[0], 1) && now().get<Mask>(masks()[0])->keys.empty());
    if (real.isEmpty()) { std::lock_guard g(lock); CHECK(asked.size() == 2 && asked[0].kind == 2 && asked[1].kind == 3 && std::abs(asked[1].at.y - .65) < .01); }

    // Раздел «Слежение»
    const Id id = masks()[0];
    CHECK(button("Следить за предметом"));
    push("Следить за предметом");
    CHECK(!button("Следить за предметом") && button("Точки") && button("Назад от курсора") && button("Вперёд от курсора"));
    CHECK(button("Проверить на кадре") && !button("Проверить на кадре")->isEnabled() && !button("Назад от курсора")->isEnabled() && !button("Убрать слежение"));
    snap("Слежение-раздел");

    // Точки
    push("Точки");
    CHECK(w.hintBar()->shown().startsWith("Щелчок по предмету"));
    click(truth(1).x, truth(1).y);
    click(.8, .8, Qt::ControlModifier);
    auto l = lookOf(*now().get<Mask>(id));
    CHECK(l.hints && l.hints->dots.size() == 2 && l.hints->dots[0].yes && !l.hints->dots[1].yes && title() == "Точки слежения" && grips() && grips()->hints.size() == 2);
    snap("Слежение-точки");
    click(.8, .8);
    CHECK(lookOf(*now().get<Mask>(id)).hints->dots.size() == 1);
    CHECK(w.cancelMouse() && w.preview()->cursor().shape() != Qt::CrossCursor);
    push("Проверить на кадре");
    CHECK(until([&] { return told("Так обведётся на этом кадре"); }, 60000) && good(id, 1));

    // Слежение: идёт, маска занята, видно ход
    forget();
    wait = 25;
    push("Вперёд от курсора");
    if (real.isEmpty()) {
        CHECK(until([&] { return calls > 20 && button("Остановить"); }));
        CHECK(!button("Карандаш") && w.hintBar()->shown().startsWith("Маска занята"));
        CHECK(until([&] { return std::get<engine::TimelineScene>(w.timeline()->view()->scene()).live.at.size() > 5; }, 3000));
        snap("Слежение-идёт");
        const auto before = doc.state().pos;
        click(truth(1).x, truth(1).y);
        CHECK(told("Маска занята слежением"));
        { Project p = now(); p.erase<Mask>(id); CHECK(!w.workspace().edit(std::move(p), "Удалить") && doc.state().pos == before); }
        { Project p = now(); Marker m; m.id = Id::make(); m.time = kFlicks; p.put(m); CHECK(w.workspace().edit(std::move(p), "Маркер")); }      // остальное править можно
        w.setTab(Tab::Subs);
        w.setTab(Tab::Clean);
        CHECK(button("Остановить"));
    }
    CHECK(until([&] { return title() == "Слежение маски"; }, 120000));
    {
        const auto m = now().get<Mask>(id);
        const auto frames = keyFrames(now(), *m);
        std::printf("  ключей %zu, вызовов %d\n", frames.size(), int(calls));
        CHECK(formed(*m) && frames.size() >= 48 && good(id, 1) && good(id, 1.52) && good(id, 2.2) && good(id, 2.88));
        // Предмет пропал на третьей секунде
        CHECK(told("Предмет потерян на") && std::abs(double(pl.place()) / double(kFlicks) - 2.96) < .05);
        CHECK(w.hintBar()->shown().startsWith("Слежение готово, ключей: ") && button("Убрать слежение") && !button("Остановить"));
        CHECK(std::get<engine::TimelineScene>(w.timeline()->view()->scene()).live.at.empty());
    }
    pl.go(kFlicks * 2, false);
    QTest::qWait(200);
    snap("Слежение-готово");
    push("Углы и поворот");
    CHECK(button("Углы") && !button("Углы")->isEnabled() && button("Сетка")->isEnabled());
    push("Углы и поворот");
    if (!real.isEmpty()) return;

    // Другой кадр, чем у точек; назад до начала маски — ничего нового
    forget();
    wait = 0;
    push("Назад от курсора");
    CHECK(told("Точки стоят на кадре") && until([&] { return w.hintBar()->shown().startsWith("Слежение готово, ключей: 26."); }));
    // Остановили рукой: найденное остаётся
    wait = 40;
    calls = 0;
    pl.go(kFlicks, false);
    push("Вперёд от курсора");
    CHECK(until([&] { return calls > 8; }));
    push("Остановить");
    CHECK(until([&] { return w.hintBar()->shown().startsWith("Слежение остановлено, ключей: "); }));
    // Отменили то, с чего начинали, — найденное не вставляется
    forget();
    calls = 0;
    const auto deep = doc.state().pos;
    push("Вперёд от курсора");
    CHECK(until([&] { return calls > 4; }));
    w.commands().trigger("undo");
    push("Остановить");
    CHECK(until([&] { return told("Маску или видео под ней изменили"); }) && doc.state().pos == deep - 1);
    // Не нашлось, не вышло
    forget();
    wait = 0;
    blind = true;
    push("Вперёд от курсора");
    CHECK(until([&] { return told("Нейросеть не нашла предмет в рамке."); }));
    blind = false;
    broken = true;
    push("Вперёд от курсора");
    CHECK(until([&] { return told("Слежение не получилось."); }) && doc.state().pos == deep - 1);
    broken = false;
    // «Убрать слежение»: форма этого кадра
    w.commands().trigger("redo");
    QTest::qWait(50);
    push("Убрать слежение");
    CHECK(now().get<Mask>(id)->keys.empty() && title() == "Убрать слежение" && lookOf(*now().get<Mask>(id)).points.size() >= 4 && !button("Убрать слежение"));
}

// Карточка 160 × 120 едет вправо и поворачивается, на третьей секунде пропадает
static void hold(MainWindow &w, const QString &dir, const QString &real) {
    Player &pl = w.player();
    const auto now = [&]() -> const Project & { return w.workspace().project(); };
    const auto &doc = w.workspace().session().doc;
    const auto title = [&] { const auto &x = doc.state(); return x.pos ? QString::fromStdString(x.steps[x.pos - 1]->title) : QString(); };
    const auto told = [&](const char *text) { for (const auto &m : w.messages().center().history()) if (QString::fromStdU32String(m.title).startsWith(QString::fromUtf8(text))) return true; return false; };
    const auto forget = [&] { const_cast<MessageCenter &>(w.messages().center()).clear(); };
    const auto button = [&](const char *text) -> QAbstractButton * { for (auto *b : w.findChildren<QAbstractButton *>()) if (b->isVisible() && b->text() == QString::fromUtf8(text)) return b; return nullptr; };
    const auto push = [&](const char *text) { auto *b = button(text); CHECK(b && b->isEnabled()); if (b) b->click(); QTest::qWait(20); };
    const auto way = [&]() -> ComboBox * { for (auto *c : w.findChildren<QWidget *>()) if (auto *b = dynamic_cast<ComboBox *>(c); b && b->isVisible() && b->items().contains(QStringLiteral("За плоской вещью"))) return b; return nullptr; };
    const auto pick = [&](int i) { if (auto *b = way()) b->setCurrent(i); QTest::qWait(60); CHECK(way() && way()->current() == i); };
    // Углы карточки на самом деле, точки кадра
    const auto truth = [](double t) { Corners r; const double a = .3 * t, c = std::cos(a), d = std::sin(a); const Spot v[]{{-80, -60}, {80, -60}, {80, 60}, {-80, 60}}; for (std::size_t i = 0; i < 4; ++i) r[i] = {150 + 70 * t + v[i].x * c - v[i].y * d, 180 + v[i].x * d + v[i].y * c}; return r; };
    const auto wrong = [&](const Id &id, double t) {
        const auto m = now().get<Mask>(id);
        const std::int64_t at = Grid(now()).snap(std::int64_t(t * kFlicks));
        const MaskBox b = trackBox(now(), *m, at);
        const auto z = now().settings();
        const Corners c = truth(double(at) / double(kFlicks));
        double r = 0;
        for (std::size_t i = 0; i < 4; ++i) r = std::max(r, std::hypot(b.at[i].x * 640 / z->width - c[i].x, b.at[i].y * 360 / z->height - c[i].y));
        return r;
    };
    const auto snap = [&](const char *name) {
        if (shots.isEmpty()) return;
        QTest::qWait(150);
        QImage all = w.grab().toImage();
        QPainter p(&all);
        for (EngineView *v : {w.preview(), w.timeline()->view()}) {
            auto got = std::make_shared<QImage>();
            auto done = std::make_shared<std::atomic<bool>>(false);
            v->engine().capture(v->hwnd(), [=](int width, int height, std::vector<UINT> dots) { *got = QImage(reinterpret_cast<const uchar *>(dots.data()), width, height, width * 4, QImage::Format_RGB32).copy(); *done = true; });
            CHECK(until([&] { return done->load(); }));
            got->setDevicePixelRatio(v->devicePixelRatioF());
            p.drawImage(v->mapTo(&w, QPoint()), *got);
        }
        p.end();
        all.save(shots + "/" + QString::fromUtf8(name) + ".png");
    };

    w.importFiles({dir + "/карточка.mp4"});
    CHECK(until([&] { return !w.importing() && !pl.empty() && now().table(Kind::Clip).size() >= 1; }));
    w.setTab(Tab::Clean);
    pl.go(0, false);
    Id id;
    {
        Project p = now();
        NewMask n;
        n.form = MaskForm::Rect;
        n.from = {70. / 640, 120. / 360};
        n.to = {230. / 640, 240. / 360};
        id = addMask(p, n, 0, {.masks = "Маски"});
        Mask m = *p.get<Mask>(id);
        m.end = 4 * kFlicks;
        p.put(m);
        CHECK(w.workspace().edit(std::move(p), "Маска"));
        w.timeline()->setPicked(w.timeline()->unit(id));
        QTest::qWait(60);
    }
    push("Следить за предметом");
    CHECK(way() && way()->currentText() == "За предметом целиком" && !button("Точки") && !button("Проверить на кадре") && button("Вперёд от курсора"));
    snap("Слежение-за-предметом");
    pick(2);
    CHECK(button("Точки") && button("Проверить на кадре"));
    pick(0);
    CHECK(!button("Точки"));

    // Модели нет — спрашивает
    push("Вперёд от курсора");
    CHECK(until([&] { const auto *q = w.library().asking(); return q && q->isVisible(); }));
    if (auto *q = w.library().asking()) { if (!shots.isEmpty()) q->grab(q->body()).save(shots + "/Слежение-скачать-точки.png"); q->close(); }
    QTest::qWait(50);

    std::atomic<int> calls = 0, wait = 0;
    std::atomic<bool> blind = false, broken = false;
    auto bench = std::make_shared<neuro::Bench>();
    // Подставная считает, что предмет стоит посреди участка; точное место находит подгонка по картинке
    w.dotNet = [&]() -> neuro::DotNet {
        if (!real.isEmpty()) return [m = std::make_shared<neuro::DotMemory>(bench, std::filesystem::path(real.toStdWString()))](const std::vector<float> &x, const std::vector<Spot> &p, std::stop_token s) { return m->step(x, p, s); };
        return [&, at = std::make_shared<std::vector<Spot>>()](const std::vector<float> &x, const std::vector<Spot> &p, std::stop_token stop) {
            ++calls;
            CHECK(x.size() == 3 * 256 * 256);
            for (int i = 0; i < wait && !stop.stop_requested(); ++i) Sleep(1);
            if (stop.stop_requested()) throw neuro::Stopped{};
            if (broken) throw neuro::Trouble(neuro::Trouble::Failed, "нарочно");
            if (!p.empty()) *at = p;
            return neuro::DotSeen{*at, std::vector<bool>(at->size(), !blind)};
        };
    };
    for (const int i : {0, 1}) {
        forget();
        pick(i);
        pl.go(0, false);
        push("Вперёд от курсора");
        if (!i && real.isEmpty()) {
            wait = 20;
            CHECK(until([&] { return calls > 10 && button("Остановить"); }));
            snap("Слежение-за-предметом-идёт");
        }
        CHECK(until([&] { return title() == "Слежение маски"; }, 120000));
        wait = 0;
        const auto m = now().get<Mask>(id);
        double worst = 0;
        CHECK(keyFrames(now(), *m).size() >= 2);
        for (double t = 0; t < 2.95; t += .13) worst = std::max(worst, wrong(id, t));
        std::printf("  %s: ключей %zu, вызовов %d, угол ушёл не больше чем на %.2f точки из 640\n", i ? "за поверхностью" : "за предметом", keyFrames(now(), *m).size(), int(calls), worst);
        CHECK(worst < 1.5 && !formed(*m) && tracked(*m) && (lookOf(*m).corners.has_value() == (i == 1)));
        CHECK(keyFrames(now(), *m).size() >= 2 && keyFrames(now(), *m).size() < 40);
        CHECK(told("Предмет потерян на") && std::abs(double(pl.place()) / double(kFlicks) - 2.96) < .05);
        CHECK(w.hintBar()->shown().startsWith("Слежение готово, ключей: ") && !w.hintBar()->shown().contains("Считал") && button("Убрать слежение"));
        pl.go(kFlicks * 2, false);
        snap(i ? "Слежение-за-поверхностью-готово" : "Слежение-за-предметом-готово");
        // Назад с середины: уже стоит верно
        push("Назад от курсора");
        CHECK(until([&] { return !button("Остановить") && w.hintBar()->shown().startsWith("Слежение готово"); }, 60000) && wrong(id, .5) < 1.5 && wrong(id, 1.4) < 1.5);
        while (title() == "Слежение маски") { w.commands().trigger("undo"); QTest::qWait(20); }
    }
    if (!real.isEmpty()) return;

    // Под маской однородно
    forget();
    pick(0);
    pl.go(0, false);
    { Project p = now(); placeMask(p, id, "place", {{.85, .2}, {}}, 0); CHECK(w.workspace().edit(std::move(p), "Перенос")); }
    push("Вперёд от курсора");
    CHECK(until([&] { return told("Не получилось зацепиться за предмет"); }) && title() == "Перенос");
    w.commands().trigger("undo");
    // Нейросеть сломалась; остановили рукой
    forget();
    broken = true;
    push("Вперёд от курсора");
    CHECK(until([&] { return told("Слежение не получилось."); }) && title() == "Маска");
    broken = false;
    wait = 40;
    calls = 0;
    push("Вперёд от курсора");
    QElapsedTimer spent;
    spent.start();
    const bool ran = until([&] { return calls > 12; });
    if (!ran) std::printf("  слежение встало: вызовов %d за %lld мс, строка «%s»\n", int(calls), spent.elapsed(), qPrintable(w.hintBar()->shown()));      // раз было в облаке 27.12.2026
    CHECK(ran);
    push("Остановить");
    CHECK(until([&] { return w.hintBar()->shown().startsWith("Слежение остановлено, ключей: "); }) && wrong(id, .2) < 1.5);
    w.commands().trigger("undo");
    w.commands().trigger("undo");
}

int followPart(int argc, char **argv) {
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
        // Красный квадрат едет вправо и на третьей секунде пропадает; серый внизу не даёт кадрам быть одинаковыми
        p.setNativeArguments("-hide_banner -loglevel error -y -f lavfi -i color=c=0x305070:s=640x360:r=25:d=4 -f lavfi -i color=c=red:s=80x80:r=25:d=4 -f lavfi -i color=c=0xd0d0d0:s=60x60:r=25:d=4 -filter_complex \"[0][1]overlay=x=100+80*t:y=120:enable='lt(t,2.99)'[a];[a][2]overlay=x='mod(400*t,580)':y=290\" -c:v libopenh264 -b:v 4M видео.mp4");
        p.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *a) { a->flags |= CREATE_NO_WINDOW; });
        p.start();
        CHECK(p.waitForFinished(60000) && p.exitCode() == 0);
        p.setNativeArguments("-hide_banner -loglevel error -y -f lavfi -i color=c=0x305070:s=1280x720:r=25:d=4 -f lavfi -i color=c=gray:s=320x240:r=25:d=0.04 -filter_complex \"[1]geq=lum='128+55*sin(X/9+Y/17)+45*sin(X/23-Y/13)':cb='128+50*sin(X/20)':cr='128+50*sin(Y/15)',loop=loop=-1:size=1,trim=end_frame=100,setpts=N/25/TB,format=rgba,pad=440:440:60:100:color=black@0,rotate=a='0.3*t':c=black@0[c];[0][c]overlay=x='80+140*t':y=140:eval=frame:enable='lt(t,2.99)'\" -c:v libopenh264 -b:v 6M карточка.mp4");
        p.start();
        CHECK(p.waitForFinished(60000) && p.exitCode() == 0);
    }
    engine::Engine engine;
    engine.setFont(theme::fontFiles());
    const QString form = qEnvironmentVariable("LAS_EDGETAM"), dots = qEnvironmentVariable("LAS_TAPNEXT");
    for (const bool first : {true, false}) {
        if (first ? form.isEmpty() && !dots.isEmpty() : !form.isEmpty() && dots.isEmpty()) continue;       // настоящей — только своя часть
        const QString set = temp.path() + (first ? "/set" : "/set2");
        Settings s(set);
        s.set("serviceFolder", temp.path() + "/кэш");
        s.set("modelsFolder", temp.path() + "/модели");
        s.set("windowsNotify", false);
        if (first) s.set("trackWay", "form");
        MainWindow w(engine, s, set + "-data");
        w.open();
        w.resize(1366, 768);
        QTest::qWait(150);
        if (first) work(w, temp.path(), form); else hold(w, temp.path(), dots);
        w.hide();
    }
    CHECK(engine.error().empty());
    std::printf("Слежение, окно: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
