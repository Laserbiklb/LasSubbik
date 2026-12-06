// LasSubbik.exe — запускалка: то же, что LasSubbik.bat, но без окна консоли, со своей иконкой и заставкой.
#include <windows.h>
#include <wchar.h>
#include <stdio.h>
#include <stdlib.h>

#define SPLASH_W 420
#define SPLASH_H 224

static HICON g_icon;
static const wchar_t *g_note = L"Запускаю программу…";
static const wchar_t *g_note2 = L"";
static HFONT g_big, g_small;
static int g_tick, g_alpha;

static int exists(const wchar_t *path) {
    return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

static void fill(HDC dc, int l, int t, int r, int b, COLORREF colour) {
    RECT rect = {l, t, r, b};
    HBRUSH brush = CreateSolidBrush(colour);
    FillRect(dc, &rect, brush);
    DeleteObject(brush);
}

static void paint(HWND wnd) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(wnd, &ps);
    HDC mem = CreateCompatibleDC(dc);                      // рисуем в память и переносим разом — без мерцания
    HBITMAP bmp = CreateCompatibleBitmap(dc, SPLASH_W, SPLASH_H);
    HGDIOBJ old_bmp = SelectObject(mem, bmp);
    fill(mem, 0, 0, SPLASH_W, SPLASH_H, RGB(28, 28, 33));
    if (g_icon) DrawIconEx(mem, (SPLASH_W - 64) / 2, 36, g_icon, 64, 64, 0, NULL, DI_NORMAL);
    SetBkMode(mem, TRANSPARENT);
    HGDIOBJ old_font = SelectObject(mem, g_big);
    SetTextColor(mem, RGB(255, 255, 255));
    RECT title = {0, 112, SPLASH_W, 146};
    DrawTextW(mem, L"LasSubbik", -1, &title, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
    SelectObject(mem, g_small);
    SetTextColor(mem, RGB(138, 138, 151));
    RECT note = {0, 146, SPLASH_W, 166};
    DrawTextW(mem, g_note, -1, &note, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
    RECT note2 = {0, 166, SPLASH_W, 184};
    DrawTextW(mem, g_note2, -1, &note2, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
    // бегущая полоска: видно, что программа не зависла
    int bx = 110, bw = 200, by = 190, chunk = 64;
    fill(mem, bx, by, bx + bw, by + 3, RGB(51, 51, 60));
    int pos = (g_tick * 5) % (bw + chunk) - chunk;
    int left = bx + (pos > 0 ? pos : 0), right = bx + (pos + chunk < bw ? pos + chunk : bw);
    if (right > left) fill(mem, left, by, right, by + 3, RGB(91, 139, 224));
    BitBlt(dc, 0, 0, SPLASH_W, SPLASH_H, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old_font);
    SelectObject(mem, old_bmp);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(wnd, &ps);
}

static LRESULT CALLBACK splash_proc(HWND wnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_TIMER:
        g_tick++;
        if (g_alpha < 255) {                               // заставка проявляется, а не выскакивает
            g_alpha = g_alpha + 30 > 255 ? 255 : g_alpha + 30;
            SetLayeredWindowAttributes(wnd, 0, (BYTE)g_alpha, LWA_ALPHA);
        }
        InvalidateRect(wnd, NULL, FALSE);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        paint(wnd);
        return 0;
    }
    return DefWindowProcW(wnd, msg, wp, lp);
}

static HWND show_splash(HINSTANCE inst) {
    WNDCLASSW cls;
    ZeroMemory(&cls, sizeof cls);
    cls.lpfnWndProc = splash_proc;
    cls.hInstance = inst;
    cls.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_APPSTARTING);
    cls.lpszClassName = L"LasSubbikSplash";
    if (!RegisterClassW(&cls)) return NULL;
    g_icon = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, 64, 64, LR_DEFAULTCOLOR);
    g_big = CreateFontW(-24, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    g_small = CreateFontW(-14, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    int x = (GetSystemMetrics(SM_CXSCREEN) - SPLASH_W) / 2, y = (GetSystemMetrics(SM_CYSCREEN) - SPLASH_H) / 2;
    HWND wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW, cls.lpszClassName, L"LasSubbik", WS_POPUP,
                               x, y, SPLASH_W, SPLASH_H, NULL, NULL, inst, NULL);
    if (!wnd) return NULL;
    SetWindowRgn(wnd, CreateRoundRectRgn(0, 0, SPLASH_W + 1, SPLASH_H + 1, 20, 20), TRUE);
    SetLayeredWindowAttributes(wnd, 0, 0, LWA_ALPHA);
    ShowWindow(wnd, SW_SHOWNOACTIVATE);
    UpdateWindow(wnd);
    SetTimer(wnd, 1, 16, NULL);
    return wnd;
}

static void pump(void) {
    MSG msg;
    while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

// Запускает команду и ждёт её конца. Заставка (если есть) висит, пока программа не сообщит, что окно показано.
static DWORD run(wchar_t *cmd, DWORD flags, WORD show, HWND splash, HANDLE ready, int keep_splash) {
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = show;
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, flags, NULL, NULL, &si, &pi)) {
        if (splash) DestroyWindow(splash);
        return (DWORD)-1;
    }
    DWORD started = GetTickCount();
    for (;;) {
        HANDLE handles[2] = {pi.hProcess, ready};
        DWORD count = (splash && ready) ? 2 : 1;
        DWORD got = MsgWaitForMultipleObjects(count, handles, FALSE, splash ? 100 : INFINITE, QS_ALLINPUT);
        if (got == WAIT_OBJECT_0) break;                                   // программа закрылась
        if (splash && !keep_splash && (got == WAIT_OBJECT_0 + 1 || GetTickCount() - started > 120000)) {
            DestroyWindow(splash);                                         // окно программы на экране — заставка больше не нужна
            splash = NULL;
        }
        pump();
    }
    if (splash && !keep_splash) DestroyWindow(splash);
    pump();
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code;
}

