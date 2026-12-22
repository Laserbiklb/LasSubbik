#include "autotest.h"
#include <QApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QImage>
#include <QTextDocument>
#include <QTimer>
#include <algorithm>
#include <cmath>

namespace {
void pump(int ms) {
    QEventLoop l;
    QTimer::singleShot(ms, Qt::PreciseTimer, &l, &QEventLoop::quit);
    l.exec();
}

RECT screenRect(HWND h) {
    RECT r{};
    GetClientRect(h, &r);
    MapWindowPoints(h, nullptr, reinterpret_cast<POINT *>(&r), 2);
    return r;
}

// Экран заблокирован или открыт системный вопрос Windows: снимать нельзя.
bool screenOpen() {
    const HDESK d = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!d) return false;
    wchar_t name[64]{};
    GetUserObjectInformationW(d, UOI_NAME, name, sizeof name, nullptr);
    CloseDesktop(d);
    return !wcscmp(name, L"Default");
}

// Видно ли в этой точке наше окно, а не чужое поверх него.
bool ours(POINT p) {
    DWORD pid = 0;
    GetWindowThreadProcessId(WindowFromPoint(p), &pid);
    return pid == GetCurrentProcessId() && screenOpen();
}
bool ours(const RECT &r) {
    return ours(POINT{r.left, r.top}) && ours(POINT{r.right - 1, r.top}) && ours(POINT{r.left, r.bottom - 1}) &&
           ours(POINT{r.right - 1, r.bottom - 1});
}

// Снимок того, что реально видно на экране.
QImage grab(const RECT &r) {
    const int w = r.right - r.left, h = r.bottom - r.top;
    QImage img(w, h, QImage::Format_RGB32);
    const HDC screen = GetDC(nullptr), mem = CreateCompatibleDC(screen);
    const HBITMAP bmp = CreateCompatibleBitmap(screen, w, h);
    const HGDIOBJ old = SelectObject(mem, bmp);
    BitBlt(mem, 0, 0, w, h, screen, r.left, r.top, SRCCOPY);
    SelectObject(mem, old);
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    GetDIBits(mem, bmp, 0, UINT(h), img.bits(), &bi, DIB_RGB_COLORS);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    return img;
}

QColor pixel(int x, int y) { return grab({x, y, x + 1, y + 1}).pixelColor(0, 0); }
bool close(QColor a, QColor b) {
    return std::abs(a.red() - b.red()) < 4 && std::abs(a.green() - b.green()) < 4 && std::abs(a.blue() - b.blue()) < 4;
}

struct Pace { size_t count = 0; int missed = 0; double worst = 0; };

struct Test {
    Engine &e;
    MainWindow &w;
    QDir dir;
    QString report;
    bool brief = false;  // короткий прогон: те же проверки, меньше повторов
    int failed = 0, skipped = 0;

    void line(const QString &s) { report += s + '\n'; }
    void check(bool ok, const QString &what, const QString &detail = {}) {
        if (!ok) ++failed;
        line(QString(ok ? "[да]  " : "[НЕТ] ") + what + (detail.isEmpty() ? "" : " — " + detail));
    }
    void skip(const QString &what) { ++skipped; line("[не проверено] " + what); }

