#pragma once
// Измерения в стороне от воспроизведения: громкость ролика, «Громкость −14», запоминание шума. Долго: в своём потоке.
#include "mixer.h"
#include <atomic>
#include <filesystem>
#include <map>
#include <mutex>

namespace sound {

// Готовое, что уже есть у проекта: звук разовых эффектов и найденная речь. Без речи «Тише под речь» не действует
enum class Doing { Mix, Plugin, Speech, Fit };                        // сводит, ждёт плагин, ищет речь, меряет добавленный файл
struct Stores {
    std::shared_ptr<const EditStore> edits;
    std::shared_ptr<SpeechStore> speech;
    std::function<void(Doing)> doing{};                               // чем занято сведение; из его же потока
};

using Progress = std::function<void(double)>;                          // 0…1

// Звук ролика подряд, как в готовом видео: отсчёты таймлайна от a до b. use получает куски стерео
struct Mixed {
    enum class How { Done, Stopped, Plugin, NoSpeech } how = How::Done;
    std::vector<std::string> without{};                                // без этих плагинов
    std::optional<PlugFailure> broken{};
};
Mixed mixdown(const core::Project &p, std::int64_t a, std::int64_t b, const std::function<void(const float *, int)> &use, std::stop_token stop = {}, const Progress &progress = {}, const Stores &have = {});

// «Измерить весь ролик»: отрезок таймлайна, как в готовом видео
struct Measured { std::optional<double> lufs; double truePeak = 0; bool stopped = false; std::vector<std::string> without{}; std::optional<PlugFailure> broken{}; bool noSpeech = false; };   // noSpeech — не вышло найти речь; without — плагины, которых нет или не загрузились; пик — усиление, см. core::decibels
Measured measure(const core::Project &p, std::int64_t from, std::int64_t to, std::stop_token stop = {}, const Progress &progress = {}, const Stores &have = {});

// Видимая часть клипа к −14 LUFS: хватает громкости клипа — меняется она, иначе в конец цепочки встают «Усиление» и «Ограничитель».
// Мерится с каналами, скоростью и включёнными эффектами, без линии, входа и выхода
struct Fitted {
    enum class Result { Done, Silent, Stopped, Broken } result = Result::Done;
    core::Clip clip;                                                   // исправленный
    bool effects = false;                                              // понадобились эффекты
    std::vector<std::string> without{};                                // без этих плагинов: их нет или не загрузились
    std::optional<PlugFailure> broken{};
    double lufs = 0;                                                   // что вышло; на 1 и больше тише −14 — «Громче не получилось»
};
inline constexpr double kGoal = -14;
Fitted fitClip(const core::Project &p, const core::Id &clip, std::stop_token stop = {}, const Progress &progress = {}, const Stores &have = {});

// Файл целиком к −14: стерео, первая дорожка, без эффектов
Fitted fitFile(const core::Media &m, std::stop_token stop = {});
// Измеренное помнится, пока программа открыта. Один файл просят сразу двое — меряет первый, второй ждёт
class FitStore {
public:
    Fitted of(const core::Media &m, std::stop_token stop = {});
    int measured() const { return m_count; }                           // для проверок

private:
    struct Slot { std::timed_mutex lock; std::optional<Fitted> got; std::filesystem::file_time_type time{}; std::uintmax_t size = 0; };
    std::mutex m_lock;
    std::map<std::string, std::shared_ptr<Slot>> m_slots;
    std::atomic<int> m_count{0};
};

// «Запомнить шум»: звук перед этим шумодавом на отрезке таймлайна. Пусто — записано меньше 0,1 с
std::shared_ptr<const core::NoiseProfile> learnNoise(const core::Project &p, const core::Id &owner, int effect, std::int64_t from, std::int64_t to, std::stop_token stop = {}, const Stores &have = {});

}  // namespace sound
