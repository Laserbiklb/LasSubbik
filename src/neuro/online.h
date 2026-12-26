#pragma once
// Речь клипов в слова через сервис в интернете. Готовое хранится так же, как распознанное на компьютере.
#include "dictation.h"
#include "services.h"

namespace neuro {

struct Online {
    hear::Service service = hear::Service::Groq;
    std::string key;
    hear::Wire wire;
    Bench *bench = nullptr;                        // уточнять время слов на этом компьютере; нет — время от сервиса
    const Ears *ears = nullptr;
    double secondMs = 1000;
    bool speakers = false;                         // отметить, кто говорит; только AssemblyAI и только когда клип один
};
struct OnlineHearing {
    enum Doing { Reading, Packing, Sending, Limit, Queued, Working, LoadTimes, Refining } doing = Reading;
    int now = 0, of = 0;                           // кусок у Groq, клип у AssemblyAI, предложение при уточнении
    int seconds = 0;                               // сколько ждать лимита или сколько уже ждём ответа
    std::uint64_t bytes = 0;                       // сколько уходит на сервер
    bool flac = false;
    double part = 0;
};
struct OnlineHeard : Heard {
    std::optional<hear::ServiceTrouble> service;   // не вышло у сервиса
    std::vector<core::HeardClip> left;             // что осталось нераспознанным
    bool asked = false;                            // сервис распознал хоть кусок; нет — всё взято готовым
    bool refined = false;                          // время слов считалось здесь: gpu и cpu — чем
};
// Говорящих придётся определять на компьютере: клипов несколько или звук уже распознан сервисом без меток
bool needVoices(const std::vector<core::HeardClip> &clips, const Keep &keep);
OnlineHeard dictateOnline(const Online &way, const std::vector<core::HeardClip> &clips, const Keep &keep, std::stop_token stop, const std::function<void(const OnlineHearing &)> &progress = {});

}  // namespace neuro
