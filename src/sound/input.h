#pragma once
// Микрофон. Звук берётся таким, каким его отдаёт Windows, вместе с её улучшениями, если они включены.
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace sound {

class Input {
public:
    enum class Trouble { None, NotFound, Denied, Broken, Lost };
    // Зовётся из своего потока. seconds — когда прозвучал первый отсчёт, по часам QueryPerformanceCounter; не число — неизвестно.
    // missed — сколько отсчётов перед этим куском Windows потеряла
    using Take = std::function<void(const float *s, int frames, double seconds, std::int64_t missed)>;
    virtual ~Input() = default;
    // Открыть и начать слушать; ждёт карту до секунды — не в окне. onLost — микрофон пропал посреди записи
    virtual Trouble start(const std::wstring &id, Take take, std::function<void(Trouble)> onLost, std::string &why) = 0;
    virtual void stop() = 0;                       // после возврата take больше не зовётся
    virtual int rate() const = 0;
    virtual int channels() const = 0;              // 1 или 2
};
// loopback — слушать не микрофон, а то, что звучит на выходе: для проверки точности
std::unique_ptr<Input> deviceInput(bool loopback = false);

}  // namespace sound
