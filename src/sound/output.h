#pragma once
// Вывод звука и главные часы просмотра. 48 кГц, стерео, 32 бита с плавающей запятой.
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace sound {

class Output {
public:
    // Зовётся из потока звука: заполнить целиком, не ждать и не трогать диск
    using Fill = std::function<void(float *stereo, int frames)>;
    virtual ~Output() = default;
    virtual void start(Fill fill) = 0;             // с чистого листа: место снова 0
    virtual void stop() = 0;                       // после возврата fill больше не зовётся
    virtual double position() const = 0;           // сколько отсчётов уже прозвучало с start()
    // Сколько прозвучало к этому мигу по часам QueryPerformanceCounter, секунды: по последнему ответу карты, без округлений. Меньше нуля — ещё ничего
    virtual double positionAt(double) const { return position(); }
    // Карта отвечает ровно. В первые доли секунды, особенно у Bluetooth, она называет место с ошибкой в десятки миллисекунд
    virtual bool settled() const { return true; }
    virtual bool alive() const { return true; }    // ложь — устройства нет, время ведут системные часы
    virtual void setDevice(const std::wstring &) {}   // пусто — как в Windows
    virtual std::string text() const = 0;          // чем выводится, для журнала
};
// Звуковая карта. Нет устройства или его отключили — время ведут системные часы, звука нет;
// устройство вернулось — звук идёт сам.
std::unique_ptr<Output> deviceOutput();
// Только часы, без звука: для проверок
std::unique_ptr<Output> silentOutput();

}  // namespace sound