    Pace pace(EngineView *v, double from, double to) const {
        const auto f = e.frames(v->hwnd(), from, to);
        const double t = refreshMs(v->hwnd()) * e.interval();
        Pace p;
        p.count = f.size();
        double prev = from;  // пауза в начале и в конце тоже считается
        for (const auto &x : f) {
            p.worst = std::max(p.worst, x.time - prev);
            if (x.time - prev > 1.5 * t) ++p.missed;
            prev = x.time;
        }
        p.worst = std::max(p.worst, to - prev);
        return p;
    }
    static QString text(const Pace &p) {
        return QString("кадров %1, пропусков %2, самая долгая пауза %3 мс").arg(p.count).arg(p.missed).arg(p.worst, 0, 'f', 1);
    }
    void shot(const QString &name) const {
        RECT r = screenRect(reinterpret_cast<HWND>(w.window()->winId()));
        if (w.floating()) {
            const RECT f = screenRect(w.preview()->hwnd());
            UnionRect(&r, &r, &f);
        }
        grab(r).save(dir.filePath(name + ".png"));
    }
    // Точка окна в пикселях экрана
    static POINT at(QWidget *x, int lx, int ly) {
        const qreal k = x->devicePixelRatioF();
        const HWND h = reinterpret_cast<HWND>(x->window()->winId());
        const QPoint p = x->mapTo(x->window(), QPoint(0, 0));
        POINT r{LONG(std::lround((p.x() + lx) * k)), LONG(std::lround((p.y() + ly) * k))};
        ClientToScreen(h, &r);
        return r;
    }
    // Секунду смотрим в одну точку: мигнуло или спряталось под картинку — цвет другой.
    void steady(QWidget *x, int lx, int ly, QColor want, const QString &what) {
        POINT p = at(x, lx, ly);
        if (!x->isWindow() && x->internalWinId()) {
            const RECT r = screenRect(reinterpret_cast<HWND>(x->winId()));
            const qreal k = x->devicePixelRatioF();
            p = {r.left + LONG(lx * k), r.top + LONG(ly * k)};
        }
        int bad = 0, n = 0, foreign = 0;
        QColor last;
        for (const double end = nowMs() + (brief ? 500 : 1000); nowMs() < end; ++n) {
            last = pixel(p.x, p.y);
            if (!close(last, want)) { ++bad; if (!ours(p)) ++foreign; }
            QCoreApplication::processEvents();
        }
        if (foreign) { skip(what + (screenOpen() ? " (сверху чужое окно)" : " (экран закрыт)")); return; }
        check(bad == 0 && n > 20, what, QString("снимков %1, плохих %2, цвет %3").arg(n).arg(bad).arg(last.name()));
    }

