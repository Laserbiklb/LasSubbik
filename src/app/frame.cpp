#include "frame.h"
#include <QTimer>
#include <QEvent>
#include <QWindow>
#include <algorithm>
#include <dwmapi.h>
#include <shellapi.h>
#include <windowsx.h>

namespace {
int metric(int id, HWND h) { return GetSystemMetricsForDpi(id, GetDpiForWindow(h)); }
int frameWidth(HWND h) { return metric(SM_CXSIZEFRAME, h) + metric(SM_CXPADDEDBORDER, h); }
int frameHeight(HWND h) { return metric(SM_CYSIZEFRAME, h) + metric(SM_CXPADDEDBORDER, h); }
}  // namespace

FrameWindow::FrameWindow(QWidget *owner, int captionHeight) : QWidget(owner, Qt::Window), m_caption(captionHeight) {
    setAttribute(Qt::WA_DontCreateNativeAncestors);
    auto make = [this](Button::Kind k, const char *icon, const QString &name) {
        auto *b = new Button(k, {}, QString::fromLatin1(icon), this);
        b->setAccessibleName(name);
        b->resize(44, m_caption);
        return b;
    };
    m_min = make(Button::Window, "min", tx("window.min"));
    m_max = make(Button::Window, "max", tx("window.max"));
    m_close = make(Button::Close, "x", tx("window.close"));
    // Мышь над этими кнопками ведёт Windows, щелчок ниже — для программ чтения с экрана и автотеста
    connect(m_min, &QAbstractButton::clicked, this, [this] { ShowWindow(hwnd(), SW_MINIMIZE); });
    connect(m_max, &QAbstractButton::clicked, this, [this] { ShowWindow(hwnd(), IsZoomed(hwnd()) ? SW_RESTORE : SW_MAXIMIZE); });
    connect(m_close, &QAbstractButton::clicked, this, [this] { PostMessageW(hwnd(), WM_CLOSE, 0, 0); });
}

