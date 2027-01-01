// Проверка главного окна целиком: настоящие окна и сообщения Windows.
//   window_tests [папка]           — на невидимом рабочем столе, экран не занят
//   window_tests --screen [папка]  — на обычном экране, двигает мышь; около 30 секунд
// Папка — куда сохранить снимки.
#include "app.h"
#include "awake.h"
#include "mainwindow.h"
#include <optional>
#include <QDir>
#include <QDragEnterEvent>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMimeData>
#include <QTemporaryDir>
#include <QTest>
#include <csignal>
#include <iterator>
#include <cstdio>
#include <exception>
#include <cstring>
#include "crashes.h"
#include <thread>

static int failed = 0, total = 0;
#define CHECK(x) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #x); std::fflush(stdout); } } while (0)

static QString shots;
static void save(QWidget &w, const char *name) {
    if (shots.isEmpty()) return;
    w.grab();
    QCoreApplication::processEvents();
    w.grab().save(shots + "/" + name + ".png");
}

static void key(HWND h, int vk) {
    PostMessageW(h, WM_KEYDOWN, WPARAM(vk), 1);
    PostMessageW(h, WM_KEYUP, WPARAM(vk), 0xC0000001);
    QTest::qWait(30);
}

// Открыть рабочее окно: первая правка нового проекта
static void begin(MainWindow &w, int fps = 25) {
    w.workspace().edit(core::withFps(w.workspace().project(), fps, 1), "Проверка");
    QTest::qWait(50);
    CHECK(w.editing());
}
static void answer(MainWindow &w, int button) {
    Question *q = w.workspace().question();
    CHECK(q && q->isVisible() && button < q->buttons().size());
    if (q && button < q->buttons().size()) q->buttons()[button]->click();
    QTest::qWait(60);
}
// Первый крестик — к списку проектов, второй закрывает
static void finish(MainWindow &w) {
    w.close();
    QTest::qWait(50);
    if (w.workspace().question()) answer(w, 0);
    CHECK(w.isVisible() && !w.editing());
    w.close();
    CHECK(!w.isVisible());
}

static LRESULT hit(FrameWindow &w, int x, int y) {
    const double k = w.devicePixelRatioF();
    POINT p{LONG((x + .5) * k), LONG((y + .5) * k)};
    ClientToScreen(w.hwnd(), &p);
    return SendMessageW(w.hwnd(), WM_NCHITTEST, 0, MAKELPARAM(p.x, p.y));
}

static void ncClick(FrameWindow &w, int code) {
    SendMessageW(w.hwnd(), WM_NCLBUTTONDOWN, WPARAM(code), 0);
    SendMessageW(w.hwnd(), WM_NCMOUSELEAVE, 0, 0);  // так бывает, когда щелчок делает окно активным
    SendMessageW(w.hwnd(), WM_NCLBUTTONUP, WPARAM(code), 0);
    QTest::qWait(400);
}

static void size(FrameWindow &w, int cx, int cy) {  // размер содержимого в точках
    if (IsZoomed(w.hwnd())) ShowWindow(w.hwnd(), SW_RESTORE);
    const double k = w.devicePixelRatioF();
    RECT o, c;
    GetWindowRect(w.hwnd(), &o);
    GetClientRect(w.hwnd(), &c);
    // Растёт от угла экрана: иначе на небольшом экране низ окна уходит за край
    MONITORINFO m{sizeof m};
    GetMonitorInfoW(MonitorFromWindow(w.hwnd(), MONITOR_DEFAULTTONEAREST), &m);
    SetWindowPos(w.hwnd(), nullptr, m.rcWork.left, m.rcWork.top, int(cx * k + .5) + (o.right - o.left - c.right), int(cy * k + .5) + (o.bottom - o.top - c.bottom), SWP_NOZORDER);
    QTest::qWait(50);
}

static QRect inWindow(MainWindow &w, QWidget *p) { return {p->mapTo(&w, QPoint()), p->size()}; }

// Место панелей — из общего расчёта; вид по умолчанию
static QRect expected(MainWindow &w, Panel p) {
    const auto o = core::layout({w.width(), w.height(), true, true, true, true, 0});
    const core::Rect r = p == Panel::Left ? o.left : p == Panel::Right ? o.right : p == Panel::Preview ? o.preview : o.timeline;
    const QRect all(r.x, r.y, r.w, r.h);
    return p == Panel::Preview ? all.adjusted(10, 0, -10, -8) : all;      // вокруг кадра поле
}

// Экран вмещает окно 1366×768 — при крупном масштабе Windows нет, тогда проверяем во всю высоту экрана
static QSize usual(MainWindow &w) {
    const QSize a = w.screen()->availableGeometry().size() - QSize(20, 20);
    return a.width() >= 1366 && a.height() >= 768 ? QSize(1366, 768) : QSize(qMin(a.width(), 1366), qMin(a.height(), 768));
}

// Ничего не наезжает и не обрезано
static void tidy(MainWindow &w) {
    QList<QRect> top;
    for (int i = 0; i < 4; ++i) top << inWindow(w, w.menuButton(i));
    for (int i = 0; i < kTabs; ++i) top << inWindow(w, w.tabButton(i));
    for (Button *b : {w.minButton(), w.maxButton(), w.closeButton()}) top << b->geometry();
    if (w.unsavedDot()) CHECK(inWindow(w, w.dot()).left() > top[3 + kTabs].right() && inWindow(w, w.dot()).right() < inWindow(w, w.undoButton()).left());
    for (int i = 1; i < top.size(); ++i) CHECK(top[i].left() > top[i - 1].right() && top[i].right() < w.width());
    for (const Panel p : {Panel::Left, Panel::Right})
        for (QWidget *c : w.panel(p)->findChildren<QWidget *>())
            if (c->isVisible() && c->focusPolicy() != Qt::NoFocus) {
                const QPoint at = c->mapTo(w.panel(p), QPoint());
                if (at.y() >= 0 && (at.x() < 0 || at.x() + c->width() > w.panel(p)->width())) std::printf("за краем панели: %s «%s», x %d, ширина %d, панель %d\n", c->metaObject()->className(), qPrintable(c->accessibleName()), at.x(), c->width(), w.panel(p)->width());
                CHECK(QRect(0, 0, w.panel(p)->width(), 9999).contains(QRect(c->mapTo(w.panel(p), QPoint()), QSize(c->width(), 1))) || at.y() < 0);
            }
    QList<QRect> strip;
    for (QWidget *c : w.timeline()->strip()->findChildren<QWidget *>(Qt::FindDirectChildrenOnly))
        if (c->isVisible() && c->focusPolicy() != Qt::NoFocus) strip << c->geometry();
    for (int i = 0; i < strip.size(); ++i)
        for (int j = 0; j < i; ++j) CHECK(!strip[i].intersects(strip[j]));
}

static void sizes(MainWindow &w) {
    const QSize a = w.screen()->availableGeometry().size();
    for (const QSize s : {QSize(1200, 700), QSize(1280, 672), QSize(1366, 768), QSize(1920, 1040)}) {
        if (s.width() > a.width() + 20 || s.height() > a.height() + 20) continue;
        size(w, s.width(), s.height());
        for (int i = 0; i < kPanels; ++i) CHECK(inWindow(w, w.panel(Panel(i))) == expected(w, Panel(i)));
        for (const Tab t : {Tab::Subs, Tab::Decor}) { w.setTab(t); QTest::qWait(30); tidy(w); }
        w.setTab(Tab::Subs);
        save(w, qPrintable(QString("size%1").arg(s.width())));
    }
    ShowWindow(w.hwnd(), SW_MAXIMIZE);
    QTest::qWait(100);
    tidy(w);
    save(w, "max");
    size(w, usual(w).width(), usual(w).height());
}

