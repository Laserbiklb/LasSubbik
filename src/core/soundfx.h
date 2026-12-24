#pragma once
// Эффекты звука: цепочка у клипа, дорожки и общего выхода, сверху вниз. Числа — такие, какими их видит человек.
#include "json.h"
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace core {

struct Id;
class Project;

enum class SoundFx { Equalizer, Compressor, Denoise, Deess, Gain, Limiter };
inline constexpr int kSoundFx = 6;

struct SoundFxSetting { const char *name; double usual, min, max; };
struct SoundFxKind { const char *name; std::vector<SoundFxSetting> settings; };
const SoundFxKind &soundFxKind(SoundFx t);

// Места настроек в SoundEffect::v
namespace fx {
enum Eq { CutOn, CutHz, LowHz, LowDb, Mid1Hz, Mid1Db, Mid1Wide, Mid2Hz, Mid2Db, Mid2Wide, HighHz, HighDb };
enum Comp { Threshold, Ratio, Attack, Release, Lift, Knee };
enum Noise { Strength, Smooth };
enum Ess { EssHz, EssThreshold, EssDepth };
enum Limit { Ceiling, LimitRelease };
}

inline constexpr int kNoiseBands = 1025;
using NoiseProfile = std::array<std::vector<float>, 2>;        // средняя сила шума по полосам, слева и справа

struct SoundEffect {
    int id = 0;                               // свой внутри цепочки
    SoundFx type = SoundFx::Gain;
    bool on = true;
    bool fitted = false;                      // поставлен кнопкой «Громкость −14»: в следующий раз она его заменит
    std::array<double, 12> v{};
    std::shared_ptr<const NoiseProfile> noise;     // у шумодава; пусто — шум не запомнен
    bool operator==(const SoundEffect &o) const;
};
using SoundChain = std::vector<SoundEffect>;

SoundEffect usualSound(SoundFx t);
int addSound(SoundChain &c, SoundFx t);                        // в конец; номер
int copySound(SoundChain &c, int id);                          // «Дублировать»: сразу ниже
bool moveSound(SoundChain &c, int id, int to);
void dropSound(SoundChain &c, int id);
SoundEffect *soundOf(SoundChain &c, int id);
void setSound(SoundEffect &e, int setting, double value);      // в пределах; поправленный рукой больше не «поставлен кнопкой»

enum class SoundSet { Usual, Voice, Quiet };                   // «Обычный», «Голос», «Музыка тише» (у эквалайзера — «Место голосу»)
bool useSet(SoundEffect &e, SoundSet s);                       // ложь — для этого эффекта такого набора нет
std::optional<SoundSet> setOf(const SoundEffect &e);           // нет — «Свои настройки»

Json chainJson(const SoundChain &c);
SoundChain parseChain(const Json &j);

// Цепочка по номеру хозяина: клип, дорожка или настройки проекта — это общий выход
SoundChain chainOf(const Project &p, const Id &owner);
Project withChain(Project p, const Id &owner, SoundChain c);

}  // namespace core
