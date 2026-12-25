#pragma once
// Уровни и громкость на слух: ITU-R BS.1770-4, 48 кГц, стерео.
#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace sound {

class Loudness {
public:
    explicit Loudness(bool truePeak = false) : m_true(truePeak) {}
    void add(const float *stereo, int count);
    std::optional<double> now() const;             // последние 3 с, без отбрасывания тихого; меньше 0,4 с или тише −70 — нет
    std::optional<double> whole() const;           // куски по 400 мс: без тех, что тише −70, и тех, что тише остальных на 10
    double peak() const { return m_peak; }         // самый громкий отсчёт
    double truePeak() const { return m_between > m_peak ? m_between : m_peak; }    // и между отсчётами, на 4-кратной частоте

private:
    struct Filter { std::array<double, 4> z{}; };  // фильтр K: две ступени подряд
    bool m_true;
    Filter m_filter[2];
    double m_sum = 0, m_peak = 0, m_between = 0;
    int m_count = 0;
    std::vector<float> m_steps;                    // средний квадрат каждых 100 мс
    std::array<std::array<float, 24>, 2> m_line{}; // последние 12 отсчётов, дважды подряд
    int m_at = 0;
};

// Наибольшее у отсчёта вместе с тем, что между ним и соседним: четыре точки на 4-кратной частоте, оба канала сразу
class Between {
public:
    static constexpr int kDelay = 5;               // ответ — про отсчёт, который был столько назад
    float next(const float *stereo);

private:
    std::array<std::array<float, 24>, 2> m_line{};
    int m_at = 0;
};

// Столбик индикатора: растёт сразу, падает на 24 дБ в секунду; черта пика стоит 1,5 с; на паузе гаснет за 0,3 с
class Needle {
public:
    static constexpr double kFloor = -60, kTop = 6;
    void step(double peak, double seconds, bool playing);      // peak — усиление
    double level() const { return m_level; }                   // дБ, −60…+6
    double mark() const { return m_mark; }
    bool over() const { return m_over; }                       // было выше 0 дБ; гаснет от щелчка
    void clear() { m_over = false; }

private:
    double m_level = kFloor, m_mark = kFloor, m_age = 0;
    bool m_over = false;
};

}  // namespace sound
