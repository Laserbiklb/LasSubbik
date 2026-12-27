#include "stretch.h"
#include <signalsmith-stretch.h>

namespace sound {

namespace {
struct Out {                                               // отсчёты через один — так, как их ждёт библиотека
    float *p;
    struct Channel { float *p; float &operator[](int i) const { return p[i * 2]; } };
    Channel operator[](int c) const { return {p + c}; }
};
// Полную тишину библиотека отсчитывает по входу и при большой скорости обрывает ещё не доигранный хвост, а потом
// вставляет его перед следующим звуком. Поэтому тишина у неё не полная: −140 дБ
struct In {
    const float *p;
    struct Channel { const float *p; float operator[](int i) const { return p[i * 2] + 1e-7f; } };
    Channel operator[](int c) const { return {p + c}; }
};
}  // namespace

struct Stretch::Impl { signalsmith::stretch::SignalsmithStretch<float> s{1}; };   // 1 — от запуска к запуску одинаково

Stretch::Stretch() : d(std::make_unique<Impl>()) { d->s.presetDefault(2, 48000); }
Stretch::~Stretch() = default;
void Stretch::pitch(double semitones, bool keep) {
    // Выше 8 кГц — шипящие: они не тон, и далеко их не сдвигают
    d->s.setTransposeSemitones(float(semitones), 8000.f / 48000);
    d->s.setFormantFactor(1, keep && semitones != 0);
}
int Stretch::seekLength(double rate) const { return d->s.outputSeekLength(float(rate)); }
void Stretch::seek(const float *in, int count) { In i{in}; d->s.outputSeek(i, count); }
void Stretch::process(const float *in, int count, float *out, int made) { In i{in}; Out o{out}; d->s.process(i, count, o, made); }

}  // namespace sound
