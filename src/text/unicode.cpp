#include "unicode.h"
#include "richtext.h"
#include <algorithm>
#include <cstdint>

namespace letters {
namespace {
struct Range { std::uint32_t from, to; std::uint8_t what; };
constexpr Range kRanges[] = {
#include "unicode_tables.inc"
};
enum { Other = 0, Control, CR, Extend, L, LF, LV, LVT, T, V, Mark, Prepend, Flag, Zwj = 17 };
int about(char32_t c) {
    const auto i = std::upper_bound(std::begin(kRanges), std::end(kRanges), std::uint32_t(c), [](std::uint32_t x, const Range &r) { return x < r.from; });
    return i == std::begin(kRanges) || c > (i - 1)->to ? 0 : (i - 1)->what;
}
}  // namespace

bool joins(char32_t c) { return c == 0xA0 || c == 0x2007 || c == 0x202F || c == 0x2060; }
bool splits(char32_t c) { return core::isSpace(c) && !joins(c); }

// UAX #29
std::vector<Sign> signs(std::u32string_view s) {
    std::vector<Sign> r;
    int flags = 0;                                 // сколько флажков подряд
    bool drawn = false;                            // перед ZWJ был рисунок
    int was = 0;
    for (std::size_t i = 0; i < s.size(); ++i) {
        const int all = about(s[i]), b = all & 31;
        bool glue = false;
        if (i) {
            if (was == CR && b == LF) glue = true;
            else if (was == Control || was == CR || was == LF || b == Control || b == CR || b == LF) glue = false;
            else if (was == L && (b == L || b == V || b == LV || b == LVT)) glue = true;
            else if ((was == LV || was == V) && (b == V || b == T)) glue = true;
            else if ((was == LVT || was == T) && b == T) glue = true;
            else if (b == Extend || b == Zwj || b == Mark || was == Prepend) glue = true;
            else if (was == Zwj && drawn && all & 128) glue = true;
            else if (was == Flag && b == Flag && flags % 2) glue = true;
        }
        if (glue) r.back().to = i + 1; else r.push_back({i, i + 1, false});
        flags = b == Flag ? flags + 1 : 0;
        if (all & 128) drawn = true; else if (b != Extend && b != Zwj) drawn = false;
        was = b;
    }
    for (Sign &g : r) {
        const char32_t a = s[g.from], b = g.to - g.from > 1 ? s[g.from + 1] : 0;
        const int k = about(a);
        if (b == 0xFE0E) continue;                 // просят обычную букву
        g.emoji = (k & 31) == Flag ? g.to - g.from > 1 : (k & 64) || (k & 32 && b == 0xFE0F) || (k & 128 && b >= 0x1F3FB && b <= 0x1F3FF) || (k & 32 && b == 0x20E3) || (k & 128 && s.substr(g.from, g.to - g.from).find(char32_t(0x200D)) != std::u32string_view::npos);
    }
    return r;
}

}  // namespace letters
