#include "stretch.h"
#include <signalsmith-stretch.h>

namespace sound {

namespace {
template <class T> struct Pairs {                          // отсчёты через один — так, как их ждёт библиотека
    T *p;
    struct Channel { T *p; T &operator[](int i) const { return p[i * 2]; } };
    Channel operator[](int c) const { return {p + c}; }
};
}  // namespace

struct Stretch::Impl { signalsmith::stretch::SignalsmithStretch<float> s{1}; };   // 1 — от запуска к запуску одинаково

Stretch::Stretch() : d(std::make_unique<Impl>()) { d->s.presetDefault(2, 48000); }
Stretch::~Stretch() = default;
int Stretch::seekLength(double rate) const { return d->s.outputSeekLength(float(rate)); }
void Stretch::seek(const float *in, int count) { Pairs<const float> i{in}; d->s.outputSeek(i, count); }
void Stretch::process(const float *in, int count, float *out, int made) { Pairs<const float> i{in}; Pairs<float> o{out}; d->s.process(i, count, o, made); }

}  // namespace sound
