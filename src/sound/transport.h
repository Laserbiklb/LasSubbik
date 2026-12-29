#pragma once
// Воспроизведение: сведение звука проекта и часы. Время ведёт звук, видео берёт кадры по now().
// Вызовы из окна не ждут диска: файлы открывает и читает свой поток.
#include "meter.h"
#include "mixer.h"
#include "output.h"
#include "stretch.h"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace sound {

// Что показывают индикаторы: то, что слышно сейчас. Пики — самое громкое с прошлого вопроса, поэтому спрашивает кто-то один
struct Heard {
    std::vector<TrackPeak> tracks;                                     // и у выключенных дорожек
    std::vector<Squeeze> squeezes;                                     // где компрессор сейчас сжимает
    float left = 0, right = 0;                                         // общий выход
    std::optional<double> now, whole;                                  // LUFS: за 3 секунды; с запуска
    double peak = 0;                                                   // самый громкий отсчёт с запуска
};

class Transport {
public:
    explicit Transport(std::unique_ptr<Output> output);
    ~Transport();
    void reread(std::set<std::string> files);                          // файлы пересохранили; следом — setProject
    void setProject(core::Project p);                                  // правка слышна и на ходу
    void setVolume(double v) { m_volume = float(v); }                  // громкость просмотра, 0–1; в ролик не попадает
    void setRate(double r);                                            // скорость просмотра 0,25–2, высота голоса прежняя; и на ходу
    double rate() const { std::lock_guard g(m_lock); return m_rate; }
    void setDevice(const std::wstring &id) { m_output->setDevice(id); }
    void play(std::int64_t from);                                      // и переход на ходу
    void stop();
    bool playing() const { return m_playing; }
    std::int64_t now() const;                                          // что слышно в этот миг, флики
    // Какое место, в отсчётах таймлайна, слышно было в этот миг (секунды по QueryPerformanceCounter). Пусто — ничего не играло
    std::optional<double> heardAt(double seconds) const;
    void scrub(std::int64_t at);                                       // отрывок 70 мс; во время воспроизведения — ничего
    Heard levels();                                                    // на паузе LUFS — последние
    Output &output() { return *m_output; }
    Mixer &mixer() { return m_mixer; }
    // Плагины: загрузился, упал, не успевает, покрутили ручку. Зовётся из чужого потока; задать до первого проекта
    std::function<void(const PlugEvent &)> onPlug;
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
    void read(std::int64_t at, float *out, int count);                 // сведённое; попутно — запись для индикаторов
    void follow(std::int64_t at);                                      // услышанное до этого места — в индикаторы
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
    std::set<std::string> m_renewed;
    bool m_edited = false, m_rated = false, m_running = false, m_stale = false;     // stale — играет очередь прежнего места
    core::Project m_project;

    struct Record { std::int64_t from; int count; std::vector<float> s; std::vector<TrackPeak> tracks; std::vector<Squeeze> squeezes; };
    std::mutex m_meterLock;                                            // вместе с m_lock не держится
    std::deque<Record> m_records;                                      // сведено, но ещё не слышно
    Loudness m_loud;
    Heard m_heardNow;
    bool m_recording = false;                                          // только для своего потока
    std::atomic<bool> m_fresh{false};                                  // пуск после паузы: счёт сначала
    std::shared_ptr<int> m_life = std::make_shared<int>(0);
    std::jthread m_thread;
};

}  // namespace sound
