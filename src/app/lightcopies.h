#pragma once
// Лёгкие копии тяжёлых видео: предложить один раз, сделать в стороне, отдать просмотру. Лежат в кэше проекта.
#include "project.h"
#include "stage.h"
#include "tasks.h"
#include <QObject>
#include <QSet>
#include <QTimer>
#include <atomic>
#include <filesystem>

class LightCopies : public QObject {
    Q_OBJECT
public:
    LightCopies(QObject *parent, Tasks &tasks, player::Stage &stage);
    // Папка кэша проекта; make создаёт её, когда есть что положить. Пусто — копий нет
    void setPlace(const std::filesystem::path &folder, std::function<void()> make);
    void setProject(const core::Project &p);
    void look();                              // какие копии уже есть; читает диск в стороне
    // Файл не успевает (или на него не хватает видеопамяти): плашка, если о нём ещё не спрашивали
    void offer(const core::Id &media, bool memory = false);
    void start(const std::string &path);
    int task(const std::string &path) const { return m_tasksOf.value(QString::fromStdString(path)); }   // 0 — не делается
    int ready() const { return m_ready; }     // сколько копий отдано просмотру

    std::function<void(core::MessageKind, const QString &title, const QString &text, const QList<MessageAction> &actions, bool sticky, qint64 ms)> tell;
    std::function<bool()> playing;            // пока идёт воспроизведение, копия ждёт
    std::function<std::uint64_t()> limit;     // сколько места в кэше можно занять
    std::function<std::uint64_t(const std::filesystem::path &)> freeSpace;   // автотест подставляет своё

    // Имя копии зависит от самого файла: поменяли файл — копия нужна новая. Пусто — файла нет
    static std::filesystem::path nameOf(const std::filesystem::path &file);

private:
    Tasks &m_tasks;
    player::Stage &m_stage;
    std::filesystem::path m_folder;
    std::function<void()> m_make;
    core::Project m_project;
    QStringList m_files;                      // видео проекта
    QHash<QString, int> m_tasksOf;
    QSet<QString> m_asked;
    int m_ready = 0;
    bool m_looking = false, m_again = false;
    std::shared_ptr<std::atomic<bool>> m_wait = std::make_shared<std::atomic<bool>>(false);
    QTimer m_watch;
};
