#pragma once
// Растяжение звука без изменения высоты (Signalsmith Stretch): скорость просмотра, дальше — и скорость клипа. Стерео, отсчёты через один.
#include <memory>

namespace sound {

class Stretch {
public:
    Stretch();
    ~Stretch();
    // Встать на новое место: in — seekLength(rate) отсчётов, начиная с этого места. Дальше process отдаёт звук ровно отсюда,
    // а на вход берёт то, что идёт следом за этим куском
    int seekLength(double rate) const;
    void seek(const float *in, int count);
    void process(const float *in, int count, float *out, int made);

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

}  // namespace sound
