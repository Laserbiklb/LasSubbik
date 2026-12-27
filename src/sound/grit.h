#pragma once
// Хрип: перегруз, одинаковый у тихого и у громкого звука. Громкость держится прежней.
#include <algorithm>
#include <cmath>

namespace sound {

struct Grit {
    double in = 1e-8, out = 1e-8, last[2]{};
    static double area(double x) { x = std::abs(x); return x + std::log1p(std::exp(-2 * x)) - .69314718055994531; }
    // drive 0…1
    void step(float *s, int n, double drive) {
        if (drive <= 0) return;
        const double k = 1 - std::exp(-1 / (.05 * 48000)), push = std::pow(10, drive * 1.5);
        for (int i = 0; i < n; ++i, s += 2) {
            in += k * ((double(s[0]) * s[0] + double(s[1]) * s[1]) / 2 - in);
            const double level = std::sqrt(in) + 1e-5;
            double y[2], sum = 0;
            for (int c = 0; c < 2; ++c) {
                // Среднее между соседними отсчётами: иначе от перегруза появляется посторонний свист
                const double x = s[c] / level / 3 * push + .12 * drive, d = x - last[c];
                y[c] = (std::abs(d) > 1e-4 ? (area(x) - area(last[c])) / d : std::tanh((x + last[c]) / 2)) * level;
                last[c] = x;
                sum += y[c] * y[c] / 2;
            }
            out += k * (sum - out);
            const double g = std::min(20., level / (std::sqrt(out) + 1e-5));
            for (int c = 0; c < 2; ++c) s[c] = float(s[c] * std::max(0., 1 - drive * 3) + y[c] * g * std::min(1., drive * 3));
        }
    }
};

}  // namespace sound
