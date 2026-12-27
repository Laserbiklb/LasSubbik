#pragma once
// «Где звучит»: характер места (срезы, плотность, хрип, помехи), потом громкость клипа, потом помещение и повторы.
// Помещение считается свёрткой по сетке таймлайна, поэтому с любого места звучит так же, как с начала.
#include "band.h"
#include "grit.h"
#include "soundplace.h"
#include "units.h"
#include "voicer.h"
#include <deque>
#include <functional>
#include <memory>
#include <vector>

namespace sound {

// Отрезок дорожки с одним местом: один клип или несколько вплотную
struct Stay {
    core::PlaceUse place;
    std::int64_t start = 0, end = 0;                           // отсчёты таймлайна
    std::int64_t in = 0, out = 0;                              // переходы на краях; 0 — резко
    bool operator==(const Stay &) const = default;
    std::int64_t from() const { return start - in / 2; }
    std::int64_t to() const { return end + out / 2; }
    double share(std::int64_t t) const;                        // доля этого места; у двух соседних вместе — 1
};
std::int64_t echoLength(const core::PlaceUse &p);              // отсчёты: сколько ещё звучит после конца
std::vector<float> reflections(const core::SceneSound &s, const std::vector<float> &stereo);      // одни отражения, той же мощности, что голос
double placeGain(const core::PlaceUse &p);                     // чем характер места возмещён по громкости

class PlaceSound {
public:
    // Звук дорожки до места: count отсчётов стерео и усиление клипа на каждый отсчёт
    using Read = std::function<void(std::int64_t at, float *out, float *gain, int count)>;
    void add(const Stay &s, const Read &read, std::int64_t at, float *out, int count);     // прибавляет к out
    void changed() { m_changed = true; }                       // проект правили: дальше — по-новому, сыгранное остаётся
    void forget() { m_ready = false; }

private:
    struct Tone {                                              // характер
        Cut low, high, lowEnd, highEnd;
        Band bell, shelf;
        std::array<Band, 8> tone;
        Grit grit;
        double fast = 1e-8, slow = 1e-8;
        std::uint64_t crack = 0;
        double click = 0, clickHz = 0, clickAt = 0;
        void step(const core::PlaceUse &p, std::int64_t begin, std::int64_t length, float *s, int n);     // begin — отсчёт от начала отрезка
    };
    struct Shot { std::int64_t at; Tone tone; };
    using Spectrum = std::shared_ptr<const std::vector<Complex>>;      // пусто — в этом куске тишина
    friend double placeGain(const core::PlaceUse &);
    void colour(const Stay &s, const Read &read, std::int64_t upto);
    const std::vector<float> &wet(const Stay &s, const Read &read, std::int64_t block);
    void plain(const Stay &s, const Read &read, std::int64_t at, float *out, int n);       // до ограничителя

    Stay m_stay;
    bool m_ready = false, m_changed = false;
    Tone m_tone;
    std::deque<Shot> m_shots;
    Voicer m_voicer;
    std::vector<float> m_done;                                 // после характера и громкости, с места m_doneAt
    std::int64_t m_doneAt = 0;
    std::deque<Spectrum> m_blocks;                             // с номера m_first
    std::int64_t m_first = 0;
    struct Wet { std::int64_t block; std::vector<float> s; };
    std::deque<Wet> m_wet;
    std::unique_ptr<Unit> m_limit;
    std::int64_t m_next = 0;                                   // что ограничитель отдаст следующим
    std::deque<std::pair<std::int64_t, std::unique_ptr<Unit>>> m_limits;
};

}  // namespace sound
