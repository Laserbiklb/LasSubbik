#pragma once
// Цепочка эффектов одного хозяина. Отдаёт звук ровно на своём месте: задержки эффектов возмещаются чтением вперёд.
#include "plugs.h"
#include "units.h"
#include <deque>
#include <functional>

namespace sound {

class Chain {
public:
    using Read = std::function<void(std::int64_t at, float *out, int count)>;     // звук до эффектов
    // count отсчётов с места at. Подряд — без разрыва; недавнее место — с того же состояния, какое там было;
    // другое — с чистого листа и с разгоном. begin — раньше него звука нет.
    // remember — хранить состояния последней секунды: просмотру — для правки на ходу
    void pull(const core::SoundChain &fx, const Read &read, std::int64_t at, float *out, int count, std::int64_t begin, bool remember);
    static int delay(const core::SoundChain &fx);              // без плагинов: их задержка известна, когда загрузятся
    std::function<PlugSeat(int id)> seats;                     // где взять плагин; нет — звук идёт мимо
    void forget();                                             // пуск или переход: у цепочки с плагином всё сначала
    double squeeze(std::size_t i) { return i < m_slots.size() && m_slots[i].on ? m_slots[i].unit->squeeze() : 0; }

private:
    struct Slot {
        int id;
        core::SoundFx type;
        std::unique_ptr<Unit> unit;
        std::vector<float> dry;                // необработанный звук с той же задержкой
        bool on = true;
        PlugSeat seat;
        Slot copy() const { return {id, type, unit->clone(), dry, on, seat}; }
    };
    struct Shot { std::int64_t next; std::vector<Slot> units; };
    void feed(const Read &read, float *out, int count);
    static std::vector<Slot> copy(const std::vector<Slot> &s);

    std::vector<Slot> m_slots;
    std::deque<Shot> m_shots;
    std::vector<float> m_spare, m_wet;
    std::int64_t m_next = 0;                   // место следующего отсчёта на выходе
    int m_delay = 0;
    bool m_ready = false;
};

}  // namespace sound
