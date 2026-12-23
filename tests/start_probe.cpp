// Подставная программа для проверки запускающего файла: дописывает свои аргументы в «имя.args» рядом с собой,
// и, как настоящая, занимает имя из LAS_PROBE_NAME.
#include <windows.h>
#include <shellapi.h>
#include <string>
int APIENTRY wWinMain(HINSTANCE, HINSTANCE, wchar_t *, int) {
    wchar_t path[1024], name[256];
    GetModuleFileNameW(nullptr, path, 1024);
    HANDLE m = nullptr;
    if (GetEnvironmentVariableW(L"LAS_PROBE_NAME", name, 256)) m = CreateMutexW(nullptr, FALSE, name);
    int n = 0;
    wchar_t **a = CommandLineToArgvW(GetCommandLineW(), &n);
    std::wstring s;
    for (int i = 1; i < n; ++i) s += (i > 1 ? L"|" : L"") + std::wstring(a[i]);
    s += L"\n";
    const HANDLE f = CreateFileW((std::wstring(path) + L".args").c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, 0, nullptr);
    DWORD k;
    WriteFile(f, s.data(), DWORD(s.size() * sizeof(wchar_t)), &k, nullptr);
    CloseHandle(f);
    if (m) Sleep(150);
    return 0;
}
