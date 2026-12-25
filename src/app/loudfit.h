#pragma once
// «При добавлении файла приводить звук к −14 LUFS»: файлы меряются в стороне, громкость ставится одним шагом на весь импорт.
#include "fit.h"
#include "fitmark.h"
#include <QObject>
#include <QTimer>
#include <functional>

class LoudFit : public QObject {
public:
    explicit LoudFit(QObject *parent);
    ~LoudFit() override { m_stop.request_stop(); }
    // Проект изменился: нет ли ждущих клипов
    void look(const core::Project &p, const core::Id &project);
    bool idle() const { return !m_busy && !m_timer.isActive(); }
    std::function<bool()> free;                // сейчас можно ставить шаг: не тянут, не пишут, отменённых шагов нет
    // Шаг «Громкость к −14»; back — что вернёт его отмена: прежний звук, но без пометок
    std::function<void(core::Project, const core::Project &back)> apply;
    std::shared_ptr<sound::FitStore> store() const { return m_store; }      // тем же пользуется рендер
    struct File { QString name; double lufs = 0; bool effects = false; };
    std::function<void(const QList<File> &)> told;
    std::function<void(const QString &name)> failed;

private:
    void next();
    struct Got { std::optional<core::FitSound> sound; File file; bool bad = false; };
    core::Project m_project;
    core::Id m_id;
    std::map<core::Id, Got> m_got;             // измеренные файлы этого проекта
    std::set<core::Id> m_done, m_lost;         // импорты, которым уже ставили: отмена шага их не возвращает; файлы, которых нет
    const std::shared_ptr<sound::FitStore> m_store = std::make_shared<sound::FitStore>();
    bool m_busy = false;
    std::stop_source m_stop;
    QTimer m_timer;
};
