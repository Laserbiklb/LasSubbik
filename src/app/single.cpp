#include "single.h"
#include <QCoreApplication>
#include <QTimer>

QString instanceName(const QString &folder) { return QString::fromStdWString(handoff::instanceName(folder.toStdWString())); }

SingleInstance::SingleInstance(const QString &name) : m_name(name.toStdWString()) { take(); }

void SingleInstance::take() {
    m_mutex = CreateMutexW(nullptr, FALSE, (L"Local\\" + m_name).c_str());
    // Мьютекс занят копией с другими правами — тоже «уже запущена»
    m_first = m_mutex ? GetLastError() != ERROR_ALREADY_EXISTS : GetLastError() != ERROR_ACCESS_DENIED;
    if (!m_first && m_mutex) CloseHandle(std::exchange(m_mutex, nullptr));  // иначе имя осталось бы занятым и после первой копии
}

SingleInstance::~SingleInstance() {
    if (m_window) { RemovePropW(m_window, m_name.c_str()); QCoreApplication::instance()->removeNativeEventFilter(this); }
    if (m_mutex) CloseHandle(m_mutex);
}

void SingleInstance::listen(HWND w) {
    m_window = w;
    SetPropW(w, m_name.c_str(), HANDLE(1));
    ChangeWindowMessageFilterEx(w, WM_COPYDATA, MSGFLT_ALLOW, nullptr);  // и от копии с меньшими правами
    QCoreApplication::instance()->installNativeEventFilter(this);
}

bool SingleInstance::callFirst(const QString &file) {
    if (handoff::call(m_name, file.toStdWString()) != handoff::Reply::None) return true;
    take();
    return !m_first;
}

bool SingleInstance::nativeEventFilter(const QByteArray &, void *message, qintptr *result) {
    const MSG *m = static_cast<MSG *>(message);
    if (m->message != WM_COPYDATA || m->hwnd != m_window) return false;
    const auto *c = reinterpret_cast<const COPYDATASTRUCT *>(m->lParam);
    if (!c || c->dwData != handoff::kMagic) return false;
    if (closing && closing()) { *result = handoff::kClosing; return true; }
    const qsizetype n = qsizetype(c->cbData / sizeof(wchar_t));
    const QString file = n > 0 && c->lpData ? QString::fromWCharArray(static_cast<const wchar_t *>(c->lpData), n).section(QChar(0), 0, 0) : QString();
    // Тот, кто просит, ждёт ответа: отвечаем сразу, дело делаем потом
    QTimer::singleShot(0, QCoreApplication::instance(), [this, file] { if (onCall) onCall(file); });
    if (result) *result = handoff::kTaken;
    return true;
}
