#pragma once
// Настройки: один файл в «AppData\Roaming\LasSubbik 2». Пишутся через 0,5 с после последней правки.
#include <QJsonObject>
#include <QObject>
#include <QTimer>

class Settings : public QObject {
public:
    explicit Settings(const QString &folder);
    ~Settings() override;
    static QString defaultFolder();
    QJsonValue value(const QString &key) const { return m_data.value(key); }
    void set(const QString &key, const QJsonValue &v);
    bool save();  // сразу, без ожидания
    QString path() const;

private:
    QString m_folder;
    QJsonObject m_data;
    QTimer m_timer;
    bool m_dirty = false;
};
