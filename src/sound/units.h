#pragma once
// Расчёт встроенных эффектов звука: 48 кГц, стерео, кусками любого размера. Формулы — глава «Звук» плана.
#include "soundfx.h"
#include <memory>

namespace sound {

class Unit {
public:
    virtual ~Unit() = default;
    virtual std::unique_ptr<Unit> clone() const = 0;           // вместе с состоянием: правка на ходу возвращается чуть назад
    virtual void set(const core::SoundEffect &e) = 0;
    virtual int delay() const { return 0; }                    // на сколько отсчётов выход позже входа
    virtual void process(float *stereo, int count) = 0;
    // at — какое место звука пришло; dry — звук без этого эффекта с его задержкой
    virtual void pass(std::int64_t, float *stereo, int count, const float *) { process(stereo, count); }
    virtual double squeeze() { return 0; }                     // «Сжатие сейчас»: наибольшее с прошлого вопроса, дБ
};
std::unique_ptr<Unit> makeUnit(core::SoundFx t);

// Быстрое преобразование Фурье на 2048 точек; back — обратное, без деления на 2048
// Для окон: что эквалайзер делает на этой частоте, дБ; во что компрессор превращает уровень x, без подъёма
double equalizerDb(const core::SoundEffect &e, double hz);
double compressedDb(const core::SoundEffect &e, double x);

struct Complex { float re, im; };
void fourier(Complex *x, bool back);
inline constexpr int kFrame = 2048, kHop = 512;

// «Запомнить шум»: средняя сила по полосам
class NoiseEar {
public:
    void add(const float *stereo, int count);
    int frames() const { return m_frames; }
    std::shared_ptr<const core::NoiseProfile> profile() const; // не набралось ни куска — пусто
private:
    std::vector<float> m_in;
    std::array<std::vector<double>, 2> m_sum{std::vector<double>(core::kNoiseBands), std::vector<double>(core::kNoiseBands)};
    int m_frames = 0;
};

}  // namespace sound
