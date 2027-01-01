#pragma once
// «Где звучит» и «Чей голос»: что выбрано у клипа и дорожки, что из этого слышно и где место меняется плавно.
// Глава «Улучшить голос», «Чей голос» и «Где звучит» плана. Сам звук считают sound/voicer.h и sound/place.h.
#include "id.h"
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace core {

struct Clip;
struct Track;
class Project;

// Auto: у клипа — «Как у дорожки», у дорожки — ещё не выбирали. Plain — «Как есть»
enum class Place { Auto, Plain, Radio, Walkie, Phone, Megaphone, Wall, Next, Water, Helmet, Room, Hall, Church, Cave, Corridor, Mind, Past, Far, God, Scene };
inline constexpr int kPlaceKinds = 20;
// «Как в сцене…»: что намерено у выбранного куска видео и чего для этого не хватает озвучке
inline constexpr std::array<int, 8> kSceneBands{100, 200, 400, 800, 1600, 3200, 6400, 12800};      // середины полос, Гц
struct SceneSound {
    double room = 0, wet = 0, bright = 6000;               // затухание, с; доля отражений по мощности; верх хвоста, Гц
    std::array<double, 8> tone{};                          // дБ по полосам
    double gain = 0;                                       // дБ: громче или тише озвучки
    std::string name;                                      // откуда: имя видео
    std::int64_t from = 0, to = 0;                         // и отрезок таймлайна, где он был
    bool operator==(const SceneSound &) const = default;
};
struct PlaceUse {
    Place kind = Place::Auto;
    int strength = 100, noise = 15, away = 30;             // «Сила», «Помехи», «Далеко», %
    std::shared_ptr<const SceneSound> scene{};             // только у Scene и всегда
    bool operator==(const PlaceUse &o) const { return kind == o.kind && strength == o.strength && noise == o.noise && away == o.away && (scene == o.scene || (scene && o.scene && *scene == *o.scene)); }
};
const char *placeName(Place p);                            // имя в файле проекта; оно же в надписях
bool hasNoise(Place p);                                    // под плитками есть «Помехи»
bool hasAway(Place p);                                     // «Далеко»
double placeTail(const PlaceUse &p);                       // сколько после конца слышно эхо, до −60 дБ, с

// Own — «Свой»
enum class Whose { Auto, Own, Monster, Giant, Demon, Child, Chipmunk, Robot, Ghost, Double, Lower, Higher, Masked };
inline constexpr int kWhose = 13;
struct VoiceTune {                                         // «Высота голоса»
    double pitch = 0;                                      // «Выше или ниже», полутона, −12…+12
    bool keep = true;                                      // «Сохранять характер»
    int sway = 0, with = 0, flat = 0, lag = 0;             // «Покачивание», «Вместе с обычным», «Без интонации», %; «Вразнобой», мс
    bool operator==(const VoiceTune &) const = default;
};
struct VoiceUse {
    Whose kind = Whose::Auto;
    int strength = 100;
    bool on = true;                                        // «Включён» в «Высоте голоса»
    bool changed = false;                                  // поправлено в «Высоте голоса»: числа — свои, не набора
    VoiceTune tune;
    bool operator==(const VoiceUse &) const = default;
};
const char *voiceName(Whose v);
VoiceTune voiceSet(Whose v);                               // числа набора
VoiceTune tuneOf(const VoiceUse &v);                       // с «Силой»; ничего не меняет — VoiceTune()
bool alters(const VoiceUse &v);                            // слышна ли разница со «Своим»
void tidy(PlaceUse &p);                                    // в пределах
void tidy(VoiceUse &v);

// Что слышно у клипа: своё главнее дорожки; место внутри голоса — пока не выбрано другое. Auto не бывает
VoiceUse voiceOf(const Clip &c, const Track &t);
PlaceUse placeOf(const Clip &c, const Track &t);

// Стык: клипы вплотную, а места разные
struct PlaceJoint { Id left, right; std::int64_t at = 0, length = 0, most = 0; };   // length — весь переход, поровну в обе стороны
inline constexpr std::int64_t kUsualJoint = 211680000, kLongestJoint = 2116800000;  // 0,3 и 3 с
std::vector<PlaceJoint> placeJoints(const Track &t, const std::vector<const Clip *> &clips);      // клипы дорожки по времени, выключенные пропускаются
std::vector<PlaceJoint> placeJoints(const Project &p, const Id &track);             // по времени
std::optional<PlaceJoint> jointAt(const Project &p, const Id &left);
double placeShare(const PlaceJoint &j, std::int64_t at);                            // доля нового места в этот миг
Project withJoint(Project p, const Id &left, std::int64_t length);                  // шаг 0,1 с, не длиннее, чем можно

// Что слышно в голосе: своей записи или сцены
struct VoiceHeard {
    bool speech = false;                                   // речи хватило, чтобы судить
    std::array<double, 8> tone{};                          // сила полос относительно средней, дБ
    double lufs = -70;                                     // громкость речи
};
struct RoomHeard { double room = 0, wet = 0; };            // какого эха не хватает озвучке
SceneSound sceneFor(const VoiceHeard &scene, const VoiceHeard &own, const RoomHeard &room);      // громкости уже с ползунками клипов и дорожек
enum class RoomWord { None, Small, Room, Hall, Large, Vast };
RoomWord roomWord(const SceneSound &s);

}  // namespace core
