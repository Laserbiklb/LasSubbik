#pragma once
// «Чей голос»: высота, «Без интонации», «Покачивание», второй голос рядом. Длина речи не меняется, звук стоит ровно на своём месте.
#include "grit.h"
#include "soundplace.h"
#include "stretch.h"
#include "units.h"
#include <deque>
#include <functional>
#include <memory>
#include <vector>

namespace sound {

struct VoiceLook {                                             // набор целиком: числа и то, что человеку не показывается
    core::VoiceTune tune;
    double drive = 0;                                          // хрип
    double metal = 0;                                          // короткие отражения
    bool operator==(const VoiceLook &) const = default;
};
VoiceLook lookOf(const core::VoiceUse &v);

class Voicer {
public:
    using Read = std::function<void(std::int64_t at, float *out, int count)>;
    // Подряд — без разрыва. Последняя секунда хранится: правка на ходу возвращается чуть назад
    void play(const Read &read, const VoiceLook &v, std::int64_t at, float *out, int count);
    void forget() { m_made.clear(); m_ready = false; }

private:
    void start(const Read &read, std::int64_t at);
    void raise(const Read &read, std::int64_t upto);           // m_high — голос другой высоты, до этого места
    void robot(const Read &read, std::int64_t at, float *add, int n, float part);
    void make(const Read &read, std::int64_t at, float *out, int n);
    float high(double t, int c) const;                         // между отсчётами

    VoiceLook m_look;
    bool m_ready = false;
    std::unique_ptr<Stretch> m_stretch;
    std::int64_t m_fed = 0, m_highAt = 0, m_doneAt = 0, m_madeAt = 0;
    std::vector<float> m_high, m_done, m_made, m_in, m_dry;    // m_done — до «Вразнобой» и второго голоса
    struct Frame { std::int64_t k; int hop; std::vector<float> s; };
    std::deque<Frame> m_frames;
    Grit m_grit;
    double m_was = 1e-9, m_now = 1e-9;                         // мощность до и после смены высоты
};

}  // namespace sound
