#pragma once
// Контур картинки по прозрачности: от него обводка, тень и сияние. Глава «Обводка, тень, фон и сияние у картинки».
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace core {

using Loop = std::vector<std::pair<double, double>>;       // замкнутая линия, точки — в долях картинки
struct Traced {
    std::vector<Loop> loops;                               // просветы идут в обратную сторону
    bool glass = false;                                    // внутри есть полупрозрачное: сквозь него видно, что под картинкой
};
// alpha — от 0 до 1, по одной на точку; край — где непрозрачность 50 %. crop — слева, сверху, справа, снизу, в долях
Traced traceShape(std::span<const float> alpha, int w, int h, const double (&crop)[4]);
Traced plainShape(const double (&crop)[4]);                // картинка без прозрачности — рамка

}  // namespace core
