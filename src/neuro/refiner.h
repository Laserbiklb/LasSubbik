#pragma once
// «Стереть», «Максимум»: DiffuEraser дорабатывает посчитанное «Хорошо»
#include "painter.h"
#include "refining.h"

namespace neuro {

inline constexpr int kRefineDots = 640 * 352;              // на видеокарте с 12 ГБ больше не помещается
inline int refineDots(std::uint64_t own) { return own >= 20ull << 30 ? 960 * 544 : kRefineDots; }

using Noise = std::function<std::vector<float>(std::size_t)>;
// Кадры, дыры на них и посчитанное «Хорошо» (prior); кадров не меньше 22. Возвращает те же кадры с дорисованными дырами.
// dots — больше точек нейросеть за раз не видит: участок уменьшается сам, готовое возвращается к прежнему размеру.
// Бросает Stopped, Trouble и NoCard
std::vector<core::Pixels> refined(Bench &bench, const std::filesystem::path &folder, const std::vector<core::Pixels> &frames, const std::vector<core::Hole> &holes,
                                  const std::vector<core::Pixels> &prior, std::stop_token stop, const std::function<void(double)> &progress = {}, int dots = kRefineDots, bool cpu = false,
                                  Noise noise = {}, bool tint = true);

}  // namespace neuro
