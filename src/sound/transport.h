#pragma once
// Воспроизведение: сведение звука проекта и часы. Время ведёт звук, видео берёт кадры по now().
// Вызовы из окна не ждут диска: файлы открывает и читает свой поток.
#include "output.h"
#include "sequence.h"
#include "clipsound.h"
#include "stretch.h"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <thread>

namespace media { class Sound; }

namespace sound {

inline constexpr int kRate = 48000, kBlock = 480;                      // кусок — 10 мс
inline constexpr std::int64_t kSample = core::kFlicks / kRate;

// Сведение: скорость и направление клипа, клип × дорожка, сумма. Один поток. Файлы открывает заранее другой поток
class Mixer {
public:
    Mixer();
    ~Mixer();
    void setProject(core::Project p);
    // count отсчётов таймлайна с отсчёта from
    void mix(std::int64_t from, float *out, int count);
    void prepare(std::int64_t from, std::int64_t to);                  // открыть в стороне файлы этого отрезка
    int opened() const;
    // Прочитать нельзя: какой файл. Зовётся из чужого потока
    std::function<void(const core::Id &media)> onBad;

private:
    struct Source;
    std::shared_ptr<Source> source(const core::Layer &l);
    void opener(std::stop_token stop);
    core::Project m_project;
    std::map<core::Id, std::shared_ptr<Source>> m_open;                // по клипу
    std::vector<float> m_part;
    std::mutex m_lock;
    std::condition_variable_any m_wake;
    std::deque<std::shared_ptr<Source>> m_wait;
    std::atomic<int> m_count{0};
    std::jthread m_opener;
};

class Transport {
public:
    explicit Transport(std::unique_ptr<Output> output);
    ~Transport();
    void setProject(core::Project p);                                  // правка слышна и на ходу
    void setVolume(double v) { m_volume = float(v); }                  // громкость просмотра, 0–1; в ролик не попадает
    void setRate(double r);                                            // скорость просмотра 0,25–2, высота голоса прежняя; и на ходу
    double rate() const { std::lock_guard g(m_lock); return m_rate; }
    void setDevice(const std::wstring &id) { m_output->setDevice(id); }
    void play(std::int64_t from);                                      // и переход на ходу
    void stop();
    bool playing() const { return m_playing; }
    std::int64_t now() const;                                          // что слышно в этот миг, флики
    void scrub(std::int64_t at);                                       // отрывок 70 мс; во время воспроизведения — ничего
    Output &output() { return *m_output; }
    Mixer &mixer() { return m_mixer; }
    int gaps() const { return m_gaps; }                                // сколько раз звук не успел

private:
    struct Block {
        std::int64_t from = 0;                                         // отсчёт таймлайна
        double rate = 1;                                               // сколько отсчётов таймлайна в одном отсчёте вывода
        float s[kBlock * 2];
    };
    using BlockPtr = std::unique_ptr<Block>;
    struct Part { double at, from; int count; double rate; };          // с какого отсчёта вывода какое место слышно
    void run(std::stop_token stop);
    void fill(float *out, int frames);
    BlockPtr make(std::int64_t from, double rate);
    static std::int64_t span(double rate) { return std::int64_t(kBlock * rate + .5); }   // таймлайна в одном куске

    std::unique_ptr<Output> m_output;
    Mixer m_mixer;                                                     // только для своего потока, кроме заданий
    // Растяжение — только для своего потока. Продолжает с m_follow; другое место или скорость — встаёт заново
    std::unique_ptr<Stretch> m_stretch;
    std::int64_t m_follow = -1, m_fed = 0;
    double m_followRate = 0;
    std::vector<float> m_input;
    std::atomic<float> m_volume{1};
    std::atomic<bool> m_playing{false};
    std::atomic<int> m_gaps{0};

    mutable std::mutex m_lock;                                         // очередь и задания: держится микросекунды
    std::condition_variable_any m_wake;
    std::deque<BlockPtr> m_queue;
    std::deque<BlockPtr> m_old;                                        // освобождаются не в потоке звука
    int m_used = 0;                                                    // сыграно из первого куска
    std::deque<Part> m_heard;
    double m_sent = 0;                                                 // отдано отсчётов
    float m_last = 1;                                                  // громкость в конце прошлой порции
    std::int64_t m_start = 0, m_next = 0;
    enum class Mode { Idle, Play, Scrub } m_mode = Mode::Idle;
    int m_turn = 0;                                                    // растёт с каждой командой
    double m_rate = 1;
    bool m_edited = false, m_rated = false, m_running = false;
    core::Project m_project;
    std::jthread m_thread;
};

}  // namespace sound
