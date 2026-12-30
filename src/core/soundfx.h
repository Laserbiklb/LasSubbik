#pragma once
// Эффекты звука: цепочка у клипа, дорожки и общего выхода, сверху вниз. Числа — такие, какими их видит человек.
#include "json.h"
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace core {

struct Id;
class Project;

// Better — «Улучшить голос»: в списках его нет и в цепочке он не хранится, см. better.h
enum class SoundFx { Equalizer, Compressor, Denoise, Deess, Gain, Limiter, Balance, Plugin, Better };      // Balance — только у кусков
inline constexpr int kSoundFx = 8;
struct BetterUse;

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

// Сторонний плагин VST3. Настройки — данные самого плагина, у нас они просто хранятся
struct PluginUse {
    std::string cid;                          // номер плагина, 32 знака
    std::string path;                         // откуда загружен в последний раз
    std::string name, vendor;
    std::string state, view;                  // настройки обработки и окна; пусто — как у нового
    bool operator==(const PluginUse &) const = default;
};

struct SoundEffect {
    int id = 0;                               // свой внутри цепочки
    SoundFx type = SoundFx::Gain;
    bool on = true;
    bool fitted = false;                      // поставлен кнопкой «Громкость −14»: в следующий раз она его заменит
    std::array<double, 12> v{};
    std::shared_ptr<const NoiseProfile> noise;     // у шумодава; пусто — шум не запомнен
    std::shared_ptr<const PluginUse> plugin;       // только у Plugin и всегда
    std::shared_ptr<const BetterUse> better;       // только у Better и всегда
    bool operator==(const SoundEffect &o) const;
};
using SoundChain = std::vector<SoundEffect>;

SoundEffect usualSound(SoundFx t);
int addSound(SoundChain &c, SoundFx t);                        // в конец; номер
int addPlugin(SoundChain &c, PluginUse p);
int copySound(SoundChain &c, int id);                          // «Дублировать»: сразу ниже
bool moveSound(SoundChain &c, int id, int to);
void dropSound(SoundChain &c, int id);
SoundEffect *soundOf(SoundChain &c, int id);
void setSound(SoundEffect &e, int setting, double value);      // в пределах; поправленный рукой больше не «поставлен кнопкой»

enum class SoundSet { Usual, Voice, Quiet };                   // «Обычный», «Голос», «Музыка тише» (у эквалайзера — «Место голосу»)
bool useSet(SoundEffect &e, SoundSet s);                       // ложь — для этого эффекта такого набора нет
std::optional<SoundSet> setOf(const SoundEffect &e);           // нет — «Свои настройки»

// До 2.0.4 баланс был у дорожки целиком: он переходит эффектом к каждому её куску
void balanceToClips(Project &p);

Json chainJson(const SoundChain &c);
SoundChain parseChain(const Json &j);

// Цепочка по номеру хозяина: клип, дорожка или настройки проекта — это общий выход
SoundChain chainOf(const Project &p, const Id &owner);
Project withChain(Project p, const Id &owner, SoundChain c);
// Человек покрутил ручку в окне плагина. Эффекта уже нет — проект прежний
Project withPlugin(Project p, const Id &owner, int id, std::shared_ptr<const PluginUse> use);

}  // namespace core
