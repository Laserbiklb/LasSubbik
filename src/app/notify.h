#pragma once
// Уведомление Windows, когда окно свёрнуто или не активно. Значок у часов виден только минуту.
#include <QObject>
#include <QTimer>
#include <functional>
class QSystemTrayIcon;
class QWidget;

class Notifier : public QObject {
public:
    explicit Notifier(QWidget *window);
    void show(const QString &title, const QString &text, bool error);
    std::function<void()> onClick;            // поднять окно
    std::function<void(const QString &, const QString &)> instead;  // автотест: не трогать область уведомлений
    bool iconVisible() const;
    // Надо ли: ошибка и загрузка — всегда, остальное — если шло дольше 20 с
    static bool worth(bool windowActive, bool error, bool download, qint64 ms) { return !windowActive && (error || download || ms > 20000); }

private:
    QSystemTrayIcon *m_icon = nullptr;
    QTimer m_hide;
};
