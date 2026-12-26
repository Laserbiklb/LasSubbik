#include "servicewire.h"
#include <QString>
#include <mutex>
#include <utility>
#include <vector>
#include <windows.h>
#include <winhttp.h>

namespace {
struct Handle {
    HINTERNET h = nullptr;
    ~Handle() { if (h) WinHttpCloseHandle(h); }
};
// Не связь, а защита соединения: просроченный или чужой сертификат, неверные часы
bool secure(DWORD e) { return e == ERROR_WINHTTP_SECURE_FAILURE || e == ERROR_WINHTTP_CLIENT_AUTH_CERT_NEEDED || (e >= ERROR_WINHTTP_SECURE_CERT_DATE_INVALID && e <= ERROR_WINHTTP_SECURE_CERT_CN_INVALID) || e == ERROR_WINHTTP_SECURE_INVALID_CA; }

hear::Answer ask(const hear::Ask &a, std::stop_token stop) {
    hear::Answer r;
    const std::wstring url = QString::fromStdString(a.url).toStdWString();
    URL_COMPONENTS u{sizeof u};
    wchar_t host[256];
    std::vector<wchar_t> path(4096);
    u.lpszHostName = host; u.dwHostNameLength = 256;
    u.lpszUrlPath = path.data(); u.dwUrlPathLength = DWORD(path.size());
    Handle session{WinHttpOpen(L"LasSubbik", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0)};
    if (!session.h || !WinHttpCrackUrl(url.c_str(), 0, 0, &u)) return r;
    WinHttpSetTimeouts(session.h, 15000, 15000, a.waitMs, a.waitMs);
    Handle c{WinHttpConnect(session.h, host, u.nPort, 0)};
    HINTERNET h = c.h ? WinHttpOpenRequest(c.h, a.post ? L"POST" : L"GET", path.data(), nullptr, nullptr, nullptr, u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : nullptr;
    if (!h) return r;
    DWORD never = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    WinHttpSetOption(h, WINHTTP_OPTION_REDIRECT_POLICY, &never, sizeof never);
    std::wstring head = L"Authorization: " + QString::fromStdString(a.key).toStdWString();
    if (!a.type.empty()) head += L"\r\nContent-Type: " + QString::fromStdString(a.type).toStdWString();
    // «Остановить» обрывает ожидание сразу: ручку закрывает тот, кто успел первым
    std::mutex m;
    const HINTERNET q = h;
    const auto close = [&] { std::lock_guard l(m); if (h) WinHttpCloseHandle(std::exchange(h, nullptr)); };
    {
        const std::stop_callback on(stop, close);
        const auto size = DWORD(a.body.size());
        if (WinHttpSendRequest(q, head.c_str(), DWORD(-1), size ? const_cast<char *>(a.body.data()) : nullptr, size, size, 0) && WinHttpReceiveResponse(q, nullptr)) {
            DWORD code = 0, n = sizeof code;
            WinHttpQueryHeaders(q, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &code, &n, nullptr);
            wchar_t v[64]{};
            n = sizeof v - sizeof(wchar_t);
            if (WinHttpQueryHeaders(q, WINHTTP_QUERY_RETRY_AFTER, nullptr, v, &n, nullptr)) { bool ok = false; if (const double s = QString::fromWCharArray(v).trimmed().toDouble(&ok); ok && s >= 0) r.retryAfter = s; }
            std::vector<char> buf(1 << 16);
            while (r.body.size() < (64u << 20)) {
                DWORD k = 0;
                if (!WinHttpReadData(q, buf.data(), DWORD(buf.size()), &k)) break;
                if (!k) { r.code = int(code); break; }
                r.body.append(buf.data(), k);
            }
        } else if (const DWORD e = GetLastError(); !stop.stop_requested() && secure(e)) r.why = "TLS " + std::to_string(e);
    }
    close();
    return r;
}
}  // namespace

hear::Wire serviceWire() { return ask; }
