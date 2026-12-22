// Проверка главного окна целиком: настоящие окна и сообщения Windows.
//   window_tests [папка]           — на невидимом рабочем столе, экран не занят
//   window_tests --screen [папка]  — на обычном экране, двигает мышь; около 30 секунд
// Папка — куда сохранить снимки.
#include "app.h"
#include "mainwindow.h"
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QTest>
#include <cstdio>
#include <cstring>
#include <dbghelp.h>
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

static LRESULT hit(FrameWindow &w, int x, int y) {
    const double k = w.devicePixelRatioF();
    POINT p{LONG((x + .5) * k), LONG((y + .5) * k)};
    ClientToScreen(w.hwnd(), &p);
    return SendMessageW(w.hwnd(), WM_NCHITTEST, 0, MAKELPARAM(p.x, p.y));
}

static void ncClick(FrameWindow &w, int code) {
    SendMessageW(w.hwnd(), WM_NCLBUTTONDOWN, WPARAM(code), 0);
    SendMessageW(w.hwnd(), WM_NCLBUTTONUP, WPARAM(code), 0);
    QTest::qWait(400);
}

static void size(FrameWindow &w, int cx, int cy) {  // размер содержимого в точках
    if (IsZoomed(w.hwnd())) ShowWindow(w.hwnd(), SW_RESTORE);
    const double k = w.devicePixelRatioF();
    RECT o, c;
    GetWindowRect(w.hwnd(), &o);
    GetClientRect(w.hwnd(), &c);
    SetWindowPos(w.hwnd(), nullptr, 0, 0, int(cx * k + .5) + (o.right - o.left - c.right), int(cy * k + .5) + (o.bottom - o.top - c.bottom), SWP_NOMOVE | SWP_NOZORDER);
    QTest::qWait(50);
}

static QRect inWindow(MainWindow &w, QWidget *p) { return {p->mapTo(&w, QPoint()), p->size()}; }

