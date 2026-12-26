#include "excerpts.h"
#include "mel.h"
#include <algorithm>
#include <limits>

namespace hear {
namespace {
constexpr std::int64_t kLongest = 170 * kRate, kGap = 20 * kRate, kSpare = kRate / 4, kSearch = 15 * kRate, kQuiet = kRate / 10;

// Середина самой тихой десятой доли секунды
std::int64_t quietest(const std::vector<float> &x) {
    const auto to = std::int64_t(x.size());
    std::int64_t best = to;
    double least = std::numeric_limits<double>::max();
    for (std::int64_t a = 0; a + kQuiet <= to; a += kQuiet / 2) {
        double sum = 0;
        for (std::int64_t i = a; i < a + kQuiet; ++i) sum += double(x[std::size_t(i)]) * x[std::size_t(i)];
        if (sum < least) { least = sum; best = a + kQuiet / 2; }
    }
    return best;
}
}  // namespace

std::vector<Part> excerpts(const std::vector<Part> &speech, const std::vector<float> &sound) {
    return excerpts(speech, std::int64_t(sound.size()), [&](std::int64_t a, std::int64_t b) { return std::vector<float>(sound.begin() + std::ptrdiff_t(a), sound.begin() + std::ptrdiff_t(b)); });
}

std::vector<Part> excerpts(const std::vector<Part> &speech, std::int64_t length, const std::function<std::vector<float>(std::int64_t, std::int64_t)> &read) {
    std::vector<Part> all;
    for (Part s : speech) {
        s.from = std::clamp<std::int64_t>(s.from, 0, length);
        s.to = std::min(s.to, length);
        if (s.to <= s.from) continue;
        if (!all.empty() && s.from - all.back().to <= kGap && s.to - all.back().from <= kLongest - 2 * kSpare) { all.back().to = std::max(all.back().to, s.to); continue; }
        while (s.to - s.from > kLongest - 2 * kSpare) {
            const std::int64_t end = s.from + kLongest - 2 * kSpare, cut = end - kSearch + quietest(read(end - kSearch, end));
            all.push_back({s.from, cut});
            s.from = cut;
        }
        all.push_back(s);
    }
    // Запас не заходит на соседний отрывок: слово не должно прозвучать дважды
    for (std::size_t i = 0; i < all.size(); ++i) {
        const std::int64_t before = i ? all[i - 1].to : 0, after = i + 1 < all.size() ? (all[i].to + all[i + 1].from) / 2 : length;
        all[i].from = std::max(all[i].from - kSpare, before);
        all[i].to = std::min(all[i].to + kSpare, after);
    }
    return all;
}

}  // namespace hear
