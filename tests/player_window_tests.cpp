// Просмотр в окне: добавить файлы, пуск, шаг, приближение, «перейти ко времени». Без звука и без экрана.
#include "captionwork.h"
#include "app.h"
#include "files.h"
#include "recordplace.h"
#include "colorpopup.h"
#include "animpopup.h"
#include "looktab.h"
#include "captiondrag.h"
#include "richtext.h"
#include "mainwindow.h"
#include "psd_build.h"
#include "theme.h"
#include "fontnet.h"
#include <QDir>
#include <QDragEnterEvent>
#include <QElapsedTimer>
#include <QMimeData>
#include <QProcess>
#include <QDirIterator>
#include <QTemporaryDir>
#include <QTest>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>

extern void showCrashes();
// Строки «Движения по точкам»: что уже движется

static int failed = 0, total = 0;
#define CHECK(x) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)

static QString shots;
static void save(QWidget &w, const char *name) { if (!shots.isEmpty()) { w.grab(); QCoreApplication::processEvents(); w.grab().save(shots + "/" + name + ".png"); } }
template <class F> static bool until(F f, int ms = 15000) { QElapsedTimer t; t.start(); while (!f()) { if (t.elapsed() > ms) return false; QTest::qWait(5); } return true; }
static void key(MainWindow &w, int vk) {
    PostMessageW(w.hwnd(), WM_KEYDOWN, WPARAM(vk), 1);
    PostMessageW(w.hwnd(), WM_KEYUP, WPARAM(vk), LPARAM(0xC0000001));
    // Занятая машина берёт нажатие не сразу: ждём, пока его не станет в очереди
    MSG m;
    until([&] { return !PeekMessageW(&m, w.hwnd(), WM_KEYFIRST, WM_KEYLAST, PM_NOREMOVE); }, 5000);
    QTest::qWait(30);
}
static QStringList toasts(MainWindow &w) { QStringList r; for (const auto &m : w.messages().center().history()) r << QString::fromStdU32String(m.title); return r; }

static bool make(const QString &dir, const QString &args) {
    QProcess p;
    p.setWorkingDirectory(dir);
    p.setProgram(QStringLiteral(LAS_FFMPEG_EXE));
    p.setNativeArguments("-hide_banner -loglevel error -y " + args);
    p.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *a) { a->flags |= CREATE_NO_WINDOW; });
    p.start();
    return p.waitForFinished(60000) && p.exitCode() == 0;
}

static void words() {
    using fileimport::dropText;
    CHECK(dropText({"обзор.mp4", "обзор-2.mp4", "логотип.png"}) == "2 видео встанут в конец, картинка — под курсор времени");
    CHECK(dropText({"a.MOV"}) == "Видео встанет в конец" && dropText({"a.mp3"}) == "Звук встанет под курсор времени");
    CHECK(dropText({"a.png", "b.jpg", "c.wav"}) == "2 картинки и звук встанут под курсор времени");
    CHECK(dropText({"a.png", "b.wav", "c.xyz"}) == "Картинка, звук и файл встанут под курсор времени");
    QStringList many;
    for (int i = 0; i < 11; ++i) many << "x.png";
    CHECK(dropText(many) == "11 картинок встанут под курсор времени" && dropText({"a.srt"}) == "Субтитры встанут под курсор времени" && dropText({"a.mp4", "a.srt"}) == "Видео встанет в конец, субтитры — под курсор времени");
    CHECK(fileimport::kindOf("С:/папка.mp4/файл") == fileimport::Kind::Other && fileimport::kindOf("x.LSUB") == fileimport::Kind::Project);
    CHECK(fileimport::filter().contains("*.srt") && fileimport::filter().startsWith("Видео, звук и картинки (*.mp4 "));
}

// Проект только что открыт, каждая вкладка открывается впервые — это самый долгий случай
static void tabs(MainWindow &w) {
    qint64 worst = 0;
    for (int i = kTabs - 1; i >= 0; --i) {
        QElapsedTimer t;
        t.start();
        QTest::mousePress(w.tabButton(i), Qt::LeftButton);
        w.repaint();
        QCoreApplication::processEvents();
        worst = qMax(worst, t.elapsed());
        QTest::mouseRelease(w.tabButton(i), Qt::LeftButton);
        CHECK(w.tab() == Tab(i) && w.tabButton(i)->isVisible());
    }
    std::printf("Вкладка переключается за %lld мс (худшее)\n", worst);
    CHECK(worst < 60);
}

static void adding(MainWindow &w, const QString &dir) {
    Player &p = w.player();
    CHECK(!w.editing() && p.empty() && !w.commands().item("play").enabled && w.commands().item("import").enabled);
    // Со стартового экрана: кнопка «Выбрать файлы…»
    w.pickFiles = [dir] { return QStringList{dir + "/видео.mp4"}; };
    CHECK(w.startScreen()->filesButton()->isEnabled());
    QElapsedTimer t;
    t.start();
    QTest::mouseClick(w.startScreen()->filesButton(), Qt::LeftButton);
    CHECK(t.elapsed() < 400);                              // окно чтения не ждёт
    CHECK(until([&] { return w.editing(); }));
    const auto &project = w.workspace().project();
    CHECK(project.settings()->fpsNum == 25 && project.settings()->width == 640 && project.settings()->height == 360);
    CHECK(project.table(core::Kind::Clip).size() == 2 && w.tab() == Tab::Subs && w.workspace().session().doc.state().steps.size() == 1);
    CHECK(std::abs(w.timeline()->shown().x(4) - w.timeline()->view()->width() * .96) < 1.5);     // первый ролик виден целиком
    CHECK(p.end() == 4 * core::kFlicks && w.timeline()->strip()->lengthText() == "00:04.000" && p.cursor() == 0);
    CHECK(until([&] { return p.stage().stats().exact && p.stage().stats().frame == 0; }));
    CHECK(QString::fromStdString(w.workspace().session().doc.state().steps[0]->title) == "Добавление файлов");
    // Сразу много: видео в конец, картинка и звук от курсора, битое — в плашку
    p.go(core::kFlicks, false);
    w.importFiles({dir + "/видео.mp4", dir + "/картинка.png", dir + "/звук.wav", dir + "/мусор.mp4"});
    CHECK(until([&] { return !w.importing() && project.table(core::Kind::Clip).size() == 6; }));
    CHECK(p.end() == 8 * core::kFlicks && project.table(core::Kind::Media).size() == 3 && toasts(w).contains("Не удалось добавить «мусор.mp4»"));
    CHECK(p.cursor() == core::kFlicks);
    w.importFiles({dir + "/нет.mp4", dir + "/мусор.mp4"});
    CHECK(until([&] { return toasts(w).contains("Не удалось добавить файлов: 2"); }) && project.table(core::Kind::Clip).size() == 6);
    w.importFiles({dir + "/речь.srt"});                    // внутри не субтитры
    CHECK(until([&] { return !w.importing(); }) && toasts(w).contains("В этом файле не нашлось реплик с таймингами.") && project.table(core::Kind::Clip).size() == 6);
    w.commands().trigger("undo");
    CHECK(p.end() == 4 * core::kFlicks);
    w.commands().trigger("redo");
    CHECK(p.end() == 8 * core::kFlicks);
    // Держат над окном
    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(dir + "/видео.mp4"), QUrl::fromLocalFile(dir + "/видео.mp4"), QUrl::fromLocalFile(dir + "/картинка.png")});
    QDragEnterEvent in(QPointF(600, 200), Qt::CopyAction, &mime, Qt::LeftButton, {});
    in.ignore();
    QApplication::sendEvent(&w, &in);
    DropCover *d = w.dropCover();
    CHECK(in.isAccepted() && d->isVisible() && d->names()->isVisible() && d->text() == "2 видео встанут в конец, картинка — под курсор времени");
    CHECK(d->geometry() == QRect(w.preview()->mapToGlobal(QPoint()), w.preview()->size()));
    save(*d, "drop_cover");
    save(*d->names(), "drop_names");
    QDragLeaveEvent out;
    QApplication::sendEvent(&w, &out);
    CHECK(!d->isVisible() && !d->names()->isVisible());
    QApplication::sendEvent(&w, &in);
    QDropEvent drop(QPointF(600, 200), Qt::CopyAction, &mime, Qt::LeftButton, {});
    QApplication::sendEvent(&w, &drop);
    CHECK(!d->isVisible() && until([&] { return project.table(core::Kind::Clip).size() == 11; }));
    CHECK(p.end() == 16 * core::kFlicks);
    w.commands().trigger("undo");
    w.commands().trigger("undo");
    CHECK(p.end() == 4 * core::kFlicks);
}

static void playing(MainWindow &w, Settings &s) {
    Player &p = w.player();
    ToolStrip *strip = w.timeline()->strip();
    const auto second = [](double x) { return std::int64_t(x * double(core::kFlicks)); };
    p.isDown = [](int) { return false; };
    p.go(second(1), false);
    CHECK(strip->timeText() == "00:01.000");
    save(w, "player_pause");
    // С возвратом: красный курсор стоит, линия бежит
    key(w, VK_SPACE);
    CHECK(p.playing() && until([&] { return p.place() > second(1.5); }) && p.cursor() == second(1));
    CHECK(strip->timeText() > "00:01.400" && strip->playButton()->accessibleName() == "Пауза");
    save(w, "player_play");
    key(w, VK_SPACE);
    CHECK(!p.playing() && p.cursor() == second(1) && strip->timeText() == "00:01.000" && strip->playButton()->accessibleName() == "Воспроизвести");
    // Enter — пауза на месте, на границе кадра
    key(w, VK_RETURN);
    CHECK(p.playing() && until([&] { return p.place() > second(1.4); }));
    key(w, VK_RETURN);
    CHECK(!p.playing() && p.cursor() > second(1.4) && p.grid().snap(p.cursor()) == p.cursor());
    CHECK(until([&] { return p.stage().stats().exact && p.stage().stats().frame == p.grid().frame(p.cursor()); }));
    // Конец: возврат к курсору; пуск с конца — с начала
    p.go(second(3.6), false);
    QTest::mouseClick(strip->playButton(), Qt::LeftButton);
    CHECK(p.playing() && until([&] { return !p.playing(); }, 3000) && p.cursor() == second(3.6));
    key(w, VK_END);
    CHECK(p.cursor() == p.end() && until([&] { return p.stage().stats().frame == 99; }));
    key(w, VK_SPACE);
    CHECK(p.playing() && p.place() < second(1));
    // Во время воспроизведения переход продолжает оттуда
    key(w, VK_HOME);
    CHECK(p.playing() && p.cursor() == 0);
    key(w, VK_SPACE);
    CHECK(!p.playing() && p.cursor() == 0);
    // «Обычный»: курсор едет сам и остаётся в конце
    s.set("playStay", true);
    key(w, VK_SPACE);
    CHECK(until([&] { return p.cursor() > second(.3); }));
    key(w, VK_SPACE);
    CHECK(!p.playing() && p.cursor() > second(.3));
    p.go(second(3.7), false);
    key(w, VK_SPACE);
    CHECK(until([&] { return !p.playing(); }, 3000) && p.cursor() == p.end());
    s.remove("playStay");
    // Шаги
    p.go(second(2), false);
    key(w, VK_RIGHT);
    CHECK(p.cursor() == p.grid().time(51));
    key(w, VK_LEFT);
    key(w, VK_LEFT);
    CHECK(p.cursor() == p.grid().time(49));
    QTest::mouseClick(strip, Qt::LeftButton, {}, QPoint(strip->width() - 3, 20));   // пустое место полосы просмотр не трогает
    CHECK(p.cursor() == p.grid().time(49));
    key(w, VK_HOME);
    key(w, VK_LEFT);
    CHECK(p.cursor() == 0);
    // Держат стрелку: через 0,35 с — быстрый проход по 4 кадра, отпустили — остановка
    bool down = true;
    p.isDown = [&](int vk) { return down && vk == VK_RIGHT; };
    w.activateWindow();
    CHECK(QTest::qWaitForWindowActive(&w));
    PostMessageW(w.hwnd(), WM_KEYDOWN, VK_RIGHT, 1);
    QTest::qWait(250);
    CHECK(p.cursor() == p.grid().time(1));
    CHECK(until([&] { return p.cursor() >= p.grid().time(41); }, 2000));
    down = false;
    QTest::qWait(60);
    const auto stood = p.cursor();
    QTest::qWait(100);
    CHECK(p.cursor() == stood && (p.grid().frame(stood) - 1) % 4 == 0);
    CHECK(until([&] { return p.stage().stats().exact && p.stage().stats().frame == p.grid().frame(stood); }));
    // Стрелка во время воспроизведения — сначала пауза
    p.isDown = [](int) { return false; };
    p.go(second(1), false);
    key(w, VK_SPACE);
    QTest::qWait(200);
    key(w, VK_RIGHT);
    CHECK(!p.playing() && p.cursor() > second(1));
    // Отмена останавливает
    key(w, VK_SPACE);
    CHECK(p.playing());
    w.commands().trigger("redo");
    CHECK(!p.playing());
    w.commands().trigger("undo");
}

static void time(MainWindow &w, Settings &s) {
    Player &p = w.player();
    ToolStrip *strip = w.timeline()->strip();
    p.go(core::kFlicks, false);
    const auto open = [&] { QTest::mouseClick(strip, Qt::LeftButton, {}, QPoint(strip->counter().right() - 20, strip->counter().center().y())); return strip->timeField(); };
    const auto type = [&](const QString &t) { TextField *f = open(); CHECK(f && f->hasFocus() && f->selectedText() == f->text()); if (f) { f->insert(t); QTest::keyClick(f, Qt::Key_Return); } QTest::qWait(10); };
    TextField *f = open();
    CHECK(f && f->text() == "00:01.000");
    save(w, "player_time");
    if (f) QTest::keyClick(f, Qt::Key_Escape);
    CHECK(!strip->timeField() && p.cursor() == core::kFlicks);
    type("2,5");
    CHECK(!strip->timeField() && p.cursor() == p.grid().snap(core::kFlicks * 5 / 2));
    // Клавиши остались у просмотра, а не ушли кнопкам и вкладкам
    const Tab tab = w.tab();
    CHECK(!qobject_cast<QAbstractButton *>(QApplication::focusWidget()));
    key(w, VK_RIGHT);
    CHECK(p.cursor() == p.grid().snap(core::kFlicks * 5 / 2) + p.grid().time(1) && w.tab() == tab);
    key(w, VK_LEFT);
    type("+0.4");
    CHECK(p.grid().frame(p.cursor()) == p.grid().frame(p.grid().snap(core::kFlicks * 5 / 2)) + 10);
    type("30к");
    CHECK(p.cursor() == p.grid().time(30));
    type("1:00");
    const auto far_ = p.cursor();
    CHECK(far_ == p.grid().snap(core::kFlicks * 60) && far_ > p.end());        // за конец ролика тоже можно: туда вставляют
    type("абв");
    CHECK(strip->timeField() && strip->timeField()->hasError() && toasts(w).contains("Время не разобрано") && p.cursor() == far_);
    if (strip->timeField()) { strip->timeField()->setText("1"); QTest::keyClick(strip->timeField(), Qt::Key_Return); }
    CHECK(!strip->timeField() && p.cursor() == core::kFlicks);
    open();
    w.setFocus();                                          // ушли без Enter
    QTest::qWait(10);
    CHECK(!strip->timeField() && p.cursor() == core::kFlicks);
    s.set("timeInFrames", true);
    CHECK(strip->timeText() == "25" && strip->lengthText() == "100");
    type("40");
    CHECK(p.cursor() == p.grid().time(40) && strip->timeText() == "40");
    s.remove("timeInFrames");
}

static void zoom(MainWindow &w, Settings &s) {
    Player &p = w.player();
    ToolStrip *strip = w.timeline()->strip();
    EngineView *v = w.preview();
    const auto wheel = [&](QPointF at, int d, Qt::KeyboardModifiers m) { QWheelEvent e(at, v->mapToGlobal(at), {}, {0, d}, Qt::NoButton, m, Qt::NoScrollPhase, false); QApplication::sendEvent(v, &e); };
    const QPointF spot(v->width() * .3, v->height() * .4);
    const auto under = [&] {                               // точка кадра под мышью, доли
        const double k = v->devicePixelRatioF();
        const auto size = w.workspace().project().settings();
        const core::Rect r = core::zoomedFrame(qRound(v->width() * k), qRound(v->height() * k), size->width, size->height, p.zoom());
        return QPointF((spot.x() * k - r.x) / r.w, (spot.y() * k - r.y) / r.h);
    };
    const QPointF before = under();
    wheel(spot, 120, {});
    CHECK(p.zoom().k == 1 && strip->zoomBox()->shown() == "Весь кадр");
    for (int i = 0; i < 4; ++i) wheel(spot, 120, Qt::ControlModifier);
    CHECK(std::abs(p.zoom().k - 2.4414) < .001 && strip->zoomBox()->shown() == "244 %" && QLineF(before, under()).length() < .004);
    save(w, "player_zoom");
    const auto y = p.zoom().y, x = p.zoom().x;
    wheel(spot, -120, {});
    CHECK(p.zoom().y > y && p.zoom().x == x);
    wheel(spot, -120, Qt::ShiftModifier);
    CHECK(p.zoom().x > x);
    // Карта кадра: щелчок ставит середину вида, колёсико приближает
    const QPoint corner(v->width() - 14 - 66, v->height() - 14 - 37);
    QTest::mousePress(v, Qt::LeftButton, {}, corner);
    QTest::mouseMove(v, corner - QPoint(200, 200));
    CHECK(p.zoom().x < .3 && p.zoom().y < .3);
    QTest::mouseRelease(v, Qt::LeftButton, {}, corner);
    const double k = p.zoom().k;
    wheel(corner, 120, {});
    CHECK(std::abs(p.zoom().k - k * 1.25) < 1e-6);
    // Размер окна меняется — середина остаётся
    p.setZoom(core::Zoom{4, .5, .5});
    w.resize(w.width() - 60, w.height() - 40);
    QTest::qWait(60);
    CHECK(p.zoom().k == 4 && std::abs(p.zoom().x - .5) < 1e-9);
    w.resize(w.width() + 60, w.height() + 40);
    // Список
    // Качество просмотра: выбор помнится
    CHECK(option(s, "quality").toString() == "auto");
    {
        const auto l = strip->zoomBox()->more();
        CHECK(l.size() == 6 && l[0].line && !l[1].enabled && l[2].checked && l[2].enabled && !l[4].checked);
        l[4].run();
        CHECK(s.value("quality").toString() == "half" && strip->zoomBox()->more()[4].checked && !strip->zoomBox()->more()[2].checked);
        l[2].run();
    }
    // Дальше целого кадра: он посередине, вокруг поле; назад — ровно весь кадр
    p.setZoom(core::Zoom{});
    wheel(spot, -120, Qt::ControlModifier);
    CHECK(std::abs(p.zoom().k - .8) < 1e-9 && strip->zoomBox()->shown() == "80 %");
    QTest::qWait(120);
    save(w, "player_zoom_far");
    wheel(spot, 120, Qt::ControlModifier);
    CHECK(p.zoom().k == 1 && strip->zoomBox()->shown() == "Весь кадр");
    strip->zoomBox()->setCurrent(2);
    CHECK(p.zoom().k == .5);
    strip->zoomBox()->setCurrent(3);
    CHECK(p.zoom().k == 2 && strip->zoomBox()->shown() == "200 %");
    QTest::keyClick(strip->zoomBox(), Qt::Key_Space);
    QTest::qWait(40);
    Menu *m = strip->zoomBox()->findChild<Menu *>();
    CHECK(m && m->items().size() == 13 && m->items()[3].checked && !m->items()[8].enabled && m->items()[9].text == "Авто");
    if (m) { save(*m, "player_zoom_list"); m->close(); QTest::qWait(30); }
    // Приближение не мешает воспроизведению
    // Занятая машина облака может запнуться сама: настоящая ошибка повторится все три раза
    bool smooth = false;
    for (int again = 0; again < 3 && !smooth; ++again) {
        const int missed = p.transport().gaps();
        p.go(0, false);
        p.toggle(false);
        for (int i = 0; i < 40; ++i) { wheel(spot, i % 8 < 4 ? 120 : -120, Qt::ControlModifier); QTest::qWait(15); }
        smooth = p.playing() && p.transport().gaps() == missed;
        p.stop();
    }
    CHECK(smooth);
    strip->zoomBox()->setCurrent(0);
    CHECK(p.zoom() == core::Zoom{});
    // Скорость просмотра: список, подсветка, на ходу
    ComboBox *speed = strip->speedBox();
    CHECK(speed->isEnabled() && speed->shown() == "1×" && p.speed() == 1);
    speed->setCurrent(6);
    CHECK(p.speed() == 2 && speed->shown() == "2×");
    p.go(0, false);
    p.toggle(false);
    QElapsedTimer t;
    CHECK(until([&] { return p.place() > 0; }, 2000));
    t.start();
    const auto a = p.place();
    QTest::qWait(700);
    const double twice = double(p.place() - a) / double(core::kFlicks) / (double(t.elapsed()) / 1000);
    CHECK(std::abs(twice - 2) < .15);
    bool slow = false;
    for (int again = 0; again < 3 && !slow; ++again) {
        const int missed = p.transport().gaps();
        speed->setCurrent(0);
        QTest::qWait(150);
        t.restart();
        const auto b = p.place();
        QTest::qWait(700);
        const double rate = double(p.place() - b) / double(core::kFlicks) / (double(t.elapsed()) / 1000);
        slow = p.playing() && std::abs(rate - .25) < .05 && p.transport().gaps() == missed && speed->shown() == "0,25×";
    }
    CHECK(slow);
    for (int i = 0; i < 7; ++i) {                      // надпись влезает при любой скорости
        speed->setCurrent(i);
        QTest::qWait(1);
        CHECK(theme::textWidth(speed->shown(), theme::inter()) <= speed->width() - 30);
    }
    speed->setCurrent(0);
    save(w, "player_speed");
    QTest::keyClick(speed, Qt::Key_Space);
    QTest::qWait(40);
    if (Menu *menu = speed->findChild<Menu *>()) { CHECK(menu->items().size() == 7 && menu->items()[0].checked); save(*menu, "player_speed_list"); menu->close(); QTest::qWait(30); } else CHECK(!"списка скорости нет");
    p.stop();
    speed->setCurrent(3);
    CHECK(p.speed() == 1 && speed->width() == 52);
    // Громкость помнится
    CHECK(strip->volume()->isEnabled() && strip->volume()->value() == 100);
    strip->volume()->setValue(40);
    CHECK(s.value("volume").toInt() == 40);
    strip->volume()->setValue(100);
    // Спрятался элемент с фокусом — фокус не прыгает к соседу
    strip->zoomBox()->setFocus(Qt::TabFocusReason);
    w.commands().trigger("full");
    QTest::qWait(30);
    CHECK(!qobject_cast<QAbstractButton *>(QApplication::focusWidget()) && !qobject_cast<QAbstractSlider *>(QApplication::focusWidget()));
    w.commands().trigger("full");
    QTest::qWait(30);
}

// Панель в отдельном окне и во весь экран: просмотр живёт дальше
static void places(MainWindow &w) {
    Player &p = w.player();
    p.go(0, false);
    p.toggle(false);
    w.detach(Panel::Preview);
    QTest::qWait(300);
    const auto a = p.stage().stats().frame;
    CHECK(until([&] { return p.stage().stats().frame > a; }, 2000) && p.playing());
    w.dock(Panel::Preview);
    QTest::qWait(100);
    const auto b = p.stage().stats().frame;
    CHECK(until([&] { return p.stage().stats().frame > b; }, 2000));
    p.stop();
}

// Что нарисовал движок в этом месте окна
static QImage engineShot(EngineView &v) {
    auto got = std::make_shared<QImage>();
    auto done = std::make_shared<std::atomic<bool>>(false);
    v.engine().capture(v.hwnd(), [=](int width, int height, std::vector<UINT> dots) { *got = QImage(reinterpret_cast<const uchar *>(dots.data()), width, height, width * 4, QImage::Format_RGB32).copy(); *done = true; });
    CHECK(until([&] { return done->load(); }));
    return *got;
}
// Окно вместе с таймлайном: сам Qt места движка в снимок не берёт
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

// Таймлайн: дорожки, масштаб, прокрутка, тяга курсора, слежение
// QTest без нажатой кнопки двигает настоящий курсор; здесь событие идёт прямо виджету
static void slide(QWidget *w, QPoint at) {
    QMouseEvent e(QEvent::MouseMove, QPointF(at), w->mapToGlobal(QPointF(at)), Qt::NoButton, QGuiApplication::mouseButtons(), {});
    QApplication::sendEvent(w, &e);
}

static void tracks(MainWindow &w, Settings &s) {
    Player &p = w.player();
    TimelinePanel &t = *w.timeline();
    EngineView *v = t.view();
    const auto second = [](double x) { return std::int64_t(x * double(core::kFlicks)); };
    const auto near_ = [](double a, double b, double e) { return std::abs(a - b) <= e; };
    const auto still = [&] { QTest::qWait(260); };          // плавные переходы кончились
    const double width = v->width();
    // Ролик добавили в пустой проект — он виден целиком
    CHECK(until([&] { return p.strips()->stats().quiet && p.strips()->stats().read > 3; }) && p.strips()->stats().waves >= 1);
    saveWhole(w, "полоски");
    CHECK(t.rows().rows.size() == 2 && core::lanesHeight(t.lanes()) <= v->height() - 24);     // новый проект — «Видео 1» и «Аудио 1»
    {   // дальше нужны четыре дорожки
        core::Project more = w.workspace().project();
        core::addTrack(more, core::TrackType::Video, "Видео");
        core::addTrack(more, core::TrackType::Audio, "Аудио");
        w.workspace().edit(more, "Ещё дорожки");
    }
    CHECK(t.rows().rows.size() == 4 && t.lanes().size() == 4);
    CHECK(t.bar()->thumb().isEmpty() && t.scale()->isEnabled());
    const double before = t.shown().scale;
    // Две минуты: видео со звуком, реплики, маска, музыка, запертая и выключенная дорожки
    core::Project q = w.workspace().project();
    core::Id film, song, video, audio, second1;
    q.each<core::Media>([&](const core::Media &m) { if (m.type == 0) film = m.id; });
    q.each<core::Track>([&](const core::Track &x) { if (x.main) (x.type == 0 ? video : audio) = x.id; else if (x.type == 1) second1 = x.id; });
    core::Media music; music.id = core::Id::make(); music.type = 1; music.path = "C:/музыка.mp3"; music.duration = second(200); q.put(music); song = music.id;
    std::vector<core::Id> old, spare;
    q.each<core::Track>([&](const core::Track &x) { if (x.type == 0 && !x.main) spare.push_back(x.id); });
    for (const core::Id &id : spare) q.erase<core::Track>(id);      // на масштабе 150 % места мало: пять дорожек помещаются всегда
    q.each<core::Clip>([&](const core::Clip &c) { old.push_back(c.id); });
    for (const core::Id &id : old) q.erase<core::Clip>(id);
    for (int i = 0; i < 30; ++i) for (const core::Id &on : {video, audio}) { core::Clip c; c.id = core::Id::make(); c.track = on; c.media = film; c.start = second(i * 4); c.length = second(4); if (i == 2) { c.speedNum = 3; c.speedDen = 2; c.out = 0; } q.put(c); }
    { core::Clip c; c.id = core::Id::make(); c.track = second1; c.media = song; c.start = second(3); c.length = second(80); q.put(c); }
    const core::Id subs = core::addTrack(q, core::TrackType::Subs, "Субтитры", true), masks = core::addTrack(q, core::TrackType::Mask, "Маски", true);
    for (int i = 0; i < 40; ++i) { core::Cue c; c.id = core::Id::make(); c.track = subs; c.start = second(i * 3 + .2); c.end = second(i * 3 + 2.6); c.text = "Сначала проверим звук"; q.put(c); }
    { core::Mask m; m.id = core::Id::make(); m.track = masks; m.start = second(6); m.end = second(30); q.put(m); core::Track x = *q.get<core::Track>(masks); x.locked = true; q.put(x); }
    w.workspace().edit(q, "Проба");
    CHECK(t.rows().rows.size() == 5 && p.end() == second(120));
    CHECK(t.shown().scale == before);                       // масштаб сам не меняется
    t.setView({0, 20});
    until([&] { return p.strips()->stats().quiet; });
    QTest::qWait(300);
    saveWhole(w, "дорожки");
    {
        const QImage i = engineShot(*v);
        const double k = v->devicePixelRatioF();
        const auto dot = [&](double sec, int row) { return i.pixel(int(sec * 20 * k), int((24 + t.lanes()[std::size_t(row)].y + t.lanes()[std::size_t(row)].h * .85) * k)) & 0xffffff; };
        CHECK(dot(1.9, 0) == 0x3b4450 && dot(2.8, 0) == 0x1b1b1b && dot(3.5, 2) != 0x1b1b1b && dot(3.5, 2) != 0x364250);   // на видео — кадры
    }
    // «Показать весь таймлайн»
    w.commands().trigger("timeline.fit");
    still();
    CHECK(near_(t.shown().x(120), width * .96, 1) && t.shown().start == 0);
    // Ctrl и колёсико: точка под мышью на месте; ползунок показывает масштаб
    const auto wheel = [&](double x, double y, int turn, Qt::KeyboardModifiers m = {}, int side = 0) {
        QWheelEvent e(QPointF(x, y), v->mapToGlobal(QPointF(x, y)), {}, QPoint(side, turn), {}, m, Qt::NoScrollPhase, false);
        QApplication::sendEvent(v, &e);
    };
    const double at = t.shown().at(300);
    const int slider = t.scale()->value();
    for (int i = 0; i < 6; ++i) { wheel(300, 60, 120, Qt::ControlModifier); QTest::qWait(16); }
    still();
    CHECK(near_(t.shown().at(300), at, .02) && near_(t.shown().scale, width * .96 / 120 * std::pow(1.25, 6), .01) && t.scale()->value() > slider && !t.bar()->thumb().isEmpty());
    for (int i = 0; i < 80; ++i) wheel(300, 60, 120, Qt::ControlModifier);
    still();
    CHECK(near_(t.shown().scale, 48000, 1) && near_(t.shown().at(300), at, .02));
    QTest::qWait(300);
    saveWhole(w, "дорожки_крупно");
    // Колёсико: время, когда дорожки помещаются; Shift — всегда время; дальше края — не уезжает
    t.setView({40, 50});
    // На 200 % окно крошечное, и дорожки не помещаются: там время — с Shift
    const Qt::KeyboardModifiers along = core::lanesHeight(t.lanes()) <= v->height() - 24 ? Qt::NoModifier : Qt::ShiftModifier;
    wheel(300, 60, -120, along);
    still();
    CHECK(near_(t.shown().start, 40 + width * .1 / 50, .01));
    wheel(300, 60, 120, Qt::ShiftModifier);
    still();
    CHECK(near_(t.shown().start, 40, .01));
    for (int i = 0; i < 100; ++i) wheel(300, 60, 120, along);
    still();
    CHECK(t.shown().start == 0);
    wheel(300, 60, 0, {}, -240);
    still();
    CHECK(near_(t.shown().start, width * .2 / 50, .01));
    // Дорожек больше, чем помещается: колёсико листает их; полоска справа
    core::Project tall = w.workspace().project();
    for (int i = 0; i < 12; ++i) core::addTrack(tall, core::TrackType::Image, "Картинки", false);
    w.workspace().edit(tall, "Ещё дорожки");
    CHECK(core::lanesHeight(t.lanes()) > v->height() - 24);
    const auto scroll = [&] { return std::get<engine::TimelineScene>(v->scene()).scroll; };
    const double start = t.shown().start;
    wheel(300, 60, -120);
    CHECK(scroll() == 48 && t.shown().start == start);
    saveWhole(w, "дорожки_много");
    for (int i = 0; i < 40; ++i) wheel(300, 60, -120);
    CHECK(scroll() == core::lanesHeight(t.lanes()) - (v->height() - 24));
    QTest::mousePress(v, Qt::LeftButton, {}, QPoint(int(width) - 5, v->height() - 6));
    slide(v, QPoint(int(width) - 5, 26));
    QTest::mouseRelease(v, Qt::LeftButton, {}, QPoint(int(width) - 5, 26));
    CHECK(scroll() == 0);
    w.commands().trigger("undo");
    CHECK(t.rows().rows.size() == 5 && scroll() == 0);
    s.set("touchpad", true);                               // тачпад: вверх-вниз — только дорожки
    wheel(300, 60, -120);
    still();
    CHECK(t.shown().start == start);
    for (int i = 0; i < 5; ++i) wheel(300, 60, 120);
    s.remove("touchpad");
    // Полоса прокрутки внизу
    t.setView({0, 50});
    const QRectF thumb = t.bar()->thumb();
    CHECK(near_(thumb.width(), t.bar()->width() * (width / 50) / 120, 1) && thumb.left() == 0);
    QTest::mousePress(t.bar(), Qt::LeftButton, {}, thumb.center().toPoint());
    slide(t.bar(), QPoint(t.bar()->width() + 50, 8));
    QTest::mouseRelease(t.bar(), Qt::LeftButton, {}, QPoint(t.bar()->width() + 50, 8));
    CHECK(near_(t.shown().x(120), width, 1));
    // Ползунок масштаба
    t.scale()->setValue(1000);
    CHECK(near_(t.shown().scale, 48000, 50));

    // Линейка: щелчок и протяжка
    t.setView({0, 20});
    const auto x = [&](double sec) { return int(std::lround(t.shown().x(sec))); };
    QTest::mouseClick(v, Qt::LeftButton, {}, QPoint(x(10), 10));
    CHECK(p.cursor() == p.grid().snap(second(10)));
    QTest::mousePress(v, Qt::LeftButton, {}, QPoint(x(10), 10));
    CHECK(t.dragging());
    slide(v, QPoint(x(20), 80));
    CHECK(p.cursor() == p.grid().snap(second(20)));
    QTest::mouseRelease(v, Qt::LeftButton, {}, QPoint(x(20), 80));
    CHECK(!t.dragging() && !p.playing());
    if (!until([&] { return p.stage().stats().exact && p.stage().stats().frame == p.grid().frame(p.cursor()) % 100; })) { const auto z = p.stage().stats(); std::printf("[НЕТ] кадр после протяжки: %lld, нужен %lld, точный %d\n", z.frame, p.grid().frame(p.cursor()) % 100, int(z.exact)); ++failed; }
    // Сама линия: рядом с ней указатель меняется, тянется и поверх клипа, без прыжка
    slide(v, QPoint(x(20) + 40, 60));
    CHECK(v->cursor().shape() == Qt::ArrowCursor);
    slide(v, QPoint(x(20) + 3, 60));
    CHECK(v->cursor().shape() == Qt::SizeHorCursor && std::get<engine::TimelineScene>(v->scene()).bright);
    QTest::mousePress(v, Qt::LeftButton, {}, QPoint(x(20) + 3, 60));
    slide(v, QPoint(x(20) + 5, 60));
    CHECK(p.cursor() == second(20) && !t.dragging());      // ещё не потянули
    slide(v, QPoint(x(25) + 3, 60));
    CHECK(t.dragging() && p.cursor() == second(25));
    QTest::mouseRelease(v, Qt::LeftButton, {}, QPoint(x(25) + 3, 60));
    // Щелчок по пустому месту ставит курсор, по клипу — нет
    t.setView({24, 20});
    int empty = 24 + t.lanes()[0].y + t.lanes()[0].h / 2;
    QTest::mouseClick(v, Qt::LeftButton, {}, QPoint(x(32.9), empty));
    CHECK(p.cursor() == p.grid().snap(second(32.9)));
    QTest::mouseClick(v, Qt::LeftButton, {}, QPoint(x(40), empty));
    CHECK(p.cursor() == p.grid().snap(second(32.9)));
    // Имя клипа — подсказкой, клип под мышью светлее
    slide(v, QPoint(x(40), empty));
    CHECK(v->toolTip() == "Сначала проверим звук" && std::get<engine::TimelineScene>(v->scene()).hover);
    // Тянут к краю — таймлайн едет
    QTest::mousePress(v, Qt::LeftButton, {}, QPoint(x(40), 10));
    slide(v, QPoint(int(width) + 60, 10));
    CHECK(until([&] { return t.shown().start > 29; }, 3000) && p.cursor() > second(24 + width / 20 + 4));
    QTest::mouseRelease(v, Qt::LeftButton, {}, QPoint(int(width) + 60, 10));
    QTest::qWait(30);
    const auto stood = t.shown().start;
    QTest::qWait(60);
    CHECK(t.shown().start == stood);
    // Курсор ушёл за край от клавиши — таймлайн за ним
    key(w, VK_HOME);
    still();
    CHECK(p.cursor() == 0 && t.shown().start == 0);

    // Воспроизведение: линия до середины, дальше стоит она, а едут клипы
    t.setView({0, 200});
    p.go(second(1), false);
    key(w, VK_SPACE);
    QTest::qWait(300);
    CHECK(p.playing() && t.shown().start == 0);
    const auto line = [&] { return t.shown().x(double(p.place()) / double(core::kFlicks)); };
    CHECK(until([&] { return t.shown().start > .5; }, 8000) && near_(line(), width / 2, 6));
    saveWhole(w, "дорожки_играет");
    wheel(300, 60, 360);                                   // прокрутить рукой нельзя: держится за линию
    CHECK(near_(line(), width / 2, 6));
    until([&] { return t.shown().start > 2; }, 8000);      // у самого начала мельче, не сдвинув линию, нельзя
    wheel(100, 60, -120, Qt::ControlModifier);             // масштаб — вокруг линии
    still();
    CHECK(near_(line(), width / 2, 6) && near_(t.shown().scale, 160, .1));
    // Потянули бегущую линию: видео ждёт, потом играет с нового места
    // Медленная машина может отстать от линии на несколько точек: тогда мышь взяла бы клип под ней
    for (int i = 0; i < 5; ++i) {
        QTest::mousePress(v, Qt::LeftButton, {}, QPoint(int(std::lround(line())), 60));
        slide(v, QPoint(int(width / 2) + 80, 60));
        if (t.dragging()) break;
        t.cancel();
        QTest::mouseRelease(v, Qt::LeftButton, {}, QPoint(int(width / 2) + 80, 60));
        t.setPicked({});
        still();
    }
    CHECK(t.dragging() && !p.playing());
    const auto held = p.cursor();
    QTest::qWait(80);
    CHECK(p.cursor() == held);
    QTest::mouseRelease(v, Qt::LeftButton, {}, QPoint(int(width / 2) + 80, 60));
    CHECK(p.playing() && p.cursor() == held && until([&] { return p.place() > held + second(.2); }));
    still();
    CHECK(near_(line(), width / 2, 6));                     // стояла правее середины — таймлайн подъехал
    // Остановили с возвратом
    p.go(second(100), false);
    QTest::qWait(300);
    CHECK(near_(line(), width / 2, 8));
    key(w, VK_SPACE);
    still();
    CHECK(!p.playing() && p.cursor() == second(100) && t.shown().x(100) >= 0 && t.shown().x(100) <= width);
    p.go(second(2), false);
    still();
    CHECK(near_(t.shown().start, std::max(0., 2 - width / 2 / t.shown().scale), .01));
    // Весь ролик виден — ничего не едет
    w.commands().trigger("timeline.fit");
    still();
    key(w, VK_SPACE);
    QTest::qWait(200);
    CHECK(t.shown().start == 0);
    key(w, VK_SPACE);
    // Вынесли таймлайн: рисуется и там
    w.detach(Panel::Timeline);
    QTest::qWait(200);
    CHECK(engineShot(*v).width() > 100);
    w.dock(Panel::Timeline);
    QTest::qWait(100);
    w.commands().trigger("undo");
    CHECK(p.end() == second(4) && t.rows().rows.size() == 4);
    t.fitAll();
    p.go(0, false);
    still();
}

