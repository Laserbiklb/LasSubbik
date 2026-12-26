#pragma once
// Звук глазами нейросети отпечатков голоса: 80 полос высоты, как в Kaldi, сто столбцов в секунду. Звук — моно 16 кГц.
#include <cstddef>
#include <vector>

namespace hear {

inline constexpr int kVoiceBands = 80, kVoiceHop = 160, kVoiceLook = 400;
// Столбцы подряд, по 80 чисел. Звук короче 400 отсчётов — пусто. Среднее не вычтено: оно своё у каждого окна
std::vector<float> fbankOf(const float *x, std::size_t n);

}  // namespace hear