static void frame(MainWindow &w) {
    CHECK(w.isMaximizedNow());  // первый запуск — развёрнуто
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(MonitorFromWindow(w.hwnd(), MONITOR_DEFAULTTONEAREST), &mi);
    POINT o{};
    RECT c;
    ClientToScreen(w.hwnd(), &o);
    GetClientRect(w.hwnd(), &c);
    // Содержимое развёрнутого окна — ровно рабочая область, ничего не срезано
    CHECK(o.x == mi.rcWork.left && o.y == mi.rcWork.top && o.x + c.right == mi.rcWork.right);
    CHECK(std::abs(o.y + c.bottom - mi.rcWork.bottom) <= 2);
    CHECK(w.size() == QSize(int(std::lround(c.right / w.devicePixelRatioF())), int(std::lround(c.bottom / w.devicePixelRatioF()))));
    CHECK(hit(w, w.width() - 60, 10) == HTMAXBUTTON && hit(w, w.width() - 10, 1) == HTCLOSE);
    CHECK(hit(w, 20, 20) == HTCLIENT);

    ncClick(w, HTMAXBUTTON);
    CHECK(!w.isMaximizedNow());
    const QSize u = usual(w);
    size(w, u.width(), u.height());
    // На крупном масштабе наименьшее окно больше просимого
    if (u.width() == 1366) CHECK(qAbs(w.width() - u.width()) <= 1 && qAbs(w.height() - u.height()) <= 1);
    CHECK(hit(w, w.width() - 22, 20) == HTCLOSE && hit(w, w.width() - 66, 20) == HTMAXBUTTON && hit(w, w.width() - 110, 20) == HTMINBUTTON);
    if (w.width() >= 1199) CHECK(hit(w, w.menuButton(3)->geometry().right() + 12, 20) == HTCAPTION);
    CHECK(hit(w, 300, 1) == HTTOP && hit(w, 2, 1) == HTTOPLEFT);
    CHECK(hit(w, w.width() / 2, 20) == HTCLIENT && hit(w, 600, 300) == HTCLIENT);
    CHECK(GetWindowLongPtrW(w.hwnd(), GWL_STYLE) & WS_THICKFRAME);  // без этого нет прилипания
    CHECK(GetWindowLongPtrW(w.hwnd(), GWL_STYLE) & WS_MAXIMIZEBOX);
    size(w, 300, 300);
    const QSize a = w.screen()->availableGeometry().size();
    CHECK(w.width() >= qMin(1199, a.width() - 20) && w.height() >= qMin(699, a.height() - 20));
    size(w, u.width(), u.height());
}

// Клавиша идёт через очередь Windows: в тесноте — дольше обычной паузы
template <class F> static bool came(F f) {
    QElapsedTimer t;
    t.start();
    while (!f()) { if (t.elapsed() > 3000) return false; QTest::qWait(5); }
    QTest::qWait(20);
    return true;
}

static void layoutAndTabs(MainWindow &w) {
    if (w.size() == QSize(1366, 768)) {
        CHECK(inWindow(w, w.panel(Panel::Preview)) == QRect(310, 40, 746, 423));
        CHECK(inWindow(w, w.panel(Panel::Timeline)) == QRect(0, 471, 1366, 275));
        CHECK(w.hintBar()->geometry() == QRect(0, 746, 1366, 22));
    }
    const char *names[] = {"subs", "clean", "decor", "sound"};
    for (int i = kTabs - 1; i >= 0; --i) {              // скорость меряет часть --player: она идёт одна
        QTest::mousePress(w.tabButton(i), Qt::LeftButton);
        w.repaint();
        QCoreApplication::processEvents();
        QTest::mouseRelease(w.tabButton(i), Qt::LeftButton);
        CHECK(w.tab() == Tab(i) && w.hintBar()->shown() == tabHint(Tab(i)));
        save(w, names[i]);
    }
}

static void menus(MainWindow &w) {
    const char *names[] = {"menu_file", "menu_edit", "menu_view", "menu_help"};
    for (int i = 0; i < 4; ++i) {
        Menu *m = w.buildMenu(i);
        m->popupAt(w.mapToGlobal(QPoint(8 + i * 57, 38)));
        QTest::qWait(20);
        save(*m, names[i]);
        if (i == 2) {  // «Панели»
            for (int k = 0; k < m->items().size(); ++k) if (m->items()[k].sub) { m->setCurrent(k, true); break; }
            QTest::qWait(20);
            CHECK(m->subMenu() && m->subMenu()->isVisible() && m->subMenu()->items().size() == 5);
            if (m->subMenu()) {
                save(*m->subMenu(), "menu_panels");
                m->subMenu()->trigger(0);  // «Левая панель»
                QTest::qWait(30);
                CHECK(w.hiddenPanel(Panel::Left));
                w.commands().trigger("panel.left");
                CHECK(!w.hiddenPanel(Panel::Left));
            }
        }
        QTest::qWait(10);
        delete w.findChild<Menu *>();
    }
    // Неготовое — серое, готовое работает
    int ready = 0;
    for (const Command &c : w.commands().all()) {
        const MenuItem m = w.commands().item(c.id);
        CHECK(!m.text.isEmpty() && (!m.enabled || c.run || c.sub));
        ready += m.enabled;
        for (const Command &d : w.commands().all())
            for (const core::Key &k : d.keys) CHECK(&d == &c || !c.keys.contains(k));  // одна клавиша — одно действие
    }
    CHECK(ready == 31);   // маркеру и отрезку нужен ролик
    key(w.hwnd(), VK_F10);
    CHECK(w.openedMenu() && w.openedMenu()->isVisible());
    if (w.openedMenu()) {
        const QPoint b = w.menuButton(0)->mapToGlobal(QPoint());
        CHECK(w.openedMenu()->geometry().top() + 24 == b.y() - 6 + 38);
        QPointer<Menu> first = w.openedMenu();
        QTest::keyClick(first, Qt::Key_Right);
        QTest::qWait(30);
        CHECK(!first && w.openedMenu() && w.menuButton(1)->isEnabled());
        if (w.openedMenu()) QTest::keyClick(w.openedMenu(), Qt::Key_Escape);
        QTest::qWait(30);
        CHECK(!w.openedMenu());
    }
}

static void panels(MainWindow &w) {
    for (int i = 0; i < kPanels; ++i) {
        const Panel p = Panel(i);
        const QRect before = inWindow(w, w.panel(p));
        CHECK(w.home(p) == (p == Panel::Preview ? before.adjusted(-10, 0, 10, 8) : before));
        const QPoint top_ = w.panel(p)->mapToGlobal(QPoint(before.width() / 2, 2));
        if (w.panelTopAt(top_) != i) std::printf("   панель %d, а под мышью %d, %s\n", i, w.panelTopAt(top_), QApplication::widgetAt(top_) ? QApplication::widgetAt(top_)->metaObject()->className() : "ничего");
        CHECK(w.panelTopAt(top_) == i);
        CHECK(w.panelTopAt(w.panel(p)->mapToGlobal(QPoint(before.width() / 2, 60))) == -1);
        w.detach(p);
        QTest::qWait(60);
        CHECK(w.floating(p) && w.panelWindow(p) && w.panelWindow(p)->isVisible());
        if (!w.panelWindow(p)) continue;
        PanelWindow &f = *w.panelWindow(p);
        CHECK(w.panel(p)->window() == &f && w.panel(p)->isVisible());
        CHECK(qAbs(w.panel(p)->width() - before.width()) <= 1 && qAbs(w.panel(p)->height() - before.height()) <= 1);
        CHECK(hit(f, 100, 15) == HTCAPTION && hit(f, f.width() - 10, 15) == HTCLOSE);
        save(f, qPrintable(QString("float%1").arg(i)));
        save(w, qPrintable(QString("without%1").arg(i)));
        CHECK(w.home(p) == (p == Panel::Preview ? before.adjusted(-10, 0, 10, 8) : before));
        ncClick(f, HTCLOSE);  // крестик возвращает на место
        CHECK(!w.floating(p) && inWindow(w, w.panel(p)) == before && w.panel(p)->isVisible());
        w.setPanelVisible(p, false);
        CHECK(!w.panel(p)->isVisible() && w.hiddenPanel(p));
        w.setPanelVisible(p, true);
        CHECK(inWindow(w, w.panel(p)) == before);
    }
    w.detach(Panel::Preview);
    w.detach(Panel::Timeline);
    QTest::qWait(60);
    save(w, "both_away");
    // Клавиши работают и в окне панели: F — полный экран просмотра в его окне
    key(w.panelWindow(Panel::Preview)->hwnd(), 'F');
    came([&] { return w.previewFull(); });
    CHECK(w.previewFull() && w.panelWindow(Panel::Preview)->isFullScreenNow() && !w.isFullScreenNow());
    CHECK(w.preview()->size() == w.panelWindow(Panel::Preview)->size());
    key(w.panelWindow(Panel::Preview)->hwnd(), VK_ESCAPE);
    CHECK(came([&] { return !w.previewFull(); }));
    w.commands().trigger("panels.back");
    QTest::qWait(60);
    CHECK(!w.floating(Panel::Preview) && !w.floating(Panel::Timeline));
    CHECK(inWindow(w, w.preview()) == expected(w, Panel::Preview));
}

