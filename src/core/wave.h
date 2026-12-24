#pragma once
// Волна звука для таймлайна: самое низкое и самое высокое место на каждом отрезке, на нескольких уровнях подробности.
// При любом масштабе на точку экрана приходится несколько готовых отрезков, поэтому рисование не зависит от длины звука.
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace core {

struct Peak {
    std::int16_t lo = 0, hi = 0;                   // −32767…32767; оба канала вместе
    bool operator==(const Peak &) const = default;
};

class Wave {
public:
    static constexpr int kUp = 4;                  // во сколько раз отрезок следующего уровня длиннее
    // first — отсчётов в самом коротком отрезке: 256 у целого файла, 1 у куска крупным планом
    Wave() = default;
    Wave(std::int64_t samples, int first);
    std::int64_t samples() const { return m_samples; }
    int first() const { return m_first; }
    std::int64_t ready() const { return m_ready; } // столько отсчётов с начала уже посчитано
    void setReady(std::int64_t n) { m_ready = n; }
    // Стереозвук с места from; from — на границе самого короткого отрезка. Верхние уровни — сразу
    void put(std::int64_t from, const float *stereo, int count);
    int levels() const { return int(m_offset.size()); }
    std::int64_t step(int level) const;            // отсчётов в отрезке уровня
    std::size_t offset(int level) const { return m_offset[std::size_t(level)]; }
    std::size_t count(int level) const { return (level + 1 < levels() ? offset(level + 1) : m_peaks.size()) - offset(level); }
    const std::vector<Peak> &peaks() const { return m_peaks; }   // все уровни подряд, от подробного
    // Уровень для такого масштаба: отрезок не длиннее того, что приходится на точку экрана
    int levelFor(double samplesPerDot) const;
    Peak over(std::int64_t from, std::int64_t to, int level) const;   // то же, что считает видеокарта

    std::string save() const;
    static bool load(std::string_view s, Wave &out);

private:
    void lay();
    std::int64_t m_samples = 0, m_ready = 0;
    int m_first = 256;
    std::vector<std::size_t> m_offset;
    std::vector<Peak> m_peaks;
};

}  // namespace core
