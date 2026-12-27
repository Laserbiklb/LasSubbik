#pragma once
// «Отделить голос от музыки»: разложение звука на частоты и сборка обратно вокруг BandIt v2.
// Куски по 8 с заходят друг на друга на половину и сливаются плавно; за краями — отражение, как у авторов.
#include "fourier.h"
#include <cstdint>
#include <functional>

namespace hear {

inline constexpr int kSplitWindow = 2048, kSplitStep = 512, kSplitBins = kSplitWindow / 2 + 1;
inline constexpr int kSplitChunk = 48000 * 8, kSplitHop = kSplitChunk / 2, kSplitFrames = kSplitChunk / kSplitStep + 1;

// Кусок одного канала ↔ кадры × частоты × (вещественная, мнимая)
class SplitSpectrum {
public:
    SplitSpectrum();
    std::vector<float> of(const std::vector<float> &sound);            // kSplitChunk отсчётов
    std::vector<float> back(const std::vector<float> &spectrum);

private:
    Fourier m_fourier;
    std::vector<float> m_window;
    double m_scale = 1;
    std::vector<std::complex<double>> m_line;
};

struct SplitIo {
    // count отсчётов стерео с места from, всё внутри звука; ложь — остановлено
    std::function<bool(std::int64_t from, float *out, int count)> read;
    std::function<std::vector<float>(const std::vector<float> &spectrum)> net;         // один канал: смесь → голос
    std::function<bool(const float *voice, int count)> write;          // подряд, стерео; ложь — остановиться
    std::function<void(double)> progress;
};
// Голос из звука длиной length отсчётов при 48 кГц. Ложь — остановлено
bool splitVoice(std::int64_t length, const SplitIo &io);

}  // namespace hear
