#include "fourier.h"
#include <numbers>

namespace hear {

Fourier::Fourier(int n) : m_n(n), m_turn(std::size_t(n)), m_out(std::size_t(n)) {
    for (int i = 0; i < n; ++i) m_turn[std::size_t(i)] = std::polar(1., -2 * std::numbers::pi * i / n);
}

void Fourier::go(const float *in, int step, int n, std::complex<double> *out) {
    if (n % 2) {                                   // нечётный остаток — в лоб
        for (int k = 0; k < n; ++k) {
            std::complex<double> s = 0;
            for (int i = 0; i < n; ++i) s += double(in[i * step]) * m_turn[std::size_t(i * k % n * step)];
            out[k] = s;
        }
        return;
    }
    const int half = n / 2;
    go(in, step * 2, half, out);
    go(in + step, step * 2, half, out + half);
    for (int k = 0; k < half; ++k) {
        const auto a = out[k], b = out[k + half] * m_turn[std::size_t(k * step)];
        out[k] = a + b;
        out[k + half] = a - b;
    }
}

void Fourier::run(const float *in, std::complex<double> *out) {
    go(in, 1, m_n, m_out.data());
    for (int k = 0; k <= m_n / 2; ++k) out[k] = m_out[std::size_t(k)];
}

}  // namespace hear
