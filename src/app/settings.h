#pragma once
// Настройки: один файл в «AppData\Roaming\LasSubbik 2». Пишутся через 0,5 с после последней правки.
// Пишет свой поток: занятый диск окно не держит.
// Рядом лежит прошлая удачная копия: испорченный файл заменяется ею.
#include "home.h"
#include <QJsonObject>
#include <QObject>
#include <QTimer>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

const core::Home &programHome();              // где лежат файлы программы: «Данные» в её папке или выбранное место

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
    bool save();  // сразу и с ожиданием диска: закрытие программы и отчёт, где без записи нельзя
    // Сразу, но не ждать; done — потом, в потоке окна: вышло ли
    void saveSoon(std::function<void(bool)> done = {});
    static inline std::function<void()> onWrite;  // для тестов: зовётся перед записью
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
    // Правки считаются: записано всё, когда номера равны
    bool dirty() const { return m_change != m_written; }
    bool write(const QJsonObject &data, int change);  // из любого потока
    void run(std::stop_token stop);
    int m_change = 0;
    std::atomic<int> m_written{0};
    std::mutex m_disk;                            // пишет кто-то один
    std::mutex m_lock;                            // задание; держится микросекунды
    std::condition_variable_any m_wake;
    bool m_has = false;
    QJsonObject m_next;
    int m_nextChange = 0;
    std::vector<std::function<void(bool)>> m_done;
    std::jthread m_thread;                        // последним: останавливается первым
};