static void fullScreen(MainWindow &w) {
    for (const bool max : {false, true}) {
        if (max) { ShowWindow(w.hwnd(), SW_MAXIMIZE); QTest::qWait(100); }
        RECT a, b, s;
        GetWindowRect(w.hwnd(), &a);
        for (int i = 0; i < 3; ++i) {
            key(w.hwnd(), i == 1 ? VK_F11 : 'F');
            came([&] { return w.previewFull(); });
            MONITORINFO mi{sizeof mi};
            GetMonitorInfoW(MonitorFromWindow(w.hwnd(), MONITOR_DEFAULTTONEAREST), &mi);
            GetWindowRect(w.hwnd(), &s);
            CHECK(w.previewFull() && EqualRect(&s, &mi.rcMonitor));
            RECT v;
            GetWindowRect(HWND(w.preview()->winId()), &v);
            CHECK(EqualRect(&v, &mi.rcMonitor));
            CHECK(!w.hintBar()->isVisible());
            for (const QWidget *t : QApplication::topLevelWidgets())  // подсказка — посередине экрана
                if (t->isVisible() && t->height() == 38) CHECK(qAbs(t->geometry().center().x() - w.screen()->geometry().center().x()) <= 1);
            key(w.hwnd(), i ? 'F' : VK_ESCAPE);
            came([&] { return !w.previewFull(); });
            GetWindowRect(w.hwnd(), &b);
            CHECK(!w.previewFull() && EqualRect(&a, &b) && w.isMaximizedNow() == max);
            CHECK(w.hintBar()->isVisible() && w.panel(Panel::Left)->isVisible());
        }
    }
    ShowWindow(w.hwnd(), SW_RESTORE);
    QTest::qWait(100);
}

static void messages(MainWindow &w) {
    Messages &m = w.messages();
    CHECK(!w.hintBar()->bell()->isVisible());
    int undone = 0;
    const int a = m.show(core::MessageKind::Done, "Ролик готов", "интервью_рус.mp4", {{"Открыть", [&] { ++undone; }, {}}, {"Показать в папке", [] {}, {}}});
    m.show(core::MessageKind::Error, "Нет связи с сервером", "Проверьте интернет и попробуйте ещё раз.");
    m.show(core::MessageKind::Info, "Есть новая версия");
    QTest::qWait(30);
    CHECK(m.toastWindows().size() == 3 && w.hintBar()->bell()->isVisible());
    const double corner = w.mapToGlobal(QPoint(w.width() - 16, w.height() - 36)).y();
    int bottom = 0;
    for (QWidget *t : m.toastWindows()) {
        CHECK(t->isVisible() && !t->isActiveWindow());  // плашка не забирает клавиатуру
        bottom = qMax(bottom, t->geometry().bottom() + 1 - 24);
    }
    CHECK(qAbs(bottom - corner) <= 1);
    int n = 0;
    for (QWidget *t : m.toastWindows()) save(*t, qPrintable(QString("toast%1").arg(n++)));
    for (auto *b : m.toastWindows().first()->findChildren<QAbstractButton *>()) if (b->text() == "Открыть") { QTest::mouseClick(b, Qt::LeftButton); break; }
    QTest::qWait(30);
    CHECK(undone == 1 && m.toastWindows().size() == 2);
    Q_UNUSED(a);
    CHECK(m.center().unreadErrors() == 1);
    save(*w.hintBar(), "hintbar");
    m.openBell(w.hintBar()->bell());
    QTest::qWait(30);
    CHECK(m.bellWindow() && m.center().unreadErrors() == 0);
    if (m.bellWindow()) { save(*m.bellWindow(), "bell"); m.bellWindow()->close(); }
    w.hintBar()->flash("Скопировано клипов: 3", 100);
    CHECK(w.hintBar()->shown() == "Скопировано клипов: 3");
    QTest::qWait(150);
    CHECK(w.hintBar()->shown() == tabHint(w.tab()));
}

// ---------------------------------------------------------------- только на экране: настоящая мышь

struct ForeignWindow {};  // поверх оказалось чужое окно — останавливаемся, ничего в нём не нажимая

static QPoint pixels(QWidget &w, const QPoint &p) {
    const double k = w.devicePixelRatioF();
    const QPoint l = w.mapTo(w.window(), p);
    POINT o{LONG((l.x() + .5) * k), LONG((l.y() + .5) * k)};
    ClientToScreen(HWND(w.window()->winId()), &o);
    return {o.x, o.y};
}

static void mouse(DWORD flags) {
    if (flags != MOUSEEVENTF_LEFTUP) {
        POINT p;
        GetCursorPos(&p);
        DWORD pid = 0;
        GetWindowThreadProcessId(WindowFromPoint(p), &pid);
        if (pid != GetCurrentProcessId()) throw ForeignWindow();
    }
    INPUT i{};
    i.type = INPUT_MOUSE;
    i.mi.dwFlags = flags;
    SendInput(1, &i, sizeof i);
    QTest::qWait(30);
}

static void glide(const QPoint &to, int steps = 12) {
    POINT a;
    GetCursorPos(&a);
    for (int i = 1; i <= steps; ++i) { SetCursorPos(a.x + (to.x() - a.x) * i / steps, a.y + (to.y() - a.y) * i / steps); QTest::qWait(12); }
}

static void screenShot(MainWindow &w, const char *name) {  // только место нашего окна
    if (shots.isEmpty()) return;
    const QRect r(w.mapToGlobal(QPoint()), w.size());
    const QPoint o = w.screen()->geometry().topLeft();
    w.screen()->grabWindow(0, r.x() - o.x(), r.y() - o.y(), r.width(), r.height()).save(shots + "/screen_" + name + ".png");
}