// Выделение, перенос, копия, подрезка, магнит — мышью, как человек
static void arranging(MainWindow &w, Settings &s) {
    Player &p = w.player();
    TimelinePanel &t = *w.timeline();
    EngineView *v = t.view();
    const auto second = [](double x) { return std::int64_t(std::llround(x * double(core::kFlicks))); };
    const auto &now = [&]() -> const core::Project & { return w.workspace().project(); };
    const auto &doc = w.workspace().session().doc;
    const auto title = [&] { const auto &x = doc.state(); return x.pos ? QString::fromStdString(x.steps[x.pos - 1]->title) : QString(); };
    core::Project q = now();
    core::Id film, v1, a1;
    q.each<core::Media>([&](const core::Media &m) { if (m.type == 0) film = m.id; });
    q.each<core::Track>([&](const core::Track &x) { if (x.main) (x.type == 0 ? v1 : a1) = x.id; });
    std::vector<core::Id> old, spare;
    q.each<core::Clip>([&](const core::Clip &c) { old.push_back(c.id); });
    q.each<core::Track>([&](const core::Track &x) { if (!x.main) spare.push_back(x.id); });
    for (const core::Id &id : old) q.erase<core::Clip>(id);
    for (const core::Id &id : spare) q.erase<core::Track>(id);
    const core::Id v2 = core::addTrack(q, core::TrackType::Video, "Видео", false);
    const auto put = [&](int n, const core::Id &on, double at, double length, double in, int link) { core::Clip c; c.id = {30, std::uint64_t(n)}; c.track = on; c.media = film; c.start = second(at); c.length = second(length); c.in = second(in); if (link) c.link = {31, std::uint64_t(link)}; q.put(c); };
    put(1, v1, 0, 3, 0, 1); put(2, a1, 0, 3, 0, 1);
    put(3, v1, 5, 2, 1, 2); put(4, a1, 5, 2, 1, 2);
    put(5, v2, 8, 1, 0, 0);
    w.workspace().edit(q, "Проба");
    const core::Id A{30, 1}, Aa{30, 2}, B{30, 3}, Ba{30, 4}, X{30, 5};
    t.setView({0, 40});
    const auto row = [&](const core::Id &track) { for (int i = 0; i < int(t.rows().rows.size()); ++i) if (t.rows().rows[std::size_t(i)]->track->id == track) return i; return -1; };
    const auto y = [&](const core::Id &track) { const core::Lane l = t.lanes()[std::size_t(row(track))]; return 24 + l.y + l.h / 2; };
    const auto at = [&](double sec, const core::Id &track) { return QPoint(int(std::lround(t.shown().x(sec))), y(track)); };
    const auto start = [&](const core::Id &id) { const auto c = now().get<core::Clip>(id); return c ? double(c->start) / double(core::kFlicks) : -1; };
    const auto end = [&](const core::Id &id) { const auto c = now().get<core::Clip>(id); return double(c->start + c->length) / double(core::kFlicks); };
    const auto near_ = [](double a, double b) { return std::abs(a - b) < 1e-4; };
    Qt::KeyboardModifiers held;
    const auto down = [&](QPoint a, Qt::KeyboardModifiers m = {}) { QTest::mousePress(v, Qt::LeftButton, m, a); };
    const auto move = [&](QPoint a, Qt::KeyboardModifiers m = {}) { held = m; QMouseEvent e(QEvent::MouseMove, QPointF(a), v->mapToGlobal(QPointF(a)), Qt::NoButton, Qt::LeftButton, m); QApplication::sendEvent(v, &e); };
    const auto up = [&](QPoint a, Qt::KeyboardModifiers m = {}) { QTest::mouseRelease(v, Qt::LeftButton, m, a); };
    p.go(second(9), false);
    const auto usual = std::exchange(t.heldKeys, [&] { return held; });
    s.set("magnet", false);
    // Щелчок выделяет, Ctrl добавляет и убирает, пустое место и просмотр снимают
    w.setTab(Tab::Subs);
    QTest::mouseClick(v, Qt::LeftButton, {}, at(1, v1));
    CHECK(t.picked() == core::Picked{A} && w.tab() == Tab::Subs && p.cursor() == second(9));
    QTest::mouseClick(v, Qt::LeftButton, Qt::ControlModifier, at(6, v1));
    CHECK((t.picked() == core::Picked{A, B}));
    QTest::mouseClick(v, Qt::LeftButton, Qt::ControlModifier, at(1, v1));
    CHECK(t.picked() == core::Picked{B});
    QTest::mouseClick(v, Qt::LeftButton, {}, at(1, a1));
    CHECK(t.picked() == core::Picked{Aa} && w.tab() == Tab::Sound);     // звук — вкладка «Звук»
    saveWhole(w, "выбран_звук");
    QTest::mouseClick(v, Qt::LeftButton, {}, at(4, v1));
    CHECK(t.picked().empty() && p.cursor() == second(4));
    w.commands().trigger("select.all");
    CHECK(t.picked().size() == 5);
    QTest::mousePress(w.preview(), Qt::LeftButton, {}, QPoint(20, 20));
    QTest::mouseRelease(w.preview(), Qt::LeftButton, {}, QPoint(20, 20));
    CHECK(t.picked().empty());
    // Рамка
    down(at(3.5, v2) + QPoint(0, 0)); move(at(4, v2)); move(at(5.5, a1));
    CHECK((t.picked() == core::Picked{B, Ba}) && t.arranging());
    saveWhole(w, "рамка");
    up(at(5.5, a1));
    CHECK((t.picked() == core::Picked{B, Ba}) && !t.arranging() && p.cursor() == second(4));
    // Перенос: звук вместе с видео, просмотр меняется на ходу, один шаг отмены
    p.go(second(3.2), false);
    const auto steps = doc.state().pos;
    down(at(1, v1)); move(at(1.2, v1)); move(at(1.8, v1));
    CHECK(near_(start(A), 0) && t.arranging() && t.picked() == core::Picked{A});          // проект ещё прежний
    CHECK(until([&] { return p.stage().stats().exact && p.stage().stats().frame >= 0; }));
    saveWhole(w, "перенос");
    up(at(1.8, v1));
    CHECK(near_(start(A), .8) && near_(start(Aa), .8) && doc.state().pos == steps + 1 && title() == "Перенос" && t.picked() == core::Picked{A});
    w.commands().trigger("undo");
    CHECK(near_(start(A), 0) && near_(start(Aa), 0));
    // Esc возвращает всё, шага нет
    down(at(1, v1)); move(at(2, v1)); move(at(2.5, v1));
    CHECK(t.cancel() && !t.arranging() && near_(start(A), 0) && doc.state().pos == steps && p.end() == second(9));
    up(at(2.5, v1));
    CHECK(near_(start(A), 0) && doc.state().pos == steps);
    // На дорожку выше; неосновная опустевшая дорожка исчезает
    down(at(6, v1)); move(at(6.1, v1)); move(at(5.5, v2));
    up(at(5.5, v2));
    CHECK(now().get<core::Clip>(B)->track == v2 && near_(start(B), 4.52) && near_(start(Ba), 4.52));
    w.commands().trigger("undo");
    down(at(8.5, v2)); move(at(8.4, v2)); move(at(8.5, v1)); up(at(8.5, v1));
    CHECK(now().get<core::Clip>(X)->track == v1 && row(v2) == -1);
    w.commands().trigger("undo");
    CHECK(row(v2) == 0);
    // Выше всех дорожек — новая; синяя линия показывает, где
    down(at(1, v1)); move(at(1.2, v1)); move({at(1, v1).x(), 5});
    CHECK(std::get<engine::TimelineScene>(v->scene()).insert == 0);
    saveWhole(w, "новая_дорожка");
    up({at(1, v1).x(), 5});
    CHECK(t.rows().rows.size() == 4 && t.rows().rows[0]->bars.size() == 1 && t.rows().rows[0]->bars[0].id == A);
    w.commands().trigger("undo");
    // Ctrl — копия, на месте оригинала пунктир
    down(at(1, v1), Qt::ControlModifier); move(at(1.5, v1), Qt::ControlModifier); move(at(11, v1), Qt::ControlModifier);
    CHECK(std::get<engine::TimelineScene>(v->scene()).ghosts && std::get<engine::TimelineScene>(v->scene()).ghosts->size() == 2);
    saveWhole(w, "копия");
    up(at(11, v1), Qt::ControlModifier);
    CHECK(now().table(core::Kind::Clip).size() == 7 && near_(start(A), 0) && title() == "Копия" && t.picked().size() == 2 && !t.picked().count(A));
    w.commands().trigger("undo");
    CHECK(now().table(core::Kind::Clip).size() == 5 && t.picked().empty());
    // Подрезка: просмотр показывает край, курсор стоит
    p.go(second(8.4), false);
    CHECK(until([&] { return p.stage().stats().exact; }));
    const QPoint edge = at(3, v1) - QPoint(3, 0);
    move(edge);
    { QMouseEvent e(QEvent::MouseMove, QPointF(edge), v->mapToGlobal(QPointF(edge)), Qt::NoButton, Qt::NoButton, {}); QApplication::sendEvent(v, &e); }
    CHECK(v->cursor().shape() == Qt::SizeHorCursor);
    down(edge); move(edge - QPoint(20, 0)); move(edge - QPoint(40, 0));
    CHECK(until([&] { return p.stage().stats().frame == 49; }) && p.cursor() == second(8.4));
    saveWhole(w, "подрезка");
    up(edge - QPoint(40, 0));
    CHECK(near_(end(A), 2) && near_(end(Aa), 2) && title() == "Подрезка" && until([&] { return p.stage().stats().frame == p.grid().frame(second(8.4)); }));
    w.commands().trigger("undo");
    // Магнит: S и кнопка; край встаёт точно к соседу
    w.commands().trigger("magnet");
    CHECK(optionOn(s, "magnet"));
    down(at(1, v1)); move(at(1.5, v1)); move(at(2.9, v1));
    CHECK(std::get<engine::TimelineScene>(v->scene()).caught >= 0);
    saveWhole(w, "магнит");
    up(at(2.9, v1));
    CHECK(near_(start(A), 2) && near_(end(A), start(B)) && std::get<engine::TimelineScene>(v->scene()).caught < 0);
    w.commands().trigger("undo");
    // И курсор цепляется за край клипа
    QTest::mousePress(v, Qt::LeftButton, {}, QPoint(at(4, v1).x(), 10));
    move({at(4.9, v1).x(), 10});
    CHECK(p.cursor() == second(5));
    up({at(4.9, v1).x(), 10});
    CHECK(p.cursor() == second(5));
    // Запертая дорожка: клип не берётся, пара разошлась — пометка
    core::Project locked = now();
    { core::Track x = *locked.get<core::Track>(a1); x.locked = true; locked.put(x); }
    w.workspace().edit(locked, "Замок");
    QTest::mouseClick(v, Qt::LeftButton, {}, at(6, a1));
    CHECK(t.picked().empty());
    down(at(1, v1)); move(at(1.3, v1)); move(at(2, v1)); up(at(2, v1));
    const auto apart = std::get<engine::TimelineScene>(v->scene()).apart;
    CHECK(near_(start(A), 1) && near_(start(Aa), 0) && apart && apart->count(A) && apart->at(A) == "−25 кадров");
    saveWhole(w, "разошлись");
    // Отмена посреди движения: начатое бросается
    down(at(2, v1)); move(at(2.3, v1)); move(at(3, v1));
    w.commands().trigger("undo");
    CHECK(!t.arranging() && near_(start(A), 0));
    up(at(3, v1));
    CHECK(near_(start(A), 0));
    // Во время воспроизведения перенос не останавливает просмотр
    w.commands().trigger("undo");
    p.go(0, false);
    key(w, VK_SPACE);
    CHECK(p.playing());
    down(at(8.5, v2)); move(at(8.7, v2)); move(at(9.5, v2)); up(at(9.5, v2));
    CHECK(p.playing() && near_(start(X), 9));
    key(w, VK_SPACE);
    w.commands().trigger("undo");
    w.commands().trigger("undo");
    s.remove("magnet");
    t.heldKeys = usual;
    CHECK(p.end() == second(4) && t.picked().empty());
    p.go(0, false);
    t.fitAll();
    QTest::qWait(260);
}

// Разрез, удаление, вставка, «Соединить», сдвиг с Shift и меню правой кнопки
static void montage(MainWindow &w, Settings &s) {
    Player &p = w.player();
    TimelinePanel &t = *w.timeline();
    EngineView *v = t.view();
    const auto second = [](double x) { return std::int64_t(std::llround(x * double(core::kFlicks))); };
    const auto &now = [&]() -> const core::Project & { return w.workspace().project(); };
    const auto title = [&] { const auto &x = w.workspace().session().doc.state(); return x.pos ? QString::fromStdString(x.steps[x.pos - 1]->title) : QString(); };
    const auto near_ = [](double a, double b) { return std::abs(a - b) < 1e-4; };
    core::Project q = now();
    core::Id film, v1, a1;
    q.each<core::Media>([&](const core::Media &m) { if (m.type == 0) film = m.id; });
    q.each<core::Track>([&](const core::Track &x) { if (x.main) (x.type == 0 ? v1 : a1) = x.id; });
    std::vector<core::Id> old, spare;
    q.each<core::Clip>([&](const core::Clip &c) { old.push_back(c.id); });
    q.each<core::Track>([&](const core::Track &x) { if (!x.main) spare.push_back(x.id); });
    for (const core::Id &id : old) q.erase<core::Clip>(id);
    for (const core::Id &id : spare) q.erase<core::Track>(id);
    const core::Id subs = core::addTrack(q, core::TrackType::Subs, "Субтитры", true);
    const auto put = [&](int n, const core::Id &on, double at, double length, double in, int link) { core::Clip c; c.id = {40, std::uint64_t(n)}; c.track = on; c.media = film; c.start = second(at); c.length = second(length); c.in = second(in); c.link = {41, std::uint64_t(link)}; q.put(c); };
    for (int i = 0; i < 3; ++i) { put(1 + i * 2, v1, i * 3, 3, .4 * i, i + 1); put(2 + i * 2, a1, i * 3, 3, .4 * i, i + 1); }
    { core::Cue c; c.id = {40, 9}; c.track = subs; c.start = second(6.4); c.end = second(8); c.text = "Привет"; q.put(c); }
    w.workspace().edit(q, "Проба");
    const core::Id A{40, 1}, B{40, 3}, C{40, 5}, Cue{40, 9};
    t.setView({0, 40});
    s.set("magnet", false);
    const auto row = [&](const core::Id &track) { for (int i = 0; i < int(t.rows().rows.size()); ++i) if (t.rows().rows[std::size_t(i)]->track->id == track) return i; return -1; };
    const auto at = [&](double sec, const core::Id &track) { const int n = row(track); CHECK(n >= 0 && n < int(t.lanes().size())); if (n < 0 || n >= int(t.lanes().size())) return QPoint(); const core::Lane l = t.lanes()[std::size_t(n)]; return QPoint(int(std::lround(t.shown().x(sec))), 24 + l.y + l.h / 2); };
    const auto piece = [&](const core::Id &id) { return core::pieceOf(now(), id); };
    const auto from = [&](const core::Id &id) { const auto x = piece(id); return x ? double(x->start) / double(core::kFlicks) : -1; };
    const auto till = [&](const core::Id &id) { const auto x = piece(id); return x ? double(x->end) / double(core::kFlicks) : -1; };
    const auto count = [&] { return int(now().table(core::Kind::Clip).size()); };
    const auto glide = [&](QPoint a, Qt::MouseButtons b, Qt::KeyboardModifiers m = {}) { QMouseEvent e(QEvent::MouseMove, QPointF(a), v->mapToGlobal(QPointF(a)), Qt::NoButton, b, m); QApplication::sendEvent(v, &e); };
    const auto scene = [&] { return std::get<engine::TimelineScene>(v->scene()); };
    p.go(second(1), false);
    // Временный ползунок: идёт за мышью, красный стоит; у самого красного и вне таймлайна его нет
    glide(at(4, v1), Qt::NoButton);
    CHECK(std::abs(scene().mouse - at(4, v1).x()) < 1 && p.cursor() == second(1));
    glide(at(1, v1), Qt::NoButton);
    CHECK(scene().mouse < 0);
    glide(at(3, v1), Qt::NoButton);
    CHECK(scene().mouse > 0);
    { QEvent gone(QEvent::Leave); QApplication::sendEvent(v, &gone); }
    CHECK(scene().mouse < 0);
    // «Обрезка»: линия под мышью, щелчок режет вместе со звуком, курсор — на разрез
    key(w, 'C');
    CHECK(until([&] { return t.tool() == TimelinePanel::Tool::Cut; }, 3000));      // на медленной машине клавиша доходит не сразу
    glide(at(4.01, v1), Qt::NoButton);
    CHECK(near_(scene().cut, 4) && scene().mouse < 0);          // у «Обрезки» над клипом своя линия
    saveWhole(w, "обрезка");
    QTest::mouseClick(v, Qt::LeftButton, {}, at(4, v1));
    CHECK(count() == 8 && near_(till(B), 4) && title() == "Разрез" && p.cursor() == second(4));
    const auto before = toasts(w).size();
    QTest::mouseClick(v, Qt::LeftButton, {}, at(3.01, v1));
    CHECK(count() == 8 && toasts(w).size() == before + 1 && toasts(w).contains("Здесь не разрезать"));
    glide(at(8.5, subs), Qt::NoButton);
    CHECK(scene().cut < 0);
    w.commands().trigger("undo");
    key(w, 'V');
    CHECK(t.tool() == TimelinePanel::Tool::Cursor && count() == 6 && scene().cut < 0);
    // Ctrl+B — по курсору
    p.go(second(7), false);
    w.commands().trigger("split");
    CHECK(count() == 8 && near_(till(C), 7) && near_(till(Cue), 8));
    w.commands().trigger("undo");
    // Удаление: всё правее подъехало, субтитры тоже, курсор вместе с ними, плашка
    CHECK(!w.commands().item("delete").enabled && !w.commands().item("copy").enabled);
    QTest::mouseClick(v, Qt::LeftButton, {}, at(4, v1));
    p.go(second(7), false);
    w.commands().trigger("delete");
    CHECK(count() == 4 && near_(from(C), 3) && near_(from(Cue), 3.4) && p.cursor() == second(4) && title() == "Удаление" && toasts(w).contains("Вырезано 3,0 с"));
    CHECK(scene().gone && !scene().gone->empty());
    w.commands().trigger("undo");
    CHECK(count() == 6 && near_(from(C), 6) && scene().fades && scene().fades->count(B) && scene().fades->at(B).flash);
    saveWhole(w, "вернулось");
    QTest::qWait(800);
    CHECK(!scene().fades);
    // Настройки: дырка остаётся; без анимации — сразу
    s.set("closeGaps", false);
    s.set("motion", false);
    QTest::mouseClick(v, Qt::LeftButton, {}, at(4, v1));
    w.commands().trigger("delete");
    CHECK(count() == 4 && near_(from(C), 6) && !scene().gone);
    w.commands().trigger("undo");
    s.remove("closeGaps");
    s.remove("motion");
    // Копировать и вставить на курсор; вставленное выделено
    QTest::mouseClick(v, Qt::LeftButton, {}, at(1, v1));
    w.commands().trigger("copy");
    p.go(second(9), false);
    w.commands().trigger("paste");
    CHECK(count() == 8 && t.picked().size() == 2 && title() == "Вставка" && p.end() == second(12));
    p.go(second(1), false);
    w.commands().trigger("paste");
    CHECK(count() == 10 && t.rows().rows.size() == 5);     // занято — новые дорожки
    saveWhole(w, "вставка");
    w.commands().trigger("undo");
    w.commands().trigger("undo");
    QTest::mouseClick(v, Qt::LeftButton, {}, at(7, v1));
    const auto till_ = p.end();
    w.commands().trigger("duplicate");
    CHECK(count() == 8 && p.end() == till_ && title() == "Дублирование");      // копия — на то же время, дорожкой выше
    w.commands().trigger("undo");
    // «Соединить»: щелчок берёт всех, цепочка у имени
    QTest::mouseClick(v, Qt::LeftButton, {}, at(1, v1));
    QTest::mouseClick(v, Qt::LeftButton, Qt::ControlModifier, at(7, subs));
    auto menu = t.menuAt(at(1, v1));
    const auto find = [&](const QString &name) { for (const MenuItem &m : menu) if (m.text == name) return m; return MenuItem(); };
    CHECK(find("Соединить").run && find("Удалить").right == "Delete" && find("Вырезать").right == "Ctrl+X" && find("Скорость…").run && t.picked().size() == 2);
    find("Соединить").run();
    CHECK(now().get<core::Clip>(A)->group && now().get<core::Clip>(A)->group == now().get<core::Cue>(Cue)->group && title() == "Соединение");
    QTest::mouseClick(v, Qt::LeftButton, {}, at(8.5, v1));
    QTest::mouseClick(v, Qt::LeftButton, {}, at(1, v1));
    CHECK(t.picked().size() == 3);
    QTest::qWait(200);
    saveWhole(w, "соединены");
    menu = t.menuAt(at(1, v1));
    find("Разъединить").run();
    CHECK(!now().get<core::Clip>(A)->group && !now().get<core::Clip>(A)->link);
    w.commands().trigger("undo");
    w.commands().trigger("undo");
    // Меню: звук, пустое место, щелчок вне выделения
    menu = t.menuAt(at(7, a1));
    CHECK(t.picked() == core::Picked{core::Id({40, 6})} && find("Эффект").sub && find("Скопировать настройки").run && find("Переход").run && find("Выключить клип").text.isEmpty() && find("Отделить голос от музыки").text.isEmpty());
    w.commands().trigger("clip.mute");
    CHECK(now().get<core::Clip>({40, 6})->off);
    w.commands().trigger("undo");
    menu = t.menuAt(at(2, subs));
    CHECK(menu.size() == 3 && menu[0].text == "Добавить текст здесь" && menu[0].run && find("Вставить").run && find("Поставить маркер здесь").run);
    {
        auto *m = new Menu(&t);
        m->set(menu);
        m->popupAt(v->mapToGlobal(at(2, subs)), 0);
        QTest::qWait(30);
        save(*m, "меню_пусто");
        m->close();
        delete m;
    }
    QMouseEvent right(QEvent::MouseButtonPress, QPointF(at(1, v1)), v->mapToGlobal(QPointF(at(1, v1))), Qt::RightButton, Qt::RightButton, {});
    QApplication::sendEvent(v, &right);
    QTest::qWait(30);
    Menu *shown = t.findChild<Menu *>();
    CHECK(shown && shown->isVisible());
    if (shown) { save(*shown, "меню_видео"); shown->close(); }
    QTest::qWait(30);
    // Край с Shift: всё правее едет вместе с ним
    const QPoint edge = at(3, v1) - QPoint(3, 0);
    QTest::mousePress(v, Qt::LeftButton, Qt::ShiftModifier, edge);
    glide(edge - QPoint(20, 0), Qt::LeftButton, Qt::ShiftModifier);
    glide(edge - QPoint(40, 0), Qt::LeftButton, Qt::ShiftModifier);
    saveWhole(w, "сдвиг");
    QTest::mouseRelease(v, Qt::LeftButton, Qt::ShiftModifier, edge - QPoint(40, 0));
    CHECK(near_(till(A), 2) && near_(from(B), 2) && near_(from(C), 5) && near_(from(Cue), 5.4) && title() == "Подрезка со сдвигом");
    w.commands().trigger("undo");
    CHECK(near_(from(C), 6));
    s.remove("magnet");
    w.commands().trigger("undo");
    CHECK(p.end() == second(4));
    p.go(0, false);
    t.fitAll();
    QTest::qWait(260);
}

// Дорожки, маркеры и отрезок для рендера
static void manage(MainWindow &w, Settings &s) {
    Player &p = w.player();
    TimelinePanel &t = *w.timeline();
    TrackHeads &h = *t.heads();
    EngineView *v = t.view();
    const auto second = [](double x) { return std::int64_t(std::llround(x * double(core::kFlicks))); };
    const auto &now = [&]() -> const core::Project & { return w.workspace().project(); };
    const auto &doc = w.workspace().session().doc;
    const auto title = [&] { const auto &x = doc.state(); return x.pos ? QString::fromStdString(x.steps[x.pos - 1]->title) : QString(); };
    const auto scene = [&] { return std::get<engine::TimelineScene>(v->scene()); };
    const auto find = [](const QList<MenuItem> &menu, const QString &name) { for (const MenuItem &m : menu) if (m.text == name) return m; return MenuItem(); };
    const auto names = [&] { QStringList l; for (const auto &r : t.rows().rows) l << QString::fromStdString(r->track->name); return l; };
    const auto undo = [&] { w.commands().trigger("undo"); };
    s.set("magnet", false);
    t.setView({0, 100});
    p.go(second(1), false);
    CHECK(names() == QStringList({"Видео 2", "Видео 1", "Аудио 1", "Аудио 2"}));
    const auto y = [&](int row) { return t.lanes()[std::size_t(row)].y + t.lanes()[std::size_t(row)].h / 2; };
    // Глаз, динамик, замок
    QTest::mouseClick(&h, Qt::LeftButton, {}, QPoint(163, y(1)));
    CHECK(!t.rows().rows[1]->track->visible && title() == "Видимость дорожки");
    QTest::mouseClick(&h, Qt::LeftButton, {}, QPoint(163, y(2)));
    CHECK(t.rows().rows[2]->track->muted && title() == "Звук дорожки");
    QTest::mouseClick(&h, Qt::LeftButton, {}, QPoint(183, y(1)));
    CHECK(t.rows().rows[1]->track->locked && title() == "Замок дорожки");
    saveWhole(w, "дорожки_выключены");
    undo(); undo(); undo();
    CHECK(t.rows().rows[1]->track->visible && !t.rows().rows[1]->track->locked && !t.rows().rows[2]->track->muted);
    // Имя: двойной щелчок, Enter, Esc, пустое — прежнее от программы
    const auto rename = [&](int row, const QString &text, int key) {
        QTest::mouseDClick(&h, Qt::LeftButton, {}, QPoint(40, y(row)));
        CHECK(h.field() && h.field()->selectedText() == h.field()->text());
        if (!h.field()) return;
        h.field()->setText(text);
        QTest::keyClick(h.field(), Qt::Key(key));
        CHECK(!h.field());
    };
    rename(1, "  Интервью ", Qt::Key_Return);
    CHECK(names()[1] == "Интервью" && title() == "Имя дорожки");
    rename(1, "Другое", Qt::Key_Escape);
    CHECK(names()[1] == "Интервью");
    rename(1, "", Qt::Key_Return);
    CHECK(names()[1] == "Видео 1");
    undo(); undo();
    // Переставить: синяя линия, звук выше видео не встаёт
    const auto slideHead = [&](QPoint a) { QMouseEvent e(QEvent::MouseMove, QPointF(a), h.mapToGlobal(QPointF(a)), Qt::NoButton, Qt::LeftButton, {}); QApplication::sendEvent(&h, &e); };
    QTest::mousePress(&h, Qt::LeftButton, {}, QPoint(40, y(1)));
    slideHead({40, y(1) - 8});
    slideHead({40, 2});
    CHECK(scene().insert < 0);                             // черты нет: дорожка сразу стоит на новом месте
    saveWhole(w, "дорожку_тянут");
    QTest::mouseRelease(&h, Qt::LeftButton, {}, QPoint(40, 2));
    CHECK(names() == QStringList({"Видео 1", "Видео 2", "Аудио 1", "Аудио 2"}) && title() == "Порядок дорожек" && scene().insert < 0);
    undo();
    QTest::mousePress(&h, Qt::LeftButton, {}, QPoint(40, y(3)));
    slideHead({40, y(3) - 8});
    slideHead({40, 2});
    QTest::mouseRelease(&h, Qt::LeftButton, {}, QPoint(40, 2));
    CHECK(names() == QStringList({"Видео 2", "Видео 1", "Аудио 2", "Аудио 1"}));
    undo();
    // Высота: край, двойной щелчок по краю, Alt и колёсико; Esc возвращает
    const int bottom = t.lanes()[0].y + t.lanes()[0].h, high = t.lanes()[0].h;
    QTest::mousePress(&h, Qt::LeftButton, {}, QPoint(40, bottom));
    slideHead({40, bottom + 10});
    slideHead({40, bottom + 30});
    CHECK(t.lanes()[0].h == high + 30 && now().get<core::Track>(t.rows().rows[0]->track->id)->height == 0);
    CHECK(t.cancel() && t.lanes()[0].h == high);
    QTest::mouseRelease(&h, Qt::LeftButton, {}, QPoint(40, bottom + 30));
    CHECK(t.lanes()[0].h == high);
    QTest::mousePress(&h, Qt::LeftButton, {}, QPoint(40, bottom));
    slideHead({40, bottom + 10});
    slideHead({40, bottom + 30});
    QTest::mouseRelease(&h, Qt::LeftButton, {}, QPoint(40, bottom + 30));
    CHECK(t.lanes()[0].h == high + 30 && title() == "Высота дорожек");
    QTest::mouseDClick(&h, Qt::LeftButton, {}, QPoint(40, t.lanes()[0].y + t.lanes()[0].h));
    CHECK(t.rows().rows[0]->track->height == 0);
    undo(); undo();
    const auto steps = doc.state().pos;
    for (int i = 0; i < 3; ++i) { QWheelEvent e(QPointF(300, 60), v->mapToGlobal(QPointF(300, 60)), {}, QPoint(-120, 0), {}, Qt::AltModifier, Qt::NoScrollPhase, false); QApplication::sendEvent(v, &e); }
    CHECK(t.lanes()[0].h == qMax(core::kLaneMin, high - 18) && t.lanes()[3].h < high && doc.state().pos == steps + 1);      // один шаг отмены
    undo();
    // Меню дорожки и «+ Дорожка»
    const core::Id top = t.rows().rows[0]->track->id, low = t.rows().rows[1]->track->id;
    auto menu = t.trackMenu(top);
    CHECK(find(menu, "Переименовать…").run && find(menu, "Добавить дорожку").sub && find(menu, "Удалить дорожку").enabled);
    find(menu, "Удалить дорожку").run();
    CHECK(names() == QStringList({"Видео 1", "Аудио 1", "Аудио 2"}) && title() == "Удаление дорожки");
    CHECK(!find(t.trackMenu(low), "Удалить дорожку").enabled);     // последняя видеодорожка
    undo();
    CHECK(t.addButton()->isEnabled());
    find(t.kindsMenu(), "Субтитры").run();
    CHECK(names()[0] == "Субтитры 1" && t.rows().rows[0]->track->main && title() == "Новая дорожка" && find(t.kindsMenu(), "Рисунки").run);
    undo();
    QTest::mouseClick(t.addButton(), Qt::LeftButton);
    QTest::qWait(30);
    Menu *shown = t.findChild<Menu *>();
    CHECK(shown && shown->isVisible() && shown->items().size() == 6);
    if (shown) { save(*shown, "меню_дорожка"); shown->close(); }
    QTest::qWait(30);
    // Маркеры: M, щелчок, Delete
    w.commands().trigger("marker");
    CHECK(now().table(core::Kind::Marker).size() == 1 && scene().marks.size() == 1 && title() == "Маркер");
    w.commands().trigger("marker");
    CHECK(now().table(core::Kind::Marker).size() == 1);            // второй на том же кадре не нужен
    p.go(second(3), false);
    QTest::mouseClick(v, Qt::LeftButton, {}, QPoint(102, 10));
    CHECK(p.cursor() == second(1) && t.marker() && scene().marks[0].picked && w.commands().item("delete").enabled);
    saveWhole(w, "маркер");
    menu = t.menuAt({100, 10});
    CHECK(menu.size() == 1 && find(menu, "Удалить маркер").run);
    w.commands().trigger("delete");
    CHECK(!now().table(core::Kind::Marker).size() && !t.marker());
    menu = t.menuAt({250, 10});
    find(menu, "Поставить маркер здесь").run();
    now().each<core::Marker>([&](const core::Marker &m) { CHECK(m.time == p.grid().snap(second(2.5))); });
    undo(); undo(); undo();
    // Отрезок: I, O, скобки, меню
    CHECK(!w.commands().item("range.clear").enabled);
    p.go(second(1), false);
    w.commands().trigger("range.in");
    CHECK(core::rangeOf(now())->from == second(1) && core::rangeOf(now())->to == second(4) && std::abs(scene().rangeTo - 4) < 1e-6);
    p.go(second(3), false);
    w.commands().trigger("range.out");
    CHECK(core::rangeOf(now())->to == second(3) && title() == "Отрезок для рендера");
    saveWhole(w, "отрезок");
    const auto slideView = [&](QPoint a) { QMouseEvent e(QEvent::MouseMove, QPointF(a), v->mapToGlobal(QPointF(a)), Qt::NoButton, Qt::LeftButton, {}); QApplication::sendEvent(v, &e); };
    QTest::mousePress(v, Qt::LeftButton, {}, QPoint(298, 14));
    slideView({280, 14});
    slideView({200, 14});
    CHECK(std::abs(scene().rangeTo - 2) < .05 && core::rangeOf(now())->to == second(3));
    QTest::mouseRelease(v, Qt::LeftButton, {}, QPoint(200, 14));
    CHECK(core::rangeOf(now())->to == second(2));
    {   // Просто щёлкнули у края отрезка: курсор туда, правки нет
        const auto steps0 = doc.state().pos;
        QTest::mouseClick(v, Qt::LeftButton, {}, QPoint(200, 14));
        CHECK(doc.state().pos == steps0 && core::rangeOf(now())->to == second(2) && std::abs(double(p.cursor() - second(2))) < double(second(.05)));
    }
    menu = t.menuAt({50, 10});
    CHECK(find(menu, "Начало отрезка здесь").run && find(menu, "Конец отрезка здесь").run && find(menu, "Убрать отрезок").right == "Ctrl+Shift+X");
    CHECK(find(t.menuAt(QPointF(150, 24 + y(1))), "Убрать отрезок для рендера").run);
    w.commands().trigger("range.clear");
    CHECK(!core::hasRange(now()) && scene().rangeFrom < 0);
    while (doc.state().pos > steps) undo();
    s.remove("magnet");
    CHECK(!core::hasRange(now()) && names().size() == 4 && p.end() == second(4));
    p.go(0, false);
    t.fitAll();
    QTest::qWait(260);
}

