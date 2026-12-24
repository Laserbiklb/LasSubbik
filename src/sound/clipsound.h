#pragma once
// Звук одного клипа с его скоростью и направлением. Место считается от начала клипа по точной дроби: ошибка не копится.
#include "sequence.h"
#include "stretch.h"
#include <functional>
#include <memory>
#include <vector>

namespace sound {

class ClipSound {
public:
    using Read = std::function<void(std::int64_t from, float *out, int count)>;   // отсчёты файла; за его краями — тишина
    // count отсчётов таймлайна с отсчёта begin от начала клипа. Подряд — без разрыва, с нового места — встаёт заново.
    // Последняя секунда хранится: правка громкости на ходу возвращается чуть назад, и растяжение от этого не сбивается
    void play(const Read &read, const core::Clip &c, std::int64_t begin, float *out, int count);
    // Клип продолжает другой, только что доигранный с того же места файла (так бывает после разреза): шов не слышен
    bool follow(ClipSound &left, const core::Clip &c);

private:
    struct Way {                                                       // что задаёт звучание
        std::int64_t in = 0, end = 0, num = 1, den = 1;
        bool reversed = false, keepPitch = true;
        bool operator==(const Way &) const = default;
    };
    static Way way(const core::Clip &c);
    void make(const Read &read, std::int64_t begin, float *out, int count);
    std::int64_t place(std::int64_t u) const { return m_way.reversed ? m_way.end - u : m_way.in + u; }
    void fetch(const Read &read, std::int64_t u, float *out, int n);   // отсчёты по ходу клипа
    void tape(const Read &read, std::int64_t begin, float *out, int count);

    Way m_way;
    std::int64_t m_next = -1, m_fed = 0;                               // откуда продолжать; сколько отдано растяжению
    std::unique_ptr<Stretch> m_stretch;
    std::vector<float> m_input, m_back;                                // m_back — кусок файла для хода назад
    std::int64_t m_backAt = 0;
    std::vector<float> m_kept;                                         // сыгранное с отсчёта m_keptAt
    std::int64_t m_keptAt = 0;
};

}  // namespace sound