    void sharp(const QString &when) {
        const RECT r = screenRect(w.preview()->hwnd());
        const SIZE s = e.bufferSize(w.preview()->hwnd());
        check(s.cx == r.right - r.left && s.cy == r.bottom - r.top, when + ": размер кадра равен месту на экране",
              QString("%1×%2 и %3×%4").arg(s.cx).arg(s.cy).arg(r.right - r.left).arg(r.bottom - r.top));
        // Шахматка с клеткой в 1 пиксель должна дойти до экрана без изменений
        const QImage k = grab({r.left + 16, r.bottom - 80, r.left + 80, r.bottom - 16});
        int bad = 0;
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x)
                if (qGray(k.pixel(x, y)) != ((x + y) & 1 ? 255 : 0)) ++bad;
        if (bad && !ours(RECT{r.left + 16, r.bottom - 80, r.left + 80, r.bottom - 16})) {
            skip(when + ": чёткость" + (screenOpen() ? " (сверху чужое окно)" : " (экран закрыт)"));
            return;
        }
        check(bad == 0, when + ": картинка чёткая, пиксель в пиксель", QString("испорчено %1 точек из 4096").arg(bad));
    }

    void overlays() {
        const bool active = GetForegroundWindow() == reinterpret_cast<HWND>(w.winId());
        w.showMenu();
        pump(400);
        if (!active) {
            skip("Меню поверх просмотра (окно не впереди, Qt меню закрывает)");
        } else {
            check(w.menu()->isVisible(), "Меню открылось");
            steady(w.menu(), 4, 4, QColor("#2d2d2d"), "Меню лежит поверх просмотра и не мигает");
        }
        shot("menu");
        w.menu()->close();

        // Под углом может быть фон или ручка рамки, поэтому помним, что там было до плашки
        const POINT c = at(w.toast(), 0, 0);
        const QColor under = pixel(c.x, c.y);
        w.showToast(true);
        pump(200);
        steady(w.toast(), 8, 28, QColor("#2d2d2d"), "Плашка лежит поверх просмотра и не мигает");
        // Угол плашки скруглён: там должен быть виден просмотр, а не чёрный или серый квадрат
        const QColor corner = pixel(c.x, c.y);
        if (!ours(c)) skip("Скруглённый угол плашки (сверху чужое окно или экран закрыт)");
        else check(close(corner, under), "Скруглённый угол плашки прозрачный", under.name() + " и " + corner.name());

        for (const bool child : {true, false}) {
            const QString kind = child ? "Поле правки внутри просмотра" : "Поле правки отдельным окошком";
            w.showEditor(true, child);
            pump(400);
            steady(w.editor(), 4, 4, QColor("#1f3052"), kind + " лежит поверх и не мигает");
            typing(kind);
            shot(child ? "edit-child" : "edit-window");
            w.showEditor(false, child);
        }
        w.showToast(false);
    }

    static void key(WORD vk, bool ctrl = false, bool shift = false) {
        std::vector<INPUT> in;
        auto add = [&](WORD k, DWORD flags) {
            INPUT i{};
            i.type = INPUT_KEYBOARD;
            i.ki.wVk = k;
            i.ki.wScan = WORD(MapVirtualKeyW(k, MAPVK_VK_TO_VSC));
            i.ki.dwFlags = flags | (k == VK_LEFT || k == VK_HOME ? KEYEVENTF_EXTENDEDKEY : 0);
            in.push_back(i);
        };
        if (ctrl) add(VK_CONTROL, 0);
        if (shift) add(VK_SHIFT, 0);
        add(vk, 0);
        add(vk, KEYEVENTF_KEYUP);
        if (shift) add(VK_SHIFT, KEYEVENTF_KEYUP);
        if (ctrl) add(VK_CONTROL, KEYEVENTF_KEYUP);
        SendInput(UINT(in.size()), in.data(), sizeof(INPUT));
        pump(40);
    }

    // Настоящие нажатия клавиш через Windows, в русской раскладке
    void typing(const QString &kind) {
        DWORD pid = 0;
        auto front = [&] { GetWindowThreadProcessId(GetForegroundWindow(), &pid); return pid == GetCurrentProcessId(); };
        HKL list[32], ru = nullptr;
        const int n = GetKeyboardLayoutList(32, list);
        for (int i = 0; i < n; ++i) if (LOWORD(list[i]) == 0x0419) ru = list[i];
        if (!front() || !ru) {
            skip(kind + ": набор клавишами (" + (ru ? "окно не впереди" : "нет русской раскладки") + ")");
            return;
        }
        const HKL before = GetKeyboardLayout(0);
        ActivateKeyboardLayout(ru, 0);
        QTextEdit *t = w.editor()->edit();
        for (const char c : {'G', 'H', 'B', 'D', 'T', 'N'}) { if (!front()) break; key(WORD(c)); }  // «привет»
        const QString typed = t->toPlainText();
        check(typed == QStringLiteral("привет"), kind + ": русский текст набирается", typed);
        if (front()) key(VK_HOME, false, true);
        check(t->textCursor().selectedText() == typed && !typed.isEmpty(), kind + ": Shift+Home выделяет");
        const POINT b = at(w.editor()->bold(), 5, 5);
        const HWND under = WindowFromPoint(b);
        GetWindowThreadProcessId(under, &pid);
        check(pid == GetCurrentProcessId(), kind + ": щелчок по кнопке попадает в неё, а не в просмотр");
        w.editor()->bold()->click();
        check(t->fontWeight() == QFont::Bold && t->hasFocus() && t->textCursor().hasSelection(),
              kind + ": «Ж» делает жирным, выделение и ввод остаются");
        if (front()) key('Z', true);
        check(t->toPlainText() == typed && t->fontWeight() != QFont::Bold && !w.editor()->bold()->isChecked(), kind + ": Ctrl+Z в русской раскладке отменяет «Ж»");
        ActivateKeyboardLayout(before, 0);
    }

    void detach() {
        const HWND before = w.preview()->hwnd();
        for (int i = 0; i < (brief ? 2 : 6); ++i) {
            const bool out = i % 2 == 0;
            const double t0 = nowMs();
            w.setDetached(out);
            // Когда на новом месте видна картинка, а не пустое окно
            double seen = -1;
            while (nowMs() - t0 < 500 && seen < 0) {
                QCoreApplication::processEvents();
                const RECT r = screenRect(w.preview()->hwnd());
                const QColor c = pixel(r.left + 5, r.top + 5);
                if (std::abs(c.red() - 43) < 4 && std::abs(c.green() - 59) < 4 && std::abs(c.blue() - 71) < 4) seen = nowMs() - t0;
            }
            pump(400);
            const Pace p = pace(w.preview(), t0, nowMs());
            const RECT v = screenRect(w.preview()->hwnd());
            if (seen < 0 && !ours(POINT{v.left + 5, v.top + 5})) skip("Отрыв или возврат: сверху чужое окно или экран закрыт");
            else check(p.worst < 100 && seen >= 0, QString(out ? "Отрыв %1" : "Возврат %1").arg(i / 2 + 1),
                  text(p) + QString(", картинка на месте через %1 мс").arg(seen, 0, 'f', 0));
            if (i == 0) {
                sharp("Оторванный просмотр");
                w.showToast(true);
                pump(200);
                steady(w.toast(), 8, 28, QColor("#2d2d2d"), "Плашка ушла за оторванным просмотром");
                shot("detached");
                w.showToast(false);
            }
        }
        check(w.preview()->hwnd() == before && w.preview()->recreated() == 0, "Окно просмотра при отрыве не пересоздаётся",
              QString("пересозданий %1").arg(w.preview()->recreated()));
    }

    void resizing() {
        const HWND h = reinterpret_cast<HWND>(w.winId());
        RECT r{};
        GetWindowRect(h, &r);
        const double t0 = nowMs();
        for (int i = 0; i < 120; ++i) {
            const int d = int(150 * std::sin(i * .15));
            SetWindowPos(h, nullptr, r.left, r.top, r.right - r.left + d, r.bottom - r.top + d / 2, SWP_NOZORDER | SWP_NOACTIVATE);
            pump(16);
        }
        const double t1 = nowMs();
        const Pace a = pace(w.preview(), t0, t1), b = pace(w.timeline(), t0, t1);
        check(a.worst < 100, "Размер окна меняется 120 раз подряд, просмотр идёт", text(a));
        check(b.worst < 100, "То же, таймлайн", text(b));
        SetWindowPos(h, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
        pump(200);
        sharp("После смены размера");
    }
};
}  // namespace