void FrameWindow::prepare() {
    m_ready = true;
    const HWND h = reinterpret_cast<HWND>(winId());
    const BOOL dark = TRUE, off = TRUE;
    const COLORREF edge = RGB(0x4a, 0x4a, 0x4a);
    DwmSetWindowAttribute(h, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof dark);
    DwmSetWindowAttribute(h, DWMWA_BORDER_COLOR, &edge, sizeof edge);
    // Оторванная панель появляется сразу, без анимации открытия
    if (parentWidget()) DwmSetWindowAttribute(h, DWMWA_TRANSITIONS_FORCEDISABLED, &off, sizeof off);
    // Qt должен знать, что заголовка нет, иначе ошибётся в расчёте места окна
    RECT r{};
    AdjustWindowRectExForDpi(&r, DWORD(GetWindowLongPtrW(h, GWL_STYLE)), FALSE, DWORD(GetWindowLongPtrW(h, GWL_EXSTYLE)), GetDpiForWindow(h));
    windowHandle()->setProperty("_q_windowsCustomMargins", QVariant::fromValue(QMargins(0, r.top, 0, 0)));
    SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// Элемент с фокусом спрятали — Qt отдаёт фокус соседу, и клавиши уходят чужой кнопке. Оставляем его окну
bool FrameWindow::focusNextPrevChild(bool next) {
    for (QWidget *w = focusWidget(); w && w != this; w = w->parentWidget())
        if (w->isHidden()) { setFocus(); return true; }
    return QWidget::focusNextPrevChild(next);
}

bool FrameWindow::event(QEvent *e) {
    const bool r = QWidget::event(e);
    // Развёрнутое сразу при запуске окно меняет состояние раньше, чем разворачивается
    if (e->type() == QEvent::WindowStateChange || e->type() == QEvent::Show || e->type() == QEvent::Resize) {
        const bool z = isMaximizedNow();
        m_max->setIconName(z ? QStringLiteral("rest") : QStringLiteral("max"));
        m_max->setAccessibleName(z ? tx("window.restore") : tx("window.max"));
    }
    if (e->type() == QEvent::WindowStateChange) emit placeChanged();
    if (e->type() == QEvent::Move) emit placeChanged();
    return r;
}

void FrameWindow::resizeEvent(QResizeEvent *e) {
    QWidget::resizeEvent(e);
    int x = width();
    for (Button *b : {m_close, m_max, m_min}) {
        x -= 44;
        b->setGeometry(x, 0, 44, m_caption);
        b->setVisible(!m_full);
    }
    emit placeChanged();
}

FrameWindow::Place FrameWindow::place() const {
    if (!hwnd() || !isVisible()) return m_place;
    WINDOWPLACEMENT p{sizeof p};
    if (m_full) p = m_before;
    else GetWindowPlacement(hwnd(), &p);
    Place r;
    r.normal = p.rcNormalPosition;
    // Свёрнутое окно помнит, было ли оно развёрнуто
    r.maximized = p.showCmd == SW_SHOWMAXIMIZED || (p.showCmd == SW_SHOWMINIMIZED && p.flags & WPF_RESTORETOMAXIMIZED);
    r.valid = true;
    return r;
}

void FrameWindow::setPlace(const Place &p) {
    m_place = p;
    const HWND h = reinterpret_cast<HWND>(winId());
    if (!m_ready) prepare();
    RECT r = p.normal;
    const HMONITOR mon = p.valid ? MonitorFromRect(&r, MONITOR_DEFAULTTOPRIMARY) : MonitorFromPoint({}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(mon, &mi);
    const LONG ww = mi.rcWork.right - mi.rcWork.left, wh = mi.rcWork.bottom - mi.rcWork.top;
    if (!p.valid) {
        const double k = GetDpiForWindow(h) / 96.;
        const LONG w = std::min(LONG(1366 * k), ww), hh = std::min(LONG(768 * k), wh);
        r = {(ww - w) / 2, (wh - hh) / 2, (ww + w) / 2, (wh + hh) / 2};
    } else {
        const LONG w = std::min(r.right - r.left, ww + 2 * frameWidth(h)), hh = std::min(r.bottom - r.top, wh + frameHeight(h));
        // Координаты WINDOWPLACEMENT считаются от рабочей области главного монитора
        MONITORINFO main{sizeof main};
        GetMonitorInfoW(MonitorFromPoint({}, MONITOR_DEFAULTTOPRIMARY), &main);
        const LONG dx = main.rcWork.left - main.rcMonitor.left, dy = main.rcWork.top - main.rcMonitor.top;
        const LONG x = std::clamp(r.left, mi.rcWork.left - dx - w + 200, mi.rcWork.right - dx - 200);
        const LONG y = std::clamp(r.top, mi.rcWork.top - dy, std::max(mi.rcWork.top - dy, mi.rcWork.bottom - dy - 100));
        r = {x, y, x + w, y + hh};
    }
    m_place.normal = r;
    m_place.valid = true;
}

void FrameWindow::showPlaced(bool activate) {
    if (!m_ready) setPlace(m_place);
    const HWND h = hwnd();
    WINDOWPLACEMENT p{sizeof p};
    p.rcNormalPosition = m_place.normal;
    p.showCmd = SW_HIDE;  // сначала размер, потом показ: окно не прыгает на глазах
    SetWindowPlacement(h, &p);
    if (!activate) setAttribute(Qt::WA_ShowWithoutActivating);
    if (m_place.maximized) setWindowState(windowState() | Qt::WindowMaximized);
    show();
    if (!m_place.maximized) {  // Qt мог поправить размер по-своему
        p.showCmd = activate ? SW_SHOWNORMAL : SW_SHOWNOACTIVATE;
        SetWindowPlacement(h, &p);
    }
}

void FrameWindow::setFullScreen(bool on) {
    if (on == m_full || !hwnd()) return;
    const HWND h = hwnd();
    if (on) {
        m_before = {sizeof m_before};
        GetWindowPlacement(h, &m_before);
        m_style = GetWindowLongPtrW(h, GWL_STYLE);
        m_full = true;
        MONITORINFO mi{sizeof mi};
        GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
        const RECT &r = mi.rcMonitor;
        SetWindowLongPtrW(h, GWL_STYLE, (m_style & ~(WS_OVERLAPPEDWINDOW)) | WS_POPUP);
        SetWindowPos(h, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
    } else {
        m_full = false;
        SetWindowLongPtrW(h, GWL_STYLE, m_style);
        SetWindowPlacement(h, &m_before);
        SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER);
    }
}

long FrameWindow::hitTest(const QPoint &p) const {
    if (m_full || p.y() < 0 || p.y() >= m_caption || p.x() < 0 || p.x() >= width()) return HTCLIENT;
    if (m_close->geometry().contains(p)) return HTCLOSE;
    if (m_max->geometry().contains(p)) return HTMAXBUTTON;
    if (m_min->geometry().contains(p)) return HTMINBUTTON;
    // За пустое место и за надписи окно можно вести, за кнопки — нет
    for (QWidget *c = childAt(p); c && c != this; c = c->parentWidget())
        if (qobject_cast<QAbstractButton *>(c)) return HTCLIENT;
    return HTCAPTION;
}

void FrameWindow::buttonState(long hit, bool press) {
    m_min->setNativeState(hit == HTMINBUTTON, press && hit == HTMINBUTTON);
    m_max->setNativeState(hit == HTMAXBUTTON, press && hit == HTMAXBUTTON);
    m_close->setNativeState(hit == HTCLOSE, press && hit == HTCLOSE);
}

bool FrameWindow::nativeEvent(const QByteArray &, void *message, qintptr *result) {
    MSG *m = static_cast<MSG *>(message);
    const HWND h = m->hwnd;
    if (!internalWinId() || h != hwnd()) return false;
    switch (m->message) {
    case WM_NCCALCSIZE: {
        if (!m->wParam) return false;
        RECT &r = reinterpret_cast<NCCALCSIZE_PARAMS *>(m->lParam)->rgrc[0];
        const LONG top = r.top;
        *result = DefWindowProcW(h, WM_NCCALCSIZE, m->wParam, m->lParam);
        if (m_full) return true;
        // Полоса заголовка убрана; развёрнутое окно выступает за экран на толщину рамки
        r.top = top + (IsZoomed(h) ? frameHeight(h) : 0);
        if (IsZoomed(h)) {
            // Панель задач прячется сама — оставляем ей 2 точки, иначе она не выедет
            MONITORINFO mi{sizeof mi};
            GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
            for (const UINT edge : {ABE_LEFT, ABE_TOP, ABE_RIGHT, ABE_BOTTOM}) {
                APPBARDATA a{sizeof a};
                a.uEdge = edge;
                a.rc = mi.rcMonitor;
                if (!SHAppBarMessage(ABM_GETAUTOHIDEBAREX, &a)) continue;
                if (edge == ABE_LEFT) r.left += 2;
                if (edge == ABE_TOP) r.top += 2;
                if (edge == ABE_RIGHT) r.right -= 2;
                if (edge == ABE_BOTTOM) r.bottom -= 2;
            }
        }
        *result = 0;
        return true;
    }
    case WM_NCHITTEST: {
        if (m_full) { *result = HTCLIENT; return true; }
        *result = DefWindowProcW(h, WM_NCHITTEST, m->wParam, m->lParam);
        if (*result != HTCLIENT) return true;
        POINT p{GET_X_LPARAM(m->lParam), GET_Y_LPARAM(m->lParam)};
        ScreenToClient(h, &p);
        const double k = devicePixelRatioF();
        const QPoint local(int(p.x / k), int(p.y / k));
        const int grip = 5;
        if (!IsZoomed(h) && local.y() < grip) *result = local.x() < 12 ? HTTOPLEFT : local.x() >= width() - 12 ? HTTOPRIGHT : HTTOP;
        else *result = hitTest(local);
        return true;
    }
    case WM_NCMOUSEMOVE: {
        if (GetKeyState(VK_LBUTTON) >= 0) m_pressed = 0;  // отпустили где-то в стороне
        buttonState(long(m->wParam), m_pressed == long(m->wParam) && m_pressed);
        TRACKMOUSEEVENT t{sizeof t, TME_LEAVE | TME_NONCLIENT, h, 0};
        TrackMouseEvent(&t);
        return false;
    }
    // Нажатие помним: щелчок по кнопке неактивного окна делает его активным, и Windows посередине присылает «мышь ушла»
    case WM_NCMOUSELEAVE: buttonState(0, false); return false;
    case WM_NCLBUTTONDOWN: case WM_NCLBUTTONDBLCLK:
        if (m->wParam != HTMINBUTTON && m->wParam != HTMAXBUTTON && m->wParam != HTCLOSE) return false;
        m_pressed = long(m->wParam);
        buttonState(m_pressed, true);
        // Мгновенный щелчок по неактивному окну: отпускание Windows теряет, смотрим сами
        QTimer::singleShot(50, this, [this, hit = m_pressed] {
            POINT p;
            if (m_pressed != hit || GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON) < 0 || !GetCursorPos(&p)) return;
            if (SendMessageW(hwnd(), WM_NCHITTEST, 0, MAKELPARAM(p.x, p.y)) == hit) SendMessageW(hwnd(), WM_NCLBUTTONUP, WPARAM(hit), MAKELPARAM(p.x, p.y));
        });
        *result = 0;
        return true;
    case WM_NCLBUTTONUP: {
        const long hit = long(m->wParam), was = m_pressed;
        m_pressed = 0;
        if (hit != HTMINBUTTON && hit != HTMAXBUTTON && hit != HTCLOSE) return false;
        buttonState(hit, false);
        if (hit == was) {
            buttonState(0, false);
            (hit == HTMINBUTTON ? m_min : hit == HTMAXBUTTON ? m_max : m_close)->click();
        }
        *result = 0;
        return true;
    }
    case WM_NCACTIVATE:  // −1: Windows не рисует свой заголовок поверх нашего
        *result = DefWindowProcW(h, WM_NCACTIVATE, m->wParam, -1);
        return false;
    case WM_GETMINMAXINFO: {
        if (m_full) return false;
        *result = DefWindowProcW(h, WM_GETMINMAXINFO, m->wParam, m->lParam);
        auto *i = reinterpret_cast<MINMAXINFO *>(m->lParam);
        const double k = devicePixelRatioF();
        MONITORINFO mi{sizeof mi};
        GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
        const QSize s = minimumPoints();
        // Не больше рабочей области экрана
        i->ptMinTrackSize.x = std::min(LONG(s.width() * k + .5) + 2 * frameWidth(h), mi.rcWork.right - mi.rcWork.left);
        i->ptMinTrackSize.y = std::min(LONG(s.height() * k + .5) + frameHeight(h), mi.rcWork.bottom - mi.rcWork.top);
        *result = 0;
        return true;
    }
    case WM_SYSCOMMAND:
        // Одиночный Alt и F10 меню не выделяют; Alt+пробел открывает меню окна
        if ((m->wParam & 0xFFF0) == SC_KEYMENU && m->lParam != VK_SPACE) { *result = 0; return true; }
        return false;
    case WM_MOVING: emit moving(); return false;
    case WM_EXITSIZEMOVE: emit moveFinished(); return false;
    default: return false;
    }
}
