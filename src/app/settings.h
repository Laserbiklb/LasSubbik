#pragma once
// Настройки: один файл в «AppData\Roaming\LasSubbik 2». Пишутся через 0,5 с после последней правки.
// Рядом лежит прошлая удачная копия: испорченный файл заменяется ею.
#include <QJsonObject>
#include <QObject>
#include <QTimer>

class Settings : public QObject {
    Q_OBJECT
public:
    enum Start { Fresh, Read, FromCopy, Broken };  // Broken — испорчен, а копии нет
    explicit Settings(const QString &folder);
    ~Settings() override;
    static QString defaultFolder();
    Start start() const { return m_start; }
    QJsonValue value(const QString &key) const { return m_data.value(key); }
    void set(const QString &key, const QJsonValue &v);
    void remove(const QString &key);
    bool save();  // сразу, без ожидания
    QString path() const;

    // Ключи сервисов («groq», «assemblyai», «deepl»): в файле только зашифрованные
    QString secret(const QString &service) const;
    bool setSecret(const QString &service, const QString &key);  // пустой — стереть

signals:
    void changed(const QString &key);

private:
    bool read(const QString &file, QJsonObject &out, bool &exists) const;
    QString copyPath() const;
    void touch(const QString &key);
    QString m_folder;
    QJsonObject m_data;
    QTimer m_timer;
    Start m_start = Fresh;
    bool m_dirty = false;
};
