#pragma once
// Скорость и направление клипа и пересчёт таймлайна вслед за ними.
#include "frameindex.h"
#include "sequence.h"

namespace core {

struct Speed { std::int64_t num = 1, den = 1; double value() const { return double(num) / double(den); } bool operator==(const Speed &) const = default; };
inline constexpr double kSlowest = .1, kFastest = 10;

struct Pace {                                      // что ставят клипу
    Speed speed;
    bool reversed = false, keepPitch = true;
};
struct PaceRules {
    bool together = true;                          // «Субтитры и маски вместе с видео»
    bool closeGaps = true;                         // «Закрывать дырки»
};
struct Paced {
    Project project;
    std::vector<std::function<std::int64_t(std::int64_t)>> steps;
    std::int64_t moved(std::int64_t t) const { for (const auto &f : steps) t = f(t); return t; }   // куда уехал курсор
};
// Длина клипа при этой скорости: целое число кадров, не короче 0,1 с. Скорость при этом может стать меньше просимой
std::int64_t lengthAt(const Project &p, const Clip &c, Speed &s);
// Скорость, при которой клип станет такой длины; длина — ближайшая возможная
Speed speedFor(const Project &p, const Clip &c, std::int64_t length);
// «В это время есть другое видео — остальное останется на месте»
bool onlyItself(const Project &p, std::span<const Id> clips);
// Одним действием всем этим видео; сцеплённый звук меняется вместе с ними
Paced setPace(Project p, std::span<const Id> clips, const Pace &pace, const PaceRules &rules = {}, const Names &names = {});

// То же, но меняется только часть: у каждого клипа остальное — своё
Paced repace(Project p, std::span<const Id> clips, const std::function<void(Pace &)> &change, const PaceRules &rules = {}, const Names &names = {});
Pace paceOf(const Clip &c);

// Кадр файла, который виден у клипа в этот миг
int shownFrame(const Clip &c, const FrameIndex &x, std::int64_t time);
// В переходе файл мог кончиться раньше клипа: виден крайний кадр, и всё остальное у клипа стоит на том же миге
std::int64_t liveTime(const Clip &c, const FrameIndex &x, std::int64_t time);
// Замедленное видео повторяет кадры: когда этот кадр показан впервые. По этому времени берутся ключи масок
std::int64_t firstShown(const Clip &c, const FrameIndex &x, const Grid &g, std::int64_t time);

}  // namespace core
