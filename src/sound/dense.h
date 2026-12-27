#pragma once
// Плотность: быстрый уровень подтягивается к среднему за последнее время, поэтому тихая и громкая запись сжимаются одинаково.
#include <algorithm>
#include <cmath>

namespace sound {

struct Dense {
    double fast = 1e-8, mean = 1e-8;
    // most — насколько сжимать, дБ; calm — медленно, как у живой речи
    // hush — паузы остаются такими же тихими, как были: иначе вместе со сжатием поднялся бы фон
    void step(float *s, int n, double most, bool calm, bool hush = false) {
        if (most <= 0) return;
        constexpr double rate = 48000;
        const double up = 1 - std::exp(-1 / ((calm ? .015 : .004) * rate)), down = 1 - std::exp(-1 / ((calm ? .25 : .09) * rate)), slow = 1 - std::exp(-1 / ((calm ? 1.2 : .7) * rate));
        const double bend = most / (most + 6);
        for (int i = 0; i < n; ++i) {
            const double x = (double(s[i * 2]) * s[i * 2] + double(s[i * 2 + 1]) * s[i * 2 + 1]) / 2;
            fast += (x > fast ? up : down) * (x - fast);
            // В паузе средний уровень речи помнится: иначе через секунду тишина сама станет «средним» и поднимется
            mean += slow * (hush && fast < mean * .05 ? .04 : 1) * (x - mean);
            const double over = 10 * std::log10((fast + 1e-10) / (mean + 1e-10));
            // Тихое почти не поднимается: вместе с ним полезли бы шум и дыхание
            const double down_ = hush && over < -9 ? -std::min(most * 1.3, (-9 - over) * .6) : 0;
            const float g = float(std::pow(10., (down_ < 0 ? down_ : std::clamp(-over * bend, -most, hush || calm ? most / 6 : most / 3)) / 20));
            s[i * 2] *= g;
            s[i * 2 + 1] *= g;
        }
    }
};

}  // namespace sound
