#pragma once
// Какие надписи видны в этот миг и где стоят: одновременные на одном месте не ложатся друг на друга.
#include "lay.h"

namespace letters {

struct Shown { std::shared_ptr<const core::Cue> cue; core::RichText text; core::CueStyle style; };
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
std::vector<Shown> shownAt(const core::Project &p, const std::vector<std::shared_ptr<const core::Cue>> &cues, Fonts &fonts);
// То же одной строкой: одинаковые строки — одинаковый вид
std::string codeOf(const core::Project &p, const std::vector<std::shared_ptr<const core::Cue>> &cues);

}  // namespace letters
