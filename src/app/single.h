#pragma once
// Запускается только одна копия программы: вторая показывает окно первой и закрывается.
#include <QAbstractNativeEventFilter>
#include <QString>
#include <functional>
#include <windows.h>

QString instanceName(const QString &folder);

class SingleInstance : public QAbstractNativeEventFilter {
public:
    explicit SingleInstance(const QString &name);
    ~SingleInstance() override;
    bool first() const { return m_first; }
    bool callFirst() const;           // попросить первую копию показаться
    void listen(HWND window);         // первая копия: ждать просьб
    std::function<void()> onCall;
    bool nativeEventFilter(const QByteArray &, void *message, qintptr *) override;

private:
    HANDLE m_mutex = nullptr;
    bool m_first = false;
    UINT m_message = 0;
    std::wstring m_name;
    HWND m_window = nullptr;
};
