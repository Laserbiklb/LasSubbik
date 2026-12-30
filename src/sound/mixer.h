#pragma once
// Сведение проекта: клип (каналы, эффекты, линия, вход и выход) → дорожка (эффекты, громкость, баланс) → общий выход
// (эффекты, громкость). Один поток.
#include "better.h"
#include "chain.h"
#include "clipsound.h"
#include "edits.h"
#include "place.h"
#include "speech.h"
#include "sequence.h"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <thread>

namespace sound {

inline constexpr int kRate = 48000, kBlock = 480;                      // кусок — 10 мс
inline constexpr std::int64_t kSample = core::kFlicks / kRate;

struct TrackPeak { core::Id track; float left = 0, right = 0; };       // после громкости и баланса, до «без звука» и «только эта»

struct Squeeze { core::Id owner; int id = 0; double db = 0; };         // «Сжатие сейчас» у компрессора

class Mixer {
public:
    // film — для готового видео: «только эта» не действует. plugs — свои плагины; с offline их ждут сколько нужно
    // nested — сведение внутри составного клипа: «только эта» не действует, общего выхода нет
    explicit Mixer(bool film = false, std::shared_ptr<Plugs> plugs = {}, bool nested = false);
    ~Mixer();
    void setProject(core::Project p);
    void reread(const std::set<std::string> &files);                   // эти файлы на диске другие: открыть заново
    // count отсчётов таймлайна с отсчёта from. Громче 0 дБ не обрезается.
    // peaks — уровни дорожек; тогда считаются и выключенные, если на них сейчас есть звук
    void mix(std::int64_t from, float *out, int count, std::vector<TrackPeak> *peaks = nullptr);
    // Звук хозяина цепочки сразу после его эффектов: до линии, громкости и баланса
    void tap(const core::Id &owner, std::int64_t from, float *out, int count);
    std::vector<Squeeze> squeezes();                                   // наибольшее с прошлого вопроса
    void prepare(std::int64_t from, std::int64_t to);                  // открыть в стороне файлы этого отрезка
    int opened() const;
    Plugs &plugs() { return *m_plugs; }
    // Плагины вместе с теми, что внутри составных клипов. Зовутся из потока сведения, cancelPlugs — из любого
    bool waitPlugs(const std::stop_token &stop, const std::function<void()> &slow = {});
    void settlePlugs();
    std::optional<PlugFailure> failure();
    void setPatience(double ms, bool strict);
    void cancelPlugs();
    void startAt(std::int64_t from) { m_place = from; }                // до setProject: какие плагины понадобятся первыми
    void lost(std::set<std::string> &names);                           // чьих плагинов сейчас нет, и внутри составных тоже
    void forget();                                                     // пуск или переход: плагинам — с чистого листа
    // Прочитать нельзя: какой файл. Зовётся из чужого потока
    std::function<void(const core::Id &media)> onBad;
    std::shared_ptr<const EditStore> edits;                            // готовый звук после разовых эффектов; задать до первого проекта
    std::shared_ptr<const SpeechStore> speech;                         // где говорят, для «Тише под речь»; тоже заранее

private:
    struct Source;
    struct Piece { std::shared_ptr<const core::Clip> clip; std::shared_ptr<const core::Media> media; std::int64_t start, end; VoiceLook voice{}; core::SoundChain better{}; bool runsIn = false, runsOut = false; };     // runs — запись на этом краю продолжается в соседнем клипе
    struct Home { core::Id key; Stay stay; };                          // key — первый клип отрезка
    struct Lane { std::shared_ptr<const core::Track> track; std::vector<Piece> pieces; std::vector<Home> homes; };    // по времени; homes пусто — мест нет
    // Звук дорожки до мест: соседним местам на стыке нужен один и тот же голос
    struct Flow { std::int64_t at = 0; std::vector<float> s, gain; std::map<core::Id, PlaceSound> places; bool changed = false; };
    std::shared_ptr<Source> source(const core::Layer &l);
    Source *ready(const Piece &p, std::int64_t from);
    void raw(const Piece &p, Source &s, std::int64_t at, float *out, int count);     // от начала клипа; вне клипа — тишина
    void whole(const Piece &p, Source &s, std::int64_t at, float *out, int count);   // с эффектами и переходами, что меняют сам звук
    void effected(const Piece &p, Source &s, std::int64_t at, float *out, int count);
    void lane(const Lane &l, std::int64_t from, float *out, int count);
    void dry(const Lane &l, std::int64_t from, float *out, float *gain, int count);  // клипы без громкости; gain — их усиление
    void flow(const Lane &l, Flow &f, std::int64_t at, float *out, float *gain, int count);
    void settle(Lane &l) const;                                                      // какие места на дорожке
    void treated(const Lane &l, std::int64_t from, float *out, int count);
    void sum(std::int64_t from, float *out, int count);
    void total(std::int64_t from, float *out, int count);
    void straight(std::int64_t from, float *out, int count);                         // составные с видеодорожек: сразу в общий выход
    Chain &chain(const core::Id &owner);
    void opener(std::stop_token stop);
    void open(Source &s);
    const bool m_film, m_nested;
    bool m_solo = false;                                               // где-то включена «только эта»
    const std::shared_ptr<Plugs> m_plugs;
    struct Kin { std::mutex lock; std::vector<std::weak_ptr<Plugs>> all; bool cancelled = false; };
    std::shared_ptr<Kin> m_kin = std::make_shared<Kin>();              // плагины всех вложенных: остановить могут из другого потока
    std::int64_t m_place = 0;                                          // где играет: ближние плагины нужнее
    core::Project m_project;
    core::Audible m_audible{m_project};
    std::map<core::Id, std::shared_ptr<Source>> m_open;                // по клипу
    std::vector<Lane> m_lanes;
    std::vector<Piece> m_direct;                                       // по времени
    std::map<core::Id, core::DuckLevel> m_ducks;                       // приглушаемые дорожки
    std::map<core::Id, Chain> m_chains;                                // дорожек и общего выхода; у клипов — в Source
    std::map<core::Id, Flow> m_flows;                                  // дорожек, где есть места
    std::vector<float> m_part, m_lane;
    std::vector<TrackPeak> *m_peaks = nullptr;
    std::int64_t m_from = 0;                                           // раньше этого места — разгон эффектов, индикаторам не нужен
    std::mutex m_lock;
    std::condition_variable_any m_wake;
    std::deque<std::shared_ptr<Source>> m_wait;
    std::atomic<int> m_count{0};
    std::jthread m_opener;
};

// Обработка мельчайших чисел процессором в сотни раз медленнее обычных: в тишине они считаются нулём
class NoDust {
public:
    NoDust();
    ~NoDust();
private:
    unsigned m_was;
};

}  // namespace sound
