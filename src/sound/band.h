#pragma once
// Фильтр второго порядка на 48 кГц, два канала
#include <cmath>
#include <cstring>
#include <initializer_list>

namespace sound {

inline constexpr double kHalfTurn = 3.14159265358979323846, kSounds = 48000;

// Фильтр второго порядка, RBJ Audio EQ Cookbook
struct Band {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double z[2][2]{};
    void tune(double B0, double B1, double B2, double A0, double A1, double A2) { b0 = B0 / A0; b1 = B1 / A0; b2 = B2 / A0; a1 = A1 / A0; a2 = A2 / A0; }
    void rest() { std::memset(z, 0, sizeof z); }
    double step(int c, double x) {
        const double y = b0 * x + z[c][0];
        z[c][0] = b1 * x - a1 * y + z[c][1];
        z[c][1] = b2 * x - a2 * y;
        return y;
    }
    void pass(double hz, bool high, double q = .70710678118654752) {       // срез
        const double w = 2 * kHalfTurn * hz / kSounds, c = std::cos(w), a = std::sin(w) / (2 * q);
        const double k = high ? 1 + c : 1 - c;
        tune(k / 2, high ? -k : k, k / 2, 1 + a, -2 * c, 1 - a);
    }
    void shelf(double hz, double db, bool high) {              // полка, S = 1
        const double A = std::pow(10, db / 40), w = 2 * kHalfTurn * hz / kSounds, c = high ? -std::cos(w) : std::cos(w), q = 2 * std::sqrt(A) * std::sin(w) / std::sqrt(2.), s = high ? -1 : 1;
        tune(A * ((A + 1) - (A - 1) * c + q), s * 2 * A * ((A - 1) - (A + 1) * c), A * ((A + 1) - (A - 1) * c - q),
             (A + 1) + (A - 1) * c + q, s * -2 * ((A - 1) + (A + 1) * c), (A + 1) + (A - 1) * c - q);
    }
    void bell(double hz, double db, double octaves) {
        const double A = std::pow(10, db / 40), w = 2 * kHalfTurn * hz / kSounds, a = std::sin(w) * std::sinh(std::log(2.) / 2 * octaves * w / std::sin(w));
        tune(1 + a * A, -2 * std::cos(w), 1 - a * A, 1 + a / A, -2 * std::cos(w), 1 - a / A);
    }
};

// Срез Баттерворта: 2, 4 или 8 порядок — «Мягко», «Обычно», «Резко»
struct Cut {
    Band part[4];
    int parts = 0;
    void set(double hz, bool high, int order) {
        const int n = order / 2;
        if (n != parts) { for (Band &b : part) b.rest(); parts = n; }
        for (int i = 0; i < n; ++i) part[i].pass(hz, high, 1 / (2 * std::cos(kHalfTurn * (2 * i + 1) / (2 * order))));
    }
    double step(int c, double x) { for (int i = 0; i < parts; ++i) x = part[i].step(c, x); return x; }
};

}  // namespace sound