static void withMouse(MainWindow &w) {
    size(w, 1366, 768);
    SetWindowPos(w.hwnd(), HWND_TOPMOST, 60, 20, 0, 0, SWP_NOSIZE);
    QTest::qWait(400);
    if (GetForegroundWindow() != w.hwnd()) throw ForeignWindow();  // впереди игра или другая программа
    screenShot(w, "main");
    // Меню: щелчок, переход наведением, закрытие
    glide(pixels(*w.menuButton(0), {15, 14}));
    mouse(MOUSEEVENTF_LEFTDOWN);
    mouse(MOUSEEVENTF_LEFTUP);
    CHECK(w.openedMenu());
    screenShot(w, "menu");
    glide(pixels(*w.menuButton(2), {15, 14}));
    QTest::qWait(60);
    CHECK(w.openedMenu() && w.openedMenu()->items().size() == 8);
    screenShot(w, "menu_view");
    if (w.openedMenu()) w.openedMenu()->close();
    // Вкладка щелчком
    glide(pixels(*w.tabButton(3), {20, 20}));
    mouse(MOUSEEVENTF_LEFTDOWN);
    mouse(MOUSEEVENTF_LEFTUP);
    CHECK(w.tab() == Tab::Sound);
    w.setTab(Tab::Subs);
    // Подсказка
    glide(pixels(*w.timeline()->strip()->fullButton(), {14, 14}));
    QTest::qWait(800);
    CHECK(Tooltips::shown() != nullptr);
    screenShot(w, "tooltip");
    // Над «Развернуть» Windows 11 показывает раскладки
    glide(pixels(*w.maxButton(), {22, 20}));
    QTest::qWait(1200);
    screenShot(w, "snap");
    glide(pixels(w, {683, 250}));
    QTest::qWait(400);
    // Полоска отрыва у каждой панели; отрыв, отмена, возврат
    for (int i = 0; i < kPanels; ++i) {
        const Panel p = Panel(i);
        QWidget &c = *w.panel(p);
        glide(pixels(c, {c.width() / 2, 60}));
        glide(pixels(c, {c.width() / 2, 2}));
        if (QGuiApplication::applicationState() != Qt::ApplicationActive) throw ForeignWindow();
        CHECK(!w.grip()->isVisible());  // не раньше 0,3 с
        QTest::qWait(500);
        CHECK(w.grip()->isVisible());
        if (!w.grip()->isVisible()) continue;
        if (i == 2) screenShot(w, "grip");
        glide(pixels(*w.grip(), {24, 3}));
        const QPoint from = pixels(*w.grip(), {24, 3});
        mouse(MOUSEEVENTF_LEFTDOWN);
        glide(from + QPoint(60, 60));
        CHECK(w.ghost()->isVisible());
        if (i == 0) screenShot(w, "drag");
        key(w.hwnd(), VK_ESCAPE);  // Esc отменяет
        CHECK(!w.ghost()->isVisible() && !w.floating(p));
        mouse(MOUSEEVENTF_LEFTUP);
        CHECK(!w.floating(p));
        glide(pixels(c, {c.width() / 2, 60}));
        glide(pixels(c, {c.width() / 2, 2}));
        QTest::qWait(500);
        if (!w.grip()->isVisible()) { CHECK(!"полоска не появилась снова"); continue; }
        glide(pixels(*w.grip(), {24, 3}));
        mouse(MOUSEEVENTF_LEFTDOWN);
        // Отпустить вне прежнего места
        const QRect home = w.home(p);
        const QPoint target = i == 3 ? QPoint(683, 200) : i == 2 ? QPoint(700, home.bottom() + 150) : QPoint(683, 300);
        glide(pixels(w, target), 25);
        mouse(MOUSEEVENTF_LEFTUP);
        QTest::qWait(250);
        CHECK(w.floating(p) && w.panelWindow(p)->isVisible());
        if (!w.floating(p)) continue;
        SetWindowPos(w.panelWindow(p)->hwnd(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE);
        QTest::qWait(100);
        screenShot(w, qPrintable(QString("float%1").arg(i)));
        // Окно за заголовок — над прежнее место: синяя рамка, отпустили — вернулось
        glide(pixels(*w.panelWindow(p), {60, 15}));
        const QPoint back = pixels(w, home.center());
        // Windows сама ведёт окно и держит наш поток, поэтому мышь двигает другой поток
        POINT at;
        GetCursorPos(&at);
        DWORD pid = 0;
        GetWindowThreadProcessId(WindowFromPoint(at), &pid);
        if (pid != GetCurrentProcessId()) throw ForeignWindow();
        std::thread mover([back] {
            INPUT press{};
            press.type = INPUT_MOUSE;
            press.mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
            SendInput(1, &press, sizeof press);
            Sleep(50);
            POINT a;
            GetCursorPos(&a);
            for (int k = 1; k <= 30; ++k) { SetCursorPos(a.x + (back.x() - a.x) * k / 30, a.y + (back.y() - a.y) * k / 30); Sleep(15); }
            Sleep(150);
            INPUT up{};
            up.type = INPUT_MOUSE;
            up.mi.dwFlags = MOUSEEVENTF_LEFTUP;
            SendInput(1, &up, sizeof up);
        });
        QTest::qWait(1000);
        mover.join();
        QTest::qWait(150);
        CHECK(!w.floating(p) && !w.ghost()->isVisible());
        if (w.floating(p)) w.dock(p);
    }
    // Граница видео и таймлайна мышью, двойной щелчок возвращает
    const int before = w.panel(Panel::Timeline)->height();
    glide(pixels(w, {683, w.panel(Panel::Timeline)->y() + 2}));
    mouse(MOUSEEVENTF_LEFTDOWN);
    glide(pixels(w, {683, w.panel(Panel::Timeline)->y() - 60}));
    mouse(MOUSEEVENTF_LEFTUP);
    CHECK(w.panel(Panel::Timeline)->height() > before + 40);
    w.resetPanels();
    CHECK(w.panel(Panel::Timeline)->height() == before);
    // Полный экран
    key(w.hwnd(), 'F');
    QTest::qWait(200);
    screenShot(w, "full");
    key(w.hwnd(), VK_ESCAPE);
    // Плашки
    w.messages().show(core::MessageKind::Info, "Есть новая версия", {}, {{"Что нового", [] {}, {}}, {"Перезапустить", [] {}, {}}});
    w.messages().show(core::MessageKind::Error, "Нет связи с сервером", "Проверьте интернет и попробуйте ещё раз.");
    QTest::qWait(200);
    screenShot(w, "toasts");
    SetWindowPos(w.hwnd(), HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE);
    ShowWindow(w.hwnd(), SW_MAXIMIZE);
    QTest::qWait(300);
    screenShot(w, "max");
}

static int onScreen(int argc, char **argv) {
    QApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
    QApplication app(argc, argv);
    if (argc > 2) { shots = QString::fromLocal8Bit(argv[2]); QDir().mkpath(shots); }
    QTranslator tr;
    CHECK(prepareApp(app, tr));
    app.setQuitOnLastWindowClosed(false);
    engine::Engine engine;
    engine.setFont(theme::fontFiles());
    QTemporaryDir dir;
    Settings s(dir.path());
    MainWindow w(engine, s, s.path() + "-data");
    w.open();
    QTest::qWait(500);
    begin(w);
    POINT was;
    GetCursorPos(&was);
    try { withMouse(w); }
    catch (ForeignWindow) { mouse(MOUSEEVENTF_LEFTUP); CHECK(!"поверх оказалось чужое окно, проверка остановлена"); }
    SetCursorPos(was.x, was.y);
    finish(w);
    std::printf("На экране: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}

// Настоящая программа: первый показ, вторая копия, память
static void program(const QString &folder) {
    const QString exe = QCoreApplication::applicationDirPath() + "/LasSubbik2.exe";
    auto start = [&](PROCESS_INFORMATION &pi) {
        std::wstring cmd = QString("\"%1\" --data \"%2\"").arg(QDir::toNativeSeparators(exe), QDir::toNativeSeparators(folder)).toStdWString();
        STARTUPINFOW si{sizeof si};
        return CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi) != 0;
    };
    struct Find { DWORD pid; HWND h; };
    auto window = [](DWORD pid) {
        Find f{pid, nullptr};
        EnumWindows([](HWND h, LPARAM p) -> BOOL {
            auto *d = reinterpret_cast<Find *>(p);
            DWORD id = 0;
            GetWindowThreadProcessId(h, &id);
            wchar_t t[64]{};
            GetWindowTextW(h, t, 64);
            if (id == d->pid && IsWindowVisible(h) && !std::wcscmp(t, L"LasSubbik 2")) d->h = h;
            return !d->h;
        }, LPARAM(&f));
        return f.h;
    };
    PROCESS_INFORMATION a{}, b{};
    QElapsedTimer t;
    t.start();
    if (!start(a)) { CHECK(!"программа не запустилась"); return; }
    HWND h = nullptr;
    while (!h && t.elapsed() < 10000) { h = window(a.dwProcessId); Sleep(5); }
    std::printf("Окно появилось через %lld мс\n", t.elapsed());
    CHECK(h && t.elapsed() < 1000);
    if (h) {
        Sleep(300);
        ShowWindow(h, SW_MINIMIZE);
        Sleep(300);
        CHECK(IsIconic(h));
        t.restart();
        CHECK(start(b));
        CHECK(WaitForSingleObject(b.hProcess, 8000) == WAIT_OBJECT_0);
        std::printf("Вторая копия показала первую и закрылась за %lld мс\n", t.elapsed());
        Sleep(300);
        CHECK(!IsIconic(h) && IsZoomed(h));
        PostMessageW(h, WM_CLOSE, 0, 0);
        CHECK(WaitForSingleObject(a.hProcess, 5000) == WAIT_OBJECT_0);
        DWORD code = 1;
        GetExitCodeProcess(a.hProcess, &code);
        CHECK(code == 0);
    }
    if (WaitForSingleObject(a.hProcess, 0) != WAIT_OBJECT_0) TerminateProcess(a.hProcess, 1);
}

// ---------------------------------------------------------------- проекты

static bool until(const std::function<bool()> &f, int ms = 5000) { return QTest::qWaitFor(f, ms); }
static void click(QWidget *w) { CHECK(w && w->isVisible()); if (w) QTest::mouseClick(w, Qt::LeftButton); QTest::qWait(40); }

static void projects() {
    QTemporaryDir dir;
    const QString set = dir.path() + "/settings", data = dir.path() + "/data", files = dir.path() + "/Проекты";
    QDir().mkpath(files);
    const QString one = files + "/интервью.lsub";
    engine::Engine engine;
    const auto put = [&](MainWindow &w, int side) { core::Project p = w.workspace().project(); auto s = *p.settings(); s.width = side; p.put(s); w.workspace().edit(p, "Размер кадра проекта"); };
    const auto wide = [](MainWindow &w) { return w.workspace().project().settings()->width; };
    const auto place = [&](MainWindow &w) {
        w.workspace().pickSave = [one](const QString &) { return one; };
        w.workspace().pickOpen = [one] { return one; };
        w.open();
        QTest::qWait(200);
        size(w, usual(w).width(), usual(w).height());
    };
    {
        Settings s(set);
        MainWindow w(engine, s, data);
        place(w);
        CHECK(!w.editing() && w.startScreen()->isVisible() && !w.tabButton(0)->isVisible() && !w.preview()->isVisible() && !w.hintBar()->isVisible());
        CHECK(w.startScreen()->cards().isEmpty() && w.workspace().firstTime());
        CHECK(hit(w, w.width() / 2, 20) == HTCAPTION);                // вкладок нет — окно за это место тянется
        for (const char *id : {"save", "undo", "redo", "new", "history", "full", "recent", "panels"}) CHECK(!w.commands().item(id).enabled);
        save(w, "start_first");

        // Первая правка — из настроек проекта
        w.commands().trigger("project.settings");
        QTest::qWait(60);
        SettingsWindow *sw = w.settingsWindow();
        CHECK(sw && sw->isVisible() && sw->sizeBox()->current() == 0 && sw->fpsBox()->currentText() == "30");
        if (!sw) return;
        sw->fpsBox()->setCurrent(4);
        CHECK(w.editing() && w.workspace().project().settings()->fpsNum == 30000 && w.workspace().project().settings()->fpsDen == 1001);
        sw->sizeBox()->setCurrent(5);                                  // «Свой…»
        CHECK(sw->widthField()->isVisible() && w.workspace().session().doc.state().steps.size() == 1);
        sw->widthField()->setValue(1001);
        CHECK(wide(w) == 1000 && sw->widthField()->value() == 1000 && SettingsWindow::evenSide(3) == 16 && SettingsWindow::evenSide(99999) == 8192);
        save(*sw, "settings_own");
        sw->sizeBox()->setCurrent(2);
        CHECK(!sw->widthField()->isVisible() && wide(w) == 1080 && w.workspace().project().settings()->height == 1920);
        sw->sizeBox()->setCurrent(0);
        save(*sw, "settings");
        QTest::keyClick(sw->sizeBox(), Qt::Key_Space);
        QTest::qWait(40);
        if (auto *list = sw->sizeBox()->findChild<Menu *>()) { save(*list, "settings_list"); list->close(); QTest::qWait(40); }
        else CHECK(!"список размеров не открылся");
        QTest::keyClick(sw, Qt::Key_Escape);
        QTest::qWait(30);
        CHECK(!w.settingsWindow());
        const auto *scene = std::get_if<engine::PreviewScene>(&w.preview()->scene());
        CHECK(scene && scene->frameW == 1920);
        CHECK(w.projectText() == "Новый проект" && w.unsavedDot() && w.undoButton()->isEnabled() && !w.redoButton()->isEnabled());

        // Отмена клавишей и «История»
        const int steps = int(w.workspace().session().doc.state().steps.size());
        CHECK(steps == 4);
        key(w.hwnd(), 'Z');
        CHECK(w.workspace().session().doc.state().pos == 4);          // без Ctrl не отменяет
        w.commands().trigger("undo");
        CHECK(wide(w) == 1080 && w.redoButton()->isEnabled());
        w.commands().trigger("history");
        QTest::qWait(60);
        HistoryWindow *h = w.history();
        CHECK(h && h->isVisible() && h->rows() == 5);
        if (h) {
            save(*h, "history");
            QTest::mouseClick(h, Qt::LeftButton, {}, h->rowRect(1).center());
            CHECK(w.workspace().session().doc.state().pos == 1 && wide(w) == 1920);
            QTest::mouseClick(h, Qt::LeftButton, {}, h->rowRect(4).center());
            CHECK(!w.workspace().session().doc.canRedo());
            QTest::keyClick(h, Qt::Key_Up);
            CHECK(w.workspace().session().doc.state().pos == 3);
            w.commands().trigger("redo");
            for (int i = 0; i < 30; ++i) put(w, 2000 + i * 2);        // длинный список прокручен к нынешнему шагу
            CHECK(h->rowAt(h->rowRect(34).center()) == 34 && h->rowAt(h->rowRect(1).center()) == -1);
            save(*h, "history_long");
        }
        w.commands().trigger("panel.history");
        QTest::qWait(30);
        CHECK(!w.history());

        // Первое сохранение
        w.commands().trigger("save");
        CHECK(until([&] { return !w.unsavedDot(); }) && w.projectText() == "интервью" && QFile::exists(one) && w.windowTitle().startsWith("интервью"));
        save(w, "saved");
        w.close();
        QTest::qWait(50);
        CHECK(w.isVisible() && !w.editing() && !w.workspace().question() && w.startScreen()->cards().size() == 1 && !w.workspace().firstTime());
        CHECK(!QFile::exists(one + "-lock") && !QFile::exists(one + "-recovery"));
        // Щелчок по карточке: всё вернулось вместе с историей
        w.setTab(Tab::Sound);
        click(w.startScreen()->cards()[0]);
        CHECK(until([&] { return w.editing(); }) && wide(w) == 2058 && w.workspace().session().doc.state().steps.size() == 34 && !w.unsavedDot());
        CHECK(w.tab() == Tab::Subs);                                   // где остановились
        w.commands().trigger("undo");
        CHECK(w.unsavedDot() && wide(w) == 2056);
        w.commands().trigger("redo");
        CHECK(!w.unsavedDot());                                       // вернулись к сохранённому

        // Вопрос при закрытии
        put(w, 640);
        w.close();
        QTest::qWait(50);
        Question *q = w.workspace().question();
        CHECK(q && q->isVisible() && !IsWindowEnabled(w.hwnd()));
        if (q) { save(*q, "ask_save"); QTest::keyClick(q, Qt::Key_Escape); QTest::qWait(40); }
        CHECK(w.editing() && wide(w) == 640 && IsWindowEnabled(w.hwnd()));
        w.commands().trigger("new");
        QTest::qWait(40);
        answer(w, 0);                                                 // «Не сохранять»
        CHECK(!w.editing());
        w.commands().trigger("open");
        CHECK(until([&] { return w.editing(); }) && wide(w) == 2058);
        put(w, 642);
        w.close();
        QTest::qWait(50);
        if ((q = w.workspace().question())) { q->check()->click(); QTest::keyClick(q, Qt::Key_Return); }  // «Всегда» и Enter — сохранить
        CHECK(until([&] { return !w.editing(); }));
        QTest::qWait(60);
        for (auto *b : w.startScreen()->findChildren<QAbstractButton *>()) CHECK(w.focusWidget() != b);  // без лишней обводки
        w.commands().trigger("open");
        CHECK(until([&] { return w.editing(); }) && wide(w) == 642);
        put(w, 644);
        w.close();                                                    // теперь без вопроса
        CHECK(!w.workspace().question() && until([&] { return !w.editing(); }));
        s.set("saveSilently", false);

        // Сохраняется сам: правка — и через несколько секунд она в файле; закрыли раньше — тоже без вопроса
        Workspace::allowAutosave(true);
        w.commands().trigger("open");
        CHECK(until([&] { return w.editing(); }) && w.workspace().savesItself() && !w.unsavedDot());
        put(w, 646);
        CHECK(w.unsavedDot() && until([&] { return !w.unsavedDot(); }, 15000));
        CHECK(core::loadProject(one.toStdWString()).state.project.settings()->width == 646 && !w.workspace().question());
        w.commands().trigger("undo");
        CHECK(w.unsavedDot() && wide(w) == 644);
        s.set("autosave", "off");
        CHECK(!w.workspace().savesItself());
        w.close();
        QTest::qWait(50);
        CHECK(w.workspace().question() != nullptr);
        if (w.workspace().question()) { QTest::keyClick(w.workspace().question(), Qt::Key_Escape); QTest::qWait(40); }
        s.set("autosave", "now");
        w.close();
        CHECK(!w.workspace().question() && until([&] { return !w.editing(); }));
        CHECK(core::loadProject(one.toStdWString()).state.project.settings()->width == 644);
        Workspace::allowAutosave(false);
        s.remove("autosave");

        // Открыть нельзя: текущий проект остаётся
        w.workspace().open(one);
        CHECK(until([&] { return w.editing(); }) && wide(w) == 644);
        QFile f(files + "/чужой.lsub");
        CHECK(f.open(QIODevice::WriteOnly) && f.write("не проект") > 0);
        f.close();
        for (const QString &bad : {f.fileName(), files + "/нет.lsub"}) {
            w.workspace().open(bad);
            CHECK(until([&] { return w.workspace().question() != nullptr; }));
            save(*w.workspace().question(), "open_failed");
            answer(w, 0);
            CHECK(w.editing() && wide(w) == 644);
        }
        {   // Занят другой программой: только для чтения
            const QString two = files + "/второй.lsub";
            CHECK(QFile::copy(one, two));
            core::LockFile l;
            std::string who;
            CHECK(l.acquire(core::fs::path((two + "-lock").toStdWString()), who) == core::Error::None);
            w.workspace().open(two);
            CHECK(until([&] { return w.workspace().question() != nullptr; }));
            CHECK(w.workspace().question() && w.workspace().question()->title().startsWith("Это копия"));
            if (w.workspace().question()) save(*w.workspace().question(), "ask_copy");
            answer(w, 1);
            CHECK(until([&] { return w.workspace().question() != nullptr; }) && w.workspace().question()->title() == "Проект уже открыт");
            if (w.workspace().question()) save(*w.workspace().question(), "ask_lock");
            answer(w, 0);
            CHECK(until([&] { return w.workspace().session().readOnly(); }) && w.projectText() == "второй");
            CHECK(core::loadProject(two.toStdWString()).meta.project != core::loadProject(one.toStdWString()).meta.project);
            put(w, 700);
            w.workspace().pickSave = [&](const QString &) { return files + "/третий"; };
            w.commands().trigger("save");                             // спросит другое место, расширение допишет
            CHECK(until([&] { return w.projectText() == "третий"; }) && !w.workspace().session().readOnly() && QFile::exists(files + "/третий.lsub"));
        }
        // Запись не вышла: проект не сохранён, окно говорит почему и не закрывается
        put(w, 702);
        w.workspace().pickSave = [&](const QString &) { return files + "/нет папки/х.lsub"; };
        w.commands().trigger("save.as");
        CHECK(until([&] { return w.workspace().question() != nullptr; }) && w.unsavedDot());
        if (w.workspace().question()) save(*w.workspace().question(), "save_failed");
        answer(w, 0);
        CHECK(w.editing() && w.unsavedDot() && w.projectText() == "третий");
        // Перетащили проект в окно
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(files)});                    // папку берём: в ней могут быть кадры
        QDragEnterEvent no(QPointF(50, 50), Qt::CopyAction, &mime, Qt::LeftButton, {});
        no.ignore();
        QApplication::sendEvent(&w, &no);
        CHECK(no.isAccepted());
        QDragLeaveEvent away;
        QApplication::sendEvent(&w, &away);
        CHECK(w.workspace().question() == nullptr && w.projectText() == "третий");
        mime.setUrls({QUrl::fromLocalFile(one)});
        QDragEnterEvent in(QPointF(50, 50), Qt::CopyAction, &mime, Qt::LeftButton, {});
        in.ignore();
        QApplication::sendEvent(&w, &in);
        CHECK(in.isAccepted());
        QDropEvent drop(QPointF(50, 50), Qt::CopyAction, &mime, Qt::LeftButton, {});
        QApplication::sendEvent(&w, &drop);
        CHECK(until([&] { return w.workspace().question() != nullptr; }));
        answer(w, 2);                                                 // «Сохранить» прежний
        CHECK(until([&] { return w.projectText() == "интервью"; }) && core::loadProject((files + "/третий.lsub").toStdWString()).state.project.settings()->width == 702);

        put(w, 800);
        CHECK(w.workspace().session().drain(3000));
        // Окно исчезает без закрытия проекта — как при падении программы
    }
    {
        Settings s(set);
        QJsonArray more = s.value("recent").toArray();
        const QDateTime now = QDateTime::currentDateTime();
        const auto add = [&](const char *n, int days) { more << QJsonObject{{"path", files + "/" + n + ".lsub"}, {"time", double(now.addDays(-days).toMSecsSinceEpoch())}}; };
        add("обзор микрофона", 1);
        add("урок по монтажу", 5);
        add("старое интервью", 400);
        s.set("recent", more);
        MainWindow w(engine, s, data);
        place(w);
        CHECK(until([&] { return !w.workspace().work().isEmpty(); }) && w.workspace().work().size() == 1 && w.workspace().work()[0].name == "интервью");
        save(w, "start_restore");
        // Открыли сам файл — тот же вопрос; Esc ничего не меняет
        w.workspace().open(one);
        CHECK(until([&] { return w.workspace().question() != nullptr; }));
        if (Question *q = w.workspace().question()) { save(*q, "ask_restore"); QTest::keyClick(q, Qt::Key_Escape); QTest::qWait(40); }
        CHECK(!w.editing() && QFile::exists(one + "-recovery"));
        // Пропавший файл и карточка, убранная из списка
        const auto n = w.startScreen()->cards().size();
        CHECK(w.startScreen()->cards()[0]->toolTip() == QDir::toNativeSeparators(one));
        CHECK(n == 6 && w.startScreen()->cards()[n - 1]->project().missing);
        click(w.startScreen()->cards()[n - 1]);
        CHECK(!w.editing() && !w.messages().toastWindows().isEmpty());
        w.startScreen()->cards()[0]->removeButton()->click();
        QTest::qWait(40);
        CHECK(w.startScreen()->cards().size() == n - 1 && QFile::exists(one));
        const auto &shown = w.messages().center().visible();
        CHECK(!shown.empty() && !shown.back().m.actions.empty());
        CHECK(w.startScreen()->restoreButtons().size() == 1);
        click(w.startScreen()->restoreButtons().value(0));
        CHECK(until([&] { return w.editing(); }) && wide(w) == 800 && w.unsavedDot() && w.projectText() == "интервью");
        save(w, "restored");
        const auto reminds = [&] { for (const auto &t : w.messages().center().visible()) if (t.m.title == U"Проект восстановлен") return true; return false; };
        CHECK(reminds());
        w.commands().trigger("save");
        CHECK(until([&] { return !w.unsavedDot(); }) && !reminds());   // сохранён — напоминать не о чем
        put(w, 802);
        CHECK(w.workspace().session().drain(3000));
        w.commands().trigger("quit");                                 // «Выход» — сразу из программы, но с вопросом
        QTest::qWait(50);
        answer(w, 2);
        CHECK(until([&] { return !w.isVisible(); }) && core::loadProject(one.toStdWString()).state.project.settings()->width == 802);
        CHECK(!QFile::exists(one + "-recovery") && core::findPending(data.toStdWString()).empty());
    }
    {   // Проект, который не сохраняли: «Не нужно» убирает его совсем
        Settings s(set);
        { MainWindow w(engine, s, data); place(w); begin(w); CHECK(w.workspace().session().drain(3000)); }
        MainWindow w(engine, s, data);
        place(w);
        const bool one_ = until([&] { return w.workspace().work().size() == 1; });
        if (!one_) std::printf("[НЕТ] несохранённых %d, на диске %d, последняя ошибка Windows %u\n", int(w.workspace().work().size()), int(core::findPending(data.toStdWString()).size()), core::lastSystemError());
        CHECK(one_ && w.workspace().work().value(0).name == "Новый проект");
        click(w.startScreen()->discardButtons().value(0));
        for (QWidget *x : QApplication::topLevelWidgets()) if (auto *q = dynamic_cast<Question *>(x); q && q->isVisible()) { q->buttons()[1]->click(); break; }       // «Точно убрать?»
        QTest::qWait(60);
        CHECK(w.workspace().work().isEmpty() && core::findPending(data.toStdWString()).empty());
    }
}

