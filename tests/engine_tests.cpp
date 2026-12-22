// Проверка движка без показа на экране: окно создаётся, но остаётся невидимым.
#include "engine.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>

static int failed = 0, total = 0;
#define CHECK(x) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
using namespace engine;

template <class F> static bool until(F f, int ms = 5000) {
    for (const double end = nowMs() + ms; nowMs() < end; Sleep(5)) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        if (f()) return true;
    }
    return false;
}

static HWND window() {
    return CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP, 0, 0, 800, 300, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
}

static void run(Adapter adapter, const char *name) {
    Engine e(adapter);
    std::ifstream f(LAS_FONT, std::ios::binary);
    std::vector<char> s((std::istreambuf_iterator<char>(f)), {});
    std::vector<std::byte> font(s.size());
    std::memcpy(font.data(), s.data(), s.size());
    CHECK(font.size() > 100000);
    e.setFont(font);
    const HWND a = window(), b = window();
    auto count = [&](HWND h) { return e.frames(h, 0, 1e18).size(); };
    e.attach(a, 800, 300);
    e.setScene(a, PreviewScene{});
    e.attach(b, 800, 300);
    e.setScene(b, TimelineScene{1.25});
    CHECK(until([&] { return count(a) && count(b); }));
    CHECK(e.error().empty() && !e.adapterName().empty());
    Sleep(300);
    // Ничего не меняется — новых кадров нет
    const size_t still = count(a) + count(b);
    Sleep(500);
    CHECK(count(a) + count(b) == still);
    // Новая сцена и новый размер — новый кадр
    TimelineScene t;
    t.cursor = 3;
    e.setScene(b, t);
    CHECK(until([&] { return count(a) + count(b) > still; }));
    e.resize(a, 1000, 555);
    CHECK(until([&] { return e.bufferSize(a).cx == 1000 && e.bufferSize(a).cy == 555; }));
    // Сброс видеокарты: всё создаётся заново и рисуется дальше
    const double t0 = nowMs();
    e.loseDeviceForTest();
    CHECK(until([&] { return e.restarts() == 1 && !e.frames(a, t0 + 1, 1e18).empty() && !e.frames(b, t0 + 1, 1e18).empty(); }));
    CHECK(e.error().empty());
    // Сто раз сменить размер и пять раз забрать окно
    for (int i = 0; i < 100; ++i) e.resize(a, 300 + i * 7, 200 + i * 3);
    CHECK(until([&] { return e.bufferSize(a).cx == 993 && e.bufferSize(a).cy == 497; }));
    for (int i = 0; i < 5; ++i) {
        e.detachAndWait(a);
        CHECK(e.bufferSize(a).cx == 0);
        e.attach(a, 640, 360);
        CHECK(until([&] { return count(a) > 0; }));
    }
    CHECK(e.error().empty());
    std::printf("Движок, %s: %ls %s\n", name, e.adapterName().c_str(), e.error().c_str());
    e.detachAndWait(a);
    e.detach(b);
    DestroyWindow(a);
    DestroyWindow(b);
}

int main() {
    SetConsoleOutputCP(CP_UTF8);
    run(Adapter::Auto, "основная видеокарта");
    run(Adapter::Warp, "программная видеокарта");
    std::printf("Движок: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
