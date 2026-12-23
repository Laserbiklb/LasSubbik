#include "tasklist.h"
#include <algorithm>
#include <cmath>

namespace core {

constexpr std::int64_t kWindow = 30000, kFirst = 2000;  // скорость — за последние 30 с, раньше 2 с не гадаем

std::int64_t Task::left(std::int64_t now) const {
    if (waiting || part < 0 || samples.size() < 2) return -1;
    if (part >= 1) return 0;
    const Sample &a = samples.front(), &b = samples.back();
    // Давно нет хода — срок растёт вместе с простоем, а не стоит на месте
    const std::int64_t dt = std::max(b.at, now) - a.at;
    const double dp = b.part - a.part;
    if (dt < kFirst || dp <= 0) return -1;
    const double ms = (1 - b.part) / dp * double(dt);
    return ms > 100. * 3600 * 1000 ? -1 : std::int64_t(ms);
}

int TaskList::add(TaskGroup g, TaskLane l, std::string kind, std::int64_t now) {
    Task t;
    t.id = m_next++;
    t.group = g;
    t.lane = l;
    t.kind = std::move(kind);
    t.waiting = l != TaskLane::Free && std::any_of(m_tasks.begin(), m_tasks.end(), [l](const Task &o) { return o.lane == l; });
    t.started = t.waiting ? 0 : now;
    m_tasks.push_back(std::move(t));
    return m_tasks.back().id;
}

void TaskList::progress(int id, double part, std::int64_t now) {
    const auto t = std::find_if(m_tasks.begin(), m_tasks.end(), [id](const Task &o) { return o.id == id; });
    if (t == m_tasks.end() || std::isnan(part)) return;
    part = std::min(part, 1.);
    // Пошла назад (новый шаг, файл скачивается заново) — считаем скорость сначала
    if (part < t->part) t->samples.clear();
    t->part = part;
    if (part < 0) { t->samples.clear(); return; }
    if (t->samples.size() > 1 && now - t->samples[t->samples.size() - 2].at < 250) t->samples.back() = {now, part};
    else t->samples.push_back({now, part});
    while (t->samples.size() > 2 && now - t->samples[1].at >= kWindow) t->samples.pop_front();
}

int TaskList::finish(int id, std::int64_t now) {
    const auto t = std::find_if(m_tasks.begin(), m_tasks.end(), [id](const Task &o) { return o.id == id; });
    if (t == m_tasks.end()) return 0;
    const TaskLane lane = t->lane;
    const bool waited = t->waiting;
    m_tasks.erase(t);
    if (waited || lane == TaskLane::Free) return 0;
    Task *next = nullptr;
    for (Task &o : m_tasks) if (o.lane == lane && o.waiting && (!next || o.group < next->group)) next = &o;
    if (!next) return 0;
    next->waiting = false;
    next->started = now;
    return next->id;
}

const Task *TaskList::find(int id) const {
    for (const Task &t : m_tasks) if (t.id == id) return &t;
    return nullptr;
}

std::vector<const Task *> TaskList::ordered() const {
    std::vector<const Task *> r;
    for (const Task &t : m_tasks) r.push_back(&t);
    // Ждущая не заслоняет ту, что идёт
    std::stable_sort(r.begin(), r.end(), [](const Task *a, const Task *b) { return a->group != b->group ? a->group < b->group : a->waiting < b->waiting; });
    return r;
}

bool TaskList::any(TaskGroup g) const { return std::any_of(m_tasks.begin(), m_tasks.end(), [g](const Task &t) { return t.group == g; }); }

TimeLeft roundLeft(std::int64_t ms) {
    const std::int64_t s = std::max<std::int64_t>((ms + 4999) / 5000 * 5, 5);
    if (s < 60) return {0, 0, int(s)};
    const std::int64_t m = std::max<std::int64_t>((ms + 30000) / 60000, 1);
    if (m < 60) return {0, int(m), 0};
    const std::int64_t r = (m + 2) / 5 * 5;       // «1 ч 20 мин» — шагом 5 минут
    return {int(r / 60), int(r % 60), 0};
}

int percent(double part) { return part >= 1 ? 100 : std::clamp(int(part * 100 + 1e-9), 0, 99); }

}  // namespace core
