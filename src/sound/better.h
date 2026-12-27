#pragma once
// «Улучшить голос»: послушать запись — и сам звук после улучшения.
#include "../core/better.h"
#include "band.h"
#include "units.h"
#include <functional>
#include <vector>

namespace sound {

// Слушает запись подряд, кусками любого размера: 48 кГц, стерео, без эффектов и громкости
class VoiceCheck {
public:
    explicit VoiceCheck(std::int64_t from = 0);                // место первого отсчёта в файле
    ~VoiceCheck();
    void add(const float *stereo, int count);
    core::BetterFound result() const;                          // можно и посреди записи: «Уже нашлось»
    // Самый разговорчивый кусок записи, до 12 секунд: на нём подбирается громкость
    std::vector<float> sample() const;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

std::unique_ptr<Unit> makeBetter();                            // настройки — SoundEffect::better
core::SoundEffect betterEffect(core::BetterPtr u);
// Подобрать усиление на куске записи, чтобы громкость вышла нужной. sample — VoiceCheck::sample
void settleGain(core::BetterUse &u, const std::vector<float> &sample);

}  // namespace sound
