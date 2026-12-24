#pragma once
// Сведение проекта: клип (каналы, линия, вход и выход) → дорожка (громкость, баланс) → общий выход. Один поток.
#include "clipsound.h"
#include "sequence.h"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <thread>

namespace sound {

inline constexpr int kRate = 48000, kBlock = 480;                      // кусок — 10 мс
inline constexpr std::int64_t kSample = core::kFlicks / kRate;

struct TrackPeak { core::Id track; float left = 0, right = 0; };       // после громкости и баланса, до «без звука» и «только эта»

class Mixer {
public:
    explicit Mixer(bool film = false);                                 // film — для готового видео: «только эта» не действует
    ~Mixer();
    void setProject(core::Project p);
    // count отсчётов таймлайна с отсчёта from. Громче 0 дБ не обрезается.
    // peaks — уровни дорожек; тогда считаются и выключенные, если на них сейчас есть звук
    void mix(std::int64_t from, float *out, int count, std::vector<TrackPeak> *peaks = nullptr);
    void prepare(std::int64_t from, std::int64_t to);                  // открыть в стороне файлы этого отрезка
    int opened() const;
    // Прочитать нельзя: какой файл. Зовётся из чужого потока
    std::function<void(const core::Id &media)> onBad;

private:
    struct Source;
    struct Lane { std::shared_ptr<const core::Track> track; std::vector<float> sum; };
    std::shared_ptr<Source> source(const core::Layer &l);
    void opener(std::stop_token stop);
    void open(Source &s);
    const bool m_film;
    core::Project m_project;
    core::Audible m_audible{m_project};
    std::map<core::Id, std::shared_ptr<Source>> m_open;                // по клипу
    std::vector<float> m_part;
    std::vector<Lane> m_lanes;                                         // место под дорожки, чтобы не заводить каждый раз
    std::mutex m_lock;
    std::condition_variable_any m_wake;
    std::deque<std::shared_ptr<Source>> m_wait;
    std::atomic<int> m_count{0};
    std::jthread m_opener;
};

// «Измерить весь ролик»: отрезок таймлайна, как в готовом видео
struct Measured { std::optional<double> lufs; double truePeak = 0; bool stopped = false; };   // пик — усиление, см. core::decibels
Measured measure(const core::Project &p, std::int64_t from, std::int64_t to, std::stop_token stop = {}, const std::function<void(double)> &progress = {});

}  // namespace sound
