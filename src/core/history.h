#pragma once
// Отмена и история. Шаг хранит разницу «было → стало». Один жест — один шаг.
#include "project.h"
#include <mutex>

namespace core {

class Step {
public:
    Step(std::int64_t serial, std::string title, std::int64_t time, std::vector<Change> changes);
    // Прочитанный из файла: правки разбираются, только когда до шага дошла отмена
    Step(std::int64_t serial, std::string title, std::int64_t time, std::string raw);
    const std::int64_t serial;               // растёт, не повторяется
    const std::string title;
    const std::int64_t time;                 // мс, часы компьютера
    const std::vector<Change> &changes() const;
    std::string raw() const;                 // правки текстом — для файла и журнала
    const std::string &stored() const { return m_raw; }      // прочитанный из файла текст, без копии; у нового шага пусто: его правки уже разобраны
    bool broken() const { changes(); return m_broken; }

private:
    mutable std::once_flag m_once;
    mutable std::vector<Change> m_changes;
    mutable bool m_broken = false;
    std::string m_raw;
};
using StepPtr = std::shared_ptr<const Step>;

// Проект вместе с историей. Копируется быстро: внутри указатели.
struct State {
    Project project;
    std::vector<StepPtr> steps;
    std::size_t pos = 0;                     // сколько шагов сделано; дальше — отменённые
    std::int64_t base = 0;                   // номер состояния до первого шага
    std::int64_t next = 1;
    std::int64_t id() const { return pos ? steps[pos - 1]->serial : base; }  // какое это состояние
};

class Document {
public:
    explicit Document(int limit = 1000) : m_limit(limit) {}
    const State &state() const { return m_state; }
    // Что показывать: во время жеста — ещё не записанный проект
    const Project &project() const { return m_live ? *m_live : m_state.project; }
    void reset(State s);
    void setLimit(int n);
    int limit() const { return m_limit; }

    void preview(Project p) { m_live = std::make_unique<Project>(std::move(p)); }  // жест идёт
    void cancelPreview() { m_live.reset(); }
    // Записать шаг; ничего не изменилось — шага нет. Тот же ключ, что у прошлого шага подряд, — шаг дополняется.
    // back — что вернёт отмена у изменённого, если это не совсем то, что было
    bool commit(Project p, std::string title, std::int64_t time, const std::string &mergeKey = {}, const Project *back = nullptr);
    bool canUndo() const { return m_state.pos > 0; }
    bool canRedo() const { return m_state.pos < m_state.steps.size(); }
    // Шаги, что ничего не меняют (увели и вернули), перешагиваются
    bool undo() { if (!canUndo()) return false; std::size_t n = m_state.pos - 1; while (n > 0 && m_state.steps[n]->changes().empty()) --n; return goTo(n); }
    bool redo() { if (!canRedo()) return false; std::size_t n = m_state.pos + 1; while (n < m_state.steps.size() && m_state.steps[n - 1]->changes().empty()) ++n; return goTo(n); }
    bool goTo(std::size_t pos);              // false — шаг не прочитался, проект не изменён

    // Для журнала восстановления
    std::function<void(const StepPtr &, bool amended)> onStep;
    std::function<void()> onGo;

private:
    void trim();
    State m_state;
    std::unique_ptr<Project> m_live;
    int m_limit;
    std::string m_mergeKey;
};

// Повтор действий из журнала — теми же правилами
void addStep(State &s, StepPtr step, bool amended, int limit);
bool goTo(State &s, std::size_t pos);
bool goToId(State &s, std::int64_t id);

}  // namespace core
