#pragma once
// Звук глазами нейросетей распознавания: 128 полос высоты, сто столбцов в секунду. Звук — моно 16 кГц.
#include <cstddef>
#include <vector>

namespace hear {

inline constexpr int kRate = 16000, kBands = 128, kHop = 160;
inline constexpr int kChunk = 100, kChunkTokens = 13;      // кусок в секунду даёт 13 меток

struct Mel {
    int frames = 0;
    std::vector<float> data;                       // [полоса][столбец]
    float at(int band, int frame) const { return data[std::size_t(band) * std::size_t(frames) + std::size_t(frame)]; }
};
Mel melOf(const float *x, std::size_t n);          // короче половины секунды — дополняется тишиной
int tokensOf(int frames);                          // сколько меток даст звук такой длины

}  // namespace hear