int runAutotest(Engine &engine, MainWindow &w, const QString &out, bool brief) {
    Test t{engine, w, QDir(out)};
    t.brief = brief;
    t.dir.mkpath(".");
    const HWND h = reinterpret_cast<HWND>(w.winId());
    // Окно целиком внутри рабочей области: на скриншоты не попадёт ничего чужого.
    // Запас справа и снизу — на отрыв панели и смену размера.
    MONITORINFO mi{};
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
    const RECT &a = mi.rcWork;
    SetWindowPos(h, HWND_TOPMOST, a.left + 10, a.top + 10, (a.right - a.left) * 4 / 5, (a.bottom - a.top) * 4 / 5, 0);
    // Меню и ввод работают только в активном окне. Windows не всегда отдаёт фокус сразу.
    for (int i = 0; i < 3 && GetForegroundWindow() != h; ++i) {
        ShowWindow(h, SW_MINIMIZE);
        ShowWindow(h, SW_RESTORE);
        SetForegroundWindow(h);
        pump(400);
    }
    pump(300);
    t.line(QString("Видеокарта: %1, масштаб %2 %, экран %3 Гц, кадров в запасе %4, рисуем раз в %5 обновления").arg(QString::fromStdWString(engine.adapterName()))
               .arg(qRound(w.devicePixelRatioF() * 100)).arg(qRound(1000 / refreshMs(h)))
               .arg(engine.queue()).arg(engine.interval()));

    double t0 = nowMs();
    pump(brief ? 1000 : 4000);
    const Pace p = t.pace(w.preview(), t0, nowMs()), q = t.pace(w.timeline(), t0, nowMs());
    t.check(p.count > 0 && p.missed <= int(p.count / 100), "Просмотр идёт ровно", Test::text(p));
    t.check(q.count > 0 && q.missed <= int(q.count / 100), "Таймлайн идёт ровно", Test::text(q));
    t.sharp("Главное окно");
    t.shot("main");
    t.overlays();
    t.detach();
    if (!brief) {
        t.resizing();
        t0 = nowMs();
        Sleep(1000);
        const Pace b = t.pace(w.preview(), t0, nowMs());
        t.check(b.missed <= int(b.count / 100) && b.count > 0, "Главное окно занято 1 с, просмотр идёт", Test::text(b));

        Bench r;
        QEventLoop l;
        engine.bench(w.preview()->hwnd(), [&](Bench x) { r = x; QMetaObject::invokeMethod(&l, &QEventLoop::quit, Qt::QueuedConnection); });
        l.exec();
        t.line(QString("Замер %1×%2: кадр без показа %3 мс, с показом %4 мс, показ стоит %5 мс; от готового кадра до экрана %6")
                   .arg(r.width).arg(r.height).arg(r.offscreenMs, 0, 'f', 3).arg(r.presentMs, 0, 'f', 3)
                   .arg(r.presentMs - r.offscreenMs, 0, 'f', 3)
                   .arg(r.latencyCount ? QString("%1 мс (%2 кадров)").arg(r.latencyMs, 0, 'f', 1).arg(r.latencyCount) : "Windows не сообщает"));
    }
    t.check(engine.error().empty(), "Движок без ошибок", QString::fromStdString(engine.error()));
    t.line(QString("Итог: не прошло %1, не проверено %2").arg(t.failed).arg(t.skipped));
    QFile f(t.dir.filePath("report.txt"));
    if (f.open(QIODevice::WriteOnly)) f.write(t.report.toUtf8());
    return t.failed ? 1 : 0;
}
