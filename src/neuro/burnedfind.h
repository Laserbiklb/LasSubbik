#pragma once
// Поиск вшитых субтитров: кадры через равные промежутки, чтение, потом точные края и путь каждой надписи. Правила — в core/burned
#include "burned.h"
#include "eyes.h"
#include <future>

namespace neuro {

struct BurnedJob {
    std::vector<core::BurnedSpan> where;
    double fps = 30;
    core::Part region;                             // доли кадра
    // Пусто — кадра не будет: остановили или не собрался. Зовётся из разных потоков, но по одному
    std::function<std::shared_ptr<const core::Dots>(std::int64_t frame)> picture;
};
struct BurnedDoing { bool loading = false, gpu = false; int found = 0, now = 0, of = 0; double part = 0; };    // of — уточняются края

// Видеокарта не справилась — run зовётся ещё раз и продолжает с того же места
class BurnedFinder {
public:
    BurnedFinder(BurnedJob job, Sight sight) : m_job(std::move(job)), m_sight(std::move(sight)) {}
    void run(Room &r, const std::function<void(const BurnedDoing &)> &progress);
    const std::vector<core::Burned> &done() const { return m_done; }       // уточнённые до конца
    int looked() const { return m_looked; }        // сколько кадров прочитано: остальные не изменились

private:
    std::shared_ptr<const core::Dots> picture(Room &r, std::int64_t frame);
    std::vector<core::SeenText> texts(Room &r, const core::Dots &whole, const core::Dots &view, const core::Cell &field, bool again = false);
    // Следующий кадр готовится, пока нейросеть читает этот; picture зовётся всегда по одному
    std::future<std::shared_ptr<const core::Dots>> m_ahead;
    std::int64_t m_aheadFrame = -1;
    const BurnedJob m_job;
    const Sight m_sight;
    core::BurnedSearch m_search;
    std::size_t m_stretch = 0;
    std::int64_t m_next = -1;
    bool m_seen = false;                           // всё просмотрено, идут края
    std::vector<core::Burning> m_all;
    // Строки прошлого раза: стоит там же и выглядит так же — не читается, но каждый четвёртый раз — всё равно
    struct Line { core::Cell at; std::vector<float> look; std::optional<core::ReadLine> said; int age = 0; };
    std::vector<Line> m_known;
    core::Dots m_last;                             // прошлая вырезка, каждая четвёртая точка
    std::vector<core::SeenText> m_lines;
    std::vector<core::Burned> m_done;
    std::size_t m_refined = 0;
    int m_looked = 0;
    double m_part = 0;
};

}  // namespace neuro
