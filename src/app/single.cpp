#include "single.h"
#include <QCoreApplication>

QString instanceName(const QString &folder) { return QStringLiteral("LasSubbik2.") + QString::number(qHash(folder.toLower(), 0), 16); }

SingleInstance::SingleInstance(const QString &name) : m_name(name.toStdWString()) {
    m_mutex = CreateMutexW(nullptr, FALSE, (L"Local\\" + m_name).c_str());
    // Мьютекс занят копией с другими правами — тоже «уже запущена»
    m_first = m_mutex ? GetLastError() != ERROR_ALREADY_EXISTS : GetLastError() != ERROR_ACCESS_DENIED;
    m_message = RegisterWindowMessageW((m_name + L".show").c_str());
}

SingleInstance::~SingleInstance() {
    if (m_window) { RemovePropW(m_window, m_name.c_str()); QCoreApplication::instance()->removeNativeEventFilter(this); }
    if (m_mutex) CloseHandle(m_mutex);
}

void SingleInstance::listen(HWND w) {
    m_window = w;
    SetPropW(w, m_name.c_str(), HANDLE(1));
    ChangeWindowMessageFilterEx(w, m_message, MSGFLT_ALLOW, nullptr);  // и от копии с меньшими правами
    QCoreApplication::instance()->installNativeEventFilter(this);
}

bool SingleInstance::callFirst() const {
    struct Find { const wchar_t *name; HWND found; } f{m_name.c_str(), nullptr};
    // Первая копия может ещё запускаться — подождём её окно
    for (int i = 0; i < 100 && !f.found; ++i) {
        EnumWindows([](HWND h, LPARAM p) -> BOOL {
            auto *d = reinterpret_cast<Find *>(p);
            if (GetPropW(h, d->name)) d->found = h;
            return !d->found;
        }, LPARAM(&f));
        if (!f.found) Sleep(50);
    }
    if (!f.found) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(f.found, &pid);
    AllowSetForegroundWindow(pid);  // только что запущенной копии Windows разрешает передать право выйти вперёд
    return PostMessageW(f.found, m_message, 0, 0);
}

bool SingleInstance::nativeEventFilter(const QByteArray &, void *message, qintptr *) {
    if (static_cast<MSG *>(message)->message != m_message) return false;
    if (onCall) onCall();
    return true;
}
