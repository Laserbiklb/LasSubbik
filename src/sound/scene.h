#pragma once
// «Подогнать под сцену»: что слышно в голосе — сколько эха, насколько он яркий и громкий.
#include "soundplace.h"
#include <stop_token>
#include <vector>

namespace sound {

// stereo — звук при 48 кГц, лучше уже без музыки. Меньше полусекунды речи — speech ложь
core::VoiceHeard hearVoice(const std::vector<float> &stereo);
// Насколько голос громче всего остального в том же отрезке, дБ
double voiceOver(const std::vector<float> &voice, const std::vector<float> &all);

// Всё вместе. Оба звука — уже с громкостью клипов и дорожек
struct SceneMatch {
    bool scene = false, own = false;                           // слышна ли речь там и тут
    double louder = 0;                                         // насколько голос в сцене громче озвучки, дБ
    core::SceneSound sound;                                    // без имени и отрезка
};
// Озвучка: примеряет к ней комнаты разной величины один раз, потом сцены сравниваются быстро
class SceneEar {
public:
    SceneEar(std::vector<float> own, std::stop_token stop = {});
    SceneMatch match(const std::vector<float> &scene, std::stop_token stop = {}) const;

private:
    core::RoomHeard room(const std::vector<float> &scene) const;
    struct Try { double room; std::vector<double> echo, both; };
    std::vector<float> m_own;
    core::VoiceHeard m_heard;
    std::vector<double> m_mine;
    std::vector<Try> m_tries;
};

}  // namespace sound
