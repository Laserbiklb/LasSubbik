#include "inflate.h"
#include <algorithm>
#include <array>

namespace core {
namespace {
struct Bits {
    const std::uint8_t *p, *end;
    std::uint64_t have = 0;
    int count = 0;
    bool bad = false;
    void fill() { while (count <= 56 && p < end) { have |= std::uint64_t(*p++) << count; count += 8; } }
    std::uint32_t take(int n) {
        if (count < n) fill();
        if (count < n) { bad = true; return 0; }
        const auto v = std::uint32_t(have & ((std::uint64_t(1) << n) - 1));
        have >>= n;
        count -= n;
        return v;
    }
};

struct Codes {                                     // код Хаффмана: сколько кодов каждой длины и знаки по порядку
    std::array<std::uint16_t, 16> counts{};
    std::array<std::uint16_t, 288> signs{};
    std::array<std::uint16_t, 1024> quick{};       // короткие коды — сразу: знак * 16 + длина
    bool build(const std::uint8_t *lengths, int n) {
        counts.fill(0);
        quick.fill(0);
        for (int i = 0; i < n; ++i) ++counts[lengths[i]];
        counts[0] = 0;
        int left = 1;
        std::array<std::uint16_t, 16> place{}, code{};
        for (int l = 1; l < 16; ++l) { left = left * 2 - counts[std::size_t(l)]; if (left < 0) return false; }
        for (std::size_t l = 1; l < 15; ++l) { place[l + 1] = std::uint16_t(place[l] + counts[l]); code[l + 1] = std::uint16_t((code[l] + counts[l]) << 1); }
        for (int i = 0; i < n; ++i) {
            const std::size_t l = lengths[i];
            if (!l) continue;
            signs[place[l]++] = std::uint16_t(i);
            const unsigned c = code[l]++;
            if (l > 10) continue;
            unsigned back = 0;
            for (std::size_t k = 0; k < l; ++k) back |= (c >> k & 1) << (l - 1 - k);
            for (; back < 1024; back += 1u << l) quick[back] = std::uint16_t(unsigned(i) << 4 | unsigned(l));
        }
        return true;
    }
    int next(Bits &b) const {
        if (b.count < 15) b.fill();
        if (const std::uint16_t q = quick[b.have & 1023]; q && (q & 15) <= b.count) { b.have >>= q & 15; b.count -= q & 15; return q >> 4; }
        int code = 0, first = 0, at = 0;
        for (std::size_t l = 1; l < 16; ++l) {
            code |= int(b.take(1));
            if (b.bad) return -1;
            const int n = counts[l];
            if (code - n < first) return signs[std::size_t(at + code - first)];
            at += n;
            first = (first + n) << 1;
            code <<= 1;
        }
        return -1;
    }
};
constexpr std::uint16_t kLength[] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr std::uint8_t kLengthMore[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr std::uint16_t kFar[] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr std::uint8_t kFarMore[] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
}  // namespace

bool inflate(const std::uint8_t *in, std::size_t count, std::vector<std::uint8_t> &out, std::size_t size, bool zlib) {
    out.clear();
    out.reserve(size);
    if (zlib) {
        if (count < 2 || (in[0] & 15) != 8 || (in[0] * 256 + in[1]) % 31 || in[1] & 32) return false;
        in += 2;
        count -= 2;
    }
    Bits b{in, in + count};
    for (bool last = false; !last && out.size() < size;) {
        last = b.take(1);
        const std::uint32_t kind = b.take(2);
        if (b.bad || kind == 3) return false;
        if (!kind) {                               // как есть
            b.take(b.count & 7);
            const std::uint32_t n = b.take(16), check = b.take(16);
            if (b.bad || (n ^ 0xffff) != check) return false;
            for (std::uint32_t i = 0; i < n && out.size() < size; ++i) { const auto v = b.take(8); if (b.bad) return false; out.push_back(std::uint8_t(v)); }
            continue;
        }
        Codes signs, far;
        std::array<std::uint8_t, 320> l{};
        if (kind == 1) {
            for (std::size_t i = 0; i < 288; ++i) l[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
            signs.build(l.data(), 288);
            l.fill(5);
            far.build(l.data(), 30);
        } else {
            const int a = int(b.take(5)) + 257, d = int(b.take(5)) + 1, c = int(b.take(4)) + 4;
            static constexpr std::uint8_t order[] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
            for (int i = 0; i < c; ++i) l[order[i]] = std::uint8_t(b.take(3));
            Codes lengths;
            if (b.bad || a > 286 || d > 30 || !lengths.build(l.data(), 19)) return false;
            l.fill(0);
            for (int i = 0; i < a + d;) {
                const int s = lengths.next(b);
                if (s < 0) return false;
                if (s < 16) { l[std::size_t(i++)] = std::uint8_t(s); continue; }
                if (s == 16 && !i) return false;
                const std::uint8_t v = s == 16 ? l[std::size_t(i - 1)] : std::uint8_t(0);
                int n = s == 16 ? 3 + int(b.take(2)) : s == 17 ? 3 + int(b.take(3)) : 11 + int(b.take(7));
                if (b.bad || i + n > a + d) return false;
                while (n--) l[std::size_t(i++)] = v;
            }
            if (!signs.build(l.data(), a) || !far.build(l.data() + a, d)) return false;
        }
        while (out.size() < size) {
            const int s = signs.next(b);
            if (s < 0) return false;
            if (s < 256) { out.push_back(std::uint8_t(s)); continue; }
            if (s == 256) break;
            if (s > 285) return false;
            std::size_t n = kLength[s - 257] + b.take(kLengthMore[s - 257]);
            const int f = far.next(b);
            if (f < 0 || f > 29) return false;
            const std::size_t back = kFar[f] + b.take(kFarMore[f]);
            if (b.bad || back > out.size()) return false;
            n = std::min(n, size - out.size());
            for (std::size_t i = 0, at = out.size() - back; i < n; ++i) out.push_back(out[at + i]);
        }
    }
    return out.size() == size;
}

}  // namespace core
