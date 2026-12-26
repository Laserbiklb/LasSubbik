#pragma once
// Преобразование Фурье любой длины вида нечётное·2^n: нейросетям нужны окна в 400 и 512 отсчётов.
#include <complex>
#include <vector>

namespace hear {

class Fourier {
public:
    explicit Fourier(int n);
    // Спектр вещественных чисел: n/2 + 1 значений
    void run(const float *in, std::complex<double> *out);

private:
    void go(const float *in, int step, int n, std::complex<double> *out);
    const int m_n;
    std::vector<std::complex<double>> m_turn, m_out;
};

}  // namespace hear