// Файлы держат над дорожками: видно, куда встанут; отпустили — там и стоят
static void dropping(MainWindow &w, Settings &s, const QString &dir) {
    TimelinePanel &t = *w.timeline();
    EngineView *v = t.view();
    const auto second = [](double x) { return std::int64_t(std::llround(x * double(core::kFlicks))); };
    const auto now = [&]() -> const core::Project & { return w.workspace().project(); };
    const auto scene = [&] { return std::get<engine::TimelineScene>(v->scene()); };
    const auto y = [&](int row) { return 24 + t.lanes()[std::size_t(row)].y + t.lanes()[std::size_t(row)].h / 2; };
    const auto place = [&](QPoint p) { return QPointF(w.mapFromGlobal(v->mapToGlobal(p))); };
    const auto bars = [&] { std::size_t n = 0; for (const auto &r : scene().rows->rows) n += r->bars.size(); return n; };
    s.set("magnet", true);
    t.setView({0, 100});
    CHECK(t.rows().rows.size() == 4 && now().table(core::Kind::Clip).size() == 2);
    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(dir + "/видео.mp4")});
    const auto enter = [&](QPoint p) { QDragEnterEvent e(place(p), Qt::CopyAction, &mime, Qt::LeftButton, {}); QApplication::sendEvent(&w, &e); };
    const auto over = [&](QPoint p) { QDragMoveEvent e(place(p), Qt::CopyAction, &mime, Qt::LeftButton, {}); QApplication::sendEvent(&w, &e); };
    // Верхняя видеодорожка, 6-я секунда: зоны поверх просмотра нет, имена есть, клип показан
    enter({600, y(0)});
    CHECK(!w.dropCover()->isVisible() && w.dropCover()->names()->isVisible());
    CHECK(until([&] { return bars() == 4; }) && scene().rows->rows[0]->bars.size() == 1 && now().table(core::Kind::Clip).size() == 2);
    saveWhole(w, "бросок_над_дорожкой");
    over({405, y(0)});                         // магнит: конец первого ролика
    CHECK(scene().caught >= 0 && std::abs(scene().caught - 4) < 1e-6);
    over({200, 10});                           // линейка — не дорожка
    CHECK(w.dropCover()->isVisible() && bars() == 2 && scene().caught < 0);
    over({405, y(0)});
    QDragLeaveEvent out;
    QApplication::sendEvent(&w, &out);
    CHECK(!w.dropCover()->isVisible() && !w.dropCover()->names()->isVisible() && bars() == 2 && scene().caught < 0);
    // Отпустили: одна правка, ролик на дорожке под мышью, звук — в то же время
    enter({405, y(0)});
    QDropEvent drop(place({405, y(0)}), Qt::CopyAction, &mime, Qt::LeftButton, {});
    QApplication::sendEvent(&w, &drop);
    CHECK(until([&] { return !w.importing() && now().table(core::Kind::Clip).size() == 4; }));
    int right = 0;
    now().each<core::Clip>([&](const core::Clip &c) { right += c.start == second(4) && (c.track == t.rows().rows[0]->track->id || now().get<core::Track>(c.track)->type == int(core::TrackType::Audio)); });
    CHECK(right == 2 && t.rows().rows.size() == 4);
    w.commands().trigger("undo");
    // Картинке своей дорожки нет: пока держат — только линия новой, потом дорожка; картинка выделена
    mime.setUrls({QUrl::fromLocalFile(dir + "/картинка.png")});
    enter({100, y(1)});
    CHECK(until([&] { return scene().insert >= 0; }) && scene().rows->rows.size() == 4);
    QDropEvent second_(place({100, y(1)}), Qt::CopyAction, &mime, Qt::LeftButton, {});
    QApplication::sendEvent(&w, &second_);
    CHECK(until([&] { return !w.importing() && now().table(core::Kind::Clip).size() == 3; }) && t.rows().rows.size() == 5 && t.picked().size() == 1);
    if (t.picked().size() == 1) CHECK(core::pieceOf(now(), *t.picked().begin())->start == second(1));
    w.commands().trigger("undo");
    CHECK(t.rows().rows.size() == 4 && now().table(core::Kind::Clip).size() == 2);
    // Папка кадров — одно видео; папка без кадров — причина словами
    CHECK(QDir(dir).mkpath("кадры") && QDir(dir).mkpath("пустая") && make(dir, "-f lavfi -i testsrc2=s=640x360:r=25 -frames:v 25 кадры/к%03d.png"));
    mime.setUrls({QUrl::fromLocalFile(dir + "/кадры")});
    enter({500, y(0)});
    CHECK(w.dropCover()->names()->isVisible() && until([&] { return bars() == 3; }));
    QDropEvent third(place({500, y(0)}), Qt::CopyAction, &mime, Qt::LeftButton, {});
    QApplication::sendEvent(&w, &third);
    CHECK(until([&] { return !w.importing() && now().table(core::Kind::Clip).size() == 3; }));
    now().each<core::Clip>([&](const core::Clip &c) { if (now().get<core::Media>(c.media)->path.ends_with("кадры")) CHECK(c.start == second(5) && c.length == second(1) && c.speedNum == c.speedDen); });
    w.player().go(second(5.5), false);
    QTest::qWait(400);
    saveWhole(w, "папка_кадров");
    w.importFiles({dir + "/пустая"});
    CHECK(until([&] { return toasts(w).contains("Не удалось добавить «пустая»"); }) && now().table(core::Kind::Clip).size() == 3);
    w.commands().trigger("undo");
    CHECK(now().table(core::Kind::Clip).size() == 2);
    // Photoshop: слои — картинки в папке данных, каждый на своей дорожке
    {
        psdfile::Layer back, front, away;
        back.name = "Фон"; back.w = 640; back.h = 360;
        front.name = "Знак: 1/2"; front.left = 600; front.top = 100; front.w = 100; front.h = 80; front.way = psdfile::Rle; front.opacity = 51;
        away.name = "за краем"; away.left = 700; away.w = 10; away.h = 10;
        psdfile::Doc doc;
        doc.w = 640; doc.h = 360;
        CHECK(core::writeFile((dir + "/лист.psd").toStdWString(), psdfile::build(doc, {back, front, away})) == core::Error::None);
        const auto gone = w.player().missing();            // пропавшие в прежних, уже отменённых правках
        std::printf("    пропавших до .psd: %d\n", int(gone.size()));
        w.importFiles({dir + "/лист.psd"});
        CHECK(until([&] { return !w.importing() && now().table(core::Kind::Clip).size() == 4; }) && t.rows().rows.size() == 6 && t.picked().size() == 2);
        now().each<core::Clip>([&](const core::Clip &c) {
            const auto m = now().get<core::Media>(c.media);
            if (m->type != int(core::MediaType::Image)) return;
            const QImage i(QString::fromStdWString(core::realPath(m->path).wstring()));
            const bool sign = now().get<core::Track>(c.track)->name == "Знак: 1/2";
            CHECK(!i.isNull() && i.size() == (sign ? QSize(40, 80) : QSize(640, 360)) && m->size > 0 && !m->print.empty());
            // Точка (10, 5) слоя: R = 10·3 + 5, G = 200 − 10, B = 5·5
            CHECK(i.pixelColor(10, 5) == QColor(35, 190, 25) && i.pixelColor(2, 5).alpha() == 0);
            if (sign) CHECK(std::abs(c.opacity - .2) < 1e-9);
        });
        QTest::qWait(400);
        CHECK(w.player().missing() == gone);               // файлы из папки данных видны и просмотру
        saveWhole(w, "слои_psd");
        w.commands().trigger("undo");
        CHECK(now().table(core::Kind::Clip).size() == 2 && t.rows().rows.size() == 4);
    }
    w.player().go(0, false);
    s.remove("magnet");
    t.fitAll();
    QTest::qWait(260);
}

// Громкость на звуковом клипе: линия, точки, уголки, меню
static void loudness(MainWindow &w, Settings &s) {
    TimelinePanel &t = *w.timeline();
    EngineView *v = t.view();
    const auto &doc = w.workspace().session().doc;
    const auto now = [&]() -> const core::Project & { return w.workspace().project(); };
    const auto scene = [&] { return std::get<engine::TimelineScene>(v->scene()); };
    const auto title = [&] { const auto &x = doc.state(); return x.pos ? QString::fromStdString(x.steps[x.pos - 1]->title) : QString(); };
    const auto find = [](const QList<MenuItem> &menu, const QString &name) { for (const MenuItem &m : menu) if (m.text == name) return m; return MenuItem(); };
    const auto move = [&](QPointF p, Qt::KeyboardModifiers m = {}) { QMouseEvent e(QEvent::MouseMove, p, v->mapToGlobal(p), Qt::NoButton, Qt::LeftButton, m); QApplication::sendEvent(v, &e); };
    const std::size_t steps = doc.state().pos;
    s.set("magnet", false);
    t.setView({0, 100});
    w.player().go(0, false);
    core::Id id;
    int row = -1;
    for (int i = 0; i < int(t.rows().rows.size()); ++i) if (t.rows().rows[std::size_t(i)]->track->type == int(core::TrackType::Audio) && !t.rows().rows[std::size_t(i)]->bars.empty()) { row = i; id = t.rows().rows[std::size_t(i)]->bars[0].id; break; }
    CHECK(row >= 0);
    if (row < 0) return;
    {   // В маленьком окне дорожка ниже 34 точек, и линии на ней нет: задаём высоту сами
        core::Project p = now();
        core::setTrackHeight(p, t.rows().rows[std::size_t(row)]->track->id, 60);
        w.workspace().edit(std::move(p), "Растянуть вверх");
    }
    const core::Lane lane = t.lanes()[std::size_t(row)];
    CHECK(lane.h - 2 >= core::kLineHeight && lane.y + lane.h <= v->height() - 24);
    if (lane.h - 2 < core::kLineHeight) return;
    const core::ClipBox box{0, 24. + lane.y + 1, 400, lane.h - 2.};
    const auto clip = [&] { return *now().get<core::Clip>(id); };
    const auto y = [&](double db) { return core::levelY(db, box); };
    // Линии громкости на куске нет: громкость — ползунком. Точки из прежних проектов звучат, их можно убрать
    {
        const QPointF spot(200, box.y + box.h / 2);
        CHECK(find(t.menuAt(spot), "Убрать точки громкости").text.isEmpty());
        core::Project q = now();
        core::Clip c = clip(); c.levels = {{48000, -10}, {96000, -20}}; q.put(c);
        w.workspace().edit(std::move(q), "Точки");
        const MenuItem drop = find(t.menuAt(spot), "Убрать точки громкости");
        CHECK(drop.run);
        if (drop.run) drop.run();
        CHECK(clip().levels.empty());
    }
    // Переход: у края — сразу форма; блок тянут за внутренний край, мышь там своя
    {
        const auto fade = [&](double x) { const MenuItem m = find(t.menuAt({x, box.y + box.h / 2}), "Переход"); return m.sub ? m.sub() : QList<MenuItem>(); };
        CHECK(fade(12).size() == 9 && find(fade(12), "Плавно").run && !find(fade(12), "Убрать переход").enabled && fade(200).size() == 2);
        if (find(fade(12), "Ровно").run) find(fade(12), "Ровно").run();
        CHECK(clip().fadeInShape == core::Fade::Even && clip().fadeIn == core::kFlicks && title() == "Нарастание звука" && find(fade(12), "Ровно").checked);
        const double corner = core::cornerX(clip(), box, false), high = box.y + box.h / 2;
        { QMouseEvent e(QEvent::MouseMove, QPointF(corner, high), v->mapToGlobal(QPointF(corner, high)), Qt::NoButton, Qt::NoButton, {}); QApplication::sendEvent(v, &e); }
        CHECK(v->cursor().shape() == Qt::BitmapCursor);
        QTest::mousePress(v, Qt::LeftButton, {}, QPoint(qRound(corner), qRound(high)));
        move({corner + 50, high});
        move({corner + 100, high});
        CHECK(scene().tip.text.ends_with(" мс"));
        saveWhole(w, "вход_клипа");
        QTest::mouseRelease(v, Qt::LeftButton, {}, QPoint(qRound(corner) + 100, qRound(high)));
        CHECK(std::abs(double(clip().fadeIn) / double(core::kFlicks) - 2) < .03 && title() == "Нарастание звука");
        if (find(fade(12), "Убрать переход").run) find(fade(12), "Убрать переход").run();
        CHECK(!core::fadeSeen(clip(), false));
    }
    // Ползунок в названии дорожки: тяга от нынешнего места, число вместо имени, двойной щелчок — 0 дБ, колесо — после щелчка
    w.setTab(Tab::Subs);                       // во вкладке «Звук» ползунки — слева, а не в названиях
    QTest::qWait(60);
    {
        TrackHeads &h = *t.heads();
        const int hy = lane.y + lane.h / 2;
        const auto track = [&] { return *t.rows().rows[std::size_t(row)]->track; };
        const auto slide = [&](QPoint a, Qt::KeyboardModifiers m = {}) { QMouseEvent e(QEvent::MouseMove, QPointF(a), h.mapToGlobal(QPointF(a)), Qt::NoButton, Qt::LeftButton, m); QApplication::sendEvent(&h, &e); };
        const std::size_t before = doc.state().pos;
        QTest::mouseClick(&h, Qt::LeftButton, {}, QPoint(120, hy));
        CHECK(track().volume == 1 && doc.state().pos == before);
        QTest::qWait(QApplication::doubleClickInterval() + 50);
        QTest::mousePress(&h, Qt::LeftButton, {}, QPoint(135, hy));
        slide({130, hy});
        slide({122, hy});
        CHECK(track().volume == 1);
        saveWhole(w, "громкость_дорожки");
        QTest::mouseRelease(&h, Qt::LeftButton, {}, QPoint(122, hy));
        CHECK(std::abs(core::sliderPlace(core::decibels(track().volume)) - (core::sliderPlace(0) - 13 / 54.)) < 1e-6 && title() == "Громкость дорожки" && doc.state().pos == before + 1);
        const auto turn = [&](int by) { QWheelEvent e(QPointF(122, hy), h.mapToGlobal(QPointF(122, hy)), {}, {0, by}, Qt::NoButton, {}, Qt::NoScrollPhase, false); QApplication::sendEvent(&h, &e); };
        const double was = core::decibels(track().volume);
        turn(120); turn(120);
        CHECK(std::abs(core::decibels(track().volume) - was - 1) < 1e-6 && doc.state().pos == before + 2);
        QTest::mouseMove(&h, QPoint(30, hy));
        { QMouseEvent e(QEvent::MouseMove, QPointF(30, hy), h.mapToGlobal(QPointF(30, hy)), Qt::NoButton, Qt::NoButton, {}); QApplication::sendEvent(&h, &e); }
        turn(120);
        CHECK(std::abs(core::decibels(track().volume) - was - 1) < 1e-6);
        { QMouseEvent e(QEvent::MouseButtonDblClick, QPointF(122, hy), h.mapToGlobal(QPointF(122, hy)), Qt::LeftButton, Qt::LeftButton, {}); QApplication::sendEvent(&h, &e); }
        CHECK(track().volume == 1);
        // Индикатор: растёт сразу, на паузе гаснет
        CHECK(h.step({{track().id, .5f, .25f}}, .03, true) && std::abs(h.level(track().id) + 6) < .1);
        bool lit = true;
        for (int i = 0; i < 40; ++i) lit = h.step({}, .03, false);
        CHECK(!lit && h.level(track().id) == sound::Needle::kFloor);
    }
    // Alt и протяжка — отрезок для эффекта, даже поверх линии; шага отмены нет, Esc и щелчок мимо снимают
    {
        const std::size_t before = doc.state().pos;
        const auto pull = [&](double from, double to) {
            QTest::mousePress(v, Qt::LeftButton, Qt::AltModifier, QPoint(qRound(from), qRound(y(0))));
            move({(from + to) / 2, y(0) + 9}, Qt::AltModifier);
            move({to, y(0) + 9}, Qt::AltModifier);
            QTest::mouseRelease(v, Qt::LeftButton, Qt::AltModifier, QPoint(qRound(to), qRound(y(0)) + 9));
        };
        pull(250, 150);
        CHECK(t.segment().clip == id && std::abs(double(t.segment().from) / double(core::kFlicks) - 1.5) < .01 && std::abs(double(t.segment().to) / double(core::kFlicks) - 2.5) < .01 && doc.state().pos == before);
        saveWhole(w, "отрезок_звука");
        CHECK(t.cancel() && !t.segment().clip);
        pull(300, 900);                        // дальше конца клипа не идёт
        CHECK(t.segment().to == core::pieceOf(now(), id)->end);
        QTest::mouseClick(v, Qt::LeftButton, {}, QPoint(600, qRound(y(0))));
        CHECK(!t.segment().clip);
        // Выключенный: имя внизу, перечёркнуто
        t.setPicked({id});
        t.muteMarked();
        QTest::qWait(60);
        saveWhole(w, "звук_выключен");
        w.commands().trigger("undo");
    }
    // «Обрезка» линию не ловит
    t.setTool(TimelinePanel::Tool::Cut);
    move({250, y(0)});
    t.setTool(TimelinePanel::Tool::Cursor);
    while (doc.state().pos > steps) w.commands().trigger("undo");
    CHECK(clip().levels.empty() && clip().volume == 1 && now().table(core::Kind::Clip).size() == 2);
    s.remove("magnet");
    t.setPicked({});
    t.fitAll();
    QTest::qWait(260);
}

// Вкладка «Звук»: дорожки слева, настройки выбранного справа
static void soundTab(MainWindow &w, Settings &) {
    TimelinePanel &t = *w.timeline();
    SoundTab &a = w.sound();
    const auto &doc = w.workspace().session().doc;
    const auto now = [&]() -> const core::Project & { return w.workspace().project(); };
    const auto title = [&] { const auto &x = doc.state(); return x.pos ? QString::fromStdString(x.steps[x.pos - 1]->title) : QString(); };
    const auto settle = [] { QTest::qWait(160); };      // панель справа обновляется не чаще 15 раз в секунду
    const std::size_t steps = doc.state().pos;
    w.setTab(Tab::Sound);
    t.setPicked({});
    settle();
    core::Id id, track;
    now().each<core::Clip>([&](const core::Clip &c) { if (now().get<core::Track>(c.track)->type == int(core::TrackType::Audio)) { id = c.id; track = c.track; } });
    CHECK(a.strips().size() == 2 && a.output()->isVisible());
    if (a.strips().size() != 2) return;
    // Щелчок по имени выбирает дорожку, ползунок — один шаг, S и динамик
    SoundStrip *s = a.strips()[0];
    const auto hit = [&](SoundStrip *x, QPoint p, Qt::KeyboardModifiers m = {}) { QTest::mouseClick(x, Qt::LeftButton, m, p); settle(); };
    hit(s, {20, 16});
    CHECK(a.pick().what == core::SoundPick::Track && a.pick().track == track && a.title() == "Аудио 1" && s->text() == "0 дБ");
    saveWhole(w, "звук_дорожка");
    const auto slide = [&](QWidget *x, QPoint from, QPoint to) {
        QTest::mousePress(x, Qt::LeftButton, {}, from);
        for (const QPoint p : {(from + to) / 2, to}) { QMouseEvent e(QEvent::MouseMove, QPointF(p), x->mapToGlobal(QPointF(p)), Qt::NoButton, Qt::LeftButton, {}); QApplication::sendEvent(x, &e); }
        QTest::mouseRelease(x, Qt::LeftButton, {}, to);
        settle();
    };
    slide(s, {180, 36}, {150, 36});
    CHECK(now().get<core::Track>(track)->volume < 1 && title() == "Громкость дорожки" && doc.state().pos == steps + 1 && s->text().startsWith("−"));
    hit(s, s->soloRect().center());
    CHECK(now().get<core::Track>(track)->solo && title() == "Только эта");
    hit(s, s->muteRect().center());
    CHECK(now().get<core::Track>(track)->muted && title() == "Звук дорожки");
    CHECK(!w.leftPanel()->page(Tab::Sound)->findChild<QAbstractButton *>("music"));
    saveWhole(w, "звук_только_эта");
    CHECK(!a.control<Switch>("Тише, когда говорят"));
    CHECK(a.control<Button>("Добавить эффект") != nullptr);
    CHECK(!a.control<NumberField>("Баланс") && !a.control<Slider>("Баланс"));      // сторона — эффект куска
    // «Тише под речь» — у дорожки с музыкой: «Что в звуке» поменяли у куска
    a.onPick({core::SoundPick::Clips, {id}, {}});
    settle();
    if (auto *k = a.control<Button>("Что в звуке")) {
        CHECK(k->text() == "Всё вместе" && a.control<QAbstractButton>("Отделить голос от музыки") && a.control<QAbstractButton>("Улучшить голос") && !a.control<ComboBox>("Изменить голос") && a.control<ComboBox>("Где звучит"));
        const auto choose = [&](int i) {
            QTest::mousePress(a.control<Button>("Что в звуке"), Qt::LeftButton);
            settle();
            Menu *m = nullptr;
            for (QWidget *x : QApplication::topLevelWidgets()) if (auto *q = dynamic_cast<Menu *>(x); q && q->isVisible()) m = q;
            CHECK(m && m->items().size() == 4 && m->items()[3].text == "Всё вместе");
            if (m) { if (i == 0) { CHECK(m->items()[3].checked); save(*m, "что_в_звуке"); } m->trigger(i); }
            settle();
        };
        choose(0);
        CHECK(now().get<core::Clip>(id)->content == core::SoundKind::Voice && title() == "Что в звуке" && a.control<ComboBox>("Изменить голос") && !a.control<QAbstractButton>("Отделить голос от музыки"));
        saveWhole(w, "звук_голос");
        choose(1);
        CHECK(now().get<core::Clip>(id)->content == core::SoundKind::Music && !a.control<QAbstractButton>("Улучшить голос") && !a.control<ComboBox>("Изменить голос"));
        saveWhole(w, "звук_музыка");
    } else CHECK(false);
    a.onPick({core::SoundPick::Track, {}, track});
    settle();
    CHECK(w.hintBar()->shown().startsWith("Правая кнопка у края звука"));
    if (auto *x = a.control<Switch>("Тише, когда говорят")) { CHECK(!x->isChecked() && !a.control<ComboBox>("Чья речь")); x->click(); settle(); } else CHECK(false);
    CHECK(now().get<core::Track>(track)->duck.under && a.control<ComboBox>("Чья речь") && a.control<ComboBox>("Чья речь")->items().size() == 1 && a.control<NumberField>("Тише на") && !a.control<NumberField>("Скорость спада"));
    CHECK(w.hintBar()->shown() == "Музыка сама становится тише, пока звучит голос");
    if (auto *x = a.control<Switch>("Тише, когда говорят")) { x->click(); settle(); CHECK(!now().get<core::Track>(track)->duck.under && !a.control<Switch>("Тише, когда говорят")->isChecked()); a.control<Switch>("Тише, когда говорят")->click(); settle(); }
    saveWhole(w, "звук_дорожка_музыка");
    if (auto *b = a.control<Button>("Подробнее")) { b->click(); settle(); }
    CHECK(a.control<Button>("Скрыть") && !a.control<Button>("Подробнее"));
    settle();
    CHECK(now().get<core::Track>(track)->duck.under && a.control<NumberField>("Тише на") && a.control<NumberField>("Тише на")->text() == "12 дБ" && a.control<NumberField>("Скорость спада")->text() == "0,25 с");
    if (auto *f = a.control<NumberField>("Скорость возврата")) { f->setValue(1.5); settle(); } else CHECK(!"возврат");
    CHECK(now().get<core::Track>(track)->duck.rise == 1500 && title() == "Тише, когда говорят: настройки");
    a.openSection("trackFx", true);
    settle();
    CHECK(a.control<Button>("Добавить эффект") != nullptr);
    if (auto *b = a.control<Button>("Добавить эффект")) {
        b->click();
        settle();
        Menu *m = nullptr;
        for (QWidget *x : QApplication::topLevelWidgets()) if (auto *k = dynamic_cast<Menu *>(x); k && k->isVisible()) m = k;
        CHECK(m && m->items().size() == 9 && m->items()[0].text == "Эквалайзер" && m->items()[7].text == "Плагины VST3" && m->items()[7].sub && m->items()[8].run);
        if (m) { m->trigger(1); settle(); }
    }
    CHECK(now().get<core::Track>(track)->sounds.size() == 1 && now().get<core::Track>(track)->sounds[0].type == core::SoundFx::Compressor && title() == "Добавить эффект");
    if (auto *x = a.control<Switch>("Компрессор")) { x->click(); settle(); }
    CHECK(!now().get<core::Track>(track)->sounds[0].on);
    if (auto *x = a.control<Switch>("Компрессор")) {      // под мышью — точки и крестик
        QEnterEvent in({5, 5}, {5, 5}, {5, 5});
        QApplication::sendEvent(x->parentWidget(), &in);
        settle();
        saveWhole(w, "звук_дорожка_всё");
        CHECK(a.control<Button>("Убрать эффект") != nullptr);
    }
    if (auto *x = a.control<Switch>("Компрессор")) {
        QEnterEvent in({5, 5}, {5, 5}, {5, 5});
        QApplication::sendEvent(x->parentWidget(), &in);
        if (auto *k = a.control<Button>("Убрать эффект")) k->click();
        settle();
    }
    CHECK(now().get<core::Track>(track)->sounds.empty() && title() == "Удалить эффект" && a.control<Button>("Добавить эффект"));
    settle();
    while (doc.state().pos > steps) w.commands().trigger("undo");
    settle();
    // Клип: выбор на таймлайне, громкость, вход, каналы
    t.setPicked(t.unit(id));
    settle();
    CHECK(a.pick().what == core::SoundPick::Clips && a.pick().clips == std::vector<core::Id>{id} && a.title() == "видео.mp4");
    // Выбрали дорожку слева и щёлкнули по тому же куску — снова его настройки
    hit(s, {20, 16});
    CHECK(a.pick().what == core::SoundPick::Track && !t.picked().empty());
    for (int i = 0; i < int(t.rows().rows.size()); ++i) if (t.rows().rows[std::size_t(i)]->track->id == track) { const core::Lane z = t.lanes()[std::size_t(i)]; QTest::mouseClick(t.view(), Qt::LeftButton, {}, QPoint(200, 24 + z.y + z.h - 4)); }
    settle();
    CHECK(a.pick().what == core::SoundPick::Clips && a.title() == "видео.mp4");
    a.openSection("clipFx", true);
    settle();
    saveWhole(w, "звук_клип");
    auto *volume = a.control<NumberField>("Громкость");
    CHECK(volume && volume->text() == "0 дБ");
    if (volume) { volume->setValue(-6.5); settle(); }
    CHECK(std::abs(core::decibels(now().get<core::Clip>(id)->volume) + 6.5) < 1e-6 && title() == "Громкость клипа" && a.control<NumberField>("Громкость")->text() == "−6,5 дБ");
    CHECK(!a.control<NumberField>("Вход"));                  // плавное начало и конец — на таймлайне
    // Одно ухо — из «Добавить эффект»: сначала левая половина, дальше выбором
    CHECK(!a.control<ComboBox>("Взять"));
    if (auto *b = a.control<Button>("Добавить эффект")) {
        b->click(); settle();
        for (Menu *m : w.findChildren<Menu *>()) if (m->isVisible()) { for (const MenuItem &x : m->items()) if (x.text == "Звук только в одном ухе" && x.enabled) { const auto run = x.run; m->close(); run(); break; } break; }
        settle();
    } else CHECK(false);
    if (auto *b = a.control<ComboBox>("Взять")) { CHECK(b->items().size() == 3 && b->shown() == "Левую половину"); } else CHECK(false);
    CHECK(now().get<core::Clip>(id)->channels == core::Channels::Left && title() == "Звук только в одном ухе");
    if (auto *x = a.control<Button>("Выключить клип")) { x->click(); settle(); }
    CHECK(now().get<core::Clip>(id)->off);
    saveWhole(w, "звук_клип_выключен");
    settle();
    CHECK(a.control<ComboBox>("Взять"));
    while (doc.state().pos > steps) w.commands().trigger("undo");
    settle();
    CHECK(!now().get<core::Clip>(id)->off && a.control<NumberField>("Громкость")->text() == "0 дБ");
    // Дорожка заперта: всё серое, справа замок
    {
        core::Project q = now();
        core::Track shut = *q.get<core::Track>(track);
        shut.locked = true;
        q.put(shut);
        w.workspace().edit(q, "Замок");
        a.onPick({core::SoundPick::Clips, {id}, {}});
        settle();
        CHECK(!a.control<NumberField>("Громкость")->isEnabled() && !a.control<QAbstractButton>("Улучшить голос")->isEnabled() && a.right()->findChild<QWidget *>("lock"));
        a.control<Button>("Выключить клип")->click();
        CHECK(!now().get<core::Clip>(id)->off && toasts(w).contains("Дорожка заперта"));
        saveWhole(w, "звук_заперта");
        w.commands().trigger("undo");
        settle();
    }
    // Общий выход: измерить ролик; правка измеренное убирает
    hit(a.output(), {20, 16});
    const auto value = [&](const QString &name) { auto *l = dynamic_cast<Label *>(a.right()->findChild<QWidget *>(name)); return l ? l->text() : QString(); };
    CHECK(a.title() == "Громкость всего ролика" && !value("С начала").isEmpty() && value("Весь ролик").isEmpty());
    CHECK(until([&] { return w.hintBar()->shown() == "Для YouTube обычно берут −14 LUFS"; }, 6000));
    if (auto *b = a.control<Button>("Измерить весь ролик")) b->click();
    CHECK(until([&] { return value("Весь ролик").startsWith("−"); }, 30000));
    saveWhole(w, "звук_выход");
    slide(a.output(), {180, 34}, {150, 34});
    CHECK(now().settings()->volume < 1 && title() == "Громкость всего ролика" && !value("С начала").isEmpty() && value("Весь ролик").isEmpty());
    while (doc.state().pos > steps) w.commands().trigger("undo");
    for (const char *key : {"duck", "trackFx", "fades", "channels"}) a.openSection(key, false);
    t.setPicked({});
    settle();
}

