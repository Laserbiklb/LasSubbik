#pragma once
// Долгие задачи: порядок в полоске внизу, очередь к видеокарте, сколько осталось. Сами задачи выполняет окно.
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace core {

enum class TaskGroup { Render, Hand, Download, Background };  // в таком порядке они и показываются
enum class TaskLane { Free, Gpu, Download };                  // Free — идёт сразу, в остальных — по одной

struct Task {
    int id = 0;
    TaskGroup group = TaskGroup::Hand;
    TaskLane lane = TaskLane::Free;
    std::string kind;                         // «speech»: по нему помнится, свёрнуто ли окно
    bool waiting = false;                     // стоит в очереди
    double part = -1;                         // 0…1, меньше нуля — неизвестно
    std::int64_t started = 0;                 // мс; у ждущей — 0
    struct Sample { std::int64_t at; double part; };
    std::deque<Sample> samples;

    // Сколько осталось, мс; −1 — пока не понять
    std::int64_t left(std::int64_t now) const;
};

class TaskList {
public:
    int add(TaskGroup g, TaskLane l, std::string kind, std::int64_t now);
    void progress(int id, double part, std::int64_t now);
    // Задача кончилась; возвращает ту, чья очередь подошла, 0 — никого
    int finish(int id, std::int64_t now);
    const Task *find(int id) const;
    std::vector<const Task *> ordered() const;
    std::size_t size() const { return m_tasks.size(); }
    bool any(TaskGroup g) const;

private:
    std::vector<Task> m_tasks;
    int m_next = 1;
};

// «2 мин»: число и что оно значит. До минуты — секунды шагом 5, дальше минуты, от часа — часы и минуты
struct TimeLeft { int hours = 0, minutes = 0, seconds = 0; };
TimeLeft roundLeft(std::int64_t ms);

int percent(double part);                     // 100 — только когда всё

}  // namespace core
