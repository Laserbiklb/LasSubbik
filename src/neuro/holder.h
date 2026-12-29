#pragma once
// Слежение «За предметом» и «За поверхностью»: TAPNext++ ведёт сетку точек, общее движение считает core/surface.
#include "bench.h"
#include "reading.h"
#include "surface.h"
#include <optional>

namespace neuro {

inline constexpr int kDotSide = 256;                       // что видит нейросеть; точки — в её точках, x и y
// forgot — помощник перезапускался, память пропала: сетку надо поставить заново
struct DotSeen { std::vector<core::Spot> at; std::vector<bool> seen; bool forgot = false; };
// Следующий кадр 3 × 256 × 256 (−1…1). start не пуст — новая сетка на этом кадре. Бросает Stopped и Trouble
using DotNet = std::function<DotSeen(const std::vector<float> &pixels, const std::vector<core::Spot> &start, std::stop_token stop)>;

class DotMemory {
public:
    DotMemory(std::shared_ptr<Bench> bench, std::filesystem::path folder) : m_bench(std::move(bench)), m_folder(std::move(folder)) {}
    DotSeen step(const std::vector<float> &pixels, const std::vector<core::Spot> &start, std::stop_token stop);
    const Bench::Done &how() const { return m_how; }

private:
    const std::shared_ptr<Bench> m_bench;
    const std::filesystem::path m_folder;
    KeptPtr m_state;                                       // лежит там, где считается
    std::vector<core::Spot> m_start;
    bool m_cpu = false;
    Bench::Done m_how;
};

struct HoldJob {
    core::MaskLook look;                                   // форма маски на первом кадре
    core::MaskBox box;                                     // и где она, точки кадра проекта
    std::int64_t from = 0, to = 0;                         // кадры таймлайна, оба входят; to меньше from — назад
    int w = 0, h = 0;                                      // кадр проекта; картинка может быть меньше
    double fps = 25;
    bool surface = false;
    std::function<std::shared_ptr<const core::Dots>(std::int64_t frame)> picture;      // пусто — кадра не будет
};
struct HoldEnd {
    std::vector<core::PathAt> found;                       // первый кадр — всегда, на месте
    int missed = 0;                                        // кадров без предмета между найденными
    std::int64_t lost = -1;                                // последний кадр, где он ещё был; −1 — не терялся
    bool stopped = false;
    bool broken = false;                                   // сбой посреди работы: найденное — в found
    bool blank = false;                                    // зацепиться не за что: под маской однородная картинка
    int grids = 0;                                         // сколько раз ставили сетку
};
// progress(пройдено кадров, всего, кадр нашёлся)
HoldEnd holdOn(const HoldJob &job, const DotNet &net, std::stop_token stop, const std::function<void(int, int, bool)> &progress = {});

}  // namespace neuro
