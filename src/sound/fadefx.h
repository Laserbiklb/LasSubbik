#pragma once
// Переходы звука, что меняют не только громкость: «Глухо», «С эхом», «Остановка плёнки». Громкость по их кривой считает ClipLevel.
#include "sequence.h"
#include <functional>
#include <vector>

namespace sound {

class FadeFx {
public:
    using Read = std::function<void(std::int64_t at, float *out, int count)>;     // звук куска от его начала
    static bool needed(const core::Clip &c);
    // Подряд — без разрыва; с другого места — с разгоном, чтобы просмотр совпал с готовым роликом
    void pull(const core::Clip &c, const Read &read, std::int64_t at, float *out, int count);
    void forget() { m_next = -1; }

private:
    void step(const core::Clip &c, const Read &read, std::int64_t at, float *out, int count);
    std::int64_t m_next = -1;
    double m_low[2][4]{};                      // «Глухо»: два звена по два порядка
    bool m_warm = false;
    std::vector<float> m_echo;                 // «С эхом»: что отзовётся
    std::int64_t m_echoAt = -1;
    std::vector<float> m_tape;                 // «Остановка плёнки»: прочитанное с места m_tapeAt
    std::int64_t m_tapeAt = 0;
};

}  // namespace sound
