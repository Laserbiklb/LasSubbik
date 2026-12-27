#pragma once
// «Где звучит» и «Чей голос»: что выбрано у клипа и дорожки, что из этого слышно и где место меняется плавно.
// Глава «Улучшить голос», «Чей голос» и «Где звучит» плана. Сам звук считают sound/voicer.h и sound/place.h.
#include "id.h"
#include <cstdint>
#include <optional>
#include <vector>

namespace core {

struct Clip;
struct Track;
class Project;

// Auto: у клипа — «Как у дорожки», у дорожки — ещё не выбирали. Plain — «Как есть»
enum class Place { Auto, Plain, Radio, Walkie, Phone, Megaphone, Wall, Next, Water, Helmet, Room, Hall, Church, Cave, Corridor, Mind, Past, Far, God };
inline constexpr int kPlaceKinds = 19;
struct PlaceUse {
    Place kind = Place::Auto;
    int strength = 100, noise = 15, away = 30;             // «Сила», «Помехи», «Далеко», %
    bool operator==(const PlaceUse &) const = default;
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
std::vector<PlaceJoint> placeJoints(const Project &p, const Id &track);             // по времени
std::optional<PlaceJoint> jointAt(const Project &p, const Id &left);
double placeShare(const PlaceJoint &j, std::int64_t at);                            // доля нового места в этот миг
Project withJoint(Project p, const Id &left, std::int64_t length);                  // шаг 0,1 с, не длиннее, чем можно

}  // namespace core