// Место панелей — из общего расчёта; вид по умолчанию
static QRect expected(MainWindow &w, Panel p) {
    const auto o = core::layout({w.width(), w.height(), true, true, true, true, 0});
    const core::Rect r = p == Panel::Left ? o.left : p == Panel::Right ? o.right : p == Panel::Preview ? o.preview : o.timeline;
    return {r.x, r.y, r.w, r.h};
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
    for (int i = 1; i < top.size(); ++i) CHECK(top[i].left() > top[i - 1].right() && top[i].right() < w.width());
    for (const Panel p : {Panel::Left, Panel::Right})
        for (QWidget *c : w.panel(p)->findChildren<QWidget *>())
            if (c->isVisible() && c->focusPolicy() != Qt::NoFocus) CHECK(QRect(0, 0, w.panel(p)->width(), 9999).contains(QRect(c->mapTo(w.panel(p), QPoint()), QSize(c->width(), 1))) || c->mapTo(w.panel(p), QPoint()).y() < 0);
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
        for (const Tab t : {Tab::Subs, Tab::Pro}) { w.setTab(t); tidy(w); }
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

static void layoutAndTabs(MainWindow &w) {
    if (w.size() == QSize(1366, 768)) {
        CHECK(inWindow(w, w.panel(Panel::Preview)) == QRect(300, 40, 766, 431));
        CHECK(inWindow(w, w.panel(Panel::Timeline)) == QRect(0, 471, 1366, 275));
        CHECK(w.hintBar()->geometry() == QRect(0, 746, 1366, 22));
    }
    const char *names[] = {"subs", "clean", "decor", "sound", "pro"};
    qint64 worst = 0;
    for (int i = kTabs - 1; i >= 0; --i) {
        QElapsedTimer t;
        t.start();
        QTest::mousePress(w.tabButton(i), Qt::LeftButton);
        w.repaint();
        QCoreApplication::processEvents();
        worst = qMax(worst, t.elapsed());
        QTest::mouseRelease(w.tabButton(i), Qt::LeftButton);
        CHECK(w.tab() == Tab(i) && w.hintBar()->shown() == tabHint(Tab(i)));
        save(w, names[i]);
    }
    std::printf("Вкладка переключается за %lld мс (худшее)\n", worst);
    CHECK(worst < 60);
}

static void menus(MainWindow &w) {
    const char *names[] = {"menu_file", "menu_edit", "menu_view", "menu_help"};
    for (int i = 0; i < 4; ++i) {
        Menu *m = w.buildMenu(i);
        m->popupAt(w.mapToGlobal(QPoint(8 + i * 57, 38)));
        QTest::qWait(20);
        save(*m, names[i]);
        if (i == 2) {  // «Панели»
            for (int k = 0; k < m->items().size(); ++k) if (m->items()[k].sub) m->setCurrent(k, true);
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
        CHECK(!m.text.isEmpty() && m.enabled == (c.run || c.sub));
        ready += m.enabled;
        for (const Command &d : w.commands().all())
            for (const core::Key &k : d.keys) CHECK(&d == &c || !c.keys.contains(k));  // одна клавиша — одно действие
    }
    CHECK(ready == 8);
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
        CHECK(w.home(p) == before);
        CHECK(w.panelTopAt(w.panel(p)->mapToGlobal(QPoint(before.width() / 2, 2))) == i);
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
        CHECK(w.home(p) == before);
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
    CHECK(w.previewFull() && w.panelWindow(Panel::Preview)->isFullScreenNow() && !w.isFullScreenNow());
    CHECK(w.preview()->size() == w.panelWindow(Panel::Preview)->size());
    key(w.panelWindow(Panel::Preview)->hwnd(), VK_ESCAPE);
    CHECK(!w.previewFull());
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
    glide(pixels(*w.tabButton(4), {20, 20}));
    mouse(MOUSEEVENTF_LEFTDOWN);
    mouse(MOUSEEVENTF_LEFTUP);
    CHECK(w.tab() == Tab::Pro);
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
    const QByteArray font = theme::fontFile();
    std::vector<std::byte> bytes(size_t(font.size()));
    std::memcpy(bytes.data(), font.constData(), bytes.size());
    engine.setFont(std::move(bytes));
    QTemporaryDir dir;
    Settings s(dir.path());
    MainWindow w(engine, s);
    w.open();
    QTest::qWait(500);
    POINT was;
    GetCursorPos(&was);
    try { withMouse(w); }
    catch (ForeignWindow) { mouse(MOUSEEVENTF_LEFTUP); CHECK(!"поверх оказалось чужое окно, проверка остановлена"); }
    SetCursorPos(was.x, was.y);
    w.close();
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

static int inside(int argc, char **argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    qInstallMessageHandler([](QtMsgType, const QMessageLogContext &, const QString &m) { std::printf("Qt: %s\n", qPrintable(m)); });
    SetUnhandledExceptionFilter([](EXCEPTION_POINTERS *e) -> LONG {
        const HANDLE me = GetCurrentProcess();
        SymInitialize(me, nullptr, TRUE);
        std::printf("[НЕТ] падение %08lx\n", e->ExceptionRecord->ExceptionCode);
        CONTEXT c = *e->ContextRecord;
        STACKFRAME64 f{};
        f.AddrPC = {c.Rip, 0, AddrModeFlat};
        f.AddrStack = {c.Rsp, 0, AddrModeFlat};
        f.AddrFrame = {c.Rbp, 0, AddrModeFlat};
        for (int n = 0; n < 25 && StackWalk64(IMAGE_FILE_MACHINE_AMD64, me, GetCurrentThread(), &f, &c, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr); ++n) {
            alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 256]{};
            auto *s = reinterpret_cast<SYMBOL_INFO *>(buf);
            s->SizeOfStruct = sizeof(SYMBOL_INFO);
            s->MaxNameLen = 255;
            IMAGEHLP_LINE64 l{sizeof l};
            DWORD d = 0;
            if (SymFromAddr(me, f.AddrPC.Offset, nullptr, s)) std::printf("   %s:%lu\n", s->Name, SymGetLineFromAddr64(me, f.AddrPC.Offset, &d, &l) ? l.LineNumber : 0);
        }
        return EXCEPTION_EXECUTE_HANDLER;
    });
    QApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
    QApplication app(argc, argv);
    if (argc > 2) { shots = QString::fromLocal8Bit(argv[2]); QDir().mkpath(shots); }
    QTranslator tr;
    CHECK(prepareApp(app, tr));
    app.setQuitOnLastWindowClosed(false);
    QTemporaryDir dir, dir2;
    engine::Engine engine;
    const QByteArray font = theme::fontFile();
    std::vector<std::byte> bytes(size_t(font.size()));
    std::memcpy(bytes.data(), font.constData(), bytes.size());
    engine.setFont(std::move(bytes));
    QRect floated;
    QSize lastSize;
    {
        Settings s(dir.path());
        MainWindow w(engine, s);
        w.open();
        QTest::qWait(300);
        CHECK(w.isVisible());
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
        w.close();
    }
    {
        Settings s(dir.path());
        MainWindow w(engine, s);
        w.open();
        QTest::qWait(200);
        CHECK(!w.isMaximizedNow() && w.size() == QSize(qMin(lastSize.width(), w.screen()->geometry().width()), lastSize.height()));
        CHECK(w.tab() == Tab::Sound && w.hiddenPanel(Panel::Left) && w.floating(Panel::Timeline));
        if (w.panelWindow(Panel::Timeline)) CHECK(w.panelWindow(Panel::Timeline)->isVisible() && w.panelWindow(Panel::Timeline)->geometry() == floated);
        w.commands().trigger("panels.back");
        QTest::qWait(50);
        CHECK(!w.hiddenPanel(Panel::Left) && !w.floating(Panel::Timeline));
        w.close();
    }
    {
        // Окно на отключённом мониторе и испорченный файл
        Settings s(dir2.path());
        s.set("window", QJsonObject{{"x", 9000}, {"y", 9000}, {"w", 1500}, {"h", 900}, {"max", false}});
        s.set("panels", QJsonObject{{"left", QJsonObject{{"x", 9000}, {"y", 9000}, {"w", 400}, {"h", 500}, {"floating", true}}}});
        MainWindow w(engine, s);
        w.open();
        QTest::qWait(100);
        CHECK(MonitorFromWindow(w.hwnd(), MONITOR_DEFAULTTONULL) && !w.floating(Panel::Left));
        w.close();
        QFile f(s.path());
        CHECK(f.open(QIODevice::WriteOnly));
        f.write("{сломано");
        f.close();
        Settings again(dir2.path());
        CHECK(again.value("window").isUndefined() && QFile::exists(s.path() + ".bad"));
    }
    QTemporaryDir dir3;
    program(dir3.path());
    std::printf("Главное окно: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}

int main(int argc, char **argv) {
    SetConsoleOutputCP(CP_UTF8);
    if (argc > 1 && !std::strcmp(argv[1], "--screen")) return onScreen(argc, argv);
    if (argc > 1 && !std::strcmp(argv[1], "--inside")) return inside(argc, argv);
    // Свой рабочий стол: окна настоящие, но на экране их не видно
    wchar_t name[64];
    swprintf_s(name, L"LasSubbik2Test%lu", GetCurrentProcessId());
    const HDESK desk = CreateDesktopW(name, nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desk) { std::printf("[НЕТ] рабочий стол для проверки: %lu\n", GetLastError()); return 1; }
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring cmd = L"\"" + std::wstring(self) + L"\" --inside";
    if (argc > 1) cmd += L" \"" + QString::fromLocal8Bit(argv[1]).toStdWString() + L"\"";
    STARTUPINFOW si{sizeof si};
    si.lpDesktop = name;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    for (HANDLE h : {si.hStdOutput, si.hStdError}) SetHandleInformation(h, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi)) return 1;
    DWORD code = 1;
    if (WaitForSingleObject(pi.hProcess, 90000) != WAIT_OBJECT_0) { std::printf("[НЕТ] проверка зависла\n"); TerminateProcess(pi.hProcess, 1); }
    else GetExitCodeProcess(pi.hProcess, &code);
    CloseDesktop(desk);
    return int(code);
}
