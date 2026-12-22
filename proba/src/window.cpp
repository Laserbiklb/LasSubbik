#include "window.h"
#include <QApplication>
#include <QCloseEvent>
#include <QHBoxLayout>
#include <QPainter>
#include <QPointer>
#include <QTimer>
#include <algorithm>
#include <dwmapi.h>

namespace {
const char kStyle[] = R"(
QWidget { background:#232323; color:#f2f2f2; font-family:'Segoe UI'; font-size:13px; }
QPushButton { background:#2d2d2d; border:0; border-radius:6px; padding:7px 10px; text-align:left; }
QPushButton:hover { background:#3a3a3a; }
QPushButton:checked { background:#2b6fe8; }
QMenu { background:#2d2d2d; border:1px solid #484848; padding:6px; }
QMenu::item { padding:6px 28px 6px 12px; border-radius:4px; }
QMenu::item:selected { background:#2b6fe8; }
QTextEdit { background:#151515; border:1px solid #4d94ff; border-radius:4px; padding:4px; }
)";

class Toast : public QWidget {
public:
    explicit Toast(QWidget *owner) : QWidget(owner, Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint) {
        setAttribute(Qt::WA_TranslucentBackground);
        setAttribute(Qt::WA_ShowWithoutActivating);
        resize(300, 56);
    }
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#2d2d2d"));
        p.drawRoundedRect(rect(), 10, 10);
        p.setPen(QColor("#f2f2f2"));
        p.drawText(rect().adjusted(16, 0, -16, 0), Qt::AlignVCenter, QStringLiteral("Плашка поверх просмотра"));
    }
};
}  // namespace

double refreshMs(HWND hwnd) {
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi);
    DEVMODEW dm{};
    dm.dmSize = sizeof dm;
    EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm);
    return 1000.0 / (dm.dmDisplayFrequency > 1 ? dm.dmDisplayFrequency : 60);
}

EngineView::EngineView(Engine &engine, Scene scene, QWidget *parent)
    : QWidget(parent), m_engine(engine), m_scene(scene) {
    setAttribute(Qt::WA_DontCreateNativeAncestors);
    setAttribute(Qt::WA_NativeWindow);
    setAttribute(Qt::WA_PaintOnScreen);
    setAttribute(Qt::WA_NoSystemBackground);
    setAttribute(Qt::WA_OpaquePaintEvent);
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
    m_engine.attach(h, m_scene, UINT(r.right), UINT(r.bottom));
}

bool EngineView::event(QEvent *e) {
    const bool r = QWidget::event(e);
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

TextEditor::TextEditor(QWidget *over, bool child)
    : QWidget(over, child ? Qt::Widget : Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint) {
    if (child) setAttribute(Qt::WA_NativeWindow);
    setAttribute(Qt::WA_StyledBackground);
    setObjectName("editor");
    setStyleSheet("#editor { background:#1f3052; }");
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(10, 10, 10, 10);
    auto *row = new QHBoxLayout;
    m_edit = new QTextEdit;
    auto button = [&](const QString &text, auto toggle) {
        auto *b = new QPushButton(text);
        b->setCheckable(true);
        b->setFocusPolicy(Qt::NoFocus);
        b->setFixedWidth(34);
        connect(b, &QPushButton::clicked, m_edit, toggle);
        row->addWidget(b);
        return b;
    };
    m_bold = button(QStringLiteral("Ж"), [this](bool on) { m_edit->setFontWeight(on ? QFont::Bold : QFont::Normal); });
    button(QStringLiteral("К"), [this](bool on) { m_edit->setFontItalic(on); });
    button(QStringLiteral("Ч"), [this](bool on) { m_edit->setFontUnderline(on); });
    // Кнопка показывает вид текста под курсором, в том числе после отмены
    connect(m_edit, &QTextEdit::currentCharFormatChanged, m_bold,
            [this](const QTextCharFormat &f) { m_bold->setChecked(f.fontWeight() >= QFont::Bold); });
    row->addStretch();
    v->addLayout(row);
    v->addWidget(m_edit);
    resize(320, 110);
}

MainWindow::MainWindow(Engine &engine) : m_engine(engine) {
    qApp->setStyleSheet(kStyle);
    setWindowTitle(QStringLiteral("LasSubbik 2 — опытный образец"));
    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto *side = new QWidget;
    side->setFixedWidth(250);
    auto *sv = new QVBoxLayout(side);
    auto add = [&](const QString &text, auto fn) {
        auto *b = new QPushButton(text);
        connect(b, &QPushButton::clicked, this, fn);
        sv->addWidget(b);
        return b;
    };
    m_detach = add(QStringLiteral("Вынести просмотр"), [this] { setDetached(!m_floating); });
    add(QStringLiteral("Меню поверх просмотра"), [this] { showMenu(); });
    add(QStringLiteral("Плашка: показать или убрать"), [this] { showToast(!m_toast->isVisible()); });
    add(QStringLiteral("Правка текста внутри просмотра"), [this] { showEditor(!m_editor, true); });
    add(QStringLiteral("Правка текста отдельным окошком"), [this] { showEditor(!m_editor, false); });
    add(QStringLiteral("Занять окно на 2 секунды"), [] { Sleep(2000); });
    m_info = new QLabel;
    m_info->setWordWrap(true);
    m_info->setStyleSheet("color:#a6a6a6");
    sv->addWidget(m_info);
    sv->addStretch();
    root->addWidget(side);

    auto *right = new QVBoxLayout;
    right->setSpacing(1);
    m_dock = new QWidget;
    m_dockLayout = new QVBoxLayout(m_dock);
    m_dockLayout->setContentsMargins(0, 0, 0, 0);
    m_preview = new EngineView(engine, Scene::Preview);
    m_dockLayout->addWidget(m_preview);
    m_timeline = new EngineView(engine, Scene::Timeline);
    right->addWidget(m_dock, 3);
    right->addWidget(m_timeline, 1);
    root->addLayout(right, 1);

    m_menu = new QMenu(this);
    auto *sub = m_menu->addMenu(QStringLiteral("Персонаж"));
    sub->addAction(QStringLiteral("Иван"));
    sub->addAction(QStringLiteral("Мария"));
    m_menu->addAction(QStringLiteral("Скопировать"));
    m_menu->addAction(QStringLiteral("Дублировать"));
    m_menu->addSeparator();
    m_menu->addAction(QStringLiteral("Удалить"));

    m_toast = new Toast(this);
    installEventFilter(this);
    m_preview->installEventFilter(this);
    resize(1100, 680);

    auto *timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, [this] { updateInfo(); });
    timer->start(500);
}

void MainWindow::setDetached(bool detached) {
    if (detached == bool(m_floating)) return;
    if (detached) {
        const QRect at(m_preview->mapToGlobal(QPoint(0, 0)), m_preview->size());
        m_floating = new QWidget(this, Qt::Window);  // владелец — главное окно, поэтому всегда над ним
        m_floating->setWindowTitle(QStringLiteral("Просмотр"));
        auto *l = new QVBoxLayout(m_floating);
        l->setContentsMargins(0, 0, 0, 0);
        m_floating->setGeometry(at.translated(40, 40));
        m_floating->installEventFilter(this);
        l->addWidget(m_preview);
        // Без анимации открытия Windows панель появляется сразу
        const BOOL off = TRUE;
        DwmSetWindowAttribute(reinterpret_cast<HWND>(m_floating->winId()), DWMWA_TRANSITIONS_FORCEDISABLED, &off, sizeof off);
        m_dock->hide();
        m_floating->show();
    } else {
        QWidget *old = std::exchange(m_floating, nullptr);
        m_dock->show();
        m_dockLayout->addWidget(m_preview);
        old->hide();
        old->deleteLater();
    }
    m_detach->setText(detached ? QStringLiteral("Вернуть просмотр") : QStringLiteral("Вынести просмотр"));
    placeOverlays();
}

void MainWindow::showMenu() {
    m_menu->popup(m_preview->mapToGlobal(QPoint(m_preview->width() / 3, m_preview->height() / 4)));
}

void MainWindow::showToast(bool show) {
    placeOverlays();
    m_toast->setVisible(show);
}

void MainWindow::showEditor(bool show, bool child) {
    delete std::exchange(m_editor, nullptr);
    if (!show) return;
    m_editor = new TextEditor(m_preview, child);
    placeOverlays();
    m_editor->show();
    if (!child) m_editor->activateWindow();
    m_editor->edit()->setFocus();
}

void MainWindow::placeOverlays() {
    const QPoint corner = m_preview->mapToGlobal(QPoint(m_preview->width(), m_preview->height()));
    m_toast->move(corner - QPoint(m_toast->width() + 16, m_toast->height() + 16));
    if (m_editor) {
        const QPoint p(m_preview->width() / 2 - m_editor->width() / 2, m_preview->height() / 2);
        m_editor->move(m_editor->isWindow() ? m_preview->mapToGlobal(p) : p);
    }
}

bool MainWindow::eventFilter(QObject *o, QEvent *e) {
    if (o == m_floating && e->type() == QEvent::Close) {
        e->ignore();  // крестик возвращает панель, а не прячет
        QTimer::singleShot(0, this, [this] { setDetached(false); });
        return true;
    }
    if (m_toast && (e->type() == QEvent::Move || e->type() == QEvent::Resize)) placeOverlays();
    return QWidget::eventFilter(o, e);
}

void MainWindow::closeEvent(QCloseEvent *e) {
    QWidget::closeEvent(e);
    qApp->quit();
}

void MainWindow::updateInfo() {
    const double now = nowMs(), t = refreshMs(m_preview->hwnd());
    const auto f = m_engine.frames(m_preview->hwnd(), now - 2000, now);
    double worst = 0;
    int missed = 0;
    for (size_t i = 1; i < f.size(); ++i) {
        const double d = f[i].time - f[i - 1].time;
        worst = std::max(worst, d);
        if (d > t * 1.5) ++missed;
    }
    const SIZE s = m_engine.bufferSize(m_preview->hwnd());
    RECT r{};
    GetClientRect(m_preview->hwnd(), &r);
    const std::string error = m_engine.error();
    m_info->setText(error.empty()
        ? QStringLiteral("Видеокарта: %1\nМасштаб экрана: %2 %\nЭкран: %3 Гц\nПросмотр: %4×%5, %6\n\n"
                         "За 2 секунды:\nкадров в секунду %7\nпропусков %8\nсамая долгая пауза %9 мс")
              .arg(QString::fromStdWString(m_engine.adapterName()))
              .arg(qRound(m_preview->devicePixelRatioF() * 100)).arg(qRound(1000 / t)).arg(s.cx).arg(s.cy)
              .arg(s.cx == r.right && s.cy == r.bottom ? QStringLiteral("пиксель в пиксель") : QStringLiteral("РАЗМЕР НЕ СОВПАЛ"))
              .arg(f.size() / 2.0, 0, 'f', 1).arg(missed).arg(worst, 0, 'f', 1)
        : QStringLiteral("Ошибка движка: ") + QString::fromStdString(error));
}
