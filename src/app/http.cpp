#include "http.h"
#include <QString>
#include <algorithm>
#include <mutex>
#include <utility>
#include <vector>
#include <windows.h>
#include <netlistmgr.h>
#include <winhttp.h>

WinHttp::WinHttp(int answerMs) : m_session(WinHttpOpen(L"LasSubbik2", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0)) {
    if (m_session) WinHttpSetTimeouts(m_session, std::min(10000, answerMs), std::min(10000, answerMs), answerMs, answerMs);
}
WinHttp::~WinHttp() { if (m_session) WinHttpCloseHandle(m_session); }

core::Http::Reply WinHttp::get(const std::string &address, std::uint64_t from, std::uint64_t to, const std::function<bool(const Reply &)> &head, const Sink &sink, std::stop_token stop) {
    const std::wstring url = QString::fromStdString(address).toStdWString();
    URL_COMPONENTS u{sizeof u};
    wchar_t host[256];
    std::vector<wchar_t> path(4096);
    u.lpszHostName = host; u.dwHostNameLength = 256;
    u.lpszUrlPath = path.data(); u.dwUrlPathLength = DWORD(path.size());
    if (!m_session || !WinHttpCrackUrl(url.c_str(), 0, 0, &u)) return {};
    const HINTERNET c = WinHttpConnect(m_session, host, u.nPort, 0);
    HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", path.data(), nullptr, nullptr, nullptr, u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : nullptr;
    Reply a;
    if (r) {
        // «Остановить» обрывает ожидание сети сразу: ручку закрывает тот, кто успел первым
        std::mutex m;
        const auto close = [&] { std::lock_guard l(m); if (r) WinHttpCloseHandle(std::exchange(r, nullptr)); };
        const HINTERNET q = r;
        {
            const std::stop_callback on(stop, close);
            const std::wstring range = L"Range: bytes=" + std::to_wstring(from) + L"-" + std::to_wstring(to - 1);
            if (WinHttpSendRequest(q, range.c_str(), DWORD(-1), nullptr, 0, 0, 0) && WinHttpReceiveResponse(q, nullptr)) {
                DWORD code = 0, n = sizeof code;
                WinHttpQueryHeaders(q, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &code, &n, nullptr);
                a.code = int(code);
                wchar_t v[128]{};
                n = sizeof v;
                if (code == 206 && WinHttpQueryHeaders(q, WINHTTP_QUERY_CONTENT_RANGE, nullptr, v, &n, nullptr)) {
                    if (const wchar_t *s = wcschr(v, L'/')) a.total = _wcstoui64(s + 1, nullptr, 10);
                } else if (code == 200 && WinHttpQueryHeaders(q, WINHTTP_QUERY_CONTENT_LENGTH, nullptr, v, &n, nullptr)) a.total = _wcstoui64(v, nullptr, 10);
                if (head(a)) {
                    // Файл может быть короче, чем просили: тогда ждём до его конца
                    std::uint64_t want = code == 206 ? (a.total ? std::min(to, a.total) : to) - from : a.total, got = 0;
                    std::vector<char> buf(1 << 18);
                    for (;;) {
                        DWORD k = 0;
                        if (!WinHttpReadData(q, buf.data(), DWORD(buf.size()), &k)) { a.cut = true; break; }
                        if (!k) { a.cut = got < want; break; }
                        got += k;
                        if (!sink(buf.data(), k)) break;
                    }
                }
            }
        }
        close();
    }
    if (c) WinHttpCloseHandle(c);
    return a;
}

bool meteredConnection() {
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool r = false;
    INetworkCostManager *m = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_NetworkListManager, nullptr, CLSCTX_ALL, IID_INetworkCostManager, reinterpret_cast<void **>(&m)))) {
        DWORD cost = 0;
        if (SUCCEEDED(m->GetCost(&cost, nullptr))) r = cost & (NLM_CONNECTION_COST_FIXED | NLM_CONNECTION_COST_VARIABLE | NLM_CONNECTION_COST_OVERDATALIMIT | NLM_CONNECTION_COST_ROAMING);
        m->Release();
    }
    if (SUCCEEDED(co)) CoUninitialize();
    return r;
}
