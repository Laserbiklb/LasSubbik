#pragma once
// Форма предмета одной ломаной: из ответа нейросети и в запись ключа. Глава «Чистка кадра», «Форма»: контур и точки.
#include "sheet.h"
#include <string>
#include <string_view>
#include <vector>

namespace core {

inline constexpr std::size_t kFormMost = 90;               // точек у контура
// chance — ответ нейросети w × h: больше нуля — предмет. Самая большая часть, без дыр; aspect — ширина кадра к высоте.
// Точки — в долях кадра, край между точками ответа — по прямой. Пусто — предмета нет
std::vector<Spot> formLine(const float *chance, int w, int h, double aspect);
double formArea(const std::vector<Spot> &v);               // по часовой — больше нуля

// Контур в долях своей рамки: по четыре знака на точку, шаг 1/4095
std::string packForm(const std::vector<Spot> &v);
std::vector<Spot> unpackForm(std::string_view s);          // испорчено — пусто

}  // namespace core