// Метка «библиотеки скачаны под этот pyproject.toml»: время его изменения. Поменялся (пришло обновление) — докачиваем.
static unsigned long long pyproject_time(void) {
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(L"pyproject.toml", GetFileExInfoStandard, &a)) return 0;
    return ((unsigned long long)a.ftLastWriteTime.dwHighDateTime << 32) | a.ftLastWriteTime.dwLowDateTime;
}

static int synced(void) {
    HANDLE f = CreateFileW(L".runtime\\synced.txt", GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;
    char buf[32] = {0};
    DWORD got = 0;
    ReadFile(f, buf, 31, &got, NULL);
    CloseHandle(f);
    return _strtoui64(buf, NULL, 10) == pyproject_time();
}

static void mark_synced(void) {
    HANDLE f = CreateFileW(L".runtime\\synced.txt", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    char buf[32];
    int len = _snprintf(buf, 31, "%llu", pyproject_time());
    DWORD put = 0;
    WriteFile(f, buf, (DWORD)len, &put, NULL);
    CloseHandle(f);
}

static void set_env(const wchar_t *name, const wchar_t *dir, const wchar_t *tail) {
    static wchar_t value[4096];
    _snwprintf(value, 4095, L"%ls%ls", dir, tail);
    value[4095] = 0;
    SetEnvironmentVariableW(name, value);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR args, int show) {
    static wchar_t dir[4096], cmd[32768], ready_name[64];
    (void)prev; (void)show;
    DWORD n = GetModuleFileNameW(NULL, dir, 4095);
    while (n > 0 && dir[n - 1] != L'\\') n--;
    dir[n] = 0;                                       // папка программы, с обратной чертой на конце
    SetCurrentDirectoryW(dir);
    set_env(L"UV_CACHE_DIR", dir, L".runtime\\cache");
    set_env(L"UV_PYTHON_INSTALL_DIR", dir, L".runtime\\python");
    set_env(L"UV_PROJECT_ENVIRONMENT", dir, L".runtime\\venv");
    SetEnvironmentVariableW(L"UV_LINK_MODE", L"copy");

    if (!exists(L"lassubbik\\__main__.py")) {
        MessageBoxW(NULL, L"Рядом с LasSubbik.exe нет папки «lassubbik».\nФайл должен лежать в папке программы.", L"LasSubbik", MB_ICONERROR);
        return 1;
    }
    // первый запуск: компоненты ещё не скачаны — показываем обычное окно с ходом загрузки
    if (!exists(L".runtime\\uv.exe") || !exists(L".runtime\\venv\\Scripts\\python.exe")) {
        if (!exists(L"LasSubbik.bat")) {
            MessageBoxW(NULL, L"Для первого запуска нужен файл LasSubbik.bat рядом с программой.", L"LasSubbik", MB_ICONERROR);
            return 1;
        }
        wcscpy(cmd, L"cmd.exe /c LasSubbik.bat --prepare");
        if (run(cmd, CREATE_NEW_CONSOLE, SW_SHOWNORMAL, NULL, NULL, 0) != 0) return 1;      // ошибку показал сам батник
        mark_synced();
    }
    // программа, когда покажет своё окно, поднимет это событие — по нему заставка закрывается
    _snwprintf(ready_name, 63, L"LasSubbikReady-%lu", (unsigned long)GetCurrentProcessId());
    ready_name[63] = 0;
    HANDLE ready = CreateEventW(NULL, TRUE, FALSE, ready_name);
    SetEnvironmentVariableW(L"LASSUBBIK_SPLASH", ready_name);
    static wchar_t self_path[4096];                   // программа запомнит этот путь: по нему Windows закрепляет её на панели задач
    if (GetModuleFileNameW(NULL, self_path, 4095)) SetEnvironmentVariableW(L"LASSUBBIK_EXE", self_path);
    HWND splash = ready ? show_splash(inst) : NULL;
    pump();
    if (!synced()) {                                  // после обновления: новые библиотеки докачиваются до запуска
        g_note = L"Докачиваю компоненты обновления…";
        g_note2 = L"Так бывает только после обновления — несколько минут.";
        if (splash) InvalidateRect(splash, NULL, FALSE);
        pump();
        wcscpy(cmd, L"\".runtime\\uv.exe\" sync --python 3.12");
        if (run(cmd, CREATE_NO_WINDOW, SW_HIDE, splash, NULL, 1) != 0) {
            if (splash) DestroyWindow(splash);
            MessageBoxW(NULL, L"Не получилось докачать компоненты обновления.\nПроверьте интернет и запустите программу ещё раз. "
                              L"Если не помогает — запустите LasSubbik.bat, в его окне будет видно, что не так.", L"LasSubbik", MB_ICONWARNING);
            return 1;
        }
        mark_synced();
        g_note = L"Запускаю программу…";
        g_note2 = L"";
        if (splash) InvalidateRect(splash, NULL, FALSE);
    }
    _snwprintf(cmd, 32767, L"\".runtime\\uv.exe\" run --python 3.12 python -m lassubbik %ls", args ? args : L"");
    cmd[32767] = 0;
    DWORD code = run(cmd, CREATE_NO_WINDOW, SW_HIDE, splash, ready, 0);
    if (ready) CloseHandle(ready);
    if (code == (DWORD)-1) {
        MessageBoxW(NULL, L"Не получилось запустить программу.\nЗапустите LasSubbik.bat — в его окне будет видно, что пошло не так.", L"LasSubbik", MB_ICONERROR);
        return 1;
    }
    if (code != 0) {
        MessageBoxW(NULL, L"LasSubbik закрылся с ошибкой.\n\nЕсли это повторяется, запустите LasSubbik.bat — в его окне будет виден текст ошибки. "
                          L"Его и файл lassubbik-errors.log из папки программы можно прислать.", L"LasSubbik", MB_ICONWARNING);
        return (int)code;
    }
    return 0;
}
