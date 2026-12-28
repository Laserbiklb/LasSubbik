#pragma once
// Стартовый экран: листы WinStart, WinStartFirst и WinStartRestore.
#include "controls.h"
#include <QDateTime>
#include <QImage>
#include <QScrollArea>

struct RecentProject {
    QString path;
    QDateTime time;
    bool missing = false;
    QImage frame;                             // где остановились; пусто — «нет кадра»
    QString name() const;
};
struct PendingWork { QString name; QDateTime time; QString otherVersion; };  // otherVersion — чьей версии работа

// «сегодня, 18:20», «вчера, 21:40», «20 декабря», «20 декабря 2025»
QString cardTime(const QDateTime &t, const QDateTime &now);
// «18:52», «вчера, 21:40», «20 декабря, 10:15»
QString workTime(const QDateTime &t, const QDateTime &now);

class ProjectCard : public Control {
public:
    ProjectCard(const RecentProject &p, QWidget *parent);
    Button *removeButton() const { return m_remove; }
    const RecentProject &project() const { return m_project; }

protected:
    void paintEvent(QPaintEvent *) override;
    bool event(QEvent *e) override;

private:
    RecentProject m_project;
    Button *m_remove;
};

class StartScreen : public QScrollArea {
public:
    explicit StartScreen(QWidget *parent);
    void show(const QList<RecentProject> &recent, const QList<PendingWork> &work, bool first);
    void setDropHot(bool on);                 // над окном держат файл
    const QList<ProjectCard *> &cards() const { return m_cards; }
    Button *openButton() const { return m_open; }
    Button *filesButton() const { return m_files; }
    QList<Button *> restoreButtons() const { return m_restore; }
    QList<Button *> discardButtons() const { return m_discard; }

    std::function<void()> onOpen, onFiles, onGuide;
    std::function<void(int)> onRecent, onRemove, onRestore, onDiscard;

protected:
    void resizeEvent(QResizeEvent *e) override;

private:
    class Page;
    void arrange();
    Page *m_page;
    Button *m_files, *m_open;
    QList<ProjectCard *> m_cards;
    QList<Button *> m_restore, m_discard;
};