// Замер времени, поэтому своей частью: она идёт одна
static void large() {
    QTemporaryDir dir;
    const QString files = dir.path() + "/Проекты";
    QDir().mkpath(files);
    engine::Engine engine;
    Settings s(dir.path() + "/settings");
    MainWindow w(engine, s, dir.path() + "/data");
    w.open();
    QTest::qWait(200);
    // Большой проект: окно не ждёт ни чтения, ни записи
    core::Project p;
    for (int i = 0; i < 30000; ++i) { core::Cue c; c.id = core::Id::make(); c.text = "Обычная длинная реплика из ролика " + std::to_string(i); c.start = i * core::kFlicks; p.put(c); }
    w.workspace().edit(p, "Импорт");
    const QString big = files + "/большой.lsub";
    w.workspace().pickSave = [&](const QString &) { return big; };
    QElapsedTimer beat;
    qint64 worst = 0;
    QTimer tick;
    tick.setTimerType(Qt::PreciseTimer);
    QObject::connect(&tick, &QTimer::timeout, [&] { worst = qMax(worst, beat.restart()); });
    beat.start();
    tick.start(1);
    w.commands().trigger("save");
    CHECK(until([&] { return !w.unsavedDot(); }, 20000));
    const qint64 atSave = std::exchange(worst, 0);
    w.close();
    CHECK(until([&] { return !w.editing(); }));
    // Чужая программа может занять процессор посреди замера: берём лучшую из трёх попыток
    qint64 opened = 1 << 30, least = 1 << 30;
    for (int i = 0; i < 3 && (i == 0 || least >= 100); ++i) {
        if (i) { w.close(); CHECK(until([&] { return !w.editing(); })); QTest::qWait(200); }
        worst = 0;
        QElapsedTimer t;
        t.start();
        w.workspace().open(big);
        CHECK(until([&] { return w.editing(); }, 20000));
        opened = qMin(opened, t.elapsed());
        QTest::qWait(50);
        least = qMin(least, worst);
    }
    worst = least;
    std::printf("30 000 реплик: открытие %lld мс; окно замирало не дольше чем на %lld мс при сохранении и %lld мс при открытии\n", opened, atSave, worst);
    const int most = qEnvironmentVariableIsSet("GITHUB_ACTIONS") ? 250 : 100;   // машина облака втрое медленнее, скорость проверяется на ПК
    CHECK(opened < 2000 && atSave < most && worst < most);
    finish(w);
}