// Вкладок четыре, все посередине; «Ставить точку при каждой правке» и микрофон — среди инструментов
static void fourTabs(MainWindow &w, Settings &) {
    const auto settle = [] { QTest::qWait(160); };      // панель справа обновляется не чаще 15 раз в секунду
    const auto middle = [&] { QRect r = w.tabButton(0)->geometry(); for (int i = 1; i < kTabs; ++i) r |= w.tabButton(i)->geometry(); return r.center().x(); };
    // Посередине, а в узком окне — левее, чтобы поместилось имя проекта
    CHECK(kTabs == 4 && (w.width() < 1200 ? middle() <= w.width() / 2 + 2 : std::abs(middle() - w.width() / 2) <= 2));
    w.timeline()->setPicked({});
    CHECK(!w.commands().item("autokey").enabled && !w.commands().item("key.add").enabled);    // обе кнопки — среди инструментов; ничего не выбрано — серые
    for (auto *b : w.timeline()->strip()->findChildren<QAbstractButton *>()) if (b->accessibleName() == "Точка здесь") CHECK(b->isVisible() && !b->isEnabled());
    const auto rows = w.timeline()->rows();
    for (const auto &r : rows.rows) if (!r->bars.empty()) { w.timeline()->setPicked({r->bars[0].id}); break; }
    CHECK(w.commands().item("autokey").enabled && w.commands().trigger("autokey") && w.autokey());
    CHECK(w.commands().trigger("autokey") && !w.autokey());
    RecordButton *mic = w.timeline()->strip()->mic();
    CHECK(mic && mic->isVisible() && mic->accessibleName() == "Записать озвучку");
    for (const Tab t : {Tab::Decor, Tab::Sound, Tab::Clean, Tab::Subs}) { w.setTab(t); settle(); saveWhole(w, qPrintable(QStringLiteral("вкладка_%1").arg(int(t)))); }
    w.timeline()->setPicked({});
}

// Окна эффектов: ползунки, график, наборы, шум; одно окно на эффект, закрывается вместе с ним
static void effectWindows(MainWindow &w, Settings &s) {
    SoundTab &a = w.sound();
    const auto &doc = w.workspace().session().doc;
    const auto now = [&]() -> const core::Project & { return w.workspace().project(); };
    const auto title = [&] { const auto &x = doc.state(); return x.pos ? QString::fromStdString(x.steps[x.pos - 1]->title) : QString(); };
    const auto settle = [] { QTest::qWait(160); };      // панель справа обновляется не чаще 15 раз в секунду
    const std::size_t steps = doc.state().pos;
    w.setTab(Tab::Sound);
    core::Id track;
    now().each<core::Clip>([&](const core::Clip &c) { if (now().get<core::Track>(c.track)->type == int(core::TrackType::Audio)) track = c.track; });
    core::SoundChain chain;
    for (int k = 0; k < int(core::SoundFx::Plugin); ++k) core::addSound(chain, core::SoundFx(k));
    w.workspace().edit(core::withChain(now(), track, chain), "Эффекты");
    a.onPick({core::SoundPick::Track, {}, track});
    settle();
    const auto effect = [&](int id) { core::SoundChain c = core::chainOf(now(), track); const auto *e = core::soundOf(c, id); return e ? *e : core::SoundEffect{}; };
    const char *const names[] = {"окно_эквалайзер", "окно_компрессор", "окно_шумодав", "окно_шипящие", "окно_усиление", "окно_ограничитель"};
    for (int k = 0; k < 6; ++k) {
        a.onOpenFx(track, chain[std::size_t(k)].id);
        FxWindow *f = w.fxWindow(track, chain[std::size_t(k)].id);
        CHECK(f && f->isVisible() && !f->isModal() && f->body().width() == (k < 2 ? 620 : k == 2 ? 480 : 420));
        if (!f) return;
        settle();
        save(*f, qPrintable(QString::fromUtf8(names[k])));
        a.onOpenFx(track, chain[std::size_t(k)].id);
        CHECK(w.fxWindow(track, chain[std::size_t(k)].id) == f);
    }
    // Эквалайзер: точку тянут, набор, возврат отменой
    FxWindow *eq = w.fxWindow(track, chain[0].id);
    CHECK(eq->bands()->current() == 3 && eq->field("Громкость") && eq->field("Ширина") && eq->setBox()->shown() == "Обычный");
    QWidget *g = eq->graph();
    const auto x = [&](double hz) { return int(std::lround(std::log10(hz / 20) / 3 * g->width())); };
    const auto drag = [&](QPoint from, QPoint to) {
        QTest::mousePress(g, Qt::LeftButton, {}, from);
        for (const QPoint p : {(from + to) / 2, to}) { QMouseEvent e(QEvent::MouseMove, QPointF(p), g->mapToGlobal(QPointF(p)), Qt::NoButton, Qt::LeftButton, {}); QApplication::sendEvent(g, &e); }
        QTest::mouseRelease(g, Qt::LeftButton, {}, to);
        settle();
    };
    const auto before = doc.state().pos;
    drag({x(500), g->height() / 2}, {x(1000), g->height() / 2 - 40});
    CHECK(eq->bands()->current() == 2 && std::abs(effect(chain[0].id).v[core::fx::Mid1Hz] - 1000) < 30 && effect(chain[0].id).v[core::fx::Mid1Db] > 8 && title() == "Настройки эффекта" && doc.state().pos == before + 1);
    CHECK(eq->setBox()->shown() == "Свои настройки");
    save(*eq, "окно_эквалайзер_правка");
    eq->bands()->setCurrent(0);
    CHECK(!eq->field("Громкость") && !eq->field("Ширина") && eq->field("Частота"));
    w.commands().trigger("undo");
    settle();
    CHECK(eq->effect().v == chain[0].v && eq->setBox()->shown() == "Обычный");
    CHECK(eq->setBox()->items() == QStringList({"Обычный", "Голос", "Место голосу"}));
    eq->setBox()->setCurrent(1);
    settle();
    CHECK(effect(chain[0].id).v[core::fx::CutOn] == 1 && effect(chain[0].id).v[core::fx::Mid2Db] == 3 && eq->setBox()->shown() == "Голос");
    // Свой набор
    FxWindow *gain = w.fxWindow(track, chain[4].id);
    CHECK(gain->setBox()->items() == QStringList({"Обычный", "Музыка тише"}) && !gain->setsMenu()[1].enabled);
    gain->field("Громкость")->setValue(4.5);
    settle();
    CHECK(effect(chain[4].id).v[0] == 4.5);
    gain->setsMenu()[0].run();
    settle();
    CHECK(gain->nameDialog() && !gain->nameDialog()->okButton()->isEnabled());
    if (NameDialog *n = gain->nameDialog()) { save(*n, "имя_набора"); n->field()->setText("Мой"); n->okButton()->click(); }
    settle();
    CHECK(gain->setBox()->shown() == "Мой" && gain->setsMenu()[1].enabled && fxsets::names(s, core::SoundFx::Gain) == QStringList{"Мой"});
    gain->setsMenu()[1].run();
    CHECK(gain->setBox()->shown() == "Свои настройки" && fxsets::names(s, core::SoundFx::Gain).isEmpty());
    // Шумодав: на паузе — подсказка; пока играет — запоминается
    FxWindow *noise = w.fxWindow(track, chain[2].id);
    w.player().stop();
    noise->learnButton()->click();
    CHECK(!noise->learning() && toasts(w).contains("Включите воспроизведение на месте, где только шум"));
    w.player().go(0, false);
    w.player().toggle(false);
    CHECK(until([&] { return w.player().playing() && w.player().place() > core::kFlicks / 10; }));
    noise->learnButton()->click();
    CHECK(noise->learning() && noise->learnButton()->text() == "Готово");
    const std::int64_t began = w.player().place();
    CHECK(until([&] { return w.player().place() - began > core::kFlicks * 7 / 10; }));
    noise->learnButton()->click();
    CHECK(until([&] { return effect(chain[2].id).noise != nullptr; }) && title() == "Запомнить шум");
    w.player().stop();
    settle();
    save(*noise, "окно_шумодав_готов");
    CHECK(noise->learnButton()->text() == "Запомнить заново");
    // Выключатель; эффект убрали — окно закрылось
    noise->onSwitch()->click();
    settle();
    CHECK(!effect(chain[2].id).on);
    while (doc.state().pos > steps) w.commands().trigger("undo");
    CHECK(until([&] { for (const auto &e : chain) if (w.fxWindow(track, e.id)) return false; return true; }));
}

// Разовые эффекты: меню, окно, «Послушать», применить одним шагом
static void oneTime(MainWindow &w) {
    TimelinePanel &t = *w.timeline();
    const auto &doc = w.workspace().session().doc;
    const auto now = [&]() -> const core::Project & { return w.workspace().project(); };
    const auto title = [&] { const auto &x = doc.state(); return x.pos ? QString::fromStdString(x.steps[x.pos - 1]->title) : QString(); };
    const auto find = [](const QList<MenuItem> &menu, const QString &name) { for (const MenuItem &m : menu) if (m.text == name) return m; return MenuItem(); };
    const std::size_t steps = doc.state().pos;
    core::Id id;
    int row = -1;
    for (int i = 0; i < int(t.rows().rows.size()); ++i) if (const auto &r = *t.rows().rows[std::size_t(i)]; r.track->type == int(core::TrackType::Audio) && !r.bars.empty()) { row = i; id = r.bars[0].id; }
    if (row < 0) { CHECK(false); return; }
    t.setView({0, 100});
    const core::Lane lane = t.lanes()[std::size_t(row)];
    const auto kinds = [&] { const MenuItem m = find(t.menuAt({200., 24. + lane.y + lane.h - 4}), "Эффект"); return m.sub ? m.sub() : QList<MenuItem>(); };
    QList<MenuItem> menu = kinds();
    CHECK(menu.size() == 5 && menu[0].text == "Усилить…" && menu[2].text == "Убрать щелчки…");
    if (menu.size() != 5) return;
    const char *const shots_[] = {"разовый_усилить", "разовый_нормализовать", "разовый_щелчки", "разовый_перегруз", "разовый_затвор"};
    for (const int k : {1, 2, 3, 4}) {
        kinds()[k].run();
        CHECK(w.oneWindow() && w.oneWindow()->isModal() && w.oneWindow()->body().width() == 400);
        QTest::qWait(150);
        if (w.oneWindow()) { save(*w.oneWindow(), qPrintable(QString::fromUtf8(shots_[k]))); w.oneWindow()->close(); }
        CHECK(until([&] { return !w.oneWindow(); }));
    }
    // «Усилить»: число по самому громкому месту; громче — только с разрешением
    kinds()[0].run();
    OneWindow *o = w.oneWindow();
    CHECK(o && until([&] { return o->about().contains("станет"); }));
    if (!o) return;
    auto *gain = o->field("Громкость");
    CHECK(gain && gain->value() > 3 && o->applyButton()->isEnabled());
    save(*o, qPrintable(QString::fromUtf8(shots_[0])));
    const double usual = gain->value();
    gain->setValue(usual + 5);
    CHECK(!o->applyButton()->isEnabled());
    o->option()->click();
    CHECK(o->applyButton()->isEnabled());
    gain->setValue(usual);
    // Послушать и остановить: проект не меняется
    o->listenButton()->click();
    CHECK(until([&] { return o->listenButton()->text() == "Стоп"; }) && doc.state().pos == steps);
    if (o->listenButton()->text() == "Стоп") o->listenButton()->click();       // короткий звук на медленной машине мог доиграть сам
    CHECK(o->listenButton()->text() == "Послушать");
    o->applyButton()->click();
    CHECK(until([&] { return title() == "Эффект: Усилить"; }) && doc.state().pos == steps + 1 && now().get<core::Clip>(id)->edits.size() == 1);
    CHECK(until([&] { return kinds().size() == 5; }));
    // Затухание — сразу, без окна; щелчков нет — плашка
    t.onOne(id, core::SoundEdit::FadeOut, false);
    CHECK(until([&] { return title() == "Эффект: Плавное затухание"; }) && !w.oneWindow() && now().get<core::Clip>(id)->edits.size() == 2);
    CHECK(until([&] { return find(t.menuAt({200., 24. + lane.y + lane.h - 4}), "Эффект").enabled; }));
    kinds()[2].run();
    if (w.oneWindow()) w.oneWindow()->applyButton()->click();
    CHECK(until([&] { return toasts(w).contains("Щелчков не найдено"); }) && doc.state().pos == steps + 2);
    while (doc.state().pos > steps) w.commands().trigger("undo");
    CHECK(now().get<core::Clip>(id)->edits.empty());
    t.setPicked({});
    t.fitAll();
    QTest::qWait(260);
}

