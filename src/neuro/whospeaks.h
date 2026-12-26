#pragma once
// «Кто говорит»: pyannote community-1 слушает все клипы подряд, чтобы один человек в разных клипах был одним голосом.
// Группировка — в hear/voicegroup, что делать с найденным — в core/voices.
#include "bench.h"
#include "dictation.h"
#include "voicegroup.h"
#include "voices.h"

namespace neuro {

struct VoiceSound {                                // моно 16 кГц
    std::int64_t samples = 0;
    std::function<std::vector<float>(std::int64_t from, std::int64_t to)> read;
};
using VoiceSpans = std::vector<hear::Part>;        // где звучат реплики одного персонажа
struct VoiceAnswer {
    hear::Voices voices;
    std::vector<std::vector<float>> known;         // отпечатки персонажей; пусто — речи меньше трёх секунд
    Bench::Done how;
};
// Чем слушать; автотест подставляет своё. Бросает Stopped и Trouble
using VoiceNet = std::function<VoiceAnswer(const VoiceSound &, const std::vector<VoiceSpans> &known, std::stop_token, const std::function<void(double)> &)>;
VoiceNet realVoices(std::shared_ptr<Bench> bench, const std::filesystem::path &folder);

struct WhoHeard {
    std::vector<std::vector<core::Turn>> turns;    // по клипу, время таймлайна
    std::map<int, core::Print> prints;
    std::map<core::Id, core::Print> known;         // отпечатки персонажей, у которых их не было
    bool gpu = false, cpu = false, fellBack = false, stopped = false;      // ни gpu, ни cpu — взято готовое
    std::string trouble;
    std::optional<Trouble::Kind> kind;
    std::vector<core::Turn> all() const;           // всё вместе, по времени
};
// ask — персонажи без отпечатка и время их реплик
using VoiceAsk = std::map<core::Id, std::vector<std::pair<std::int64_t, std::int64_t>>>;
VoiceAsk voicesToKnow(const core::Project &view);
WhoHeard hearVoices(const VoiceNet &net, const std::vector<core::HeardClip> &clips, const VoiceAsk &ask, const Keep &keep, std::stop_token stop, const std::function<void(double)> &progress = {});

}  // namespace neuro
