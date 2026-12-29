#include "engineview.h"
#include <QEvent>

EngineView::EngineView(engine::Engine &engine, engine::Scene scene, QWidget *parent)
    : QWidget(parent), m_engine(engine), m_scene(scene) {
    setAttribute(Qt::WA_DontCreateNativeAncestors);
    setAttribute(Qt::WA_NativeWindow);
    setAttribute(Qt::WA_PaintOnScreen);
    setAttribute(Qt::WA_NoSystemBackground);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setMouseTracking(true);
    bind();
}

EngineView::~EngineView() { if (m_hwnd) m_engine.detachAndWait(m_hwnd); }

void EngineView::bind() {
    const HWND h = reinterpret_cast<HWND>(winId());
    if (h == m_hwnd) return;
    if (m_hwnd) { m_engine.detach(m_hwnd); ++m_recreated; }
    m_hwnd = h;
    RECT r{};
    GetClientRect(h, &r);
    m_engine.attach(h, UINT(r.right), UINT(r.bottom));
    m_engine.setScene(h, m_scene);
    if (m_running) m_engine.setRunning(h, true);
}

void EngineView::setRunning(bool on) {
    m_running = on;
    m_engine.setRunning(m_hwnd, on && isVisible());
}

void EngineView::setScene(const engine::Scene &scene) {
    m_scene = scene;
    if (!m_hidden) m_engine.setScene(m_hwnd, scene);         // покажут — отдадим
}

bool EngineView::event(QEvent *e) {
    const bool r = QWidget::event(e);
    // Спрятанное (таймлайн в полном экране) не рисуется: иначе каждый кадр ждёт и его
    if (m_hwnd && (e->type() == QEvent::Hide || e->type() == QEvent::Show)) {
        m_hidden = e->type() == QEvent::Hide;
        m_engine.setRunning(m_hwnd, m_running && isVisible()); if (isVisible()) m_engine.setScene(m_hwnd, m_scene); }
    if (e->type() == QEvent::WinIdChange && m_hwnd && internalWinId()) bind();
    return r;
}

bool EngineView::nativeEvent(const QByteArray &, void *message, qintptr *result) {
    const MSG *m = static_cast<MSG *>(message);
    // Размер берём у Windows: это точные пиксели экрана, без округлений масштаба.
    if (m->message == WM_SIZE && m->hwnd == m_hwnd) m_engine.resize(m_hwnd, LOWORD(m->lParam), HIWORD(m->lParam));
    if (m->message == WM_ERASEBKGND) { *result = 1; return true; }
    return false;
}
