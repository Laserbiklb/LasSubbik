// Помощник плагина: один процесс — один плагин. Упадёт или зависнет плагин — программа останется цела.
//   LasSubbik2Plug.exe --check файл труба            — что внутри файла
//   LasSubbik2Plug.exe --run память пуск ответ туда обратно
#include "base64.h"
#include "files.h"
#include "host.h"
#include <algorithm>
#include <array>
#include <avrt.h>
#include <cwchar>
#include <ole2.h>
#include <shellapi.h>
#include <thread>
#include <xmmintrin.h>

using namespace plug;

namespace {
HANDLE handleOf(const wchar_t *s) { return reinterpret_cast<HANDLE>(std::uintptr_t(_wcstoui64(s, nullptr, 16))); }
// Окно Windows «программа не работает» здесь ни к чему: о падении скажет сама программа
LONG WINAPI onCrash(EXCEPTION_POINTERS *e) { TerminateProcess(GetCurrentProcess(), e->ExceptionRecord->ExceptionCode); return EXCEPTION_EXECUTE_HANDLER; }

struct Work {
    Shared *s = nullptr;
    HANDLE go = nullptr, back = nullptr, in = nullptr, out = nullptr;
    HWND messages = nullptr;
    std::unique_ptr<Host> host;
    std::atomic<bool> ready{false}, stop{false};
    std::thread audio;
    std::mutex talk;
    void tell(Say what, const core::Json &j) { std::lock_guard g(talk); say(out, what, j); }
};
Work g;

void audio() {
    _mm_setcsr(_mm_getcsr() | 0x8040);
    DWORD task = 0;
    HANDLE boost = nullptr;
    std::uint32_t seen = 0;
    while (!g.stop) {
        const bool asked = WaitForSingleObject(g.go, 20) == WAIT_OBJECT_0;
        if (g.stop) break;
        if (!g.ready) continue;
        if (!asked || g.s->asked == seen) { g.host->idle(); continue; }
        if (!boost && !(g.s->flags & Shared::Offline)) boost = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task);
        seen = g.s->asked;
        if (g.s->flags & Shared::Fresh) SendMessageW(g.messages, Host::kReset, 0, 0);
        g.host->process(g.s->in, g.s->out, std::clamp(int(g.s->count), 0, kMax), g.s->place);
        g.s->done = seen;
        SetEvent(g.back);
    }
    if (boost) AvRevertMmThreadCharacteristics(boost);
}

void onSay(Say what, const core::Json &j) {
    const auto data = [&](const char *n) { return core::fromText64(j[n].toString()).value_or(std::string()); };
    switch (what) {
    case Say::Load: {
        g.host = std::make_unique<Host>(g.messages);
        g.host->tell = [](Say w, core::Json x) { g.tell(w, x); };
        const std::string why = g.host->load(j["path"].toString(), j["cid"].toString(), j["offline"].toBool(), data("state"), data("view"));
        core::Json r{core::Json::Object()};
        if (!why.empty()) { r.set("why", why); return g.tell(Say::Failed, r); }
        SetTimer(g.messages, 1, 30, nullptr);
        g.ready = true;
        r.set("delay", g.host->delay());
        r.set("window", g.host->hasWindow());
        g.tell(Say::Ready, r);
        break;
    }
    case Say::State: if (g.ready) g.host->setState(data("state"), data("view"), j["number"].toInt()); break;
    case Say::Show: if (g.ready) g.host->show(core::fromUtf8(j["title"].toString()).wstring(), j); break;
    case Say::Hide: if (g.ready) g.host->hide(); break;
    case Say::Quit: PostQuitMessage(0); break;
    default: break;
    }
}

LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case Host::kMessage: {
        const std::unique_ptr<std::pair<Say, core::Json>> x(reinterpret_cast<std::pair<Say, core::Json> *>(l));
        onSay(x->first, x->second);
        return 0;
    }
    case Host::kRestart: if (g.ready) g.host->onRestart(int(w)); return 0;
    case Host::kReset: if (g.ready) g.host->reset(); return 0;
    case WM_TIMER: if (g.ready) g.host->onTimer(); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int run(wchar_t **a) {
    const HANDLE map = handleOf(a[0]);
    g.go = handleOf(a[1]);
    g.back = handleOf(a[2]);
    g.in = handleOf(a[3]);
    g.out = handleOf(a[4]);
    g.s = static_cast<Shared *>(MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared)));
    if (!g.s || g.s->version != kVersion) return 2;
    // Без окна на экране Windows 11 считает процесс неважным и замедляет его: звук бы не успевал
    PROCESS_POWER_THROTTLING_STATE p{PROCESS_POWER_THROTTLING_CURRENT_VERSION, PROCESS_POWER_THROTTLING_EXECUTION_SPEED, 0};
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &p, sizeof p);
    WNDCLASSW c{};
    c.lpfnWndProc = proc;
    c.hInstance = GetModuleHandleW(nullptr);
    c.lpszClassName = L"LasSubbik2PluginMessages";
    RegisterClassW(&c);
    g.messages = CreateWindowW(c.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, c.hInstance, nullptr);
    std::thread([] {
        Say what;
        core::Json j;
        while (hear(g.in, what, j)) PostMessageW(g.messages, Host::kMessage, 0, reinterpret_cast<LPARAM>(new std::pair<Say, core::Json>(what, std::move(j))));
        // Программы больше нет
        PostMessageW(g.messages, Host::kMessage, 0, reinterpret_cast<LPARAM>(new std::pair<Say, core::Json>(Say::Quit, core::Json())));
        Sleep(3000);
        TerminateProcess(GetCurrentProcess(), 0);
    }).detach();
    g.audio = std::thread(audio);
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
    g.stop = true;
    SetEvent(g.go);
    // Поток звука мог ждать ответа этого потока
    while (MsgWaitForMultipleObjects(1, std::array{g.audio.native_handle()}.data(), FALSE, 1000, QS_SENDMESSAGE) == WAIT_OBJECT_0 + 1) PeekMessageW(&m, nullptr, 0, 0, PM_NOREMOVE);
    g.audio.detach();
    g.ready = false;
    g.host.reset();
    TerminateProcess(GetCurrentProcess(), 0);          // чужие потоки и деструкторы не задержат
    return 0;
}
}  // namespace

int APIENTRY wWinMain(HINSTANCE, HINSTANCE, wchar_t *, int) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    SetUnhandledExceptionFilter(onCrash);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    OleInitialize(nullptr);
    if (__argc == 4 && !std::wcscmp(__wargv[1], L"--check")) {
        say(handleOf(__wargv[3]), Say::Ready, listEffects(core::toUtf8(__wargv[2])));
        TerminateProcess(GetCurrentProcess(), 0);
    }
    return __argc == 7 && !std::wcscmp(__wargv[1], L"--run") ? run(__wargv + 2) : 1;
}
