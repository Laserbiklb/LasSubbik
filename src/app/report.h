#pragma once
// Отчёт о неполадке: что уйдёт, архив, очередь и отправка. Всё тяжёлое — не в потоке окна.
#include "crash.h"
#include <QObject>
#include <QString>
#include <functional>
#include <memory>
#include <list>
#include <mutex>
#include <thread>

struct ReportPart {
    enum Kind { Text, Log, Dump, Project };
    Kind kind = Text;
    QString name;                             // имя в архиве
    QString path;                             // где лежит сейчас
    QByteArray packed;
    quint32 crc = 0;
    qint64 size = 0;                          // до сжатия
};

struct ReportFit {                            // что поместилось в предел
    QList<int> keep;
    bool noProject = false, noDump = false, lessLog = false;
    qint64 bytes = 0;
};

struct ReportText { QString kind, version, contact, text; };

namespace report {
inline constexpr qint64 kLimit = 49ll << 20;  // Telegram берёт от бота до 50 МБ, запас — на обёртку
inline constexpr int kText = 2000, kContact = 100, kMessage = 1000, kKeep = 5, kDays = 14;

// Собрать из программы: журнал, настройки, сведения о компьютере. Проект кладёт project, если он есть.
void makeCase(const core::CrashWhere &w, const QString &folder, const std::function<void(const core::fs::path &)> &project);
QList<ReportPart> scan(const QString &folder);          // прочитать и сжать
ReportFit fit(const QList<ReportPart> &parts, bool project, qint64 limit = kLimit);
QByteArray zip(const QList<ReportPart> &parts, const ReportFit &f, const ReportText &t);
QString message(const ReportText &t);                   // подпись в Telegram, до 1000 знаков
QByteArray body(const QByteArray &zip, const ReportText &t);
QString fileName(const QString &version);
QString sizeText(qint64 bytes);                         // «240 КБ»
QString filesText(int n);                               // «3 файла»
// Папка случая живёт, пока она кому-то нужна
class CaseFolder {
public:
    explicit CaseFolder(QString path) : m_path(std::move(path)) {}
    ~CaseFolder();
    CaseFolder(const CaseFolder &) = delete;
    CaseFolder &operator=(const CaseFolder &) = delete;
    const QString &path() const { return m_path; }
private:
    const QString m_path;
};
// Работа в фоне; done — в потоке окна, если owner ещё есть. Закрыть окно можно не дожидаясь
void background(QObject *owner, std::function<void()> job, std::function<void()> done);
void sweep(const QString &data);                        // забытые копии старше суток
}  // namespace report

class ReportSender : public QObject {
public:
    enum Result { Sent, Offline, Refused };
    explicit ReportSender(const QString &data, QObject *parent = nullptr);
    ~ReportSender() override;                 // недосланное остаётся в очереди
    static QString address();                 // посредник; пусто — отправлять некуда
    void send(const QByteArray &body, std::function<void(Result, const QString &why)> done);
    void flush(std::function<void(int sent)> done = {});  // то, что ждёт интернета
    QStringList waiting() const;
    QString contact() const;
    void setContact(const QString &c);
    std::function<qint64()> clock;            // для проверок

private:
    struct Answer { Result result; int code; };
    Answer post(const QString &file);
    void prune();
    void run(std::function<void()> work);
    const QString m_folder;
    std::list<std::thread> m_threads;
    std::mutex m_mutex, m_one;
    void *m_request = nullptr;
    bool m_stop = false;
    std::atomic<bool> m_flushing{false};
};
