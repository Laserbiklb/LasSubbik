#include "app.h"
#include "popup.h"
#include "theme.h"
#include <QHash>
#include <QIcon>
#include <QTimer>
#include <chrono>

namespace {
GuardBlock *g_block = nullptr;
const char *g_action = "";
void (*g_other)(QtMsgType, const QMessageLogContext &, const QString &) = nullptr;
void onQtMessage(QtMsgType t, const QMessageLogContext &c, const QString &s) {
    if (core::Log *l = core::theLog(); l && t != QtDebugMsg)
        l->foreign(t == QtInfoMsg ? core::LogLevel::Info : t == QtWarningMsg ? core::LogLevel::Warning : core::LogLevel::Error, "qt", s.toStdString());
    if (g_other) g_other(t, c, s);
}
}  // namespace

bool prepareApp(QApplication &app, QTranslator &tr) {
    const bool ok = tr.load(QStringLiteral(":/i18n/lassubbik_ru.qm"));
    app.installTranslator(&tr);
    // Значок окон, панели задач и уведомлений лежит в самой программе под номером 1
    QIcon icon;
    for (const int px : {16, 20, 24, 32, 40, 48, 64, 256})
        if (const HICON h = HICON(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, px, px, 0))) { icon.addPixmap(QPixmap::fromImage(QImage::fromHICON(h))); DestroyIcon(h); }
    if (!icon.isNull()) app.setWindowIcon(icon);
    theme::apply();
    new Tooltips(&app);
    return ok;
}

void noteAction(const QString &id) {
    static QHash<QString, QByteArray> names;
    auto it = names.find(id);
    if (it == names.end()) it = names.insert(id, id.toLatin1());
    g_action = it->constData();
    if (g_block) putText(g_block->action, it->toStdString());
    core::note("do", {{"action", core::Word::known(g_action)}});
}
const char *currentAction() { return g_action; }
GuardBlock *guardBlock() { return g_block; }

App *App::s_app = nullptr;

App::App(int &argc, char **argv) : QApplication(argc, argv) {
    s_app = this;
    m_hook = SetWindowsHookExW(WH_GETMESSAGE, hook, nullptr, GetCurrentThreadId());
    g_other = qInstallMessageHandler(onQtMessage);
    m_beat.setInterval(1000);
    connect(&m_beat, &QTimer::timeout, this, [this] {
        ++m_block->beat;
        // Завершение Windows отменили — программа работает дальше
        if (m_ends && m_block->beat > quint64(m_ends) + 30) { m_ends = 0; m_block->state = GuardBlock::Running; }
    });
}

App::~App() {
    UnhookWindowsHookEx(m_hook);
    qInstallMessageHandler(g_other);
    g_block = nullptr;
    s_app = nullptr;
}

void App::watch(GuardBlock *b) {
    m_block = g_block = b;
    if (!b) return;
    ++b->beat;
    m_beat.start();
}

void App::windowsEnds() {
    if (!m_block) return;
    m_ends = qint64(m_block->beat.load());
    m_block->state = GuardBlock::Closing;
}

LRESULT CALLBACK App::hook(int code, WPARAM w, LPARAM l) {
    if (s_app && code >= 0) { ++s_app->m_loops; s_app->flush(); }
    return CallNextHookEx(nullptr, code, w, l);
}

void App::flush() {
    if (m_pending <= 0) return;
    const double ms = std::exchange(m_pending, 0);
    core::warn("slow", {{"ms", ms}, {"in", core::Word::known(m_pendingWhat)}, {"after", core::Word::known(*g_action ? g_action : "start")}});
    if (onSlow) onSlow(ms, m_pendingWhat);
}

bool App::notify(QObject *o, QEvent *e) {
    const quint64 loops = m_loops;
    // Виджет может удалиться внутри события; имя класса — постоянная строка
    const char *what = o->metaObject()->className();
    const auto t = std::chrono::steady_clock::now();
    const bool r = QApplication::notify(o, e);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
    // Внешнее событие длиннее вложенного и заменяет его. Внутри крутился цикл (окно Windows) — это не задержка
    if (ms > kSlow && loops == m_loops) { m_pending = ms; m_pendingWhat = what; }
    return r;
}
