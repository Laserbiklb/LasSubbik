#include "sign.h"
#include "sha256.h"
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#endif

namespace core {
namespace {
using Bytes = std::vector<unsigned char>;
[[maybe_unused]] std::string toHex(const Bytes &b) {
    static const char d[] = "0123456789abcdef";
    std::string s;
    for (const unsigned char c : b) { s += d[c >> 4]; s += d[c & 15]; }
    return s;
}
[[maybe_unused]] bool fromHex(std::string_view s, Bytes &out, std::size_t size) {
    const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    if (s.size() != size * 2) return false;
    out.clear();
    for (std::size_t i = 0; i < s.size(); i += 2) {
        const int a = digit(s[i]), b = digit(s[i + 1]);
        if (a < 0 || b < 0) return false;
        out.push_back(static_cast<unsigned char>(a * 16 + b));
    }
    return true;
}
[[maybe_unused]] Bytes digest(std::string_view text) {
    Sha256 h;
    h.add(text.data(), text.size());
    Bytes b;
    fromHex(h.hex(), b, 32);
    return b;
}
}  // namespace

#ifdef _WIN32
namespace {
constexpr std::size_t kSide = 32;
struct Algorithm {
    BCRYPT_ALG_HANDLE h = nullptr;
    Algorithm() { if (BCryptOpenAlgorithmProvider(&h, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) < 0) h = nullptr; }
    ~Algorithm() { if (h) BCryptCloseAlgorithmProvider(h, 0); }
};
struct Key {
    BCRYPT_KEY_HANDLE h = nullptr;
    ~Key() { if (h) BCryptDestroyKey(h); }
};
bool load(const Algorithm &a, Key &k, const Bytes &raw, bool secret) {
    Bytes blob(sizeof(BCRYPT_ECCKEY_BLOB));
    auto *head = reinterpret_cast<BCRYPT_ECCKEY_BLOB *>(blob.data());
    head->dwMagic = secret ? BCRYPT_ECDSA_PRIVATE_P256_MAGIC : BCRYPT_ECDSA_PUBLIC_P256_MAGIC;
    head->cbKey = ULONG(kSide);
    blob.insert(blob.end(), raw.begin(), raw.end());
    return a.h && BCryptImportKeyPair(a.h, nullptr, secret ? BCRYPT_ECCPRIVATE_BLOB : BCRYPT_ECCPUBLIC_BLOB, &k.h, blob.data(), ULONG(blob.size()), 0) >= 0;
}
}  // namespace

SignKeys makeSignKeys() {
    const Algorithm a;
    Key k;
    if (!a.h || BCryptGenerateKeyPair(a.h, &k.h, 256, 0) < 0 || BCryptFinalizeKeyPair(k.h, 0) < 0) return {};
    Bytes blob(sizeof(BCRYPT_ECCKEY_BLOB) + 3 * kSide);
    ULONG n = 0;
    if (BCryptExportKey(k.h, nullptr, BCRYPT_ECCPRIVATE_BLOB, blob.data(), ULONG(blob.size()), &n, 0) < 0 || n != blob.size()) return {};
    const auto from = blob.begin() + sizeof(BCRYPT_ECCKEY_BLOB);
    return {toHex(Bytes(from, from + 2 * kSide)), toHex(Bytes(from, blob.end()))};   // открытый — первые две трети секретного
}

std::string signText(std::string_view text, const std::string &secret) {
    const Algorithm a;
    Key k;
    Bytes raw, hash = digest(text), sign(2 * kSide);
    ULONG n = 0;
    if (!fromHex(secret, raw, 3 * kSide) || !load(a, k, raw, true)) return {};
    if (BCryptSignHash(k.h, nullptr, hash.data(), ULONG(hash.size()), sign.data(), ULONG(sign.size()), &n, 0) < 0 || n != sign.size()) return {};
    return toHex(sign);
}

bool checkSign(std::string_view text, const std::string &sign, const std::string &open) {
    const Algorithm a;
    Key k;
    Bytes raw, given, hash = digest(text);
    return fromHex(open, raw, 2 * kSide) && fromHex(sign, given, 2 * kSide) && load(a, k, raw, false)
        && BCryptVerifySignature(k.h, nullptr, hash.data(), ULONG(hash.size()), given.data(), ULONG(given.size()), 0) >= 0;
}
#else
// Обновления бывают только на Windows; без проверки подписи ничего не принимается
SignKeys makeSignKeys() { return {}; }
std::string signText(std::string_view, const std::string &) { return {}; }
bool checkSign(std::string_view, const std::string &, const std::string &) { return false; }
#endif

}  // namespace core