void showCrashes() { traceCrashes(); }

static int inside(int argc, char **argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    qInstallMessageHandler([](QtMsgType, const QMessageLogContext &, const QString &m) { std::printf("Qt: %s\n", qPrintable(m)); });
    showCrashes();
    QApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
    QApplication app(argc, argv);
    if (argc > 2) { shots = QString::fromLocal8Bit(argv[2]); QDir().mkpath(shots); }
    QTranslator tr;
    CHECK(prepareApp(app, tr));
    app.setQuitOnLastWindowClosed(false);
    if (!std::strcmp(argv[1], "--projects")) {
        projects();
        std::printf("Проекты в окне: проверок %d, не прошло %d\n", total, failed);
        return failed ? 1 : 0;
    }
    if (!std::strcmp(argv[1], "--large")) {
        large();
        std::printf("Большой проект: проверок %d, не прошло %d\n", total, failed);
        return failed ? 1 : 0;
    }
    QTemporaryDir dir, dir2;
    engine::Engine engine;
    engine.setFont(theme::fontFiles());
    QRect floated;
    QSize lastSize;
    {
        Settings s(dir.path());
        MainWindow w(engine, s, s.path() + "-data");
        w.open();
        QTest::qWait(300);
        CHECK(w.isVisible() && !w.editing());
        begin(w);
        frame(w);
        layoutAndTabs(w);
        sizes(w);
        menus(w);
        panels(w);
        fullScreen(w);
        messages(w);
        // Оставить непривычный вид — он должен вернуться после перезапуска
        size(w, 1200, qMin(700, w.screen()->availableGeometry().height() - 20));
        lastSize = w.size();
        w.setTab(Tab::Sound);
        w.setPanelVisible(Panel::Left, false);
        w.detach(Panel::Timeline, QRect(200, 300, 900, 260));
        QTest::qWait(700);
        floated = w.panelWindow(Panel::Timeline)->geometry();
        CHECK(QFile::exists(s.path()));  // записалось само, без закрытия
        finish(w);
    }
    {
        Settings s(dir.path());
        MainWindow w(engine, s, s.path() + "-data");
        w.open();
        QTest::qWait(200);
        CHECK(!w.panelWindow(Panel::Timeline) || !w.panelWindow(Panel::Timeline)->isVisible());  // на стартовом экране панелей нет
        begin(w);
        QTest::qWait(100);
        CHECK(!w.isMaximizedNow() && w.size() == QSize(qMin(lastSize.width(), w.screen()->geometry().width()), lastSize.height()));
        CHECK(w.tab() == Tab::Sound && w.hiddenPanel(Panel::Left) && w.floating(Panel::Timeline));
        if (w.panelWindow(Panel::Timeline)) CHECK(w.panelWindow(Panel::Timeline)->isVisible() && w.panelWindow(Panel::Timeline)->geometry() == floated);
        w.commands().trigger("panels.back");
        QTest::qWait(50);
        CHECK(!w.hiddenPanel(Panel::Left) && !w.floating(Panel::Timeline));
        finish(w);
    }
    {
        // Окно на отключённом мониторе и испорченный файл
        Settings s(dir2.path());
        s.set("window", QJsonObject{{"x", 9000}, {"y", 9000}, {"w", 1500}, {"h", 900}, {"max", false}});
        s.set("panels", QJsonObject{{"left", QJsonObject{{"x", 9000}, {"y", 9000}, {"w", 400}, {"h", 500}, {"floating", true}}}});
        MainWindow w(engine, s, s.path() + "-data");
        w.open();
        QTest::qWait(100);
        CHECK(MonitorFromWindow(w.hwnd(), MONITOR_DEFAULTTONULL) && !w.floating(Panel::Left));
        w.close();
        QFile f(s.path());
        CHECK(f.open(QIODevice::WriteOnly));
        f.write("{сломано");
        f.close();
        Settings again(dir2.path());
        CHECK(again.start() == Settings::FromCopy && again.value("window").isObject() && QFile::exists(s.path() + ".bad"));
    }
    QTemporaryDir dir3;
    program(dir3.path());
    std::printf("Главное окно: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}


int reportsPart(int argc, char **argv);       // report_window_tests.cpp

int tasksPart(int argc, char **argv);         // task_window_tests.cpp
int settingsPart(int argc, char **argv);      // settings_window_tests.cpp
int updatesPart(int argc, char **argv);       // update_window_tests.cpp
int playerPart(int argc, char **argv);        // player_window_tests.cpp
int decorPart(int argc, char **argv);         // decor_window_tests.cpp
int cleanPart(int argc, char **argv);         // clean_window_tests.cpp
int spellPart(int argc, char **argv);         // spell_window_tests.cpp
int autosubsPart(int argc, char **argv);      // autosubs_window_tests.cpp
int loudPart(int argc, char **argv);
int readPart(int argc, char **argv);          // read_window_tests.cpp
int burnedPart(int argc, char **argv);        // burned_window_tests.cpp
int erasePart(int argc, char **argv);        // erase_window_tests.cpp
int followPart(int argc, char **argv);       // follow_window_tests.cpp
int walkPart(int argc, char **argv);         // walk_window_tests.cpp
int guidePart(int argc, char **argv);        // guide_window_tests.cpp
int betterPart(int argc, char **argv);       // better_window_tests.cpp
int splitPart(int argc, char **argv);        // split_window_tests.cpp
int placesPart(int argc, char **argv);       // places_window_tests.cpp
int renderPart(int argc, char **argv);        // render_window_tests.cpp
int longPart(int argc, char **argv);          // long_window_tests.cpp
int busyPart(int argc, char **argv);          // busy_window_tests.cpp

int main(int argc, char **argv) {
    SetConsoleOutputCP(CP_UTF8);
    qputenv("LASSUBBIK_REPORT_URL", "-");                        // ни одного отчёта настоящему боту
    Player::makeOutput = [] { return sound::silentOutput(); };   // ни звука из колонок
    if (argc > 1 && !std::strcmp(argv[1], "--player")) return playerPart(argc, argv);
    if (argc > 1 && !std::strcmp(argv[1], "--decor")) return decorPart(argc, argv);
    if (argc > 1 && !std::strcmp(argv[1], "--clean")) return cleanPart(argc, argv);
    if (argc > 1 && !std::strcmp(argv[1], "--spell")) return spellPart(argc, argv);
    if (argc > 1 && !std::strcmp(argv[1], "--speech")) return loudPart(argc, argv);
    if (argc > 1 && !std::strcmp(argv[1], "--autosubs")) return autosubsPart(argc, argv);
    if (argc > 1 && !std::strcmp(argv[1], "--read")) return readPart(argc, argv);
    if (argc > 1 && !std::strcmp(argv[1], "--burned")) return burnedPart(argc, argv);
    if (argc > 1 && !std::strcmp(argv[1], "--erase")) return erasePart(argc, argv);
    if (argc > 1 && !std::strcmp(argv[1], "--follow")) return followPart(argc, argv);
    if (argc > 1 && !std::strcmp(argv[1], "--split")) return splitPart(argc, argv);
    if (argc > 1 && !std::strcmp(argv[1], "--walk")) return walkPart(argc, argv);
    if (argc > 1 && !std::strcmp(argv[1], "--guide")) return guidePart(argc, argv);
    if (argc > 1 && !std::strcmp(argv[1], "--better")) return betterPart(argc, argv);
    if (argc > 1 && !std::strcmp(argv[1], "--places")) return placesPart(argc, argv);
    if (argc > 1 && !std::strcmp(argv[1], "--render")) return renderPart(argc, argv);
    if (argc > 1 && !std::strcmp(argv[1], "--long")) return longPart(argc, argv);
    if (argc > 1 && !std::strcmp(argv[1], "--busy")) return busyPart(argc, argv);
    if (argc > 1 && !std::strcmp(argv[1], "--reports")) return reportsPart(argc, argv);
    if (argc > 1 && !std::strcmp(argv[1], "--tasks")) return tasksPart(argc, argv);
    if (argc > 1 && !std::strcmp(argv[1], "--settings")) return settingsPart(argc, argv);
    if (argc > 1 && !std::strcmp(argv[1], "--updates")) return updatesPart(argc, argv);
    if (argc > 1 && !std::strcmp(argv[1], "--screen")) return onScreen(argc, argv);
    if (argc > 1 && (!std::strcmp(argv[1], "--inside") || !std::strcmp(argv[1], "--projects") || !std::strcmp(argv[1], "--large"))) return inside(argc, argv);
    // Свой рабочий стол: окна настоящие, но на экране их не видно. Части идут одновременно, каждая на своём.
    // На ПК — только один набор сразу: несколько уже дважды сбивали Дмитрию экран
    const HANDLE single = CreateMutexW(nullptr, TRUE, L"Local\\LasSubbik2.test.window");
    if (GetLastError() == ERROR_ALREADY_EXISTS && !qEnvironmentVariableIsSet("GITHUB_ACTIONS")) { std::printf("[НЕТ] тесты окон уже идут: второй набор сразу не запускаем\n"); if (single) CloseHandle(single); return 1; }
    std::optional<Awake> awake;                // только на время замеров
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    const char *const parts[] = {"--inside", "--projects", "--reports", "--settings", "--updates", "--decor", "--clean", "--spell", "--autosubs", "--read", "--burned", "--erase", "--follow", "--split", "--places", "--better", "--guide", "--walk", "--render", "--tasks", "--player", "--large", "--long", "--busy"};       // --long и --busy — только по просьбе: LAS_PART=--long
    constexpr int kParts = int(std::size(parts)), kTogether = kParts - 4;   // последние четыре меряют время: идут после остальных, каждая одна
    HANDLE run[kParts]{};
    HDESK desks[kParts]{};
    for (HANDLE h : {GetStdHandle(STD_OUTPUT_HANDLE), GetStdHandle(STD_ERROR_HANDLE)}) SetHandleInformation(h, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    const QByteArray only = qgetenv("LAS_PART");
    if (!only.isEmpty() && std::none_of(std::begin(parts), std::end(parts), [&](const char *x) { return only == x; })) { std::printf("[НЕТ] нет такой части: %s\n", only.constData()); return 1; }
    std::fflush(stdout);
    // Сразу — по одной на три ядра: иначе в облаке, где их четыре, замеры меряют тесноту
    const int limit = qMax(2, int(std::thread::hardware_concurrency()) / 3);
    for (int i = 0; i < kParts; ++i) {
        for (;;) {
            std::vector<HANDLE> busy;
            for (int j = 0; j < i; ++j) if (WaitForSingleObject(run[j], 0) != WAIT_OBJECT_0) busy.push_back(run[j]);
            if (int(busy.size()) < limit || WaitForMultipleObjects(DWORD(busy.size()), busy.data(), FALSE, 90000) == WAIT_TIMEOUT) break;
        }
        if (i >= kTogether) { WaitForMultipleObjects(DWORD(i), run, TRUE, 90000); if (!awake) awake.emplace(); }
        if (only.isEmpty() ? !std::strcmp(parts[i], "--long") || !std::strcmp(parts[i], "--busy") : only != parts[i]) { run[i] = CreateEventW(nullptr, TRUE, TRUE, nullptr); continue; }
        wchar_t name[64];
        swprintf_s(name, L"LasSubbik2Test%lu-%d", GetCurrentProcessId(), i);
        desks[i] = CreateDesktopW(name, nullptr, nullptr, 0, GENERIC_ALL, nullptr);
        if (!desks[i]) { std::printf("[НЕТ] рабочий стол для проверки: %lu\n", GetLastError()); return 1; }
        std::wstring cmd = L"\"" + std::wstring(self) + L"\" " + QString::fromLatin1(parts[i]).toStdWString();
        if (argc > 1) cmd += L" \"" + QString::fromLocal8Bit(argv[1]).toStdWString() + L"\"";
        STARTUPINFOW si{sizeof si};
        si.lpDesktop = name;
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
        si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi)) return 1;
        CloseHandle(pi.hThread);
        run[i] = pi.hProcess;
    }
    int bad = 0;
    std::fflush(stdout);
    WaitForMultipleObjects(kParts, run, TRUE, only == "--long" || only == "--busy" ? 900000 : 90000);
    for (int i = 0; i < kParts; ++i) {
        DWORD code = 1;
        if (!desks[i]) continue;              // эту часть не просили
        if (WaitForSingleObject(run[i], 0) != WAIT_OBJECT_0) { std::printf("[НЕТ] проверка зависла: %s\n", parts[i]); TerminateProcess(run[i], 1); }
        else if (GetExitCodeProcess(run[i], &code); code > 1) std::printf("[НЕТ] проверка %s оборвалась, код %08lx\n", parts[i], code);  // без итога — не прошла
        bad |= code != 0;
        CloseDesktop(desks[i]);
    }
    return bad;
}
