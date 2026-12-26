#pragma once
// Какие надписи видны в этот миг и где стоят: одновременные на одном месте не ложатся друг на друга.
#include "cueanim.h"
#include "lead.h"
#include "lay.h"

namespace letters {

// ride — куда привела маска, за которой надпись едет: действует последним. style — с ключами на этот миг, без анимаций; motion — они. moves — вид меняется со временем
struct Shown { std::shared_ptr<const core::Cue> cue; core::RichText text; core::CueStyle style; core::Motion motion; bool moves = false; std::optional<core::Ride> ride{}; };
// То же для просмотра: список готовится раз на правку, а спрашивают его каждый кадр
class CueTimes {
public:
    explicit CueTimes(const core::Project &p = {});
    std::vector<std::shared_ptr<const core::Cue>> at(std::int64_t time) const;

private:
    struct One { std::int64_t start, end; double order; std::shared_ptr<const core::Cue> cue; };
    std::vector<One> m_all;                        // по началу
    std::int64_t m_longest = 0;
};
// Реплики видимых дорожек, снизу вверх
std::vector<std::shared_ptr<const core::Cue>> cuesAt(const core::Project &p, std::int64_t time);
// С местом: прижатые к верху отодвигаются вниз, остальные — вверх. Реплика со своим видом стоит, где поставили
std::vector<Shown> shownAt(const core::Project &p, const std::vector<std::shared_ptr<const core::Cue>> &cues, std::int64_t time, Fonts &fonts);
// За своими масками: заново на другой миг
void rideTo(std::vector<Shown> &all, const core::Project &p, std::int64_t time, const core::Hold &hold = {});
// Анимации на другой миг: ключи и место прежние
void moveTo(std::vector<Shown> &all, std::int64_t time);
// Примерка анимаций на паузе: part — что играет, ms — сколько прошло, still — сколько надпись стоит между появлением и исчезанием
struct Demo { int parts = core::kAllParts; double ms = 0, still = 600; bool mark = false; std::vector<core::Id> clips; };       // mark — показывает водяной знак, clips — картинки, а не надписи
void moveTo(std::vector<Shown> &all, const Demo &demo);
double demoLength(const Shown &s, const Demo &demo);      // мс

}  // namespace letters
