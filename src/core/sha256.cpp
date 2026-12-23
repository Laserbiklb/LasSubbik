#include "sha256.h"
#include <array>
#include <cstring>
#include <fstream>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#endif

namespace core {

static std::string text(const std::uint8_t *d) {
    std::string s;
    for (int i = 0; i < 32; ++i) { s += "0123456789abcdef"[d[i] >> 4]; s += "0123456789abcdef"[d[i] & 15]; }
    return s;
}

#ifdef _WIN32
struct Sha256::Impl { BCRYPT_HASH_HANDLE h = nullptr; };
Sha256::Sha256() : m(std::make_unique<Impl>()) { BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &m->h, nullptr, 0, nullptr, 0, 0); }
Sha256::~Sha256() { if (m->h) BCryptDestroyHash(m->h); }
void Sha256::add(const void *d, std::size_t n) { BCryptHashData(m->h, static_cast<PUCHAR>(const_cast<void *>(d)), ULONG(n), 0); }
std::string Sha256::hex() {
    std::uint8_t r[32]{};
    BCryptFinishHash(m->h, r, 32, 0);
    return text(r);
}
#else
struct Sha256::Impl {
    std::array<std::uint32_t, 8> s{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    std::uint8_t buf[64]{};
    std::size_t used = 0;
    std::uint64_t total = 0;
    static std::uint32_t rot(std::uint32_t x, int n) { return x >> n | x << (32 - n); }
    void block(const std::uint8_t *p) {
        static constexpr std::uint32_t K[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
            0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
            0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
            0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        std::uint32_t w[64];
        for (int i = 0; i < 16; ++i) w[i] = std::uint32_t(p[i * 4]) << 24 | std::uint32_t(p[i * 4 + 1]) << 16 | std::uint32_t(p[i * 4 + 2]) << 8 | p[i * 4 + 3];
        for (int i = 16; i < 64; ++i)
            w[i] = w[i - 16] + (rot(w[i - 15], 7) ^ rot(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (rot(w[i - 2], 17) ^ rot(w[i - 2], 19) ^ w[i - 2] >> 10);
        auto v = s;
        for (int i = 0; i < 64; ++i) {
            const std::uint32_t a = v[7] + (rot(v[4], 6) ^ rot(v[4], 11) ^ rot(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + K[i] + w[i];
            const std::uint32_t b = (rot(v[0], 2) ^ rot(v[0], 13) ^ rot(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            v = {a + b, v[0], v[1], v[2], v[3] + a, v[4], v[5], v[6]};
        }
        for (int i = 0; i < 8; ++i) s[i] += v[i];
    }
};
Sha256::Sha256() : m(std::make_unique<Impl>()) {}
Sha256::~Sha256() = default;
void Sha256::add(const void *data, std::size_t n) {
    auto *p = static_cast<const std::uint8_t *>(data);
    m->total += n;
    while (n) {
        const std::size_t k = std::min(n, 64 - m->used);
        std::memcpy(m->buf + m->used, p, k);
        m->used += k; p += k; n -= k;
        if (m->used == 64) { m->block(m->buf); m->used = 0; }
    }
}
std::string Sha256::hex() {
    const std::uint64_t bits = m->total * 8;
    add("\x80", 1);
    while (m->used != 56) add("", 1);
    std::uint8_t l[8], r[32];
    for (int i = 0; i < 8; ++i) l[i] = std::uint8_t(bits >> (56 - 8 * i));
    add(l, 8);
    for (int i = 0; i < 32; ++i) r[i] = std::uint8_t(m->s[std::size_t(i / 4)] >> (24 - 8 * (i % 4)));
    return text(r);
}
#endif

Error sha256File(const fs::path &p, std::string &hex, const std::function<bool(std::uint64_t)> &step) {
    hex.clear();
    std::error_code ec;
    if (!fs::exists(p, ec)) return Error::NotFound;
    std::ifstream f;
    f.rdbuf()->pubsetbuf(nullptr, 0);         // читаем сразу большими кусками
    f.open(p, std::ios::binary);
    if (!f) return Error::Io;
    std::vector<char> buf(1 << 20);
    Sha256 h;
    while (f) {
        f.read(buf.data(), std::streamsize(buf.size()));
        const auto n = f.gcount();
        if (!n) break;
        h.add(buf.data(), std::size_t(n));
        if (step && !step(std::uint64_t(n))) return Error::None;
    }
    if (f.bad()) return Error::Io;
    hex = h.hex();
    return Error::None;
}

}  // namespace core
