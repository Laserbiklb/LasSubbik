#include "framepack.h"
#include <algorithm>
#include <cstring>
#include <emmintrin.h>
#include <vector>

// Точка хранится как G, R − G, B − G. Каждое число предсказывается точкой сверху, разница делится на 3 с округлением:
// ошибка не больше 1 и вниз по кадру не копится, потому что предсказание идёт от уже восстановленного.
// Разницы лежат пачками по 128: сколько бит хватает самой большой, столько и у всех в пачке.
namespace core {
namespace {
constexpr int kLot = 128;
using V = __m128i;

int bitsOf(const std::uint16_t *v) {
    V m = _mm_setzero_si128();
    for (int i = 0; i < kLot; i += 8) m = _mm_or_si128(m, _mm_load_si128(reinterpret_cast<const V *>(v + i)));
    alignas(16) std::uint16_t x[8];
    _mm_store_si128(reinterpret_cast<V *>(x), m);
    unsigned all = 0;
    for (const unsigned k : x) all |= k;
    int b = 0;
    while (all) { ++b; all >>= 1; }
    return b;
}

// Восемь столбцов по 16 чисел: числа одного столбца идут подряд, бит к биту
void write(const std::uint16_t *v, int b, std::uint8_t *to) {
    V word = _mm_setzero_si128();
    int at = 0;
    for (int i = 0; i < 16; ++i) {
        const V x = _mm_load_si128(reinterpret_cast<const V *>(v + i * 8));
        word = _mm_or_si128(word, _mm_sll_epi16(x, _mm_cvtsi32_si128(at)));
        at += b;
        if (at >= 16) {
            _mm_storeu_si128(reinterpret_cast<V *>(to), word);
            to += 16;
            at -= 16;
            word = at ? _mm_srl_epi16(x, _mm_cvtsi32_si128(b - at)) : _mm_setzero_si128();
        }
    }
}
void read(const std::uint8_t *from, int b, std::uint16_t *v) {
    if (!b) { std::memset(v, 0, kLot * 2); return; }
    const V mask = _mm_set1_epi16(short(b == 16 ? -1 : (1 << b) - 1));
    V word = _mm_loadu_si128(reinterpret_cast<const V *>(from));
    int at = 0;
    for (int i = 0; i < 16; ++i) {
        V x = _mm_srl_epi16(word, _mm_cvtsi32_si128(at));
        at += b;
        if (at >= 16 && (i < 15 || at > 16)) {
            from += 16;
            word = _mm_loadu_si128(reinterpret_cast<const V *>(from));
            at -= 16;
            if (at) x = _mm_or_si128(x, _mm_sll_epi16(word, _mm_cvtsi32_si128(b - at)));
        }
        _mm_store_si128(reinterpret_cast<V *>(v + i * 8), _mm_and_si128(x, mask));
    }
}
struct Row { alignas(16) std::int16_t v[8]; };
std::size_t lots(int w) { return (std::size_t(w) + kLot - 1) / kLot; }
}  // namespace

void packFrame(const void *rgb10, std::size_t pitch, int w, int h, std::string &out) {
    const std::size_t n = lots(w), wide = n * kLot;
    std::vector<Row> store(wide / 8 * 4, Row{});            // три восстановленные строки и разницы
    std::int16_t *up[3] = {store[0].v, store[wide / 8].v, store[wide / 8 * 2].v}, *diff = store[wide / 8 * 3].v;
    out.resize(std::size_t(h) * 3 * n * (1 + 16 * 12));    // с запасом: больше 12 бит разница не бывает
    auto *to = reinterpret_cast<std::uint8_t *>(out.data());
    const V low = _mm_set1_epi32(1023), third = _mm_set1_epi16(21846), one = _mm_set1_epi16(1);
    for (int y = 0; y < h; ++y) {
        const auto *line = reinterpret_cast<const std::uint32_t *>(static_cast<const std::uint8_t *>(rgb10) + std::size_t(y) * pitch);
        for (int c = 0; c < 3; ++c) {
            const V shift = _mm_cvtsi32_si128(c == 0 ? 10 : c == 1 ? 0 : 20);
            for (std::size_t x = 0; x < wide; x += 8) {
                alignas(16) std::uint32_t edge[8];
                const std::uint32_t *p = line + x;
                if (x + 8 > std::size_t(w)) {              // край строки повторяется
                    for (std::size_t i = 0; i < 8; ++i) edge[i] = line[std::min(x + i, std::size_t(w) - 1)];
                    p = edge;
                }
                const V a = _mm_and_si128(_mm_srl_epi32(_mm_loadu_si128(reinterpret_cast<const V *>(p)), shift), low);
                const V b = _mm_and_si128(_mm_srl_epi32(_mm_loadu_si128(reinterpret_cast<const V *>(p + 4)), shift), low);
                V v = _mm_packs_epi32(a, b);
                if (c) v = _mm_sub_epi16(v, _mm_load_si128(reinterpret_cast<const V *>(up[0] + x)));
                const V last = _mm_load_si128(reinterpret_cast<const V *>(up[c] + x));
                const V d = _mm_sub_epi16(v, last), sign = _mm_srai_epi16(d, 15);
                // (|d| + 1) / 3 — ближайшее к d / 3
                const V q = _mm_mulhi_epu16(_mm_add_epi16(_mm_sub_epi16(_mm_xor_si128(d, sign), sign), one), third);
                const V s = _mm_sub_epi16(_mm_xor_si128(q, sign), sign);
                _mm_store_si128(reinterpret_cast<V *>(up[c] + x), _mm_add_epi16(last, _mm_add_epi16(s, _mm_add_epi16(s, s))));
                _mm_store_si128(reinterpret_cast<V *>(diff + x), _mm_xor_si128(_mm_add_epi16(s, s), _mm_srai_epi16(s, 15)));
            }
            for (std::size_t k = 0; k < n; ++k) {
                const auto *v = reinterpret_cast<const std::uint16_t *>(diff + k * kLot);
                const int b = bitsOf(v);
                *to++ = std::uint8_t(b);
                write(v, b, to);
                to += b * 16;
            }
        }
    }
    out.resize(std::size_t(to - reinterpret_cast<std::uint8_t *>(out.data())));
}

bool unpackFrame(std::string_view in, int w, int h, void *rgb10, std::size_t pitch) {
    const std::size_t n = lots(w), wide = n * kLot;
    std::vector<Row> store(wide / 8 * 3 + kLot / 8, Row{});
    std::int16_t *up[3] = {store[0].v, store[wide / 8].v, store[wide / 8 * 2].v};
    auto *part = reinterpret_cast<std::uint16_t *>(store[wide / 8 * 3].v);
    const auto *from = reinterpret_cast<const std::uint8_t *>(in.data()), *end = from + in.size();
    const V zero = _mm_setzero_si128(), one = _mm_set1_epi16(1), most = _mm_set1_epi16(1023), full = _mm_set1_epi32(int(3u << 30));
    std::vector<std::uint32_t> tail(8);
    for (int y = 0; y < h; ++y) {
        for (int c = 0; c < 3; ++c)
            for (std::size_t k = 0; k < n; ++k) {
                if (from >= end) return false;
                const int b = *from++;
                if (b > 12 || end - from < b * 16) return false;
                read(from, b, part);
                from += b * 16;
                std::int16_t *u = up[c] + k * kLot;
                for (int i = 0; i < kLot; i += 8) {
                    const V z = _mm_load_si128(reinterpret_cast<const V *>(part + i));
                    const V s = _mm_xor_si128(_mm_srli_epi16(z, 1), _mm_sub_epi16(zero, _mm_and_si128(z, one)));
                    const V v = _mm_add_epi16(_mm_load_si128(reinterpret_cast<const V *>(u + i)), _mm_add_epi16(s, _mm_add_epi16(s, s)));
                    _mm_store_si128(reinterpret_cast<V *>(u + i), v);
                }
            }
        auto *line = reinterpret_cast<std::uint32_t *>(static_cast<std::uint8_t *>(rgb10) + std::size_t(y) * pitch);
        for (std::size_t x = 0; x < std::size_t(w); x += 8) {
            const V gg = _mm_load_si128(reinterpret_cast<const V *>(up[0] + x));
            const auto fit = [&](V v) { return _mm_min_epi16(_mm_max_epi16(v, zero), most); };
            const V g = fit(gg), r = fit(_mm_add_epi16(gg, _mm_load_si128(reinterpret_cast<const V *>(up[1] + x)))), b = fit(_mm_add_epi16(gg, _mm_load_si128(reinterpret_cast<const V *>(up[2] + x))));
            const auto mix = [&](V rr, V g2, V bb) { return _mm_or_si128(_mm_or_si128(rr, _mm_slli_epi32(g2, 10)), _mm_or_si128(_mm_slli_epi32(bb, 20), full)); };
            const V a0 = mix(_mm_unpacklo_epi16(r, zero), _mm_unpacklo_epi16(g, zero), _mm_unpacklo_epi16(b, zero)), a1 = mix(_mm_unpackhi_epi16(r, zero), _mm_unpackhi_epi16(g, zero), _mm_unpackhi_epi16(b, zero));
            std::uint32_t *p = x + 8 <= std::size_t(w) ? line + x : tail.data();
            _mm_storeu_si128(reinterpret_cast<V *>(p), a0);
            _mm_storeu_si128(reinterpret_cast<V *>(p + 4), a1);
            if (p != line + x) std::memcpy(line + x, p, (std::size_t(w) - x) * 4);
        }
    }
    return from == end;
}

}  // namespace core