// Кэш собранных кадров: в тишине готовится сам, полоска на линейке показывает, что готово
static void storing(MainWindow &w, const QString &dir) {
    w.player().go(0, false);                   // кадры готовятся вперёд от курсора
    using Stripe = engine::TimelineScene::Stripe;
    Player &p = w.player();
    core::Bank &bank = p.stage().baker()->bank();
    const auto stripes = [&] { return std::get<engine::TimelineScene>(w.timeline()->view()->scene()).stripes; };
    bank.reserve = 1 << 20;                                // в облаке свободного места мало
    CHECK(bank.limit() == 25'000'000'000 && w.library().limitGb() == 50);   // половина предела служебных файлов
    core::Id video;
    w.workspace().project().each<core::Clip>([&](const core::Clip &c) { if (const auto m = w.workspace().project().get<core::Media>(c.media); m && m->type == 0) if (const auto t = w.workspace().project().get<core::Track>(c.track); t && t->type == 0) video = c.id; });
    p.stage().baker()->slow({video});                      // «не успевал играть»
    CHECK(until([&] { return stripes() == std::vector<Stripe>{{0, 4, false}}; }));
    CHECK(until([&] { return stripes() == std::vector<Stripe>{{0, 4, true}}; }, 90000) && bank.count() == 100);
    CHECK(QDir(dir + "/кэш/" + QString::fromStdString(w.workspace().session().id().text())).entryList({"*.kadr"}).size() == 1);
    // Правка клипа: полоска сразу серая, после отмены снова голубая
    core::Project other = w.workspace().project();
    core::Clip c = *other.get<core::Clip>(video);
    c.size = .5;
    other.put(c);
    w.workspace().edit(other, "Размер");
    CHECK(until([&] { return stripes() == std::vector<Stripe>{{0, 4, false}}; }, 1500));
    w.commands().trigger("undo");
    CHECK(until([&] { return stripes() == std::vector<Stripe>{{0, 4, true}}; }, 1500));
    p.stage().clearStats();
    p.go(0, false);
    p.toggle(false);
    CHECK(until([&] { return p.stage().stats().baked > 20; }));
    p.stop();
    // Папку кэша сменили при открытом проекте: кадры готовятся в новой
    const QString place = dir + "/место";
    QDir().mkpath(place);
    w.library().pickFolder = [place] { return place; };
    w.library().choose(Library::Service);
    CHECK(until([&] { return bank.count() == 0; }) && until([&] { return !QDir(dir + "/кэш").exists(); }));
    CHECK(until([&] { return bank.count() == 100 && stripes() == std::vector<Stripe>{{0, 4, true}}; }, 90000));
    const QString there = QString::fromStdWString(w.library().serviceFolder().wstring());
    CHECK(there.startsWith(QDir::toNativeSeparators(place)) && QDir(there).entryList({"*"}, QDir::Dirs | QDir::NoDotAndDotDot).size() == 1);
    // «Очистить» в «Месте на диске» работает и при открытом проекте
    w.library().clearProject(w.workspace().session().id().text());
    CHECK(until([&] { return QDir(there).entryList({"*"}, QDir::Dirs | QDir::NoDotAndDotDot).isEmpty(); }));
    p.go(core::kFlicks, false);
    CHECK(until([&] { return p.stage().stats().exact && p.stage().stats().frame == 25; }));
}

// Лёгкая копия: предложение один раз, задача в полоске, просмотр с копии, «Очистить» убирает и её
static void light(MainWindow &w) {
    Player &p = w.player();
    core::Id media;
    std::string path;
    w.workspace().project().each<core::Media>([&](const core::Media &m) { if (m.type == 0) { media = m.id; path = m.path; } });
    const auto offers = [&] { return toasts(w).count("«видео.mp4» не успевает в просмотре"); };
    const auto folder = [&] { return QString::fromStdWString((w.library().serviceFolder() / w.workspace().session().id().text()).wstring()); };
    const auto copies = [&] { return QDir(folder()).entryList({"*.light.mp4"}).size(); };
    emit p.heavyFile(media);
    CHECK(until([&] { return offers() == 1; }) && w.lights().ready() == 0);
    QTest::qWait(300);
    CHECK(!w.messages().toastWindows().isEmpty());
    if (const auto t = w.messages().toastWindows(); !t.isEmpty()) save(*t.last(), "light-offer");
    emit p.heavyFile(media);
    QTest::qWait(200);
    CHECK(offers() == 1 && QDir(folder()).entryList({"*.asked"}).size() == 1);
    // Видеопамять: меньше кадров — просто плашка, без кнопок
    emit p.memoryTight();
    CHECK(until([&] { return toasts(w).contains("Не хватает видеопамяти"); }));
    QTest::qWait(300);
    CHECK(!w.messages().toastWindows().isEmpty());
    if (const auto t = w.messages().toastWindows(); !t.isEmpty()) save(*t.last(), "memory-less");
    // Нет места — говорим, сколько нужно
    const auto space = w.lights().freeSpace;
    w.lights().freeSpace = [](const auto &) { return std::uint64_t(1000000000); };
    w.lights().start(path);
    CHECK(w.lights().task(path) && until([&] { return !w.lights().task(path); }) && toasts(w).filter("не хватает места").size() == 1 && copies() == 0);
    w.lights().freeSpace = space;
    // Пока идёт воспроизведение, копия ждёт
    p.go(0, false);
    p.toggle(false);
    w.lights().start(path);
    QTest::qWait(1200);
    CHECK(p.playing() && w.lights().task(path) && w.tasks().name(w.lights().task(path)) == "Лёгкая копия: видео.mp4");
    save(w, "light-task");
    p.stop();
    CHECK(until([&] { return w.lights().ready() == 1; }, 60000) && copies() == 1 && toasts(w).contains("Лёгкая копия готова"));
    CHECK(QDir(folder()).entryList({"*.part", "*.asked"}).isEmpty());
    p.go(core::kFlicks, false);
    CHECK(until([&] { return p.stage().stats().exact && p.stage().stats().frame == 25; }) && p.stage().stats().light == 0);
    p.stage().show(core::kFlicks * 2, true);
    w.timeline()->view()->refresh();
    CHECK(until([&] { p.stage().show(core::kFlicks * 2, true); w.preview()->refresh(); return p.stage().stats().light == 1; }));
    // Копия открыта, а стереть её можно
    w.library().clearProject(w.workspace().session().id().text());
    CHECK(until([&] { return !QDir(folder()).exists() || copies() == 0; }) && until([&] { return w.lights().ready() == 0; }));
    p.go(core::kFlicks * 3, false);
    CHECK(until([&] { return p.stage().stats().exact && p.stage().stats().frame == 75; }) && p.stage().stats().light == 0);
}

static void missing(engine::Engine &engine, const QString &dir) {
    const QString set = dir + "/set2";
    const QString file = dir + "/проект.lsub";
    QFile::copy(dir + "/видео.mp4", dir + "/пропажа.mp4");
    Settings s(set);
    s.set("serviceFolder", dir + "/кэш3");
    {
        MainWindow w(engine, s, set + "-data");
        w.workspace().pickSave = [file](const QString &) { return file; };
        w.open();
        w.importFiles({dir + "/пропажа.mp4"});
        CHECK(until([&] { return !w.player().empty(); }) && until([&] { return w.player().stage().stats().exact; }));
        w.player().go(core::kFlicks * 2, false);
        bool saved = false;
        w.workspace().save([&] { saved = true; });
        CHECK(until([&] { return saved; }));
        w.close();                                         // к списку проектов
        CHECK(until([&] { return !w.editing(); }) && w.player().empty() && w.timeline()->strip()->timeText() == "00:00.000");
        CHECK(until([&] { return QFile::remove(dir + "/пропажа.mp4"); }, 3000));   // закрытый проект файлы не держит
        w.workspace().open(file);
        CHECK(until([&] { return w.editing(); }));
        CHECK(w.player().cursor() == core::kFlicks * 2);   // где остановились
        CHECK(until([&] { return toasts(w).contains("«пропажа.mp4»: файл не найден"); }));
        w.player().toggle(false);
        QTest::qWait(200);
        CHECK(w.player().playing());
        w.player().stop();
        CHECK(toasts(w).count("«пропажа.mp4»: файл не найден") == 1);
        // Окно со списком: поиск по папке находит и переименованный файл, клипы оживают
        CHECK(until([&] { return w.missingWindow() != nullptr; }));
        if (MissingWindow *m = w.missingWindow()) {
            CHECK(m->rows().size() == 1 && m->restButton()->text() == "Открыть без них" && m->searchButton()->isVisible() && m->body().width() == 620);
            save(*m, "missing");
            w.pickLostFolder = [&] { return dir + "/set2"; };
            m->searchButton()->click();
            CHECK(until([&] { return toasts(w).contains("В этой папке их нет"); }) && m->searchButton()->isEnabled());
            w.pickLost = [&](const QString &) { return dir + "/картинка.png"; };
            m->pointButton(0)->click();
            CHECK(until([&] { return toasts(w).contains("«картинка.png» не подходит"); }));
            CHECK(QDir(dir).mkpath("нашлось/глубже") && QFile::copy(dir + "/видео.mp4", dir + "/нашлось/глубже/новое имя.mp4"));
            w.pickLostFolder = [&] { return dir + "/нашлось"; };
            m->searchButton()->click();
            CHECK(until([&] { return m->rows()[0].found.endsWith("новое имя.mp4"); }) && m->restButton()->text() == "Готово" && !m->searchButton()->isVisible());
            save(*m, "missing_found");
            CHECK(until([&] { return core::missingFiles(w.workspace().project()).empty() && w.player().missing().empty(); }));
            m->restButton()->click();
            CHECK(until([&] { return !w.missingWindow(); }) && w.unsavedDot());
        }
        w.hide();
    }
}

// Добавленные файлы — к −14: один шаг на весь импорт, отмена его не возвращает
static void louder(engine::Engine &engine, const QString &dir) {
    const QString set = dir + "/set5";
    Settings s(set);
    s.set("serviceFolder", dir + "/кэш5");
    s.set("fitLoud", true);
    MainWindow w(engine, s, set + "-data");
    w.open();
    w.importFiles({dir + "/видео.mp4", dir + "/звук.wav"});
    const auto title = [&] { const auto &x = w.workspace().session().doc.state(); return x.pos ? QString::fromStdString(x.steps[x.pos - 1]->title) : QString(); };
    CHECK(until([&] { return title() == "Громкость к −14"; }, 60000));
    int waits = 0, changed = 0;
    const auto count = [&] { waits = changed = 0; w.workspace().project().each<core::Clip>([&](const core::Clip &c) { waits += bool(c.fit); changed += c.volume != 1 || !c.sounds.empty(); }); };
    count();
    CHECK(waits == 0 && changed == 2 && w.workspace().session().doc.state().pos == 2);
    w.commands().trigger("undo");
    QTest::qWait(1000);
    count();
    CHECK(changed == 0 && waits == 0 && title() == "Добавление файлов" && w.workspace().session().doc.canRedo());      // и пометки нет: рендер громкость тоже не тронет
    w.hide();
}

// Настройки видео: место и скорость видео, рамка с ручками на кадре, край клипа с Ctrl, «Заменить»
static void proTab(engine::Engine &engine, const QString &dir) {
    const QString set = dir + "/set6";
    Settings s(set);
    s.set("serviceFolder", dir + "/кэш6");
    MainWindow w(engine, s, set + "-data");
    w.open();
    w.resize(1366, 768);
    w.importFiles({dir + "/видео.mp4"});
    CHECK(until([&] { return !w.importing() && !w.player().empty(); }));
    Player &p = w.player();
    TimelinePanel &t = *w.timeline();
    ProTab &a = w.pro();
    EngineView *v = w.preview(), *lanes = t.view();
    const auto now = [&]() -> const core::Project & { return w.workspace().project(); };
    const auto title = [&] { const auto &x = w.workspace().session().doc.state(); return x.pos ? QString::fromStdString(x.steps[x.pos - 1]->title) : QString(); };
    const auto pos = [&] { return w.workspace().session().doc.state().pos; };
    const auto settle = [] { QTest::qWait(160); };      // панель справа обновляется не чаще 15 раз в секунду
    const auto sec = [](double x) { return std::int64_t(std::llround(x * double(core::kFlicks))); };
    core::Id film, sound;
    now().each<core::Clip>([&](const core::Clip &c) { (now().get<core::Track>(c.track)->type == int(core::TrackType::Video) ? film : sound) = c.id; });
    const auto clip = [&](const core::Id &id) { return *now().get<core::Clip>(id); };
    const auto grips = [&] { return std::get<engine::PreviewScene>(v->scene()).grips; };
    const auto undoTo = [&](std::size_t to) { while (pos() > to) w.commands().trigger("undo"); settle(); };
    s.set("magnet", false);
    p.go(sec(1), false);
    // Ничего не выбрано: справа подсказка. На других вкладках рамки нет
    t.setPicked({});
    w.setTab(Tab::Decor);
    settle();
    CHECK(!a.page()->isVisible() && !grips());
    saveWhole(w, "профи_пусто");
    t.setPicked(t.unit(film));
    CHECK(until([&] { return grips().has_value(); }));         // размер картинки читается в стороне
    CHECK(t.picked().contains(film) && a.page()->isVisible() && a.title() == "видео.mp4" && a.clips() == std::vector<core::Id>{film});
    w.setTab(Tab::Subs);
    CHECK(!grips());
    w.setTab(Tab::Decor);
    CHECK(grips().has_value());
    // «Размер и место» открыто сразу, остальное свёрнуто; открытое помнится
    CHECK(a.control<NumberField>("Размер") && !a.control<NumberField>("Слева") && !a.control<NumberField>("Скорость") && !a.control<KeyButton>("Точка: Размер"));
    for (const char *k : {"place", "crop"}) a.openSection(k, true);
    settle();
    saveWhole(w, "профи_место");
    const std::size_t first = pos();
    auto *fit = a.control<Segmented>("Как вписать");
    CHECK(fit && fit->current() == 0 && a.control<NumberField>("Размер")->text() == "100 %" && a.control<NumberField>("Поворот")->text() == "0°");
    const auto number = [&](const char *name, double x) { if (auto *f = a.control<NumberField>(name)) { f->setValue(x); settle(); } else CHECK(false); };
    number("Размер", 50);
    CHECK(clip(film).size == .5 && title() == "Размер видео" && pos() == first + 1 && a.control<Segmented>("Как вписать")->current() == -1);
    number("Поворот", 30);
    number("По горизонтали", 100);
    number("По вертикали", -50);
    number("Непрозрачность", 80);
    CHECK(clip(film).turn == 30 && clip(film).x == 100 && clip(film).y == -50 && std::abs(clip(film).opacity - .8) < 1e-9 && title() == "Непрозрачность видео" && clip(film).keys.empty());
    number("Слева", 60);
    number("Справа", 60);
    CHECK(std::abs(clip(film).left - .6) < 1e-9 && std::abs(clip(film).right - .39) < 1e-9 && a.control<NumberField>("Справа")->text() == "39" && title() == "Обрезка краёв");
    saveWhole(w, "профи_повёрнуто");
    if (auto *f = a.control<Segmented>("Как вписать")) { f->setCurrent(0); settle(); }
    CHECK(clip(film).size == 1 && clip(film).turn == 0 && clip(film).x == 0 && title() == "Место видео");
    undoTo(first);
    CHECK(clip(film).size == 1 && clip(film).left == 0);
    // Мышью на кадре
    const double ratio = v->devicePixelRatioF();
    const auto at = [&](double x, double y) { const core::Rect f = p.frameRect(); return QPoint(qRound((f.x + x * f.w) / ratio), qRound((f.y + y * f.h) / ratio)); };   // доли кадра
    const auto down = [&](QPoint q) { QTest::mousePress(v, Qt::LeftButton, {}, q); };
    const auto move = [&](QPoint q, Qt::KeyboardModifiers m = {}) { QMouseEvent e(QEvent::MouseMove, QPointF(q), v->mapToGlobal(QPointF(q)), Qt::NoButton, Qt::LeftButton, m); QApplication::sendEvent(v, &e); };
    const auto up = [&](QPoint q) { QTest::mouseRelease(v, Qt::LeftButton, {}, q); settle(); };
    down(at(.5, .5));
    move(at(.55, .5));
    move(at(.75, .6));
    CHECK(clip(film).x == 0 && std::abs(grips()->box.cx - 640 * .75) < 3 && a.control<NumberField>("По горизонтали")->text() != "0");       // на экране уже сдвинуто, шага ещё нет
    saveWhole(w, "профи_перенос");
    up(at(.75, .6));
    CHECK(std::abs(clip(film).x - 480) < 8 && std::abs(clip(film).y - 108) < 8 && title() == "Место видео" && pos() == first + 1);
    down(at(.75, .6));                                         // Esc возвращает
    move(at(.3, .3));
    w.cancelMouse();
    up(at(.3, .3));
    CHECK(std::abs(clip(film).x - 480) < 8 && pos() == first + 1);
    undoTo(first);
    // Ровная рамка не вылезает за окно: угол полного кадра — в 8 точках от края
    const core::Rect f = p.frameRect();
    const QPoint corner(qMin(qRound((f.x + f.w) / ratio), v->width() - 8), qMin(qRound((f.y + f.h) / ratio), v->height() - 8)), middle = at(.5, .5);
    down(corner);
    move((corner + middle) / 2 + QPoint(1, 1));
    up((corner + middle) / 2);
    CHECK(std::abs(clip(film).size - .5) < .03 && title() == "Размер видео" && pos() == first + 1);
    const QPoint top = at(.5, .25) - QPoint(0, 22);            // кружок поворота
    down(top);
    move(at(.7, .3));
    move(at(.9, .5));
    up(at(.9, .5));
    CHECK(std::abs(clip(film).turn - 90) < 3 && title() == "Поворот видео");
    saveWhole(w, "профи_ручки");
    QTest::mouseClick(v, Qt::LeftButton, {}, at(.02, .02));    // мимо всего
    settle();
    CHECK(t.picked().empty() && !grips());
    QTest::mouseClick(v, Qt::LeftButton, {}, middle);
    settle();
    CHECK(t.picked().contains(film) && grips());
    undoTo(first);
    // Скорость
    for (const char *k : {"place", "crop"}) a.openSection(k, false);
    a.openSection("speed", true);
    settle();
    p.go(sec(2), false);
    number("Скорость", 2);
    CHECK(clip(film).length == sec(2) && clip(sound).length == sec(2) && clip(film).speedNum == 2 * clip(film).speedDen && title() == "Скорость видео" && p.cursor() == sec(1));      // курсор — на том же кадре
    auto *length = a.control<LengthField>("Длина");
    CHECK(length && length->text() == "00:02.000");
    saveWhole(w, "профи_скорость");
    if (length) { length->setFocus(); length->selectAll(); QTest::keyClicks(length, "0:08"); QTest::keyClick(length, Qt::Key_Return); settle(); }
    CHECK(clip(film).length == sec(8) && a.control<NumberField>("Скорость")->text() == "0,5×");
    if (auto *b = a.control<CheckBox>("Задом наперёд")) { b->click(); settle(); }
    CHECK(clip(film).reversed && clip(sound).reversed && clip(film).length == sec(8));
    if (auto *b = a.control<CheckBox>("Не менять высоту голоса")) { CHECK(b->isEnabled() && b->isChecked()); b->click(); settle(); }
    CHECK(!clip(sound).keepPitch);
    if (auto *b = a.control<CheckBox>("Субтитры и маски вместе с видео")) { CHECK(b->isEnabled() && b->isChecked()); b->click(); settle(); }
    CHECK(!s.value("paceTogether").toBool(true));
    s.remove("paceTogether");
    if (auto *b = a.control<Button>("Вернуть 1×")) { b->click(); settle(); } else CHECK(false);
    CHECK(clip(film).speedNum == clip(film).speedDen && clip(film).length == sec(4) && clip(film).reversed);
    undoTo(first);
    // Ctrl и правый край: пока тянут, шага нет. Верхняя дорожка — пустая «Видео 2»
    t.setView({0, 40});
    const int row = [&] { for (int i = 0; i < int(t.rows().rows.size()); ++i) if (t.rows().rows[std::size_t(i)]->track->id == clip(film).track) return i; return 0; }();
    const auto edge = [&](double x) { return QPoint(int(std::lround(t.shown().x(x))), 24 + t.lanes()[std::size_t(row)].y + t.lanes()[std::size_t(row)].h / 2); };
    const auto pull = [&](QPoint q) { QMouseEvent e(QEvent::MouseMove, QPointF(q), lanes->mapToGlobal(QPointF(q)), Qt::NoButton, Qt::LeftButton, Qt::ControlModifier); QApplication::sendEvent(lanes, &e); };
    const QPoint from = edge(4) - QPoint(2, 0);
    QTest::mousePress(lanes, Qt::LeftButton, Qt::ControlModifier, from);
    pull(from + QPoint(20, 0));
    pull(from + QPoint(160, 0));
    CHECK(pos() == first && std::get<engine::TimelineScene>(lanes->scene()).tip.text == "0,5× · 00:08.000");
    saveWhole(w, "профи_край");
    QTest::mouseRelease(lanes, Qt::LeftButton, Qt::ControlModifier, from + QPoint(160, 0));
    settle();
    CHECK(clip(film).length == sec(8) && clip(sound).length == sec(8) && title() == "Скорость видео" && pos() == first + 1);
    undoTo(first);
    // «Скорость…» в меню правой кнопки
    bool there = false;
    for (const MenuItem &m : t.menuAt(edge(1))) if (m.text == "Скорость…") { there = m.enabled; if (m.run) m.run(); }
    CHECK(there && until([&] { return w.speedPopup() != nullptr; }));
    if (SpeedPopup *x = w.speedPopup()) {
        CHECK(x->speed()->text() == "1" || x->speed()->text() == "1×");
        QTest::qWait(60);
        x->speed()->setText("4");
        x->speed()->setModified(true);
        save(*x, "профи_окошко");
        QTest::keyClick(x->speed(), Qt::Key_Return);
        settle();
    }
    CHECK(clip(film).length == sec(1) && title() == "Скорость видео");
    undoTo(first);
    // Ключи: ромб у числа, «Запись ключей», список слева
    a.openSection("speed", false);
    a.openSection("place", true);
    settle();
    p.go(sec(1), false);
    settle();
    using Mark = core::KeyMark;
    const auto rhomb = [&](const char *name) { return a.control<KeyButton>(QStringLiteral("Точка: ") + name); };
    CHECK(!rhomb("Размер"));
    { core::Project q = now(); CHECK(core::toggleKey(q, film, "opacity", sec(1))); w.workspace().edit(q, "Точка"); }       // точка есть — у чисел ромбы
    settle();
    CHECK(rhomb("Размер") && rhomb("Размер")->mark() == Mark::None && movingRows(now(), film).size() == 1);
    if (auto *b = rhomb("Размер")) { b->click(); settle(); }
    CHECK(rhomb("Размер")->mark() == Mark::Here && title() == "Точка движения" && movingRows(now(), film).size() == 2 && rhomb("Поворот")->mark() == Mark::None);
    p.go(sec(3), false);
    settle();
    CHECK(rhomb("Размер")->mark() == Mark::Elsewhere);
    if (!w.autokey()) w.commands().trigger("autokey");
    CHECK(w.autokey());
    number("Размер", 200);
    CHECK(rhomb("Размер")->mark() == Mark::Here && clip(film).keys.find("size")->keys.size() == 2 && title() == "Размер видео");
    down(at(.5, .5));                                          // и мышью
    move(at(.55, .5));
    move(at(.6, .5));
    up(at(.6, .5));
    CHECK(clip(film).keys.find("place") && rhomb("По горизонтали")->mark() == Mark::Here && rhomb("По вертикали")->mark() == Mark::Here);
    saveWhole(w, "профи_ключи");
    if (w.autokey()) w.commands().trigger("autokey");
    p.go(sec(2), false);
    settle();
    CHECK(!w.autokey() && a.control<NumberField>("Размер")->text() == "150 %");
    number("Размер", 160);                                     // между ключами едут оба
    CHECK(std::abs(core::placementAt(clip(film), sec(1)).size - 1.1) < 1e-6 && std::abs(core::placementAt(clip(film), sec(3)).size - 2.1) < 1e-6);
    w.commands().trigger("key.add");
    CHECK(rhomb("Размер")->mark() == Mark::Here && title() == "Точка движения");
    w.commands().trigger("key.add");
    CHECK(toasts(w).contains("Здесь точка уже стоит"));
    if (auto *b = rhomb("Размер")) { b->click(); settle(); }
    CHECK(rhomb("Размер")->mark() == Mark::Elsewhere && title() == "Убрать точку");
    undoTo(first);
    // Эффекты
    a.openSection("place", false);
    a.openSection("effects", true);
    settle();
    const auto menu = [] { Menu *m = nullptr; for (QWidget *x : QApplication::topLevelWidgets()) if (auto *k = dynamic_cast<Menu *>(x); k && k->isVisible()) m = k; return m; };
    const auto add = [&](int i) {
        if (auto *b = a.control<Button>("Добавить эффект")) b->click(); else { CHECK(false); return; }
        settle();
        Menu *m = menu();
        CHECK(m && m->items().size() >= 8 && m->items()[0].text == "Цвет" && m->items()[7].right == "слева направо или сверху вниз");
        if (m) { if (i == 0) save(*m, "профи_меню_эффектов"); m->trigger(i); settle(); }
    };
    add(0);
    CHECK(clip(film).effects.size() == 1 && a.control<NumberField>("Яркость") && title() == "Добавить эффект");
    number("Яркость", 12);
    CHECK(clip(film).effects[0].v[0] == 12 && a.control<NumberField>("Яркость")->text() == "+12" && title() == "Настройки эффекта");
    add(3);
    number("Сила", 250);
    CHECK(clip(film).effects[1].v[0] == 250);
    saveWhole(w, "профи_эффекты");
    if (auto *x = a.control<Switch>("Размытие")) { x->click(); settle(); } else CHECK(false);
    CHECK(!clip(film).effects[1].on);
    const auto more = [&](const char *name, int i) {           // меню «…» — у раскрытого
        for (QWidget *x : a.right()->findChildren<QWidget *>("fxHead")) if (x->accessibleName().startsWith(name)) for (QWidget *b : x->findChildren<QWidget *>()) if (auto *k = dynamic_cast<Button *>(b)) { k->click(); break; }
        settle();
        if (Menu *m = menu()) { CHECK(m->items().size() == 5); m->trigger(i); settle(); } else CHECK(false);
    };
    more("Размытие", 0);
    CHECK(clip(film).effects[0].type == core::EffectType::Blur && title() == "Порядок эффектов");
    more("Цвет", 3);
    CHECK(clip(film).effects[1].v[0] == 0);
    more("Цвет", 4);
    CHECK(clip(film).effects.size() == 1 && title() == "Удалить эффект");
    more("Размытие", 4);
    // «Взять с видео»: цвет точки, по которой щёлкнули
    add(6);
    p.go(sec(1), false);
    CHECK(until([&] { return p.stage().stats().exact && p.stage().stats().frame == p.grid().frame(sec(1)); }));
    core::Rgb before{};
    if (auto *b = a.control<Switch>("Убрать цвет фона")) { b->click(); QTest::qWait(300); }      // без него видно сам кадр
    const QPoint spot = at(.3, .7);
    const QColor seen = engineShot(*v).pixelColor(spot * ratio);
    if (auto *b = a.control<Button>("Взять с видео")) b->click(); else CHECK(false);
    QTest::mouseClick(v, Qt::LeftButton, {}, spot);
    if (!clip(film).effects.empty()) before = clip(film).effects[0].color;
    CHECK(until([&] { return title() == "Настройки эффекта"; }));
    if (!clip(film).effects.empty()) {
        const core::Rgb now_ = clip(film).effects[0].color;
        std::printf("Цвет с видео: %.0f %.0f %.0f, на экране %d %d %d\n", now_[0], now_[1], now_[2], seen.red(), seen.green(), seen.blue());
        CHECK(now_ != before && std::abs(now_[0] - seen.red()) < 12 && std::abs(now_[1] - seen.green()) < 12 && std::abs(now_[2] - seen.blue()) < 12);
    }
    more("Убрать", 4);
    // Готовый цвет: негодный файл не добавляется
    { QFile q(dir + "/плохой.cube"); if (q.open(QIODevice::WriteOnly)) q.write("LUT_3D_SIZE 2\n0 0 0\n"); }
    { QFile q(dir + "/кино.cube"); if (q.open(QIODevice::WriteOnly)) q.write("LUT_3D_SIZE 2\n0 0 0\n1 0 0\n0 1 0\n1 1 0\n0 0 1\n1 0 1\n0 1 1\n1 1 1\n"); }
    w.pickCube = [&] { return dir + "/плохой.cube"; };
    add(1);
    CHECK(until([&] { return toasts(w).contains("плохой.cube"); }) && clip(film).effects.empty());
    w.pickCube = [&] { return dir + "/кино.cube"; };
    add(1);
    CHECK(until([&] { return clip(film).effects.size() == 1; }));
    settle();
    CHECK(a.control<ComboBox>("Файл") && a.control<ComboBox>("Файл")->currentText() == "кино.cube");
    saveWhole(w, "профи_готовый_цвет");
    undoTo(first);
    // Ромбики на таймлайне: тянутся, Delete, плавность
    p.go(sec(1), false);
    w.commands().trigger("key.add");
    p.go(sec(3), false);
    a.openSection("effects", false);
    a.openSection("place", true);
    settle();
    if (!w.autokey()) w.commands().trigger("autokey");
    number("Размер", 200);
    if (w.autokey()) w.commands().trigger("autokey");
    t.setView({0, 100});
    settle();
    const auto onLane = [&](double x, int up_) { return QPoint(int(std::lround(t.shown().x(x))), 24 + t.lanes()[std::size_t(row)].y + t.lanes()[std::size_t(row)].h - up_); };
    const auto pullTo = [&](QPoint q, Qt::KeyboardModifiers m = {}) { QMouseEvent e(QEvent::MouseMove, QPointF(q), lanes->mapToGlobal(QPointF(q)), Qt::NoButton, Qt::LeftButton, m); QApplication::sendEvent(lanes, &e); };
    const auto dragTo = [&](QPoint q, QPoint to, Qt::KeyboardModifiers m = {}) { QTest::mousePress(lanes, Qt::LeftButton, m, q); pullTo((q + to) / 2, m); pullTo(to, m); QTest::mouseRelease(lanes, Qt::LeftButton, m, to); settle(); };
    const auto scene = [&] { return std::get<engine::TimelineScene>(lanes->scene()); };
    CHECK(clip(film).keys.names().size() == 4 && core::keyFrames(now(), clip(film)).size() == 2);
    saveWhole(w, "ключи_на_клипе");
    dragTo(onLane(3, 8), onLane(3.4, 8));
    CHECK(core::keyFrames(now(), clip(film)) == std::vector<std::int64_t>({sec(1), sec(3.4)}) && title() == "Перенос точки" && t.key().at == sec(3.4));
    QTest::mousePress(lanes, Qt::LeftButton, {}, onLane(1, 8));        // Esc возвращает
    pullTo(onLane(1.3, 8));
    pullTo(onLane(1.6, 8));
    CHECK(w.cancelMouse());
    QTest::mouseRelease(lanes, Qt::LeftButton, {}, onLane(1.6, 8));
    CHECK(core::keyFrames(now(), clip(film)).front() == sec(1));
    {   // Выбран ключ, а «Удалить» нажали в меню клипа: уходит клип. Заперли дорожку — ключ не удалить
        const auto &doc = w.workspace().session().doc;
        const auto steps0 = doc.state().pos;
        QTest::mouseClick(lanes, Qt::LeftButton, {}, onLane(1, 8));
        CHECK(t.key().clip == film);
        t.erasePicked();
        CHECK(!now().get<core::Clip>(film) && title() == "Удаление");
        w.commands().trigger("undo");
        settle();
        QTest::mouseClick(lanes, Qt::LeftButton, {}, onLane(1, 8));
        { core::Project q = now(); core::Track z = *q.get<core::Track>(clip(film).track); z.locked = true; q.put(z); w.workspace().edit(q, "Замок"); }
        settle();
        CHECK(!t.key().clip && t.keyMenu(onLane(1, 8)).isEmpty());
        t.eraseMarked();
        CHECK(core::keyFrames(now(), clip(film)).size() == 2);
        while (doc.state().pos > steps0) w.commands().trigger("undo");
        settle();
        t.setPicked({film});
        settle();
    }
    // Меню ключа и своя кривая
    auto items = t.keyMenu(onLane(1, 8));
    CHECK(items.size() == 12 && items[1].text == "Ровно" && items[1].checked && items[6].text == "Своя кривая…" && items[9].text == "Показать кривую" && items[10].text == "Убрать точку" && items[11].text == "Убрать все точки");
    if (items.size() == 12) {
        items[2].run();
        CHECK(core::easeAt(now(), clip(film), sec(1)).ease == core::Ease::Smooth && title() == "Плавность движения");
        t.keyMenu(onLane(1, 8))[6].run();
        settle();
        CurveWindow *c = t.curveWindow();
        CHECK(c != nullptr);
        if (c) {
            c->use({.2, 1.4, .6, 1});
            settle();
            save(*c, "своя_кривая");
            CHECK(core::easeAt(now(), clip(film), sec(1)).ease == core::Ease::Smooth);         // пока только видно
            QTest::keyClick(c, Qt::Key_Return);
            settle();
        }
        CHECK(core::easeAt(now(), clip(film), sec(1)).ease == core::Ease::Custom && std::abs(core::easeAt(now(), clip(film), sec(1)).curve[1] - 1.4) < 1e-9);
    }
    // Полоска кривой: из меню точки
    const int high = core::lanesHeight(t.lanes());
    for (const MenuItem &m : t.keyMenu(onLane(1, 8))) if (m.text == "Показать кривую") for (const MenuItem &z : m.sub()) if (z.text == "Размер") { z.run(); break; }
    settle();
    CHECK(scene().curve.row == row && scene().curve.lines.size() == 1 && scene().curve.dots.size() == 2 && t.lanes()[std::size_t(row)].below == core::kCurveHeight && core::lanesHeight(t.lanes()) <= qMax(high, lanes->height()));
    saveWhole(w, "полоска_кривой");
    const auto dotAt = [&](std::size_t i) { const auto s_ = scene().curve; return QPoint(int(std::lround(t.shown().x(s_.dots[i].at))), int(std::lround(24 + t.lanes()[std::size_t(row)].y + t.lanes()[std::size_t(row)].h + s_.pad + (1 - s_.dots[i].y) * (s_.height - 2 * s_.pad)))); };
    const double was = core::placementAt(clip(film), sec(3.4)).size;
    if (scene().curve.dots.size() == 2) dragTo(dotAt(1), dotAt(1) + QPoint(3, 10), Qt::ShiftModifier);      // Shift — только значение
    CHECK(core::placementAt(clip(film), sec(3.4)).size < was - .05 && core::keyFrames(now(), clip(film)).back() == sec(3.4) && title() == "Точка: Размер");
    t.closeCurve();
    CHECK(scene().curve.row < 0 && t.lanes()[std::size_t(row)].below == 0);
    QTest::mouseClick(lanes, Qt::LeftButton, {}, onLane(3.4, 8));
    CHECK(w.commands().item("delete").enabled && t.key().clip == film);
    w.commands().trigger("delete");
    CHECK(core::keyFrames(now(), clip(film)).size() == 1 && title() == "Убрать точку" && clip(film).length == sec(4));      // клип цел
    undoTo(first);
    {   // Наконечник красной линии: взялись сбоку — не прыгает, тянется на столько же; рядом с ним линейка прежняя
        t.setView({0, 100});
        p.go(sec(2), false);
        settle();
        const auto headAt = [&](double at, int by) { return QPoint(int(std::lround(t.shown().x(at))) + by, 14); };
        const std::int64_t stood = p.cursor();
        QTest::mousePress(lanes, Qt::LeftButton, {}, headAt(2, 6));
        QTest::mouseRelease(lanes, Qt::LeftButton, {}, headAt(2, 6));
        settle();
        CHECK(p.cursor() == stood);
        const QPoint head = headAt(2, 6);
        dragTo(head, head + QPoint(137, 0));
        CHECK(std::abs(double(p.cursor() - stood) / double(core::kFlicks) - 1.37) < .05);
        saveWhole(w, "наконечник");
        QTest::mouseClick(lanes, Qt::LeftButton, {}, headAt(1, 0));
        settle();
        CHECK(std::abs(double(p.cursor() - sec(1))) / double(core::kFlicks) < .03);
    }
    // Переход: «+» на стыке, край, меню, Delete
    p.go(sec(2), false);
    t.setPicked({});
    w.commands().trigger("split");
    t.setView({0, 100});
    settle();
    const auto glide = [&](QPoint q) { QMouseEvent e(QEvent::MouseMove, QPointF(q), lanes->mapToGlobal(QPointF(q)), Qt::NoButton, Qt::NoButton, {}); QApplication::sendEvent(lanes, &e); settle(); };
    const auto half = [&](double x) { return QPoint(int(std::lround(t.shown().x(x))), 24 + t.lanes()[std::size_t(row)].y + t.lanes()[std::size_t(row)].h / 2); };
    glide(half(1));
    CHECK(scene().plusRow < 0);
    glide(half(2));
    CHECK(scene().plusRow == row && scene().plusHot);
    saveWhole(w, "переход_плюс");
    QTest::mouseClick(lanes, Qt::LeftButton, {}, half(2));
    settle();
    core::Id left;
    now().each<core::Clip>([&](const core::Clip &c) { if (c.joinTo) left = c.id; });
    CHECK(left && clip(left).joinType == 0 && title() == "Переход" && scene().joins.size() == 1 && t.join() == left);
    if (!left) return;
    dragTo(half(2 + core::Grid(now()).time(core::Grid(now()).nearest(clip(left).joinLength)) / double(core::kFlicks) / 2) - QPoint(1, 0), half(2.4));
    CHECK(clip(left).joinLength > sec(.7) && title() == "Длина перехода");
    saveWhole(w, "переход");
    t.joinMenu(left, lanes->mapToGlobal(half(2)));
    settle();
    CHECK(t.joinWindow() != nullptr);
    if (JoinWindow *x = t.joinWindow()) { save(*x, "переход_меню"); x->choose(3); settle(); CHECK(clip(left).joinType == 3 && x->isVisible() && w.player().playing()); QTest::mouseClick(w.timeline(), Qt::LeftButton, {}, {5, 5}); settle(); CHECK(t.joinWindow() == x && x->isVisible()); CHECK(until([&] { return !w.player().playing(); }, 8000)); x->choose(JoinWindow::kSides + 3); settle(); CHECK(clip(left).joinSide == 3); save(*x, "переход_сторона"); x->choose(9); settle(); CHECK(clip(left).joinType == 9 && clip(left).joinSide == 0); saveWhole(w, "переход_круг"); x->choose(3); settle(); x->close(); settle(); }
    CHECK(clip(left).joinType == 3 && title() == "Переход");
    CHECK(t.join() == left);
    w.commands().trigger("delete");
    CHECK(!clip(left).joinTo && title() == "Убрать переход" && scene().joins.empty());
    undoTo(first);
    t.setPicked({film});
    p.go(sec(1), false);                                       // новое видео короче: курсор должен остаться на нём
    settle();
    // «Заменить»: место остаётся, короче — до конца файла; звука нет — прежний остаётся сам
    CHECK(make(dir, "-f lavfi -i testsrc2=s=320x320:r=25 -t 2 -c:v libopenh264 -g 25 -b:v 1M замена.mp4"));
    a.openSection("place", true);
    settle();
    number("Размер", 70);
    w.pickReplace = [&](const QString &was) { CHECK(was.endsWith("видео.mp4")); return dir + "/звук.wav"; };
    if (auto *b = a.control<Button>("Заменить")) b->click(); else CHECK(false);
    CHECK(until([&] { return toasts(w).contains("«звук.wav» не подходит"); }));
    w.pickReplace = [&](const QString &) { return dir + "/замена.mp4"; };
    if (auto *b = a.control<Button>("Заменить")) b->click();
    CHECK(until([&] { return title() == "Замена видео"; }));
    settle();
    CHECK(clip(film).length == sec(2) && clip(film).size == .7 && !clip(film).link && clip(sound).length == sec(4) && a.title() == "замена.mp4" && grips());
    // Заперта
    { core::Project q = now(); core::Track x = *q.get<core::Track>(clip(film).track); x.locked = true; q.put(x); w.workspace().edit(q, "Проба"); settle(); }
    CHECK(t.picked().empty() && !a.control<NumberField>("Размер"));       // запертое снимается с выделения, настраивать нечего
    if (const auto g = grips()) std::printf("рамка у запертого: ручки %d, ещё %d, квадратов %d\n", g->handles, int(g->more.size()), int(g->squares.size()));
    CHECK(!grips());
    CHECK(engine.error().empty());
    w.hide();
}

// Составной клип: Alt+G, вкладка над линейкой, правка внутри, «Распаковать»
static void compounds(engine::Engine &engine, const QString &dir) {
    const QString set = dir + "/set7";
    Settings s(set);
    s.set("serviceFolder", dir + "/кэш7");
    MainWindow w(engine, s, set + "-data");
    w.open();
    w.resize(1366, 768);
    w.importFiles({dir + "/видео.mp4"});
    CHECK(until([&] { return !w.importing() && !w.player().empty(); }));
    Player &p = w.player();
    TimelinePanel &t = *w.timeline();
    EngineView *v = t.view();
    const auto now = [&]() -> const core::Project & { return w.workspace().project(); };
    const auto title = [&] { const auto &x = w.workspace().session().doc.state(); return x.pos ? QString::fromStdString(x.steps[x.pos - 1]->title) : QString(); };
    const auto sec = [](double x) { return std::int64_t(std::llround(x * double(core::kFlicks))); };
    const auto settle = [] { QTest::qWait(160); };      // панель справа обновляется не чаще 15 раз в секунду
    const auto clips = [&] { return int(now().table(core::Kind::Clip).size()); };
    const auto exact = [&](std::int64_t at) { return until([&] { const auto z = p.stage().stats(); return z.exact && z.frame == p.grid().frame(at); }); };
    p.go(sec(1), false);
    CHECK(exact(sec(1)));
    const QImage before = engineShot(*w.preview());
    t.pickAll();
    CHECK(w.commands().item("compound").enabled && !w.commands().item("unpack").enabled);
    w.commands().trigger("compound");
    settle();
    CHECK(clips() == 1 && title() == "Составной клип" && t.picked().size() == 1 && w.commands().item("unpack").enabled && p.end() == sec(4) && t.tabs()->isHidden());
    if (t.picked().size() != 1) return;
    const core::Id id = *t.picked().begin(), media = now().get<core::Clip>(id)->media;
    CHECK(now().get<core::Media>(media)->name == "Составной 1" && until([&] { return p.stage().nested() == 1; }) && exact(sec(1)));       // прежний кадр тоже был точным: сначала — новая сцена
    // На экране то же самое
    const QImage after = engineShot(*w.preview());
    int apart = 0;
    CHECK(before.size() == after.size() && !before.isNull());
    if (before.size() == after.size()) for (int y = 3; y < before.height(); y += 7) for (int x = 3; x < before.width(); x += 7) { const QColor a = before.pixelColor(x, y), b = after.pixelColor(x, y); apart = std::max({apart, std::abs(a.red() - b.red()), std::abs(a.green() - b.green()), std::abs(a.blue() - b.blue())}); }
    std::printf("Составной в просмотре отличается на %d из 255\n", apart);
    CHECK(apart <= 6);
    saveWhole(w, "составной");
    // Меню и двойной щелчок
    const auto row = [&] { for (int i = 0; i < int(t.rows().rows.size()); ++i) if (!t.rows().rows[std::size_t(i)]->bars.empty()) return i; return 0; };
    const auto at = [&](double x) { const core::Lane l = t.lanes()[std::size_t(row())]; return QPoint(int(std::lround(t.shown().x(x))), 24 + l.y + l.h / 2); };
    const auto menu = t.menuAt(at(2));
    CHECK(menu.size() > 4 && menu[0].text == "Открыть" && menu[0].right == "двойной щелчок" && menu[1].text == "Переименовать…" && menu[2].text == "Распаковать");
    QTest::mouseDClick(v, Qt::LeftButton, {}, at(2));
    settle();
    CHECK(w.workspace().at() == media && clips() == 2 && !t.tabs()->isHidden() && t.tabs()->tabs().size() == 2 && t.tabs()->now() == media && p.cursor() == sec(1) && p.end() == sec(4));
    CHECK(!w.commands().item("range.in").enabled && exact(sec(1)));
    saveWhole(w, "составной_открыт");
    // Правка внутри: разрезали и убрали середину — снаружи клип на месте, а картинка другая
    t.setPicked({});
    p.go(sec(2), false);
    w.commands().trigger("split");
    CHECK(clips() == 4 && title() == "Разрез");
    QTest::mouseClick(v, Qt::LeftButton, {}, at(3));
    w.commands().trigger("delete");
    settle();
    CHECK(clips() == 2 && p.end() == sec(2));
    QTest::mouseClick(t.tabs(), Qt::LeftButton, {}, t.tabs()->place(0).center());
    settle();
    CHECK(!w.workspace().at() && clips() == 1 && now().get<core::Clip>(id)->length == sec(4) && now().get<core::Media>(media)->duration == sec(2) && t.tabs()->tabs().size() == 2 && p.cursor() == sec(1));
    // Отмена работает и отсюда; отменили сворачивание — вкладки больше нет
    QTest::mouseClick(t.tabs(), Qt::LeftButton, {}, t.tabs()->place(1).center());
    settle();
    CHECK(w.workspace().at() == media && p.cursor() == sec(2));
    w.commands().trigger("undo");
    w.commands().trigger("undo");
    settle();
    CHECK(w.workspace().at() == media && clips() == 2 && p.end() == sec(4));
    w.commands().trigger("undo");
    settle();
    CHECK(!w.workspace().at() && clips() == 2 && t.tabs()->isHidden() && title() == "Добавление файлов");
    w.commands().trigger("redo");
    settle();
    CHECK(clips() == 1 && title() == "Составной клип");
    // Имя, «Профи», закрыть вкладку
    if (t.onCompound) t.onCompound(TimelinePanel::Comp::Rename, id);
    settle();
    CHECK(w.nameDialog() != nullptr);
    if (NameDialog *n = w.nameDialog()) { CHECK(n->field()->text() == "Составной 1"); n->field()->setText("Заставка"); n->okButton()->click(); settle(); }
    CHECK(now().get<core::Media>(media)->name == "Заставка" && title() == "Имя составного клипа");
    t.setPicked({id});
    w.setTab(Tab::Decor);
    settle();
    CHECK(w.pro().title() == "Заставка" && w.pro().control<Button>("Открыть") && !w.pro().control<Button>("Заменить"));
    if (auto *b = w.pro().control<Button>("Открыть")) { b->click(); settle(); }
    CHECK(w.workspace().at() == media && t.tabs()->tabs().size() == 2 && t.tabs()->tabs()[1].name == "Заставка");
    QTest::mouseClick(t.tabs(), Qt::LeftButton, {}, t.tabs()->cross(1).center());
    settle();
    CHECK(!w.workspace().at() && t.tabs()->isHidden());
    // Распаковали: клипы на прежних дорожках
    t.setPicked({id});
    w.commands().trigger("unpack");
    settle();
    CHECK(clips() == 2 && title() == "Распаковать" && t.picked().size() == 2 && now().table(core::Kind::Media).size() == 1 && p.end() == sec(4));
    CHECK(exact(p.cursor()) && engine.error().empty());
    // Файл проекта хранит составной
    w.commands().trigger("undo");
    settle();
    CHECK(clips() == 1 && w.workspace().whole().table(core::Kind::Clip).size() == 3);
    w.hide();
}

// «Собрать проект» и открытие архива: из программы в программу
static void collecting(engine::Engine &engine, const QString &dir) {
    const QString set = dir + "/set4", home = dir + "/сборка";
    CHECK(QDir(home).mkpath(".") && QFile::copy(dir + "/видео.mp4", home + "/ролик.mp4"));
    Settings s(set);
    s.set("serviceFolder", dir + "/кэш4");
    MainWindow w(engine, s, set + "-data");
    w.open();
    w.importFiles({home + "/ролик.mp4", dir + "/картинка.png"});
    CHECK(until([&] { return !w.importing() && !w.player().empty(); }));
    s.set("collectFolder", home);
    w.commands().trigger("collect");
    CollectWindow *c = w.collectWindow();
    CHECK(c != nullptr);
    if (!c) return;
    CHECK(until([&] { return c->goButton()->isEnabled(); }) && c->body().width() == 500);
    CHECK(c->rows().size() == 2 && c->rows()[0].startsWith("Видео 1 — ") && c->rows()[1].startsWith("Картинки 1 — ") && c->totalText().startsWith("Всего "));
    save(*c, "collect");
    const QString zip = home + "/проба.zip";
    w.pickCollect = [&](const QString &) { return zip; };
    c->browseButton()->click();
    CHECK(QDir::fromNativeSeparators(c->to()) == zip);
    c->goButton()->click();
    CHECK(until([&] { return toasts(w).contains("Проект собран"); }) && QFile::exists(zip) && !w.collectWindow());
    w.workspace().pickSave = [&](const QString &) { return dir + "/прежний.lsub"; };
    bool saved = false;
    w.workspace().save([&] { saved = true; });
    CHECK(until([&] { return saved; }));
    w.workspace().open(zip);
    CHECK(until([&] { return w.projectText() == "Новый проект" && w.workspace().session().file().parent_path().filename() == L"проба"; }));
    CHECK(until([&] { return !w.player().empty(); }) && w.workspace().project().table(core::Kind::Clip).size() == 3 && core::missingFiles(w.workspace().project()).empty());
    { QFile f(home + "/чужой.zip"); if (f.open(QIODevice::WriteOnly)) f.write("не архив"); }
    w.workspace().open(home + "/чужой.zip");
    CHECK(until([&] { return toasts(w).contains("Проект «чужой» не открылся"); }));
    w.hide();
}

// Плагины VST3 и программа: список в папке данных, правка из окна плагина — шаг в проекте, отмена возвращает и плагин
static HWND pluginWindow(unsigned long pid) {
    std::pair<DWORD, HWND> x{pid, nullptr};
    EnumWindows([](HWND h, LPARAM l) -> BOOL {
        auto &y = *reinterpret_cast<std::pair<DWORD, HWND> *>(l);
        DWORD p = 0;
        GetWindowThreadProcessId(h, &p);
        if (p == y.first && IsWindowVisible(h)) if (const HWND v = FindWindowExW(h, nullptr, L"LasProbeView", nullptr)) y.second = v;
        return TRUE;
    }, reinterpret_cast<LPARAM>(&x));
    return x.second;
}
static void plugins(MainWindow &w, const QString &dir) {
    namespace fs = std::filesystem;
    const fs::path here = QCoreApplication::applicationDirPath().toStdWString(), own = (dir + "/плагины").toStdWString(), data = dir.toStdWString();
    fs::create_directories(own);
    fs::copy_file(here / "plugins" / "Probe.vst3", own / "Probe.vst3");
    core::writeFile(own / "junk.vst3", "мусор");
    core::PluginUse use;
    {
        PluginCatalog c(data, {own});
        CHECK(!c.known() && c.list().files.empty());
        int steps = 0;
        QObject::connect(&c, &PluginCatalog::changed, [&] { ++steps; });
        QElapsedTimer t;
        t.start();
        c.search();
        c.search();                                        // второй раз подряд ничего не портит
        CHECK(c.searching() && t.elapsed() < 50);
        CHECK(until([&] { return !c.searching(); }));
        CHECK(c.known() && steps >= 4 && c.total() == 2 && c.list().effects().size() == 10 && c.list().failed().size() == 1);
        for (const auto &x : c.list().effects()) if (x.effect->name == "Probe Plain") use = {x.effect->cid, "Z:/нет/Probe.vst3", x.effect->name, x.effect->vendor, {}, {}};
    }
    PluginCatalog c(data, {own});                          // с прошлого раза; место находится по номеру
    CHECK(c.known() && c.list().effects().size() == 10 && !use.cid.empty());
    core::Id track;
    w.workspace().project().each<core::Track>([&](const core::Track &t) { track = t.id; });
    core::SoundChain chain;
    core::addPlugin(chain, use);
    w.workspace().edit(core::withChain(w.workspace().project(), track, chain), "Добавить эффект");
    sound::Plugs &all = w.player().transport().mixer().plugs();
    CHECK(until([&] { const auto i = all.info(track, 1); return i && i->state == sound::PlugState::Ready; }));
    QTest::qWait(700);
    const auto pos = [&] { return w.workspace().session().doc.state().pos; };
    const auto state = [&] { return core::chainOf(w.workspace().project(), track)[0].plugin->state; };
    const auto before = pos();
    CHECK(state().empty());                                // загрузка проект не меняет
    // Наша полоска с набором, под ней — окно самого плагина; едут вместе
    w.sound().onOpenFx(track, 1);
    FxWindow *strip = w.fxWindow(track, 1);
    CHECK(strip && strip->isVisible() && strip->body().width() == 520 && strip->setBox()->items() == QStringList{"Обычный"});
    HWND v = nullptr;
    CHECK(until([&] { return (v = pluginWindow(all.process(track, 1))) != nullptr; }));
    const auto beside = [&] { RECT r{}; GetWindowRect(GetAncestor(v, GA_ROOT), &r); const QPoint a = strip->under(); return std::abs(r.left - a.x()) <= 1 && std::abs(r.top - a.y()) <= 1; };
    if (strip) {
        CHECK(until(beside, 3000));
        save(*strip, "окно_плагин");
        strip->move(strip->pos() + QPoint(-60, 30));
        CHECK(until(beside, 3000));
    }
    // Три быстрых поворота — один шаг, через секунду — другой
    for (const int x : {40, 80, 120}) { PostMessageW(v, WM_LBUTTONDOWN, 0, MAKELPARAM(x, 20)); QTest::qWait(300); }
    CHECK(until([&] { return pos() == before + 1 && !state().empty(); }, 3000));
    QTest::qWait(1100);
    const std::string first = state();
    PostMessageW(v, WM_LBUTTONDOWN, 0, MAKELPARAM(200, 20));
    CHECK(until([&] { return pos() == before + 2 && state() != first; }, 3000));
    CHECK(QString::fromStdString(w.workspace().session().doc.state().steps.back()->title) == "Настройки эффекта");
    w.commands().trigger("undo");
    QTest::qWait(800);
    CHECK(state() == first && pos() == before + 1);        // плагин на отмену новой правкой не отвечает
    w.commands().trigger("undo");
    w.commands().trigger("undo");
    CHECK(until([&] { return !all.info(track, 1); }) && until([&] { return !w.fxWindow(track, 1); }));
}

// Разовый эффект: готовый звук лежит у проекта, переезжает при сохранении, лишнее убирается
static void edits(MainWindow &w, const QString &dir) {
    namespace fs = std::filesystem;
    Workspace &all = w.workspace();
    core::Id id;
    all.project().each<core::Clip>([&](const core::Clip &c) { if (const auto t = all.project().get<core::Track>(c.track); t && t->type == 1) id = c.id; });
    const auto clip = [&] { return *all.project().get<core::Clip>(id); };
    const auto media = [&] { return *all.project().get<core::Media>(clip().media); };
    const auto files = [&] { int n = 0; std::error_code ec; for (fs::directory_iterator it(all.session().dataFolder() / "audio" / "edits", ec), end; !ec && it != end; ++it) ++n; return n; };
    const auto apply = [&](core::SoundEdit t) {
        const core::Clip c = clip();
        const auto r = sound::makeEdit(media(), c, core::newEdit(c, t), *w.player().edits());
        CHECK(r.result == sound::EditMade::Result::Done);
        core::Project p = all.project();
        p.put(*core::withEdit(c, c, r.step));
        all.edit(p, "Эффект");
    };
    const auto ready = [&] { return w.player().edits()->state(clip(), media()) == sound::EditStore::State::Ready; };
    // Звук от разовых эффектов прошлой проверки ещё лежит: его могли бы вернуть повтором
    CHECK(clip().edits.empty() && until([&] { w.player().edits()->sweep({}); return files() == 0; }));
    apply(core::SoundEdit::Normalize);
    CHECK(files() == 1 && ready());
    apply(core::SoundEdit::FadeOut);
    CHECK(files() == 2 && ready());
    // Сохранили: папка данных теперь рядом с проектом, прежней нет, звук на месте
    const fs::path before = all.session().dataFolder();
    all.pickSave = [&](const QString &) { return dir + "/ролик.lsub"; };
    bool saved = false;
    all.save([&] { saved = true; });
    CHECK(until([&] { return saved; }) && fs::exists((dir + "/ролик.lsub").toStdWString()) && all.session().dataFolder() != before && files() == 2);
    CHECK(until([&] { const QImage i(all.frameFile(dir + "/ролик.lsub")); return i.width() >= 428 && i.height() >= 244; }));      // кадр для карточки проекта
    CHECK(until([&] { return ([&] { std::error_code ec; return !fs::exists(before / "audio" / "edits", ec) && !ec; })(); }));    // убирается в стороне
    CHECK(until([&] { return ready(); }));
    // Отменили и стёрли папку — звук досчитывается сам и ложится в новую
    w.commands().trigger("undo");
    CHECK(clip().edits.size() == 1);
    std::error_code ec;
    fs::remove_all(all.session().dataFolder() / "audio", ec);
    w.player().setEdits({}, {});
    w.player().setEdits(all.session().dataFolder() / "audio" / "edits", {});
    CHECK(until([&] { return files() == 1 && ready(); }));
    // Шагов больше нет ни в проекте, ни в истории — при сохранении файл уходит
    w.commands().trigger("undo");
    core::Clip c = clip();
    c.volume = .5;
    core::Project p = all.project();
    p.put(c);
    all.edit(p, "Громкость клипа");
    saved = false;
    all.save([&] { saved = true; });
    CHECK(until([&] { return saved; }) && until([&] { return files() == 0; }));
}

// «Тише под речь»: речь ищется сама, найденное ложится в кэш проекта, просмотр при этом не ждёт
static void ducking(MainWindow &w) {
    Workspace &all = w.workspace();
    core::Id lead;
    all.project().each<core::Clip>([&](const core::Clip &c) { if (const auto t = all.project().get<core::Track>(c.track); t && t->type == 1) lead = t->id; });
    core::Project p = all.project();
    const core::Id quiet = core::addTrack(p, core::TrackType::Audio, "Музыка");
    core::Track t = *p.get<core::Track>(quiet);
    t.duck.under = lead;
    p.put(t);
    int found = 0;
    const auto c = QObject::connect(&w.player(), &Player::speechFound, [&] { ++found; });
    all.edit(p, "Автоприглушение");
    CHECK(until([&] { return found > 0 && w.player().speech()->state(all.project(), lead) == sound::SpeechStore::State::Ready; }));
    const QString cache = QString::fromStdWString((w.library().serviceFolder() / all.session().id().text()).wstring());
    CHECK(until([&] { return !QDir(cache).entryList({"*.rech"}).isEmpty(); }));
    QObject::disconnect(c);
    w.commands().trigger("undo");
}

// Микрофон для проверок: гудок, по 10 мс в настоящем времени
struct FakeMic : sound::Input {
    static inline Trouble trouble = Trouble::None;
    static inline std::function<void(Trouble)> lost;
    std::jthread t;
    Trouble start(const std::wstring &, Take take, std::function<void(Trouble)> l, std::string &why) override {
        why = "0x88890004";
        if (trouble != Trouble::None) return trouble;
        lost = std::move(l);
        t = std::jthread([take](std::stop_token s) {
            LARGE_INTEGER f, q;
            QueryPerformanceFrequency(&f);
            QueryPerformanceCounter(&q);
            const double from = double(q.QuadPart) / double(f.QuadPart);
            for (int i = 0; !s.stop_requested(); ++i) {
                float b[480];
                for (int k = 0; k < 480; ++k) b[k] = float(.3 * std::sin((i * 480 + k) * .05));
                for (;; Sleep(1)) { QueryPerformanceCounter(&q); if (double(q.QuadPart) / double(f.QuadPart) >= from + (i + 1) * .01) break; }
                take(b, 480, from + i * .01, 0);
            }
        });
        return Trouble::None;
    }
    void stop() override { t = {}; }
    int rate() const override { return 48000; }
    int channels() const override { return 1; }
};

static void recording(MainWindow &w, const QString &dir) {
    namespace fs = std::filesystem;
    VoiceOver::makeInput = [] { return std::make_unique<FakeMic>(); };
    Workspace &all = w.workspace();
    VoiceOver &v = w.voice();
    Player &p = w.player();
    const auto steps = [&] { return all.session().doc.state().pos; };
    const auto title = [&] { const auto &s = all.session().doc.state(); return QString::fromStdString(s.steps[s.pos - 1]->title); };
    const auto clips = [&] { return all.project().table(core::Kind::Clip).size(); };
    const auto newest = [&] { core::Clip r; for (const core::Change &c : all.session().doc.state().steps[steps() - 1]->changes()) if (c.kind == core::Kind::Clip && c.after) r = static_cast<const core::Clip &>(*c.after); return r; };
    w.setTab(Tab::Sound);
    RecordButton *b = w.timeline()->strip()->mic();
    CHECK(b && until([&] { return b->isEnabled(); }) && b->text().isEmpty() && b->accessibleName() == "Записать озвучку");
    save(w, "голос-до");
    w.setTab(Tab::Subs);
    w.commands().trigger("go.start");
    p.setSpeed(1.5);
    const auto before = steps();
    const auto count = clips();
    CHECK(w.commands().trigger("record") && v.active());
    CHECK(until([&] { return v.rolling(); }) && w.tab() == Tab::Subs && p.recording() && p.speed() == 1);
    CHECK(until([&] { return b->text().startsWith("0:01"); }));
    CHECK(w.hintBar()->shown().startsWith("Идёт запись. ") && w.hintBar()->shown().contains("Ctrl+R") && w.hintBar()->shown().endsWith("или Esc — остановить"));
    {   // На таймлайне растёт красный клип, дорожка для него видна
        const auto take = [&] { return std::get<engine::TimelineScene>(w.timeline()->view()->scene()).take; };
        CHECK(until([&] { const auto z = take(); return z.row >= 0 && z.peaks && z.peaks->size() > 20; }) && take().row < int(w.timeline()->lanes().size()));
        const auto loud = take().peaks;
        CHECK(loud && *std::max_element(loud->begin(), loud->end()) > .01f);
        saveWhole(w, "голос-таймлайн");
    }
    save(w, "голос-запись");
    // Ничего не правится и не сохраняется, перемотки нет; всё объясняется одной плашкой
    for (const char *id : {"undo", "save", "import"}) CHECK(!w.commands().trigger(id));
    w.commands().trigger("frame.next");
    w.commands().trigger("go.end");
    p.setSpeed(2);
    all.edit(core::Project(), "Чужое");
    CHECK(steps() == before && v.rolling() && p.speed() == 1 && toasts(w).contains("Идёт запись — сначала остановите её."));
    save(w, "голос-плашка");
    int late = 0;
    v.later([&] { CHECK(clips() == count + 1); ++late; });     // итог начатого раньше — сразу после записи
    w.commands().trigger("play");
    CHECK(until([&] { return !v.active(); }) && late == 1 && !p.playing() && p.cursor() == 0 && p.speed() == 1.5);
    CHECK(std::get<engine::TimelineScene>(w.timeline()->view()->scene()).take.row < 0 && w.timeline()->lanes().size() == w.timeline()->rows().rows.size());
    CHECK(steps() == before + 1 && title() == "Запись" && clips() == count + 1);
    core::Clip c = newest();
    const auto media = all.project().get<core::Media>(c.media);
    CHECK(c.length > core::kFlicks && c.start < core::kFlicks / 10 && media && media->path.starts_with(":data/audio/recordings/Запись 20") && media->duration == c.length);
    const fs::path file = core::realPath(media->path);
    CHECK(fs::exists(file) && !fs::exists(sound::Recorder::notePath(file)));
    // Слышно ли то, что записали
    core::Track own = *all.project().get<core::Track>(c.track);
    {
        sound::Mixer m;
        core::Project q = all.project();
        own.solo = true;
        q.put(own);
        m.setProject(q);
        std::vector<float> s(9600);
        m.mix((c.start + c.length / 2) / sound::kSample, s.data(), 4800);
        float peak = 0;
        for (const float x : s) peak = std::max(peak, std::abs(x));
        CHECK(std::abs(peak - .3) < .01);
    }
    p.setSpeed(1);
    // Esc; микрофон пропал посреди записи — записанное остаётся
    w.commands().trigger("record");
    CHECK(until([&] { return v.rolling() && v.seconds() > .4; }));
    key(w, VK_ESCAPE);
    CHECK(until([&] { return !v.active(); }) && steps() == before + 2);
    w.commands().trigger("record");
    CHECK(until([&] { return v.rolling() && v.seconds() > .4; }));
    FakeMic::lost(sound::Input::Trouble::Lost);
    CHECK(until([&] { return !v.active(); }) && steps() == before + 3 && toasts(w).contains("Запись остановлена: микрофон пропал"));
    // Совсем короткая — ничего
    w.commands().trigger("record");
    CHECK(until([&] { return v.rolling(); }));
    w.commands().trigger("record");
    CHECK(until([&] { return !v.active(); }) && steps() == before + 3);
    // Windows не пускает; микрофона нет
    FakeMic::trouble = sound::Input::Trouble::Denied;
    QString url;
    w.openUrl = [&](const QString &u) { url = u; };
    w.commands().trigger("record");
    CHECK(until([&] { return v.question() != nullptr && !v.active(); }) && v.question()->title() == "Windows не пускает к микрофону" && v.question()->buttons().size() == 2);
    if (v.question()) { save(*v.question(), "голос-не-пускает"); v.question()->buttons()[1]->click(); }
    CHECK(until([&] { return url == "ms-settings:privacy-microphone"; }));
    FakeMic::trouble = sound::Input::Trouble::NotFound;
    w.commands().trigger("record");
    CHECK(until([&] { return toasts(w).contains("Микрофон не найден"); }) && until([&] { return !v.active(); }));
    FakeMic::trouble = sound::Input::Trouble::None;

    // Программа упала посреди записи: рядом с файлом осталась записка
    const fs::path folder = core::recordingsFolder(all.session().dataFolder()), broken = folder / core::fromUtf8("Запись 2026-01-01 00-00-00.wav");
    fs::copy_file(file, broken);
    core::writeFile(sound::Recorder::notePath(broken), "{\"track\":\"" + core::Id{}.text() + "\",\"name\":\"Запись 77\",\"begun\":true,\"first\":96000,\"last\":100000,\"between\":4000}");
    v.rescue();
    CHECK(until([&] { return steps() == before + 4; }) && title() == "Запись" && newest().start == 2 * core::kFlicks && all.project().get<core::Track>(newest().track)->name == "Запись 77");
    CHECK(until([&] { return !fs::exists(sound::Recorder::notePath(broken)); }));

    // Закрывают посреди записи: сначала запись дописывается, потом вопрос со строкой о записях
    w.commands().trigger("record");
    CHECK(until([&] { return v.rolling() && v.seconds() > .7; }));
    // Таким проект останется на диске, если программа упадёт сейчас: сам файл, журнал и папка данных
    const fs::path here = dir.toStdWString(), crash = here / L"упало";
    fs::create_directories(crash);
    for (const wchar_t *n : {L"ролик.lsub", L"ролик.lsub-recovery"}) fs::copy_file(here / n, crash / n);
    fs::copy(all.session().dataFolder(), crash / all.session().dataFolder().filename(), fs::copy_options::recursive);
    bool left = false;
    all.leave([&] { left = true; });
    CHECK(until([&] { return all.question() != nullptr; }) && !v.active() && steps() == before + 5);
    if (all.question()) {
        CHECK(all.question()->text().contains("Записи с микрофона (5) будут удалены, если не сохранить."));
        save(*all.question(), "голос-вопрос");
        all.question()->buttons()[0]->click();             // «Не сохранять»
    }
    CHECK(until([&] { return left; }));
    const auto files = [&] { int n = 0; std::error_code ec; for (fs::directory_iterator it(folder, ec), end; !ec && it != end; ++it) ++n; return n; };
    CHECK(until([&] { return files() == 0; }) && fs::exists((dir + "/ролик.lsub").toStdWString()));
}

// Программа упала посреди записи: восстановили работу — запись на месте
static void crashed(engine::Engine &engine, const QString &dir) {
    namespace fs = std::filesystem;
    fs::remove(fs::path((dir + "/ролик.lsub").toStdWString()));
    Settings s(dir + "/crash");
    s.set("serviceFolder", dir + "/кэш2");
    MainWindow w(engine, s, dir + "/crash-data");
    w.open();
    Workspace &all = w.workspace();
    all.open(dir + "/упало/ролик.lsub");
    CHECK(until([&] { return all.question() != nullptr; }));
    if (!all.question()) return;
    CHECK(all.question()->buttons().size() == 3);
    all.question()->buttons()[2]->click();                 // «Восстановить»
    const auto title = [&] { const auto &x = all.session().doc.state(); return x.pos ? QString::fromStdString(x.steps[x.pos - 1]->title) : QString(); };
    // Четыре прежние записи и та, что оборвалась
    CHECK(until([&] { return all.hasProject() && title() == "Запись" && core::recordingsIn(all.session().doc.state()).size() == 5; }));
    bool there = false;
    all.project().each<core::Media>([&](const core::Media &m) { there = there || (m.path.starts_with(":data/") && m.duration > core::kFlicks / 2 && std::filesystem::exists(core::realPath(m.path))); });
    CHECK(there && all.session().dirty());
    // Скопировали записи и открыли другой проект, а этот закрыли без сохранения: файлы едут вместе с клипами
    w.timeline()->pickAll();
    w.commands().trigger("copy");
    const auto first = all.session().dataFolder();
    w.commands().trigger("new");
    CHECK(until([&] { return all.question() != nullptr; }));
    if (all.question()) all.question()->buttons()[0]->click();     // «Не сохранять»
    CHECK(until([&] { return !w.editing(); }));
    core::Project fresh;
    core::Cue cue; cue.id = core::Id::make(); cue.end = core::kFlicks; fresh.put(cue);
    all.edit(fresh, "Проба");
    CHECK(until([&] { return w.editing(); }) && w.commands().item("paste").enabled);
    w.commands().trigger("paste");
    int voices = 0, alive = 0;
    all.project().each<core::Media>([&](const core::Media &m) { if (m.path.starts_with(":data/")) { ++voices; std::error_code ec; alive += fs::exists(core::realPath(m.path), ec); } });
    CHECK(all.session().dataFolder() != first && voices == 5 && alive == 5);
    w.hide();
}

// Файлы субтитров: кнопка, меню, вопрос, вместе с видео, сохранение
static void subtitles(engine::Engine &engine, const QString &dir) {
    const QString set = dir + "/set7";
    Settings s(set);
    s.set("serviceFolder", dir + "/кэш7");
    MainWindow w(engine, s, set + "-data");
    w.open();
    w.resize(1366, 768);
    const auto write = [&](const char *name, const char *text) { QFile f(dir + "/" + QString::fromUtf8(name)); if (f.open(QIODevice::WriteOnly)) f.write(text); };
    write("видео.srt", "1\n00:00:00,500 --> 00:00:01,500\nПервая <i>реплика</i>\n\n2\n00:00:01,000 --> 00:00:02,000\nвнахлёст\n");
    write("серия 2.srt", "00:00:01,000 --> 00:00:02,000\nиз второй");
    write("серия 10.vtt", "WEBVTT\n\n00:01.000 --> 00:02.000\nиз десятой");
    const auto now = [&]() -> const core::Project & { return w.workspace().project(); };
    const auto &doc = w.workspace().session().doc;
    const auto cues = [&] { return int(now().table(core::Kind::Cue).size()); };
    const auto title = [&] { const auto &x = doc.state(); return x.pos ? QString::fromStdString(x.steps[x.pos - 1]->title) : QString(); };
    // Вместе с видео: имена совпали — от начала этого видео, один шаг
    w.importFiles({dir + "/видео.mp4"});
    CHECK(until([&] { return !w.importing() && now().table(core::Kind::Clip).size() == 2; }));
    w.importFiles({dir + "/видео.mp4", dir + "/видео.srt"});
    CHECK(until([&] { return !w.importing() && cues() == 2; }) && title() == "Добавление файлов" && doc.state().pos == 2 && now().table(core::Kind::Clip).size() == 4);
    now().each<core::Cue>([&](const core::Cue &c) { CHECK(c.start == 4 * core::kFlicks + (c.text == "внахлёст" ? core::kFlicks : core::kFlicks * 13 / 25)); if (c.text != "внахлёст") CHECK(c.text == "Первая реплика" && c.words.array().size() == 1); });
    CHECK(w.hintBar()->shown() == "Загружено реплик: 2, дорожек: 2");
    QTest::qWait(300);
    saveWhole(w, "субтитры_загружены");
    w.setTab(Tab::Subs);
    // Список: по времени, выбор общий с таймлайном, курсор — на начало реплики
    CueList &list = *w.cueList();
    QTest::qWait(100);
    CHECK(list.isVisible() && list.count() == 2 && list.textAt(0) == "Первая реплика" && list.timeAt(0) == "00:04" && list.timeAt(1) == "00:05" && list.rectAt(0).height() == 25);
    const auto hit = [&](int row, Qt::KeyboardModifiers m = {}) { QTest::mouseClick(list.viewport(), Qt::LeftButton, m, list.rectAt(row).center()); QTest::qWait(30); };
    hit(1);
    CHECK(w.timeline()->picked() == core::Picked{list.idAt(1)} && list.current() == list.idAt(1) && w.player().cursor() == 5 * core::kFlicks);
    hit(0, Qt::ShiftModifier);
    CHECK(w.timeline()->picked().size() == 2);
    saveWhole(w, "субтитры_список");
    hit(0, Qt::ControlModifier);
    CHECK(w.timeline()->picked() == core::Picked{list.idAt(1)});
    w.timeline()->setPicked({list.idAt(0)});
    CHECK(list.current() == list.idAt(0));
    QTest::keyClick(&list, Qt::Key_Down);
    CHECK(list.current() == list.idAt(1) && w.timeline()->picked() == core::Picked{list.idAt(1)});
    {
        const auto m = w.cueMenu(list.idAt(1));
        CHECK(m.last().text == "Удалить" && m.last().enabled);
        const auto up = std::find_if(m.begin(), m.end(), [](const MenuItem &x) { return x.text == "Дублировать" && x.run; });
        CHECK(up != m.end());
        if (up == m.end()) return;
        up->run();
        QTest::qWait(30);
        CHECK(list.count() == 3);
        w.commands().trigger("undo");
        CHECK(list.count() == 2);
    }
    // Английский под переводом и длинный текст: строка выше
    {
        core::Project q = now();
        core::Cue c = *q.get<core::Cue>(list.idAt(0));
        c.original = "The first line";
        c.text = "Очень длинная реплика, которая в узкой панели слева обязательно займёт несколько строк";
        c.words = {};
        q.put(c);
        w.workspace().edit(q, "Перевод");
        QTest::qWait(100);
        // Сколько строк — зависит от ширины панели, а она на других масштабах экрана другая
        const int tall = list.rectAt(0).height();
        CHECK(tall >= 8 + 3 * 17 + 16 && (tall - 8 - 16) % 17 == 0);
        saveWhole(w, "субтитры_перевод");
        s.set("showOriginal", false);
        QTest::qWait(60);
        CHECK(list.rectAt(0).height() >= 8 + 3 * 17 && (list.rectAt(0).height() - 8) % 17 == 0 && list.rectAt(0).height() <= tall + 1);
        s.remove("showOriginal");
        w.commands().trigger("undo");
    }
    // Правка в строке: двойной щелчок, оформление слов, Enter; один шаг отмены
    {
        const auto text = [&](int row) { const auto c = now().get<core::Cue>(list.idAt(row)); return core::RichText{c->text, core::wordsFrom(c->words, c->text.size())}; };
        const auto pos = [&] { return doc.state().pos; };
        const auto step0 = pos();
        // keyClicks кириллицу не умеет
        const auto type = [](QWidget *to, const char *what) { for (const QChar ch : QString::fromUtf8(what)) { QKeyEvent d(QEvent::KeyPress, 0, Qt::NoModifier, QString(ch)), u(QEvent::KeyRelease, 0, Qt::NoModifier, QString(ch)); QApplication::sendEvent(to, &d); QApplication::sendEvent(to, &u); } };
        w.hintBar()->flash({}, 1);      // «Загружено реплик» ещё на экране
        QTest::mouseClick(list.viewport(), Qt::LeftButton, {}, list.rectAt(0).center());
        QTest::mouseDClick(list.viewport(), Qt::LeftButton, {}, list.rectAt(0).center());
        QTest::qWait(60);
        CueEditor *e = list.editor();
        CHECK(e && e->field()->textCursor().selectedText() == "Первая реплика" && e->start()->text() == "00:04.520" && e->end()->text() == "00:05.520");
        CHECK(w.hintBar()->shown().startsWith("Enter — готово, Tab"));
        if (!e) return;
        // Выделено всё — панель справа о реплике; часть — только о буквах
        CHECK(w.look() && !w.look()->lettersOn() && !e->field()->marked(CueField::Italic));
        QTextCursor c = e->field()->textCursor();
        c.setPosition(7); c.setPosition(14, QTextCursor::KeepAnchor);
        e->field()->setTextCursor(c);
        CHECK(w.look()->lettersOn() && e->field()->marked(CueField::Italic) && !e->field()->marked(CueField::Bold));
        QTest::qWait(30);                                      // панель собралась заново: теперь она о буквах
        CHECK(w.look()->control<ComboBox>("Жирный и курсив") && w.look()->control<ComboBox>("Жирный и курсив")->current() == 3);
        if (auto *weight = w.look()->control<ComboBox>("Жирный и курсив")) weight->setCurrent(2);          // реплика жирная вся, эти буквы — нет
        const auto step1 = pos();                              // вид букв из панели — свой шаг, и поле о нём знает
        CHECK(step1 == step0 + 1 && text(0).at(std::string("Первая ").size()).thin && e->field()->rich() == text(0));
        CHECK(!e->field()->marked(CueField::Bold) && e->field()->marked(CueField::Italic) && list.editor() == e && e->field()->hasFocus() && e->field()->textCursor().selectedText() == "реплика");
        QTest::mouseClick(e, Qt::LeftButton, {}, QPoint(e->width() - 3, e->height() - 3));
        CHECK(list.editor() == e && e->field()->hasFocus());
        e->field()->setBack("#ffe14d");
        e->field()->setSize(150);
        QTest::qWait(30);
        saveWhole(w, "субтитры_правка");
        // На видео — то, что печатают; Esc возвращает прежнее
        const auto white = [&] { QTest::qWait(120); const QImage i = engineShot(*w.preview()); int n = 0; for (int y = i.height() / 2; y < i.height(); ++y) for (int x = 0; x < i.width(); ++x) { const QColor c = i.pixelColor(x, y); n += c.red() > 250 && c.green() > 250 && c.blue() > 250; } return n; };
        const int shown = white();
        CHECK(shown > 300);
        QTest::keyClick(e->field(), Qt::Key_End);
        type(e->field(), " и ещё слова");
        CHECK(white() > shown * 1.3 && pos() == step1);
        for (int i = 0; i < 12; ++i) QTest::keyClick(e->field(), Qt::Key_Backspace);
        CHECK(std::abs(white() - shown) < 20);
        QTest::keyClick(e->field(), Qt::Key_End);
        type(e->field(), " <b>");
        QTest::keyClick(e->field(), Qt::Key_Return, Qt::ShiftModifier);
        type(e->field(), "две");
        if (list.rectAt(0).height() <= 110) std::printf("строка с правкой: высота %d\n", list.rectAt(0).height());
        CHECK(list.rectAt(0).height() > 110);
        QTest::keyClick(e->field(), Qt::Key_Return);
        QTest::qWait(60);
        CHECK(!list.editor() && pos() == step1 + 1 && title() == "Текст реплики" && text(0).text == "Первая реплика <b>\nдве" && list.hasFocus());
        const core::WordLook k = text(0).at(std::string("Первая ").size());
        CHECK(k.thin && k.italic && k.back == "#ffe14d" && k.size == 150 && !text(0).at(0).thin);
        CHECK(w.hintBar()->shown() != "");
        // Ничего не изменили — шага нет; Esc — как было; пустой не сохраняется
        QTest::keyClick(&list, Qt::Key_F2);
        QTest::qWait(30);
        CHECK(list.editor());
        if (list.editor()) QTest::keyClick(list.editor()->field(), Qt::Key_Return);
        CHECK(pos() == step1 + 1);
        list.edit(list.idAt(0));
        type(list.editor()->field(), "новое");
        QTest::keyClick(list.editor()->field(), Qt::Key_Escape);
        CHECK(pos() == step1 + 1 && !list.editor());
        list.edit(list.idAt(0));
        QTest::keyClick(list.editor()->field(), Qt::Key_Delete);
        QTest::keyClick(list.editor()->field(), Qt::Key_Return);
        CHECK(pos() == step1 + 1 && text(0).text.starts_with("Первая"));
        // Tab — записать и к следующей; щелчок по другой строке тоже записывает
        list.edit(list.idAt(0));
        type(list.editor()->field(), "Раз");
        QTest::keyClick(list.editor()->field(), Qt::Key_Tab);
        CHECK(text(0).text == "Раз" && !list.editor() && list.current() == list.idAt(1) && pos() == step1 + 2);
        list.edit(list.idAt(0));
        type(list.editor()->field(), "Два");
        QTest::qWait(30);
        QTest::mouseClick(list.viewport(), Qt::LeftButton, {}, list.rectAt(1).center());
        QTest::qWait(30);
        CHECK(text(0).text == "Два" && !list.editor() && list.current() == list.idAt(1));
        // Щелчок по времени выбранной строки — сразу в «Начало»; у невыбранной только выбирает
        QTest::mouseClick(list.viewport(), Qt::LeftButton, {}, list.timeRect(0).center());
        CHECK(!list.editor() && list.current() == list.idAt(0));
        QTest::mouseClick(list.viewport(), Qt::LeftButton, {}, list.timeRect(0).center());
        CHECK(list.editor() && list.editor()->start()->hasFocus() && list.editor()->start()->selectedText() == "00:04.520");
        list.finish(false);
        // Двойной щелчок по строке ниже открытой правки открывает именно её
        list.edit(list.idAt(0));
        QTest::qWait(30);
        const core::Id below = list.idAt(1);
        const QPoint there = list.rectAt(1).center();          // после первого щелчка правка свёрнута, под мышью уже не она
        QTest::mouseClick(list.viewport(), Qt::LeftButton, {}, there);
        QTest::mouseDClick(list.viewport(), Qt::LeftButton, {}, there);
        CHECK(list.editor() && list.editor()->id() == below);
        list.finish(false);
        {   // Английский текст: вписать, править только его, Tab — к следующей, меню серой строки, кнопка справа, Ctrl+S
            const auto start = pos();
            const auto english = [&](int row) { return now().get<core::Cue>(list.idAt(row))->original; };
            const std::string russian = text(0).text;
            const auto pickItem = [&](const QList<MenuItem> &l, const char *name) { for (const MenuItem &i : l) if (i.text == name && i.enabled && i.run) { i.run(); QTest::qWait(40); return true; } return false; };
            list.edit(list.idAt(0));
            QTest::qWait(30);
            CHECK(list.editor() && !list.editor()->only() && list.editor()->under() && !list.editor()->under()->isHidden() && list.editor()->under()->text().isEmpty());
            list.finish(false);
            CHECK(!w.look()->control<Button>("Изменить только английский"));
            CHECK(pickItem(list.menu(list.idAt(0)), "Добавить английский текст"));
            CHECK(list.editor() && list.editor()->only() && list.editor()->under()->hasFocus() && list.editor()->field()->isHidden());
            if (!list.editor()) return;
            QTest::keyClicks(list.editor()->under(), "First line");
            saveWhole(w, "субтитры_только_английский");
            QTest::keyClick(list.editor()->under(), Qt::Key_Tab);
            QTest::qWait(40);
            CHECK(english(0) == "First line" && text(0).text == russian && title() == "Английский текст" && pos() == start + 1);
            CHECK(list.editor() && list.editor()->only() && list.editor()->id() == list.idAt(1) && list.editor()->under()->hasFocus());
            if (list.editor()) QTest::keyClick(list.editor()->under(), Qt::Key_Escape);
            CHECK(!list.editor() && english(1).empty() && pos() == start + 1);
            // Двойной щелчок по серой строке — только он; Ctrl+S записывает и его
            const QRect r = list.rectAt(0);
            const QPoint gray(r.left() + 60, r.bottom() - 9);
            QTest::mouseClick(list.viewport(), Qt::LeftButton, {}, gray);
            QTest::mouseDClick(list.viewport(), Qt::LeftButton, {}, gray);
            QTest::qWait(40);
            CHECK(list.editor() && list.editor()->only());
            if (list.editor()) {
                list.editor()->under()->selectAll();
                QTest::keyClicks(list.editor()->under(), "Second");
                w.commands().refuse("save");
                CHECK(english(0) == "Second" && list.editor() && text(0).text == russian);
                QTest::keyClick(list.editor()->under(), Qt::Key_Return);
            }
            CHECK(!list.editor() && pos() == start + 2);
            // Кнопка справа
            w.timeline()->setPicked({list.idAt(0)}, list.idAt(0));
            QTest::qWait(60);
            auto *b = w.look()->control<Button>("Изменить только английский");
            CHECK(b != nullptr);
            if (b) { b->click(); QTest::qWait(40); }
            CHECK(list.editor() && list.editor()->only() && list.editor()->under()->hasFocus());
            list.finish(false);
            // Меню серой строки
            QStringList names;
            for (const MenuItem &i : list.menuUnder(list.idAt(0))) if (!i.line) names << i.text;
            CHECK(names == QStringList({"Изменить только английский", "Скопировать английский текст", "Убрать английский текст", "Не показывать английский"}));
            CHECK(pickItem(list.menuUnder(list.idAt(0)), "Убрать английский текст") && english(0).empty() && pos() == start + 3);
            while (pos() > start) w.commands().trigger("undo");
            CHECK(english(0).empty() && text(0).text == russian);
        }
        // Отмена при открытой правке отменяет напечатанное
        list.edit(list.idAt(0));
        type(list.editor()->field(), "Три");
        w.commands().trigger("undo");
        CHECK(text(0).text == "Два" && !list.editor());
        // Ctrl+S при открытой правке: напечатанное записано, правка не закрылась
        list.edit(list.idAt(0));
        type(list.editor()->field(), "Сохранено");
        w.commands().refuse("save");
        CHECK(text(0).text == "Сохранено" && list.editor() && title() == "Текст реплики");
        list.finish(false);
        w.commands().trigger("undo");
        CHECK(text(0).text == "Два");
        // Время числом: уход в поле записывает текст, Enter — время; «+» — от нынешнего; ошибка — в поле
        list.edit(list.idAt(0));
        type(list.editor()->field(), "Время");
        e = list.editor();
        e->start()->setFocus();
        QTest::qWait(30);
        CHECK(list.editor() == e && text(0).text == "Время" && title() == "Текст реплики");
        e->start()->setText("+0.2");
        e->end()->setText("+0,2");
        QTest::keyClick(e->end(), Qt::Key_Return);
        CHECK(title() == "Время реплики" && now().get<core::Cue>(e->id())->start == core::kFlicks * 118 / 25 && now().get<core::Cue>(e->id())->end == core::kFlicks * 143 / 25 && e->start()->text() == "00:04.720");
        e->end()->setText("абв");
        QTest::keyClick(e->end(), Qt::Key_Return);
        CHECK(e->end()->hasError());
        e->end()->setText("1");
        QTest::keyClick(e->end(), Qt::Key_Return);
        CHECK(e->end()->hasError() && e->end()->toolTip().startsWith("Конец должен быть") && w.hintBar()->shown() == "Конец должен быть позже начала");
        saveWhole(w, "субтитры_время");
        QTest::keyClick(e->end(), Qt::Key_Escape);
        QTest::keyClick(e->field(), Qt::Key_Escape);
        QTest::qWait(20);
        CHECK(!w.hintBar()->shown().startsWith("Конец"));
        // «+ Реплика»: на курсоре, сразу в правке
        w.player().go(7 * core::kFlicks, false);
        w.addCue();
        QTest::qWait(60);
        CHECK(list.count() == 3 && list.editor() && list.editor()->field()->textCursor().selectedText() == "Текст" && list.textAt(2) == "Текст" && title() == "Новая реплика");
        // «Добавить текст здесь»: где щёлкнули, курсор там же
        w.commands().trigger("undo");
        w.timeline()->onText(9 * core::kFlicks, {});
        QTest::qWait(60);
        CHECK(list.count() == 3 && list.editor() && w.player().cursor() == 9 * core::kFlicks && now().get<core::Cue>(list.idAt(2))->start == 9 * core::kFlicks && title() == "Новая реплика");
        // Реплику удалили со стороны — строка закрылась
        w.commands().trigger("undo");
        CHECK(list.count() == 2 && !list.editor());
        while (pos() > step0) w.commands().trigger("undo");
        // Реплик нет: «Добавить текст» на пустом месте списка
        {
            core::Project p = now();
            std::vector<core::Id> all;
            p.each<core::Cue>([&](const core::Cue &c) { all.push_back(c.id); });
            for (const core::Id &id : all) p.erase<core::Cue>(id);
            w.workspace().edit(std::move(p), "Без реплик");
            QTest::qWait(60);
            auto *own = w.findChild<QAbstractButton *>("own"), *load = w.findChild<QAbstractButton *>("load");
            CHECK(own && own->isVisible() && load->isVisible() && load->mapToGlobal(QPoint(0, load->height())).y() <= own->mapToGlobal(QPoint(0, 0)).y() && own->width() >= own->sizeHint().width() && load->width() >= load->sizeHint().width());
            saveWhole(w, "субтитры_пусто");
            w.player().go(3 * core::kFlicks, false);
            own->click();
            QTest::qWait(60);
            CHECK(!own->isVisible() && list.count() == 1 && list.editor() && now().get<core::Cue>(list.idAt(0))->start == 3 * core::kFlicks && title() == "Новая реплика");
            saveWhole(w, "субтитры_первый_текст");
            while (pos() > step0) w.commands().trigger("undo");
            QTest::qWait(60);
            CHECK(list.count() == 2 && !own->isVisible());
        }
    }
    w.timeline()->setPicked({});
    // Персонажи: «Кто говорит», цвет в списке и на таймлайне, окно
    {
        const auto step0 = doc.state().pos;
        const auto entry = [](const QList<MenuItem> &l, const QString &text) { for (const MenuItem &m : l) if (m.text == text) return m; return MenuItem(); };
        const auto speaker = [&](int row) { return now().get<core::Cue>(list.idAt(row))->speaker; };
        const core::Id one = list.idAt(0), two = list.idAt(1);
        w.timeline()->setPicked({one});
        QTest::qWait(30);
        CHECK(list.tintAt(0) == -1);
        QList<MenuItem> who = entry(list.menu(one), "Кто говорит").sub();
        CHECK(who.size() == 4 && who[0].text == "Никто" && who[0].checked && who.last().text == "Персонажи…");
        entry(who, "Новый персонаж").run();
        CHECK(title() == "Новый персонаж" && speaker(0) && list.tintAt(0) == 0xC2410C && !speaker(1));
        w.timeline()->setPicked({two});
        QTest::qWait(30);
        entry(w.whoItem().sub(), "Новый персонаж").run();
        CHECK(list.tintAt(1) == 0x0F766E);
        w.timeline()->setPicked({one, two});
        QTest::qWait(30);
        who = w.whoItem().sub();
        CHECK(who.size() == 6 && who[0].text == "Персонаж 1" && !who[0].checked && !who[1].checked);     // у выбранных разные
        // Имя в раскрытой строке
        list.edit(one);
        QTest::qWait(60);
        CueEditor *e = list.editor();
        CHECK(e && e->whoButton()->isVisible() && e->who().size() == 6 && e->whoButton()->geometry().right() < e->width() && e->whoButton()->x() > e->end()->geometry().right());
        list.finish(false);
        // Окно: щелчок выделяет реплики, двойной — имя, цвет — меню
        w.openPeople();
        QTest::qWait(60);
        PersonWindow *pw = w.peopleWindow();
        CHECK(pw && pw->rows() == 2 && pw->current() == speaker(0) && pw->merge()->isEnabled());
        if (!pw) return;
        QTest::mouseClick(pw, Qt::LeftButton, {}, pw->rowRect(1).center());
        QTest::qWait(30);
        CHECK(pw->current() == speaker(1) && w.timeline()->picked() == core::Picked{two} && list.current() == two);
        QTest::mouseDClick(pw, Qt::LeftButton, {}, pw->rowRect(0).center());
        CHECK(pw->field() && pw->field()->selectedText() == "Персонаж 1");
        if (pw->field()) { pw->field()->setText("  "); QTest::keyClick(pw->field(), Qt::Key_Return); }
        CHECK(!pw->field() && now().get<core::Person>(speaker(0))->name == "Персонаж 1");                // пустое не принято
        pw->editName(0);
        pw->field()->setText("Иван");
        QTest::keyClick(pw->field(), Qt::Key_Return);
        CHECK(title() == "Имя персонажа" && now().get<core::Person>(speaker(0))->name == "Иван");
        pw->editName(1);
        pw->field()->setText("не то");
        QTest::keyClick(pw->field(), Qt::Key_Escape);
        CHECK(!pw->field() && now().get<core::Person>(speaker(1))->name == "Персонаж 2");
        entry(pw->colorMenu(speaker(1)), "Синий").run();
        CHECK(title() == "Цвет персонажа" && list.tintAt(1) == 0x1D4ED8);
        QTest::qWait(60);
        save(*pw, "персонажи");
        saveWhole(w, "субтитры_персонажи");
        // Объединить и удалить: реплики остаются
        const core::Id ivan = speaker(0), second = speaker(1);
        pw->setCurrent(second);
        CHECK(pw->mergeMenu().size() == 1 && pw->mergeMenu()[0].text == "Иван");
        pw->mergeMenu()[0].run();
        CHECK(speaker(1) == ivan && !now().get<core::Person>(second) && pw->rows() == 1 && pw->current() == ivan && !pw->merge()->isEnabled() && title() == "Объединение персонажей");
        if (auto *gone = static_cast<QAbstractButton *>(pw->drop())) gone->click();
        CHECK(pw->rows() == 0 && !speaker(0) && list.count() == 2 && !pw->drop()->isEnabled());
        w.commands().trigger("undo");
        CHECK(pw->rows() == 1 && speaker(0) == ivan);
        list.edit(one);
        QTest::qWait(60);
        saveWhole(w, "субтитры_имя");
        list.finish(false);
        pw->close();
        while (doc.state().pos > step0) w.commands().trigger("undo");
        CHECK(!now().table(core::Kind::Person).size());
    }
    w.timeline()->setPicked({});
    // Правая панель: вид меняется кнопками и сразу виден
    {
        LookTab &look = *w.look();
        const auto step0 = doc.state().pos;
        const core::Id one = list.idAt(0), two = list.idAt(1);
        const auto styleAt = [&](const core::Id &id) { return core::styleOf(now(), *now().get<core::Cue>(id)); };
        const auto level = [&](const core::Id &id) { return core::levelOf(now(), *now().get<core::Cue>(id)); };
        const auto styles = [&] { return look.control<ComboBox>("Стиль"); };
        using L = core::Level;
        QTest::qWait(30);
        CHECK(styles() && !styles()->isEnabled() && !look.control<NumberField>("Размер")->isEnabled() && !look.control<Segmented>("Чей вид меняется"));      // ничего не выбрано — серая
        w.player().go(5 * core::kFlicks + core::kFlicks / 5, false);
        w.timeline()->setPicked({one});
        QTest::qWait(60);
        CHECK(styles()->isEnabled() && look.level() == L::All && styles()->items() == QStringList({"Автосубтитры", "Свой стиль"}) && styles()->shown() == "Автосубтитры" && look.styleName().isEmpty());
        // Стиль, числа, цвет
        look.put(core::readyStyles()[1].style);
        QTest::qWait(20);
        CHECK(title() == "Оформление: стиль" && styleAt(one).color == "#ffd54a" && styleAt(two).color == "#ffd54a");
        auto *size = look.control<NumberField>("Размер");
        CHECK(size && size->text() == "56");
        size->setValue(80.5);
        CHECK(title() == "Оформление: размер" && styleAt(two).size == 80.5 && size->text() == "80,5");
        auto *slider = look.control<Slider>("Размер");
        const auto steps = doc.state().pos;
        slider->setSliderDown(true);
        for (const int v : {200, 400, 500}) slider->setValue(v);
        CHECK(doc.state().pos == steps && styleAt(one).size == 80.5);                // пока тянут, шага нет
        slider->setSliderDown(false);
        CHECK(doc.state().pos == steps + 1 && styleAt(one).size != 80.5 && title() == "Оформление: размер");
        w.commands().trigger("undo");
        look.control<NumberField>("Обводка")->setValue(20);
        CHECK(styleAt(one).outline.width == 20 && title() == "Оформление: обводка");
        look.control<Switch>("Обводка")->click();
        QTest::qWait(60);
        CHECK(!styleAt(one).outline.on && styleAt(one).outline.width == 20 && look.control<Switch>("Обводка"));       // выключена, но в списке, и толщина помнится
        w.commands().trigger("undo");
        QTest::qWait(60);
        CHECK(styleAt(one).outline.on && look.control<NumberField>("Обводка")->text() == "20");
        look.control<ComboBox>("Жирный и курсив")->setCurrent(3);
        CHECK(styleAt(one).bold && styleAt(one).italic);
        look.control<Segmented>("Место")->setCurrent(0);
        CHECK(styleAt(one).edge == core::CueStyle::Top && look.control<Segmented>("Место")->current() == 0);
        // Фон: из «Добавить» — строкой с выключателем, числом и цветом
        CHECK(!look.control<NumberField>("Фон") && look.control<Button>("Добавить"));
        for (const MenuItem &m : static_cast<ProCue &>(look).fxMenu()) if (m.text == "Фон") m.run();
        QTest::qWait(60);
        CHECK(styleAt(one).box && look.control<NumberField>("Фон") && look.control<ColorButton>("Цвет фона") && look.control<Switch>("Фон")->isChecked());
        saveWhole(w, "субтитры_панель");
        // «Свой стиль»: своя копия, другие не меняются; «Автосубтитры» — снова вместе
        styles()->setCurrent(1);
        QTest::qWait(30);
        CHECK(look.level() == L::Cue && level(one) == L::Cue && styleAt(one) == styleAt(two) && styles()->shown() == "Свой стиль");
        look.control<NumberField>("Размер")->setValue(40);
        CHECK(level(one) == L::Cue && styleAt(one).size == 40 && styleAt(two).size == 80.5);
        w.timeline()->setPicked({two});
        QTest::qWait(30);
        CHECK(look.level() == L::All && look.style().size == 80.5);
        w.timeline()->setPicked({one});
        QTest::qWait(30);
        CHECK(look.level() == L::Cue && look.style().size == 40 && look.menu().last().text == "Сделать таким вид автосубтитров");
        styles()->setCurrent(0);
        QTest::qWait(30);
        CHECK(level(one) == L::All && styleAt(one).size == 80.5);
        // Персонаж
        { core::Project q = now(); const core::Id who = core::newPerson(q); core::setSpeaker(q, {one}, who); w.workspace().edit(q, "Персонаж"); }
        QTest::qWait(30);
        CHECK(styles()->items().size() == 3 && styles()->items().first() == "Автосубтитры" && styles()->items().last() == "Свой стиль");
        styles()->setCurrent(1);
        QTest::qWait(30);
        CHECK(look.level() == L::Person);
        look.put(core::readyStyles()[3].style);
        QTest::qWait(20);
        CHECK(level(one) == L::Person && styleAt(one).glow && !styleAt(two).glow);
        CHECK(look.control<NumberField>("Размер") && look.control<NumberField>("Размер")->isVisible());      // состав сменился — панель не пустеет
        saveWhole(w, "субтитры_панель_персонаж");
        // Несколько выбранных
        w.timeline()->setPicked({one, two});
        QTest::qWait(30);
        CHECK(look.level() == L::Cue && styles()->shown() == "Свой стиль" && styles()->items().size() == 2);
        // Окно цвета: живой показ, один шаг после закрытия
        const auto pop = [] { for (QWidget *x : QApplication::topLevelWidgets()) if (auto *c = dynamic_cast<ColorPopup *>(x); c && c->isVisible()) return c; return static_cast<ColorPopup *>(nullptr); };
        const auto before = doc.state().pos;
        QTest::mouseClick(look.control<ColorButton>("Цвет текста"), Qt::LeftButton);
        QTest::qWait(60);
        ColorPopup *c = pop();
        CHECK(c && c->code()->text() == QString::fromStdString(look.style().color).mid(1).toUpper() && c->cells() == 9);
        if (!c) return;
        save(*c, "цвет");
        QTest::mouseClick(c, Qt::LeftButton, {}, c->cell(4).center());
        CHECK(c->color() == "#ff3b8a" && doc.state().pos == before);
        c->code()->setFocus();
        c->code()->selectAll();
        QTest::keyClicks(c->code(), "2040ff80");
        CHECK(c->color() == "#2040ff80" && c->seen()->value() == 50);
        QTest::mouseClick(c, Qt::LeftButton, {}, c->cell(0).center());                // «+» запоминает
        CHECK(c->mine() == 1 && c->cells() == 10);
        QTest::mouseClick(c, Qt::RightButton, {}, c->cell(1).center());
        CHECK(c->mine() == 0);
        c->take(QColor(0x10, 0x20, 0x30));                                              // пипетка: видимость прежняя
        CHECK(c->color() == "#10203080");
        QTest::mouseClick(c, Qt::LeftButton, {}, c->square().topRight());
        CHECK(c->color().startsWith("#0") || c->color().startsWith("#ff") || c->seen()->value() == 50);
        c->take(QColor(0x10, 0x20, 0x30));
        QTest::keyClick(c, Qt::Key_Escape);
        QTest::qWait(30);
        CHECK(!pop() && doc.state().pos == before + 1 && title() == "Оформление: цвет текста" && styleAt(one).color == "#10203080" && styleAt(two).color == "#10203080" && level(two) == L::Cue);
        // Шрифт: недавних нет — сразу окно; примерка на видео без шага отмены, «Применить» — один шаг
        CHECK(until([&] { return w.fonts().ready(); }));
        const auto field = [&] { return look.control<ComboBox>("Шрифт"); };
        const auto openField = [&] { QTest::mousePress(field(), Qt::LeftButton); QTest::mouseRelease(field(), Qt::LeftButton); QTest::qWait(60); };
        openField();
        QPointer<FontWindow> f = w.fontWindow();
        CHECK(f && f->isVisible() && f->rows().size() > 10 && f->current() == QString::fromStdString(styleAt(one).face));
        if (!f) return;
        CHECK(until([&] { f->grab(); return f->drawn(); }));
        save(*f, "окно_шрифты");
        const auto was = doc.state().pos;
        const auto plainShot = engineShot(*w.preview());
        QTest::keyClicks(f->find(), "impact");
        QTest::keyClick(f->find(), Qt::Key_Down);
        CHECK(f->current() == "Impact" && doc.state().pos == was && styleAt(one).face != "Impact");
        QTest::qWait(150);
        CHECK(engineShot(*w.preview()) != plainShot);           // на видео — уже новый
        QTest::keyClick(f->find(), Qt::Key_Escape);
        QTest::qWait(150);
        CHECK(!f && doc.state().pos == was && engineShot(*w.preview()) == plainShot);
        openField();
        f = w.fontWindow();
        CHECK(f);
        if (!f) return;
        QTest::keyClicks(f->find(), "times new");
        QTest::keyClick(f->find(), Qt::Key_Down);
        QTest::keyClick(f->find(), Qt::Key_Return);
        QTest::qWait(30);
        CHECK(!f && styleAt(one).face == "Times New Roman" && title() == "Оформление: шрифт" && doc.state().pos == was + 1 && w.fonts().recent() == QStringList{"Times New Roman"});
        // Теперь — меню недавних; стрелки листают шрифты прямо в поле
        openField();
        const auto menu = [] { for (QWidget *x : QApplication::topLevelWidgets()) if (auto *q = dynamic_cast<Menu *>(x); q && q->isVisible()) return q; return static_cast<Menu *>(nullptr); };
        CHECK(menu() && menu()->items().size() == 4 && menu()->items()[1].text == "Times New Roman" && menu()->items()[1].checked && menu()->items()[3].text == "Все шрифты…");
        if (menu()) { save(*menu(), "меню_шрифтов"); QTest::keyClick(menu(), Qt::Key_Escape); }
        QTest::qWait(30);
        QTest::keyClick(field(), Qt::Key_Down);
        CHECK(styleAt(one).face != "Times New Roman" && doc.state().pos == was + 2 && w.fonts().recent().size() == 1);
        QTest::keyClick(field(), Qt::Key_Up);
        CHECK(styleAt(one).face == "Times New Roman");
        // Нескачанный: «Скачать и применить» — окно закроется само, один шаг; кому шрифт тем временем сменили, тому не ляжет
        {
            QTemporaryDir fonts;
            const QString models = w.library().folder(Library::Models);
            const auto net = std::make_shared<FontNet>();
            FontShop &shop = w.fonts();
            shop.net.http = [net] { return net; };
            shop.net.options.waits = {5};
            shop.readCatalog(fontCatalog({fontOffer(*net, "Qwera", 0), fontOffer(*net, "Qwerb", 0), fontOffer(*net, "Qwerc", 0)}));
            s.set("modelsFolder", fonts.path());              // задачи напоминают окну о папке из настроек
            shop.setFolder(fonts.path());
            CHECK(until([&] { return shop.loadable("Qwera") && shop.find("Qwera"); }));
            const auto take = [&](const char *name) {
                look.onFonts();
                f = w.fontWindow();
                if (!f) return;
                f->setSection(core::kCatalogFonts);
                f->setCurrent(name);
                f->applyButton()->click();
            };
            net->slow = 5;
            auto at = doc.state().pos;
            take("Qwera");
            CHECK(f && f->applyButton()->text() == "Качается… (применится)" && doc.state().pos == at);
            const auto tellFonts = [&](const char *where) {       // облако расскажет, чего не хватило
                std::printf("  шрифты, %s: окно %d, папка %s, вызовов %d, надпись %s\n", where, int(!f.isNull()), qPrintable(w.library().folder(Library::Models)), int(net->calls), styleAt(one).face.c_str());
                for (const char *n : {"Qwera", "Qwerb", "Qwerc"}) std::printf("    %s: на месте %d, качается %d, можно %d\n", n, int(shop.find(n) && shop.find(n)->here), int(shop.loading(n)), int(shop.loadable(n)));
                for (QDirIterator i(fonts.path(), QDir::Files | QDir::Hidden, QDirIterator::Subdirectories); i.hasNext();) { const QString x = i.next(); std::printf("    %s %lld\n", qPrintable(x), QFileInfo(x).size()); }
                for (const auto &m : w.messages().center().history()) std::printf("    сообщение: %s\n", qPrintable(QString::fromStdU32String(m.title)));
                for (QWidget *x : QApplication::topLevelWidgets()) if (x->isVisible()) std::printf("    окно %s «%s»\n", x->metaObject()->className(), qPrintable(x->windowTitle()));
            };
            if (!until([&] { return !f; })) tellFonts("Qwera");
            CHECK(!f && styleAt(one).face == "Qwera" && doc.state().pos == at + 1 && title() == "Оформление: шрифт" && w.fonts().recent()[0] == "Qwera");
            take("Qwerb");
            if (f) f->close();
            QTest::qWait(20);
            CHECK(look.setFont("Arial", false) && shop.loading("Qwerb"));
            at = doc.state().pos;
            if (!until([&] { return shop.find("Qwerb")->here; })) tellFonts("Qwerb");
            CHECK(shop.find("Qwerb")->here);
            QTest::qWait(250);
            CHECK(styleAt(one).face == "Arial" && doc.state().pos == at);
            // Окно закрыли, а менять не стали — ляжет само
            take("Qwerc");
            if (f) f->close();
            CHECK(until([&] { return styleAt(one).face == "Qwerc"; }) && doc.state().pos == at + 1);
            // Слова: шрифт — выделенным, примерка на видео есть и у них
            list.edit(one);
            CHECK(list.editor());
            if (CueEditor *e = list.editor()) {
                QTextCursor part = e->field()->textCursor();
                part.setPosition(0);
                part.setPosition(3, QTextCursor::KeepAnchor);
                e->field()->setTextCursor(part);
                CHECK(look.lettersOn() && look.onFonts);
                look.onFonts();
                f = w.fontWindow();
                CHECK(f && f->video()->isVisible() && list.editor() == e);
                if (f) { save(*f, "окно_шрифты_слов"); f->setCurrent("Impact"); f->applyButton()->click(); }
                QTest::qWait(30);
                CHECK(!f && list.editor() == e);
                if (list.editor() == e) {
                    const core::RichText r = e->text();
                    CHECK(!r.words.empty() && r.words[0].look.face == "Impact" && r.words[0].from == 0);
                    QTest::keyClick(e->field(), Qt::Key_Escape);
                }
            }
            s.set("modelsFolder", models);
            shop.setFolder(models);
            CHECK(until([&] { return !shop.find("Qwera")->here; }));
        }
        // Стили, как в старой программе: сохранить, выбрать из списка, вернуться к «Своему стилю», удалить
        {
            const auto had = LookTab::own(s).size();
            const core::CueStyle mine = look.style();
            look.askName = [](std::function<void(const QString &)> then) { then(" Мой "); };
            look.menu()[0].run();
            auto *pick = look.control<ComboBox>("Стиль");
            CHECK(LookTab::own(s).size() == had + 1 && look.styleName() == "Мой" && pick && pick->shown() == "Мой");
            look.put(core::readyStyles()[3].style);
            QTest::qWait(20);
            CHECK(look.styleName().isEmpty() && look.style().glow && !look.menu()[1].enabled);
            look.pickStyle(int(look.control<ComboBox>("Стиль")->items().indexOf("Мой")));
            QTest::qWait(20);
            CHECK(look.style() == mine && look.styleName() == "Мой");
            look.pickStyle(1);
            QTest::qWait(20);
            CHECK(look.style().glow && look.styleName().isEmpty());
            look.pickStyle(int(look.control<ComboBox>("Стиль")->items().indexOf("Мой")));
            QTest::qWait(20);
            look.menu()[1].run();
            CHECK(LookTab::own(s).size() == had && look.styleName().isEmpty());
        }
        while (doc.state().pos > step0) w.commands().trigger("undo");
        CHECK(styleAt(one) == core::CueStyle() && engine.error().empty());
    }
    w.timeline()->setPicked({});
    // Надпись мышью прямо на видео
    {
        const auto step0 = doc.state().pos;
        const core::Id one = list.idAt(0), two = list.idAt(1);
        Player &pl = w.player();
        const auto look = [&](const core::Id &id) { return core::styleOf(now(), *now().get<core::Cue>(id)); };
        const auto level = [&](const core::Id &id) { return core::levelOf(now(), *now().get<core::Cue>(id)); };
        const double ratio = w.preview()->devicePixelRatioF();
        const auto toView = [&](double x, double y) { const core::Rect f = pl.frameRect(); const auto s = now().settings(); return QPoint(qRound((f.x + x * f.w / s->width) / ratio), qRound((f.y + y * f.h / s->height) / ratio)); };
        const auto box = [&](const core::Id &id) { for (const auto &x : letters::shownAt(now(), letters::cuesAt(now(), pl.place()), pl.place(), *letters::systemFonts())) if (x.cue->id == id) return letters::captionBox(x, now().settings()->width, now().settings()->height, *letters::systemFonts()); return core::FrameBox{}; };
        const auto middle = [&](const core::Id &id) { const auto b = box(id); return toView(b.cx, b.cy); };
        const auto grips = [&] { return std::get<engine::PreviewScene>(w.preview()->scene()).grips; };
        const auto send = [&](QEvent::Type t, QPoint at, Qt::MouseButton b, Qt::KeyboardModifiers k = {}) { QMouseEvent e(t, QPointF(at), w.preview()->mapToGlobal(QPointF(at)), t == QEvent::MouseMove ? Qt::NoButton : b, t == QEvent::MouseButtonRelease ? Qt::NoButton : b, k); QApplication::sendEvent(w.preview(), &e); };
        const auto drag = [&](QPoint a, QPoint b, Qt::KeyboardModifiers k = {}) { send(QEvent::MouseButtonPress, a, Qt::LeftButton, k); send(QEvent::MouseMove, (a + b) / 2, Qt::LeftButton, k); send(QEvent::MouseMove, b, Qt::LeftButton, k); send(QEvent::MouseButtonRelease, b, Qt::LeftButton, k); QTest::qWait(20); };
        pl.go(4 * core::kFlicks + core::kFlicks * 3 / 5, false);                      // видна одна
        QTest::qWait(60);
        // Рамка — только пока мышь над надписью
        CHECK(!grips());
        slide(w.preview(), middle(one));
        CHECK(grips() && grips()->handles && w.preview()->cursor().shape() == Qt::SizeAllCursor);
        saveWhole(w, "надпись_рамка");
        slide(w.preview(), QPoint(20, 20));
        CHECK(!grips());
        // Тянуть можно сразу, без щелчка; один шаг; меняется общий вид
        QPoint at = middle(one);
        drag(at, at + QPoint(90, -120));
        CHECK(doc.state().pos == step0 + 1 && title() == "Перенос надписи" && w.timeline()->picked() == core::Picked{one} && level(one) == core::Level::All && (middle(one) - at - QPoint(90, -120)).manhattanLength() <= 3);
        // Щелчок без сдвига шага не делает; Esc возвращает
        at = middle(one);
        send(QEvent::MouseButtonPress, at, Qt::LeftButton);
        send(QEvent::MouseButtonRelease, at, Qt::LeftButton);
        CHECK(doc.state().pos == step0 + 1);
        send(QEvent::MouseButtonPress, at, Qt::LeftButton);
        send(QEvent::MouseMove, at + QPoint(50, 50), Qt::LeftButton);
        CHECK(w.cancelMouse() && doc.state().pos == step0 + 1);
        send(QEvent::MouseButtonRelease, at + QPoint(50, 50), Qt::LeftButton);
        CHECK(doc.state().pos == step0 + 1 && (middle(one) - at).manhattanLength() <= 1);
        // Угол — размер, круглая ручка — поворот
        auto b = box(one);
        drag(toView(b.x[2], b.y[2]) + QPoint(5, 5), toView(b.cx + 1.6 * (b.x[2] - b.cx), b.cy + 1.6 * (b.y[2] - b.cy)) + QPoint(5, 5));
        CHECK(title() == "Размер надписи" && look(one).size > 75 && look(one).size < 100);
        QTest::qWait(20);
        b = box(one);
        const QPoint top = toView((b.x[0] + b.x[1]) / 2, b.y[0]) - QPoint(0, 27);
        slide(w.preview(), top);
        drag(top, top + QPoint(60, 25));
        CHECK(title() == "Поворот надписи" && look(one).turn > 20 && look(one).turn < 85);
        slide(w.preview(), middle(one));
        saveWhole(w, "надпись_повёрнута");
        w.commands().trigger("undo");
        // Бок — своя ширина, двойной щелчок по нему возвращает
        b = box(one);
        const QPoint right = toView(b.x[1], b.cy) + QPoint(5, 0);
        drag(right, right - QPoint(120, 0));
        CHECK(title() == "Рамка надписи" && look(one).frameWide > 0);
        b = box(one);
        send(QEvent::MouseButtonDblClick, toView(b.x[1], b.cy) + QPoint(5, 0), Qt::LeftButton);
        CHECK(look(one).frameWide == 0 && !w.videoText());
        // Alt + стрелки
        const double was = look(one).side;
        CHECK(w.commands().refuse("нет такой") == false);
        { core::Key k; k.vk = VK_RIGHT; k.alt = true; CHECK(w.keyFilter().handle(k, false) && std::abs(look(one).side - was - 1) < 1e-6 && title() == "Перенос надписи"); const auto n = doc.state().pos; w.keyFilter().handle(k, true); w.keyFilter().handle(k, true); CHECK(doc.state().pos == n && std::abs(look(one).side - was - 3) < 1e-6); k.shift = true; w.keyFilter().handle(k, false); CHECK(doc.state().pos == n + 1 && std::abs(look(one).side - was - 13) < 1e-6); }
        // Правка текста на месте: двойной щелчок
        send(QEvent::MouseButtonDblClick, middle(one), Qt::LeftButton);
        QTest::qWait(80);
        CueEditor *e = w.videoText();
        CHECK(e && e->field()->toPlainText() == "Первая реплика" && !e->field()->textCursor().hasSelection() && w.hintBar()->shown().startsWith("Enter — готово, Shift") && !e->start()->isVisible());
        if (!e) return;
        save(*e->window(), "надпись_поле");
        CHECK(QRect(w.preview()->mapToGlobal(QPoint(0, 0)), w.preview()->size()).contains(e->window()->geometry()));
        e->field()->selectAll();
        e->field()->insertPlainText("Новый текст");
        QTest::keyClick(e->field(), Qt::Key_Return);
        QTest::qWait(30);
        CHECK(!w.videoText() && list.textAt(0) == "Новый текст" && title() == "Текст реплики");
        // Правка одна: открыли на видео — в списке закрылась, и наоборот; набранное сохранено
        list.edit(one);
        list.editor()->field()->selectAll();
        list.editor()->field()->insertPlainText("Из списка");
        w.editOnVideo(one);
        QTest::qWait(30);
        CHECK(!list.editor() && w.videoText() && w.videoText()->field()->toPlainText() == "Из списка");
        if (w.videoText()) { w.videoText()->field()->selectAll(); w.videoText()->field()->insertPlainText("С видео"); }
        list.edit(one);
        QTest::qWait(30);
        CHECK(!w.videoText() && list.editor() && list.editor()->field()->toPlainText() == "С видео" && list.textAt(0) == "С видео");
        list.finish(true);
        CHECK(list.textAt(0) == "С видео");
        w.commands().trigger("undo");
        w.commands().trigger("undo");
        CHECK(list.textAt(0) == "Новый текст");
        w.editOnVideo(one);
        w.videoText()->field()->selectAll();
        w.videoText()->field()->insertPlainText("не то");
        QTest::keyClick(w.videoText()->field(), Qt::Key_Escape);
        CHECK(!w.videoText() && list.textAt(0) == "Новый текст");
        // Меню: копия над оригиналом, оформление
        { core::Project q = now(); core::restyle(q, core::Level::Cue, {one}, [](core::CueStyle &x) { x.size = 90; x.color = "#ffd54a"; }); w.workspace().edit(q, "Свой вид"); }
        const auto entry = [&](const QString &text) { for (const MenuItem &m : w.captionMenu(one)) if (m.text == text) return m; return MenuItem(); };
        CHECK(w.captionMenu(one).size() >= 11 && !entry("Вставить оформление").enabled);
        entry("Скопировать оформление").run();
        w.timeline()->setPicked({two});
        QTest::qWait(20);
        entry("Вставить оформление").run();
        CHECK(level(two) == core::Level::Cue && look(two).size == look(one).size && title() == "Вставить оформление");
        w.commands().trigger("undo");
        {   // Скопированное на видео вставляется и в таймлайне
            bool can = false;
            for (const MenuItem &m : w.timeline()->presets(two)) can = can || (m.text == "Вставить настройки" && m.enabled);
            CHECK(can);
        }
        w.commands().trigger("undo");
        w.timeline()->setPicked({one});
        entry("Дублировать").run();
        CHECK(list.count() == 3 && toasts(w).contains("Копия создана на отдельной дорожке над оригиналом."));
        w.commands().trigger("undo");
        // Углы и сетка: режимы из меню «Форма», полоска над видео, Enter и Esc
        {
            const auto from = doc.state().pos;
            const core::Rect fr = pl.frameRect();
            const auto form = [&] { const auto c = now().get<core::Cue>(one); const core::CueStyle x = core::styleAt(now(), *c, pl.place()); return letters::Form(letters::lay({c->text, core::wordsFrom(c->words, c->text.size())}, x, now().settings()->width, now().settings()->height, *letters::systemFonts()), x); };
            const auto spot = [&](const letters::Point &q) { return toView(q.x, q.y); };
            const auto sub = [&](const QString &text) { for (const MenuItem &m : entry("Форма").sub()) if (m.text == text) return m; return MenuItem(); };
            const auto key = [&](int vk) { core::Key k; k.vk = vk; return w.keyFilter().handle(k, false); };
            CHECK(entry("Форма").sub().size() == 5 && !sub("Убрать перспективу").enabled && !sub("Убрать изгиб").enabled && !sub("Перспектива").checked);
            { core::Project q = now(); core::restyle(q, core::Level::Cue, {one}, [](core::CueStyle &x) { x.size = 110; x.offset = 300; }); w.workspace().edit(q, "Крупнее"); }
            w.timeline()->setPicked({one});
            sub("Перспектива").run();
            QTest::qWait(60);
            CHECK(w.forming() == Forming::Corners && w.formBar()->isVisible() && w.formBar()->text() == "Тяните углы" && !w.formBar()->flat()->isEnabled() && w.hintBar()->shown().startsWith("Тяните углы, чтобы") && sub("Перспектива").checked);
            CHECK(QRect(w.preview()->mapToGlobal(QPoint(0, 0)), w.preview()->size()).contains(w.formBar()->mapToGlobal(w.formBar()->body().center())) && w.formBar()->body().height() == 40);
            slide(w.preview(), QPoint(20, 20));
            CHECK(grips() && grips()->handles && grips()->corners);          // рамка видна и без мыши
            auto c = form().corners();
            const auto grabbed = spot(c[1]) + QPoint(4, -4);
            slide(w.preview(), grabbed);
            CHECK(w.preview()->cursor().shape() == Qt::CrossCursor);
            drag(grabbed, grabbed + QPoint(40, -50));
            const auto c1 = form().corners();
            CHECK(title() == "Перспектива" && doc.state().pos == from + 2 && (spot(c1[1]) - spot(c[1]) - QPoint(40, -50)).manhattanLength() <= 3 && (spot(c1[3]) - spot(c[3])).manhattanLength() <= 1 && level(one) == core::Level::Cue && w.formBar()->flat()->isEnabled());
            QTest::qWait(40);
            saveWhole(w, "надпись_углы");
            save(*w.formBar(), "надпись_углы_полоска");
            // Тело — перенос, режим остаётся
            at = spot(form().on({.5, .5}));
            drag(at, at + QPoint(20, -10));
            CHECK(title() == "Перенос надписи" && w.forming() == Forming::Corners);
            // Сетка: включилась — углы выключились
            sub("Изогнуть").run();
            QTest::qWait(60);
            CHECK(w.forming() == Forming::Mesh && w.formBar()->text() == "Тяните сетку" && grips() && grips()->pins.size() == 16 && grips()->lines.size() == 8 && !grips()->handles && sub("Изогнуть").checked && !sub("Перспектива").checked);
            auto pins = form().pins();
            slide(w.preview(), spot(pins[3]));
            CHECK(w.preview()->cursor().shape() == Qt::CrossCursor);
            drag(spot(pins[3]), spot(pins[3]) + QPoint(10, -30));
            CHECK(title() == "Деформация" && (spot(form().pins()[3]) - spot(pins[3]) - QPoint(10, -30)).manhattanLength() <= 3);
            at = spot(form().on(form().mesh().at(.5, .5)));
            slide(w.preview(), at);
            CHECK(w.preview()->cursor().shape() == Qt::SizeAllCursor);
            drag(at, at + QPoint(0, 35));
            CHECK((spot(form().on(form().mesh().at(.5, .5))) - at - QPoint(0, 35)).manhattanLength() <= 3);
            // Alt + щелчок — линии; правый щелчок по точке — убрать; нельзя — сказано почему
            at = spot(form().on(form().mesh().at(.42, .45)));
            const auto steps = doc.state().pos;
            send(QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::AltModifier);
            send(QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::AltModifier);
            CHECK(doc.state().pos == steps + 1 && form().mesh().cols() == 7 && form().mesh().rows() == 7);
            send(QEvent::MouseButtonPress, at, Qt::LeftButton, Qt::AltModifier);
            send(QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::AltModifier);
            CHECK(doc.state().pos == steps + 1 && w.hintBar()->shown().startsWith("Здесь точку не добавить"));
            QTest::qWait(40);
            saveWhole(w, "надпись_сетка");
            send(QEvent::MouseButtonPress, spot(form().pins()[0]), Qt::RightButton);
            CHECK(doc.state().pos == steps + 1 && w.hintBar()->shown().startsWith("Эту точку не убрать"));
            send(QEvent::MouseButtonPress, spot(form().pins()[3 * 7 + 3]), Qt::RightButton);
            CHECK(doc.state().pos == steps + 2 && form().mesh().cols() == 4 && form().mesh().rows() == 4);
            // Esc сначала отменяет начатое, потом закрывает режим; Enter — тоже закрывает
            at = spot(form().on(form().mesh().at(.5, .5)));
            send(QEvent::MouseButtonPress, at, Qt::LeftButton);
            send(QEvent::MouseMove, at + QPoint(30, 30), Qt::LeftButton);
            CHECK(key(VK_ESCAPE) && w.forming() == Forming::Mesh && doc.state().pos == steps + 2);
            send(QEvent::MouseButtonRelease, at + QPoint(30, 30), Qt::LeftButton);
            CHECK(key(VK_ESCAPE) && w.forming() == Forming::None && !w.formBar()->isVisible() && doc.state().pos == steps + 2);
            w.setForming(one, Forming::Mesh);
            CHECK(w.forming() == Forming::Mesh);
            w.formBar()->flat()->click();
            CHECK(title() == "Убрать изгиб" && !letters::bentEver(now(), one) && letters::leansEver(now(), one) && w.forming() == Forming::Mesh && !w.formBar()->flat()->isEnabled());
            CHECK(key(VK_RETURN) && w.forming() == Forming::None);
            w.setForming(one, Forming::Corners);
            w.formBar()->done()->click();
            CHECK(w.forming() == Forming::None);
            sub("Убрать перспективу").run();
            CHECK(title() == "Убрать перспективу" && !letters::leansEver(now(), one));
            // Без режима: Ctrl и угол. Мимо надписи — режим закрыт
            c = form().corners();
            slide(w.preview(), spot(form().on({.5, .5})));
            drag(spot(c[0]) - QPoint(5, 5), spot(c[0]) - QPoint(5, 5) + QPoint(-30, 10), Qt::ControlModifier);
            CHECK(title() == "Перспектива" && (spot(form().corners()[0]) - spot(c[0]) - QPoint(-30, 10)).manhattanLength() <= 3);
            w.setForming(one, Forming::Corners);
            const QPoint aside(6, w.preview()->height() - 6);      // надпись — у верхнего края
            send(QEvent::MouseButtonPress, aside, Qt::LeftButton);
            send(QEvent::MouseButtonRelease, aside, Qt::LeftButton);
            CHECK(w.forming() == Forming::None);
            CHECK(w.timeline()->picked().empty());
            // Изгиб: сетку тянут — он стал сеткой той же формы, тем же шагом отмены
            {
                w.timeline()->setPicked({one});
                core::Project z = now();
                CHECK(letters::chooseBend(z, core::Level::Cue, {one}, {}, 1) && w.workspace().edit(std::move(z), "Изгиб"));
                w.setForming(one, Forming::Mesh);
                const auto old_ = form().pins();
                CHECK(form().bent() && w.formBar()->flat()->isEnabled() && grips()->pins.size() == 16);
                drag(spot(old_[3]), spot(old_[3]) + QPoint(20, -15));
                CHECK(title() == "Деформация" && !core::styleOf(now(), *now().get<core::Cue>(one)).bend && (spot(form().pins()[3]) - spot(old_[3]) - QPoint(20, -15)).manhattanLength() <= 3 && (spot(form().pins()[12]) - spot(old_[12])).manhattanLength() <= 2);
                w.commands().trigger("undo");
                CHECK(core::styleOf(now(), *now().get<core::Cue>(one)).bend == 1);
                w.formBar()->flat()->click();
                CHECK(!letters::bentEver(now(), one) && !form().bent());
                w.setForming({}, Forming::None);
            }
            w.timeline()->setPicked({one});
            w.setForming(one, Forming::Mesh);
            w.timeline()->setPicked({two});
            QTest::qWait(20);
            CHECK(w.forming() == Forming::None && fr.w == pl.frameRect().w && engine.error().empty());
            while (doc.state().pos > from) w.commands().trigger("undo");
        }
        // Свёрнутые разделы под главным: эффекты, градиент, перспектива, точки
        {
            const auto from = doc.state().pos;
            w.timeline()->setPicked({one});
            w.setTab(Tab::Subs);
            slide(w.preview(), QPoint(20, 20));
            QTest::qWait(60);
            ProCue &a = *w.look();
            CHECK(grips() && a.control<ComboBox>("Стиль") && a.control<NumberField>("Размер"));
            const QPoint in = middle(one);
            slide(w.preview(), in);
            CHECK(w.preview()->cursor().shape() == Qt::SizeAllCursor);
            drag(in, in + QPoint(30, -40));
            CHECK(title() == "Перенос надписи" && doc.state().pos == from + 1 && (middle(one) - in - QPoint(30, -40)).manhattanLength() <= 3);
            // Включили эффект — кадр другой, число дошло до надписи
            a.openSection("fx:bevel", true);
            QTest::qWait(300);
            const QImage plain = engineShot(*w.preview());
            a.addFx("bevel");
            CHECK(until([&] { return title() == "Выпуклость" && engineShot(*w.preview()) != plain; }, 3000));
            saveWhole(w, "профи_эффекты");
            a.openSection("fx:bevel", false);
            a.openSection("fx:stroke0", true);
            CHECK(a.control<Button>("Градиент обводки") && !a.control<Button>("Градиент букв"));
            a.control<Button>("Градиент обводки")->click();
            QTest::qWait(60);
            CHECK(a.gradients() && a.gradients()->isVisible());
            if (GradientPopup *g = a.gradients()) {
                g->on()->click();
                CHECK(title() == "Градиент" && look(one).outline.gradient.on);
                saveWhole(w, "профи_градиент");
                save(*g, "профи_градиент_окно");
                g->close();
            }
            a.openSection("fx:stroke0", false);
            // «Перспектива» и «Сделать ровной»
            const auto form = [&](const QString &text, bool run = true) { for (const MenuItem &m : w.formItem(one).sub()) if (m.text == text) { if (run && m.enabled) m.run(); return m.enabled; } return false; };
            CHECK(!a.control<Button>("Перспектива") && !form("Убрать перспективу", false));
            CHECK(form("Перспектива"));
            QTest::qWait(60);
            CHECK(w.forming() == Forming::Corners && w.formBar()->isVisible() && grips() && grips()->corners);
            const auto shape = [&] { const auto c = now().get<core::Cue>(one); const core::CueStyle x = core::styleAt(now(), *c, pl.place()); return letters::Form(letters::lay({c->text, core::wordsFrom(c->words, c->text.size())}, x, now().settings()->width, now().settings()->height, *letters::systemFonts()), x); };
            const auto corner = [&] { const auto q = shape().corners()[1]; return toView(q.x, q.y) + QPoint(4, -4); };
            const QPoint tip = corner();
            drag(tip, tip + QPoint(20, -30));
            CHECK(title() == "Перспектива" && letters::leansEver(now(), one) && form("Убрать перспективу", false));
            CHECK(form("Убрать перспективу"));
            CHECK(title() == "Убрать перспективу" && !letters::leansEver(now(), one));
            CHECK(form("Перспектива"));
            CHECK(w.forming() == Forming::None);
            // Что движется и полоска кривой под репликой
            {
                TimelinePanel &t = *w.timeline();
                auto *lanes = t.view();
                const auto scene = [&] { return std::get<engine::TimelineScene>(lanes->scene()); };
                const auto cue = [&] { return *now().get<core::Cue>(one); };
                const auto keysFrom = doc.state().pos;
                const std::int64_t first = cue().start, last = cue().end;
                const std::int64_t mid = core::Grid(now()).snap(first + (last - first) / 2);
                { core::Project q = now(); for (const char *n : {"outline.width", "place", "color"}) CHECK(core::toggleKey(q, one, n, first) && core::toggleKey(q, one, n, mid)); w.workspace().edit(q, "Ключи"); }
                QTest::qWait(30);
                QStringList names;
                for (const auto &r : movingRows(now(), one)) names << r.second;
                CHECK(names == QStringList({"Цвет текста", "Толщина обводки", "Место"}));
                if (names.size() == 3) {
                    t.openCurve(one, "outline.width");
                    QTest::qWait(60);
                    const int under = scene().curve.row;
                    CHECK(under >= 0 && scene().curve.lines.size() == 1 && scene().curve.dots.size() == 2 && t.lanes()[std::size_t(qMax(0, under))].below == core::kCurveHeight && t.curveOf(one) == "outline.width");
                    saveWhole(w, "профи_кривая_реплики");
                    const auto dot = [&](std::size_t i) { const auto c = scene().curve; const auto &l = t.lanes()[std::size_t(under)]; return QPoint(int(std::lround(t.shown().x(c.dots[i].at))), int(std::lround(24 + l.y + l.h + c.pad + (1 - c.dots[i].y) * (c.height - 2 * c.pad)))); };
                    const auto pull = [&](QPoint from_, QPoint to, Qt::KeyboardModifiers m) {
                        QTest::mousePress(lanes, Qt::LeftButton, m, from_);
                        for (const QPoint q : {(from_ + to) / 2, to}) { QMouseEvent e(QEvent::MouseMove, QPointF(q), lanes->mapToGlobal(QPointF(q)), Qt::NoButton, Qt::LeftButton, m); QApplication::sendEvent(lanes, &e); }
                        QTest::mouseRelease(lanes, Qt::LeftButton, m, to);
                        QTest::qWait(40);
                    };
                    const auto width = [&](std::size_t i) { return cue().keys.find("outline.width")->keys[i]; };
                    if (under >= 0) {
                        const double thick = width(1).value.n[0];
                        pull(dot(1), dot(1) + QPoint(2, -10), Qt::ShiftModifier);      // Shift — только значение
                        CHECK(width(1).value.n[0] > thick && width(1).at == mid - first && title() == "Точка: Толщина обводки" && doc.state().pos == keysFrom + 2);
                        const double kept = width(1).value.n[0];
                        pull(dot(1), dot(1) + QPoint(30, 2), Qt::ShiftModifier);       // и только время
                        CHECK(width(1).value.n[0] == kept && width(1).at > mid - first && cue().keys.find("place")->keys[1].at == mid - first);
                        t.openCurve(one, "place");
                        QTest::qWait(40);
                        CHECK(scene().curve.lines.size() == 2 && scene().curve.dots.size() == 4 && t.curveOf(one) == "place");
                        t.openCurve(one, "color");
                        QTest::qWait(40);
                        CHECK(scene().curve.lines.empty() && scene().curve.dots.size() == 2);
                        const auto tint = cue().keys.find("color")->keys[1];
                        pull(dot(1), dot(1) + QPoint(25, -12), {});    // линии нет: цвет цел, меняется время
                        CHECK(cue().keys.find("color")->keys[1].value == tint.value && cue().keys.find("color")->keys[1].at > tint.at && title() == "Точка: Цвет текста");
                        // Ключей не стало — нет и полоски
                        { core::Project q = now(); for (const std::int64_t when : core::keyFrames(q, cue())) core::dropKeysAt(q, one, when, "color"); w.workspace().edit(q, "Ключи"); }
                        QTest::qWait(40);
                        CHECK(scene().curve.row < 0 && movingRows(now(), one).size() == 2);
                        t.openCurve(one, "place");
                        t.closeCurve();
                        CHECK(t.curveOf(one).empty() && scene().curve.row < 0);
                    }
                }
                while (doc.state().pos > keysFrom) w.commands().trigger("undo");
                CHECK(cue().keys.empty());
                t.setPicked({one});
            }
            w.setTab(Tab::Subs);
            while (doc.state().pos > from) w.commands().trigger("undo");
        }
        // Две вместе: взятая получает свой вид и едет одна
        pl.go(5 * core::kFlicks + core::kFlicks / 5, false);
        w.timeline()->setPicked({});
        QTest::qWait(60);
        const auto low = middle(one);
        at = middle(two);
        slide(w.preview(), QPoint(20, 20));
        slide(w.preview(), at);
        drag(at, at + QPoint(-80, -60));
        CHECK(level(two) == core::Level::Cue && level(one) == core::Level::All && toasts(w).contains("Тексты стояли друг на друге.") && (middle(one) - low).manhattanLength() <= 1);
        // Обе выбраны: у второй рамка без ручек
        w.timeline()->setPicked({one, two});
        slide(w.preview(), middle(one));
        CHECK(grips() && grips()->handles && grips()->more.size() == 1);
        saveWhole(w, "надписи_две");
        // Щелчок мимо снимает выделение
        send(QEvent::MouseButtonPress, QPoint(30, 200), Qt::LeftButton);
        send(QEvent::MouseButtonRelease, QPoint(30, 200), Qt::LeftButton);
        CHECK(w.timeline()->picked().empty());
        while (doc.state().pos > step0) w.commands().trigger("undo");
        CHECK(look(one) == core::CueStyle() && engine.error().empty());
    }
    w.timeline()->setPicked({});
    // Окно «Появление»: плитки, длительность, примерка на видео
    {
        LookTab &look = *w.look();
        Player &pl = w.player();
        const auto step0 = doc.state().pos;
        const core::Id one = list.idAt(0), two = list.idAt(1);
        const auto style = [&](const core::Id &id) { return core::styleOf(now(), *now().get<core::Cue>(id)); };
        using E = core::Enter;
        pl.go(4 * core::kFlicks + core::kFlicks * 24 / 25, false);                    // появление к этому кадру уже кончилось
        w.timeline()->setPicked({one});
        QTest::qWait(60);
        auto *box = look.control<ComboBox>("Анимация");
        CHECK(box && box->isEnabled() && box->shown() == "Нет");
        if (!box) return;
        {   // Число без Enter — той реплике, для которой печатали; просто зашли в поле и вышли — ничего
            const core::CueStyle was1 = style(one), was2 = style(two);
            { core::Project q = now(); core::restyle(q, core::Level::Cue, {one}, [](core::CueStyle &x) { x.size = 57.348; }); core::restyle(q, core::Level::Cue, {two}, [](core::CueStyle &x) { x.size = 40; }); w.workspace().edit(q, "Размеры"); }
            QTest::qWait(60);
            const auto n = doc.state().pos;
            auto *f = look.control<NumberField>("Размер");
            CHECK(f != nullptr);
            if (f) {
                f->setFocus();
                QTest::qWait(30);
                f->clearFocus();
                CHECK(doc.state().pos == n && style(one).size == 57.348);
                f = look.control<NumberField>("Размер");
                f->setFocus();
                QTest::qWait(30);
                f->selectAll();
                QTest::keyClicks(f, "80");
                w.timeline()->setPicked({two});
                QTest::qWait(60);
                CHECK(style(one).size == 80 && style(two).size == 40 && doc.state().pos == n + 1);
            }
            while (doc.state().pos > step0) w.commands().trigger("undo");
            CHECK(style(one) == was1 && style(two) == was2);
            w.timeline()->setPicked({one});
            QTest::qWait(60);
        }
        const auto open = [&] { look.control<ComboBox>("Анимация")->onOpen(); QTest::qWait(60); return look.anims(); };
        const auto over = [](AnimTile *t, bool on) { if (on) { QEnterEvent e(QPointF(20, 20), QPointF(20, 20), t->mapToGlobal(QPointF(20, 20))); QApplication::sendEvent(t, &e); } else { QEvent e(QEvent::Leave); QApplication::sendEvent(t, &e); } };
        const auto tile = [&](AnimPopup *a, const char *name) { for (AnimTile *t : a->tiles()) if (t->accessibleName() == QString::fromUtf8(name)) return t; CHECK(false); return a->tiles().first(); };
        AnimPopup *a = open();
        CHECK(a && a->tiles().size() == 25 && a->tiles()[0]->on() && !a->slider()->isEnabled() && !a->field()->isEnabled() && a->body().size() == QSize(356, 521));
        if (!a) return;
        {   // Мышью, как у человека: щелчок открывает, второй закрывает и заново не открывает
            a->close();
            QTest::qWait(60);
            const auto press = [&] {
                auto *c = look.control<ComboBox>("Анимация");
                const QPoint at = c->mapTo(c->window(), c->rect().center());
                QTest::mouseClick(c->window()->windowHandle(), Qt::LeftButton, {}, at);
                QTest::qWait(80);
            };
            press();
            CHECK(look.anims() && look.anims()->isVisible());
            const QPointer<QWidget> before = look.anims();
            press();
            if (look.anims() && look.anims()->isVisible()) {
                const auto *c = look.control<ComboBox>("Анимация");
                const QRect b(look.anims()->mapToGlobal(look.anims()->body().topLeft()), look.anims()->body().size()), k(c->mapToGlobal(QPoint()), c->size());
                std::printf("окошко анимаций: %s, %d,%d %dx%d, список %d,%d %dx%d, впереди %d\n", before == look.anims() ? "то же" : "новое", b.x(), b.y(), b.width(), b.height(), k.x(), k.y(), k.width(), k.height(), QApplication::activePopupWidget() == look.anims());
            }
            CHECK(!look.anims() || !look.anims()->isVisible());
            QTest::qWait(500);                                 // дальше — отдельный щелчок, а не двойной
            press();
            CHECK(look.anims() && look.anims()->isVisible());
            if (look.anims()) look.anims()->close();
            QTest::qWait(60);
            // Мимо полей панели и по серому: реплика остаётся выбранной
            QTest::mouseClick(w.windowHandle(), Qt::LeftButton, {}, w.panel(Panel::Right)->mapTo(&w, QPoint(3, w.panel(Panel::Right)->height() - 6)));      // страница длиннее панели и листается
            QTest::qWait(30);
            CHECK(w.timeline()->picked() == core::Picked{one});
            a = open();
            if (!a) return;
        }
        // Стоит слева от панели, не заходя на неё
        CHECK(a->mapToGlobal(a->body().topRight()).x() + 6 <= look.right()->mapToGlobal(QPoint(0, 0)).x() + 1);
        QTest::qWait(500);
        const QImage still = engineShot(*w.preview());
        // Мышь над плиткой — играет, проект прежний; ушла — как было
        over(tile(a, "Всплытие"), true);
        CHECK(pl.demo() && doc.state().pos == step0 && style(one).in == 0);
        QTest::qWait(40);
        const QImage moving = engineShot(*w.preview());
        CHECK(!moving.isNull() && moving != still);
        over(tile(a, "Всплытие"), false);
        CHECK(!pl.demo());
        CHECK(until([&] { return engineShot(*w.preview()) == still; }, 3000));
        // Щелчок выбирает: один шаг, у всех реплик, и показывает
        QTest::mouseClick(tile(a, "Всплытие"), Qt::LeftButton);
        CHECK(doc.state().pos == step0 + 1 && title() == "Появление надписи" && style(one).in == int(E::Up) && style(two).in == int(E::Up) && tile(a, "Всплытие")->on() && !a->tiles()[0]->on() && look.control<ComboBox>("Анимация")->shown() == "Всплытие");
        CHECK(pl.demo() && a->slider()->isEnabled());
        over(tile(a, "Всплытие"), false);
        CHECK(until([&] { return !pl.demo(); }, 3000));
        QRect differs;
        const auto rests = [&] {                               // надпись снова стоит; доли точки не в счёт
            const QImage i = engineShot(*w.preview());
            differs = {};
            if (i.size() != still.size()) return false;
            for (int y = 0; y < i.height(); ++y) for (int x = 0; x < i.width(); ++x) { const QColor a = i.pixelColor(x, y), b = still.pixelColor(x, y); if (std::max({std::abs(a.red() - b.red()), std::abs(a.green() - b.green()), std::abs(a.blue() - b.blue())}) > 12) differs |= QRect(x, y, 1, 1); }
            return differs.isEmpty();
        };
        if (!until(rests, 3000)) { std::printf("после показа отличается: %d,%d %dx%d\n", differs.x(), differs.y(), differs.width(), differs.height()); saveWhole(w, "анимации_после_показа"); }
        CHECK(rests());       // кончилась — надпись на месте
        a->field()->setValue(700);
        CHECK(style(one).inMs == 700 && title() == "Длительность анимации");
        const auto steps = doc.state().pos;
        a->slider()->setSliderDown(true);
        for (const int v : {300, 400, 500}) a->slider()->setValue(v);
        CHECK(doc.state().pos == steps && style(one).inMs == 700);
        a->slider()->setSliderDown(false);
        CHECK(style(one).inMs == 1030 && a->field()->text() == "1030 мс");
        a->field()->setValue(300);
        QTest::qWait(30);
        save(*a, "анимации_появление");
        // Прокрутка и последние плитки
        { QWheelEvent e(QPointF(a->body().center()), a->mapToGlobal(QPointF(a->body().center())), {}, QPoint(0, -1200), Qt::NoButton, {}, Qt::NoScrollPhase, false); QApplication::sendEvent(a, &e); }
        CHECK(a->tiles().last()->geometry().bottom() <= a->tiles().last()->parentWidget()->height());
        save(*a, "анимации_появление_низ");
        a->parts()->setCurrent(1);
        CHECK(a->tiles().size() == 26 && a->tiles()[2]->accessibleName() == "Вниз" && a->tiles()[0]->on() && !a->field()->isEnabled());
        QTest::mouseClick(tile(a, "Плавно"), Qt::LeftButton);
        CHECK(title() == "Исчезание надписи" && style(one).out == int(E::Fade) && style(one).in == int(E::Up));
        save(*a, "анимации_исчезание");
        a->parts()->setCurrent(2);
        CHECK(a->tiles().size() == 14 && a->body().size() == QSize(356, 421));
        QTest::mouseClick(tile(a, "Парение"), Qt::LeftButton);
        CHECK(title() == "Движение надписи" && style(one).loop == int(core::Around::Float) && a->field()->text() == "100 %");
        a->field()->setValue(150);
        CHECK(style(one).loopSpeed == 150 && title() == "Скорость анимации");
        a->field()->setValue(100);
        save(*a, "анимации_всё_время");
        saveWhole(w, "анимации_панель");
        // «Показать на видео» — всё вместе
        a->play()->click();
        CHECK(pl.demo());
        a->close();
        QTest::qWait(30);
        CHECK(!look.anims() && !pl.demo());
        // Не под курсором — подсказка
        pl.go(core::kFlicks, false);
        a = open();
        a->play()->click();
        CHECK(!pl.demo() && w.hintBar()->shown().startsWith("Чтобы увидеть анимацию"));
        a->close();
        QTest::qWait(30);
        // В самом ролике: в начале реплики надписи почти нет, дальше стоит
        const auto from = now().get<core::Cue>(one)->start;
        const auto motion = [&](std::int64_t t) { for (const auto &x : letters::shownAt(now(), letters::cuesAt(now(), t), t, *letters::systemFonts())) if (x.cue->id == one) return x.motion; return core::Motion(); };
        CHECK(motion(from).alpha < .2 && motion(from).dy > 60);
        while (doc.state().pos > step0) w.commands().trigger("undo");
        // Ключи реплики: «Запись ключей», числа панели идут за курсором, ромбик на таймлайне
        pl.go(from, false);
        w.timeline()->setPicked({one});
        QTest::qWait(60);
        CHECK(w.commands().trigger("autokey") && w.autokey());
        look.control<NumberField>("Размер")->setValue(80);
        const auto cue = [&] { return *now().get<core::Cue>(one); };
        CHECK(cue().keys.names() == std::vector<std::string>{"size"} && style(one).size == 56 && look.control<NumberField>("Размер")->text() == "80");
        const auto later = pl.grid().snap(from + core::kFlicks * 2 / 5);
        pl.go(later, false);
        QTest::qWait(30);
        look.control<NumberField>("Размер")->setValue(160);
        CHECK(cue().keys.find("size")->keys.size() == 2);
        w.commands().trigger("autokey");
        pl.go(pl.grid().snap(from + core::kFlicks / 5), false);
        QTest::qWait(30);
        CHECK(std::abs(look.control<NumberField>("Размер")->value() - 120) < 1e-6);
        saveWhole(w, "ключи_реплики");
        // Ромбик выбирается, тянется и удаляется
        TimelinePanel &t = *w.timeline();
        const auto spot = [&](std::int64_t at) { for (std::size_t i = 0; i < t.rows().rows.size(); ++i) for (const core::Bar &b : t.rows().rows[i]->bars) if (b.id == one) { const core::Lane l = t.lanes()[i]; return QPoint(qRound(t.shown().x(double(at) / double(core::kFlicks))), 24 + l.y + l.h - 8); } return QPoint(); };
        QTest::mouseClick(t.view(), Qt::LeftButton, {}, spot(later));
        QTest::qWait(30);
        saveWhole(w, "ключи_ромбик");
        const auto menu = t.menuAt(spot(later));
        CHECK(menu.size() > 6 && menu.last().right == "Delete");
        QTest::mouseClick(t.view(), Qt::LeftButton, {}, spot(later));
        w.commands().trigger("delete");
        CHECK(cue().keys.find("size") && cue().keys.find("size")->keys.size() == 1 && title() == "Убрать точку" && cues() == 2);
        // «Ключ на этом кадре» и мышью на видео
        w.commands().trigger("key.add");
        CHECK(cue().keys.find("size")->keys.size() == 2 && title() == "Точка движения");
        pl.go(core::kFlicks, false);
        w.commands().trigger("key.add");
        CHECK(toasts(w).contains("Курсор не на реплике"));
        while (doc.state().pos > step0) w.commands().trigger("undo");
        CHECK(style(one) == core::CueStyle() && cue().keys.empty() && engine.error().empty());
    }
    w.timeline()->setPicked({});
    // Меню «Автосубтитры ▾»
    auto *arrow = w.leftPanel()->page(Tab::Subs)->findChild<QAbstractButton *>("source");
    CHECK(arrow && arrow->isEnabled());
    if (arrow) {
        until([&] { return w.isActiveWindow(); }, 2000);       // окно «Персонажи» только что закрылось: фокус возвращается не сразу
        const auto menus = [] { QList<Menu *> r; for (QWidget *x : QApplication::topLevelWidgets()) if (auto *k = dynamic_cast<Menu *>(x); k && k->isVisible()) r << k; return r; };
        const auto before = menus().size();
        QTest::mousePress(arrow, Qt::LeftButton);
        until([&] { return menus().size() > before; }, 2000);
        Menu *m = nullptr;
        for (Menu *k : menus()) if (k->parentWidget() == arrow) m = k;
        if (!m || m->items().size() != 19) {
            std::printf("меню: было %d, стало %d, окно впереди %d, фокус %s\n", int(before), int(menus().size()), w.isActiveWindow(), QApplication::focusWidget() ? QApplication::focusWidget()->metaObject()->className() : "нет");
            for (Menu *k : menus()) std::printf("  меню у %s, строк %d, первая «%s»\n", k->parentWidget() ? k->parentWidget()->metaObject()->className() : "никого", int(k->items().size()), k->items().isEmpty() ? "" : qPrintable(k->items()[0].text));
        }
        CHECK(m && m->items().size() == 19 && m->items().last().text == "Сохранить…" && m->items().last().enabled && m->items()[1].enabled && m->items()[1].checked);
        if (m) { save(*m, "меню_субтитры"); m->close(); }
        QTest::qWait(60);
    }
    // Вопрос: отмена ничего не меняет, «Поверх» — на новые дорожки, «Заменить» — вместо прежних; серия 2 раньше серии 10
    w.pickSubs = [&] { return QStringList{dir + "/серия 10.vtt", dir + "/серия 2.srt", dir + "/речь.srt", dir + "/нет такого.srt"}; };
    const auto ask = [&](int button) {
        w.commands().trigger("subs.load");
        CHECK(until([&] { return w.subsQuestion() && w.subsQuestion()->isVisible(); }));
        if (!w.subsQuestion()) return;
        CHECK(w.subsQuestion()->buttons().size() == 3);
        if (button == 0) save(*w.subsQuestion(), "вопрос_субтитры");
        w.subsQuestion()->buttons()[button]->click();
        QTest::qWait(100);
    };
    ask(0);
    CHECK(cues() == 2 && doc.state().pos == 2 && toasts(w).contains("Не загружены"));
    ask(1);
    CHECK(cues() == 4 && title() == "Загрузка субтитров" && w.hintBar()->shown() == "Загружено реплик: 2 из файлов: 2");
    w.commands().trigger("undo");
    ask(2);
    CHECK(cues() == 2 && now().table(core::Kind::Track).size() >= 4);
    std::vector<std::pair<double, std::string>> up;
    now().each<core::Cue>([&](const core::Cue &c) { up.push_back({-now().get<core::Track>(c.track)->order, c.text}); });
    std::sort(up.begin(), up.end());
    CHECK(up.size() == 2 && up[0].second == "из второй" && up[1].second == "из десятой");
    // Сохранить: вид — как выбрали, прочитали обратно — то же
    w.commands().trigger("undo");
    QString offered;
    w.pickSubsSave = [&](const QString &name) { offered = name; return std::pair{dir + "/вышло.srt", true}; };
    w.commands().trigger("subs.save");
    CHECK(until([&] { return QFile::exists(dir + "/вышло.vtt"); }) && offered.endsWith("/видео.srt"));
    QTest::qWait(100);
    std::string bytes;
    CHECK(core::readFile((dir + "/вышло.vtt").toStdWString(), bytes) == core::Error::None && bytes.starts_with("\xEF\xBB\xBFWEBVTT") && bytes.find("Первая <i>реплика</i>") != std::string::npos && bytes.find("00:00:04.520 --> ") != std::string::npos);
    CHECK(w.hintBar()->shown() == "Субтитры сохранены");
    while (cues()) w.commands().trigger("undo");
    w.commands().trigger("subs.save");
    CHECK(!w.commands().item("subs.save").enabled && engine.error().empty());
    // Субтитры внутри видео: список дорожек, «Не нужно», вставка от начала этого клипа
    { QFile f(dir + "/внутри.srt"); CHECK(f.open(QIODevice::WriteOnly)); f.write("1\n00:00:00,400 --> 00:00:00,800\n<b>Внутри</b> видео\n"); }
    CHECK(make(dir, "-f lavfi -i testsrc2=s=320x180:r=25 -i внутри.srt -i внутри.srt -t 1 -map 0 -map 1 -map 2 -c:v libopenh264 -c:s:0 ass -c:s:1 srt -metadata:s:s:0 language=eng \"свои субтитры.mkv\""));
    const auto offer = [&] {
        w.importFiles({dir + "/свои субтитры.mkv"});
        CHECK(until([&] { return w.subsInWindow() && w.subsInWindow()->isVisible(); }));
        return w.subsInWindow();
    };
    const auto at0 = doc.state().pos;
    if (SubsInWindow *q = offer()) {
        CHECK(q->list()->items() == QStringList({"Английский, с оформлением", "Дорожка 2, текст"}) && q->list()->current() == 0 && q->note().isEmpty());
        save(*q, "свои_субтитры");
        q->no()->click();
        QTest::qWait(60);
    }
    CHECK(!w.subsInWindow() && cues() == 0 && doc.state().pos == at0 + 1);
    if (SubsInWindow *q = offer()) {
        q->list()->setCurrent(1);
        QTest::keyClick(q, Qt::Key_Return);
        CHECK(until([&] { return cues() == 1; }) && title() == "Вшитые субтитры: 1");
        now().each<core::Cue>([&](const core::Cue &c) { CHECK(c.text == "Внутри видео" && !core::wordsFrom(c.words, c.text.size()).empty());
            std::int64_t last = 0;                             // начало только что добавленного клипа
            now().each<core::Clip>([&](const core::Clip &x) { if (now().get<core::Media>(x.media)->path.ends_with("свои субтитры.mkv")) last = std::max(last, x.start); });
            CHECK(last > 0 && c.start == last + core::kFlicks * 2 / 5); });
    }
    // Брошены вместе с файлом субтитров — про внутренние не спрашивает
    w.importFiles({dir + "/свои субтитры.mkv", dir + "/внутри.srt"});
    CHECK(until([&] { return w.subsQuestion() && w.subsQuestion()->isVisible(); }));
    if (w.subsQuestion()) w.subsQuestion()->buttons()[1]->click();
    CHECK(until([&] { return cues() == 2; }) && !w.subsInWindow());
    w.hide();
}

int playerPart(int argc, char **argv) {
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
    CHECK(make(dir, "-f lavfi -i sine=600:r=44100 -t 2 звук.wav") && make(dir, "-f lavfi -i testsrc2=s=800x200 -frames:v 1 картинка.png"));
    for (const char *n : {"мусор.mp4", "речь.srt"}) { QFile f(dir + "/" + QString::fromUtf8(n)); if (f.open(QIODevice::WriteOnly)) f.write("не видео"); }
    words();
    engine::Engine engine;
    engine.setFont(theme::fontFiles());
    {
        Settings s(dir + "/set");
        s.set("serviceFolder", dir + "/кэш");
        MainWindow w(engine, s, dir + "/set-data");
        w.open();
        w.resize(1366, 768);
        QTest::qWait(150);
        adding(w, dir);
        tabs(w);
        playing(w, s);
        time(w, s);
        zoom(w, s);
        places(w);
        tracks(w, s);
        arranging(w, s);
        montage(w, s);
        manage(w, s);
        dropping(w, s, dir);
        loudness(w, s);
        soundTab(w, s);
        effectWindows(w, s);
        oneTime(w);
        fourTabs(w, s);
        storing(w, dir);
        light(w);
        plugins(w, dir);
        edits(w, dir);
        ducking(w);
        recording(w, dir);
        w.hide();
    }
    crashed(engine, dir);
    missing(engine, dir);
    collecting(engine, dir);
    louder(engine, dir);
    subtitles(engine, dir);
    proTab(engine, dir);
    compounds(engine, dir);
    CHECK(engine.error().empty());
    std::printf("Просмотр в окне: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
