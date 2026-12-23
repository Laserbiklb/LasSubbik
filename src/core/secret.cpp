#include "secret.h"
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <dpapi.h>
#include <wincrypt.h>
#endif

namespace core {

#ifdef _WIN32
namespace {
// Чтобы чужая программа не расшифровала случайно: без этого слова Windows не откроет
constexpr char kSalt[] = "LasSubbik 2";
DATA_BLOB blob(const void *p, std::size_t n) { return {DWORD(n), reinterpret_cast<BYTE *>(const_cast<void *>(p))}; }
}  // namespace

std::string sealSecret(std::string_view plain) {
    if (plain.empty()) return {};
    DATA_BLOB in = blob(plain.data(), plain.size()), salt = blob(kSalt, sizeof kSalt), out{};
    if (!CryptProtectData(&in, nullptr, &salt, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
    DWORD n = 0;
    std::string r;
    if (CryptBinaryToStringA(out.pbData, out.cbData, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, nullptr, &n)) {
        r.resize(n);
        if (CryptBinaryToStringA(out.pbData, out.cbData, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, r.data(), &n)) r.resize(n);
        else r.clear();
    }
    LocalFree(out.pbData);
    return r;
}

bool openSecret(std::string_view sealed, std::string &plain) {
    plain.clear();
    DWORD n = 0;
    if (sealed.empty() || !CryptStringToBinaryA(sealed.data(), DWORD(sealed.size()), CRYPT_STRING_BASE64, nullptr, &n, nullptr, nullptr)) return false;
    std::vector<BYTE> b(n);
    if (!CryptStringToBinaryA(sealed.data(), DWORD(sealed.size()), CRYPT_STRING_BASE64, b.data(), &n, nullptr, nullptr)) return false;
    DATA_BLOB in = blob(b.data(), n), salt = blob(kSalt, sizeof kSalt), out{};
    if (!CryptUnprotectData(&in, nullptr, &salt, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return false;
    plain.assign(reinterpret_cast<char *>(out.pbData), out.cbData);
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return true;
}
#else
std::string sealSecret(std::string_view) { return {}; }
bool openSecret(std::string_view, std::string &plain) { plain.clear(); return false; }
#endif

}  // namespace core
