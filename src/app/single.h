#pragma once
// Запускается только одна копия программы: вторая передаёт ей свой файл и закрывается.
#include "handoff.h"
#include <QAbstractNativeEventFilter>
#include <QString>
#include <functional>

QString instanceName(const QString &folder);

class SingleInstance : public QAbstractNativeEventFilter {
public:
    explicit SingleInstance(const QString &name);
    ~SingleInstance() override;
    bool first() const { return m_first; }
    // Попросить первую копию показаться и открыть файл. false — она закрылась, теперь первая — мы
    bool callFirst(const QString &file);
    void listen(HWND window);         // первая копия: ждать просьб
    std::function<void(const QString &file)> onCall;
    std::function<bool()> closing;    // уже закрывается: файл пусть берёт следующий запуск
    bool nativeEventFilter(const QByteArray &, void *message, qintptr *result) override;

private:
    void take();
    HANDLE m_mutex = nullptr;
    bool m_first = false;
    std::wstring m_name;
    HWND m_window = nullptr;
};
