// Сторож: программа падает и зависает разными способами, проверяется, что осталось для отчёта.
// Тот же файл играет все роли: проверка, «программа» (--child) и окно, которое открывает сторож (--crash, --hang).
#include "secret.h"
#include "crash.h"
#include "guard.h"
#include "json.h"
#include "session.h"
#include <cstring>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <intrin.h>
#include <thread>
#include <psapi.h>

using namespace core;
static int failed = 0, total = 0;
#define CHECK(x) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s  (%s)\n", __FILE__, __LINE__, #x, how.c_str()); } } while (0)

static std::wstring self() { wchar_t p[1024]; GetModuleFileNameW(nullptr, p, 1024); return p; }
static std::string text(const fs::path &p) { std::string s; readFile(p, s); return s; }

#pragma warning(push)
#pragma warning(disable : 4717 4702 6011)
static volatile int g_sink;
__declspec(noinline) static int deep(int n) { volatile char a[4096]; a[n % 4096] = char(n); g_sink = a[0]; return deep(n + 1) + a[1]; }

static void die(const std::string &how) {
    if (how == "null" || how == "early") *static_cast<volatile int *>(nullptr) = 1;
    if (how == "thread") std::thread([] { *static_cast<volatile int *>(nullptr) = 1; }).join();
    if (how == "stack") g_sink = deep(0);
    if (how == "abort") std::abort();
    if (how == "throw") throw std::runtime_error("oops");
    if (how == "terminate") std::terminate();
    if (how == "fastfail") __fastfail(7);
    if (how == "param") { char b[2]; strcpy_s(b, 2, "too long"); }
    if (how == "heap") {
        HeapSetInformation(nullptr, HeapEnableTerminationOnCorruption, nullptr, 0);
        const HANDLE h = GetProcessHeap();
        auto *p = static_cast<char *>(HeapAlloc(h, 0, 5000));
        HeapFree(h, 0, p);
        HeapFree(h, 0, p);
        HeapFree(h, 0, p);
    }
    if (how == "kill") TerminateProcess(GetCurrentProcess(), 1);
}
#pragma warning(pop)

static int child(const std::string &how, const fs::path &f) {
    SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS);   // запрет от того, кто запустил; сторож обязан его снять
    const fs::path data = f / "Data";
    fs::create_directories(data / "log");
    writeFile(f / "settings.json", "{\"language\":\"ru\",\"groqKey\":\"gsk_secret_in_settings\",\"serviceKeys\":{\"deepl\":\"" + sealSecret("sealed_key_4815") + "\"}}");
    static char inMemory[] = "Authorization: sealed_key_4815";  // программа держит ключ открытым текстом
    volatile char onStack[sizeof inMemory];
    for (size_t i = 0; i < sizeof inMemory; ++i) onStack[i] = inMemory[i];
    Guard::Options o;
    o.exe = (fs::path(self()).parent_path() / "LasSubbik2Guard.exe").wstring();
    o.program = self();
    o.arguments = L"--data \"" + f.wstring() + L"\"";
    o.data = data.wstring();
    o.settings = (f / "settings.json").wstring();
    o.app = "2.0.0-test";
    const auto t = std::chrono::steady_clock::now();
    auto g = std::make_unique<Guard>(o);
    writeFile(f / "start.txt", std::to_string(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count()));
    GuardBlock *b = g->block();
    if (!b) return 5;
    // fastfail доходит до нас только через отчёты Windows, остальным они не нужны
    if (how != "fastfail") SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS);
    if (how == "early") die(how);
    Log log(data / "log");
    log.setTail(&b->tail);
    log.write(LogLevel::Info, "child.start");
    putText(b->action, how);
    // Проект с правками: копия должна забрать и файл, и правки
    std::mutex m;
    std::deque<std::function<void()>> q;                     // очередь потока окна
    Session s(data, "2.0.0-test", 100, [&](std::function<void()> fn) { std::lock_guard l(m); q.push_back(std::move(fn)); });
    const auto pump = [&] { for (;;) { std::function<void()> fn; { std::lock_guard l(m); if (q.empty()) return; fn = std::move(q.front()); q.pop_front(); } fn(); } };
    s.create();
    std::atomic<bool> stored = false;
    s.save(f / "wedding.lsub", [&](Error) { stored = true; });
    while (!stored) { pump(); Sleep(5); }
    putText(b->project, (f / "wedding.lsub").wstring());
    putText(b->id, s.id().text());
    const auto edit = [&](int width) { Project p = s.doc.project(); ProjectSettings v = *p.settings(); v.width = width; p.put(v); s.doc.commit(p, "width", nowMs()); };
    edit(1080);
    // Живое окно
    std::atomic<bool> alive = true, stop = false;
    std::thread beat([&] { while (!stop) { if (alive) ++b->beat; Sleep(10); } });
    // Правка записывается сама, без просьбы; на медленном диске — позже
    if (how != "saving") {
        Sleep(400);
        Pending p;
        for (int i = 0; i < 1000 && !findPendingFor(data, f / "wedding.lsub", p); ++i) { pump(); Sleep(10); }
    }
    log.write(LogLevel::Info, "child.last");
    volatile char secret[] = "gsk_planted_on_stack_123";     // лежит в стеке; в дампе быть не должно
    wchar_t path[] = L"C:\\Users\\ivan\\Videos\\wedding.mp4", words[] = L"Привет, это реплика";
    g_sink = secret[1] + path[1] + words[1];
    int r = 0;
    if (how == "saving") {
        // Падение посреди записи проекта
        std::thread([] { Sleep(3); *static_cast<volatile int *>(nullptr) = 1; }).detach();
        for (int i = 0;; ++i) { edit(1000 + i); std::atomic<bool> d = false; s.save({}, [&](Error) { d = true; }); while (!d) pump(); }
    }
    if (how == "hang" || how == "revive" || how == "restart") {
        alive = false;
        for (int i = 0; i < 1500 && !fs::exists(f / "window.txt"); ++i) Sleep(10);
        if (how == "restart") { Sleep(200); TerminateProcess(GetCurrentProcess(), kExitRestart); }
        if (how == "revive") alive = true;
        Sleep(300);
        if (how == "hang") TerminateProcess(GetCurrentProcess(), 1);
    } else if (how == "closing") {                           // Windows выключается
        b->state = GuardBlock::Closing;
        TerminateProcess(GetCurrentProcess(), 0x40010004);
    } else if (how != "clean")
        die(how);
    stop = true;
    beat.join();
    s.close();
    return r;
}

// У каждого потока в снимке целые регистры: cs = 0x33 (ss Crashpad не пишет)
static bool threadsReadable(const std::string &d) {
    const auto at = [&]<class T>(std::size_t i, T v) { if (i + sizeof v <= d.size()) std::memcpy(&v, d.data() + i, sizeof v); return v; };
    const auto streams = at(8, std::uint32_t(0)), dir = at(12, std::uint32_t(0));
    for (std::uint32_t s = 0; s < streams; ++s) {
        if (at(dir + s * 12, std::uint32_t(0)) != 3) continue;   // ThreadListStream
        const auto list = at(dir + s * 12 + 8, std::uint32_t(0)), n = at(list, std::uint32_t(0));
        for (std::uint32_t t = 0; t < n; ++t) {
            const auto c = at(list + 4 + t * 48 + 44, std::uint32_t(0));
            if (at(c + 0x38, std::uint16_t(0)) != 0x33) return false;
        }
        return n > 0;
    }
    return false;
}

static HANDLE run(const std::wstring &args) {
    std::wstring line = L"\"" + self() + L"\" " + args;
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return nullptr;
    CloseHandle(pi.hThread);
    return pi.hProcess;
}

int wmain(int argc, wchar_t **argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::vector<std::wstring> a(argv, argv + argc);
    if (argc > 3 && a[1] == L"--child") return child(toUtf8(fs::path(a[2])), a[3]);
    if (argc > 4 && (a[1] == L"--crash" || a[1] == L"--hang")) {   // окно, открытое сторожем
        if (GetConsoleWindow()) return 1;                    // терминал не должен вылезать на экран
        writeFile(fs::path(a.back()) / "window.txt", toUtf8(fs::path(a[1] + L"\n" + a[2] + L"\n")));
        return 0;
    }
    SetEnvironmentVariableW(L"SOME_API", L"env_secret_987654");
    const fs::path root = fs::temp_directory_path() / ("guard_tests-" + std::to_string(nowMs()));
    struct Case { std::string how; const char *window; bool dump; };
    const std::vector<Case> all = {
        {"null", "--crash", true}, {"thread", "--crash", true}, {"stack", "--crash", true}, {"abort", "--crash", true}, {"throw", "--crash", true},
        {"terminate", "--crash", true}, {"param", "--crash", true}, {"heap", "--crash", true}, {"fastfail", "--crash", true}, {"early", "--crash", true},
        {"saving", "--crash", true}, {"hang", "--hang", true}, {"revive", "--hang", true}, {"restart", "--hang", true},
        {"kill", nullptr, false}, {"clean", nullptr, false}, {"closing", nullptr, false}};
    std::vector<HANDLE> h;
    const std::int64_t begin = nowMs();
    for (const Case &c : all) {
        // Часы сторожа спешат только там, где ждём зависания: иначе заминка медленного компьютера сойдёт за него
        SetEnvironmentVariableW(L"LASSUBBIK_GUARD_SPEED", c.window && !std::strcmp(c.window, "--hang") ? L"20" : nullptr);
        fs::create_directories(root / c.how);
        h.push_back(run(L"--child " + fs::path(c.how).wstring() + L" \"" + (root / c.how).wstring() + L"\""));
    }
    for (const HANDLE p : h) {
        const auto left = std::max<std::int64_t>(0, 30000 - (nowMs() - begin));
        if (WaitForSingleObject(p, DWORD(left)) == WAIT_TIMEOUT) { const std::string how = "застряла"; CHECK(false); TerminateProcess(p, 1); }
    }
    // Сторожа заканчивают сами: их папка дампов исчезает последней
    const auto t = std::chrono::steady_clock::now();
    for (const Case &c : all) {
        std::error_code ec;
        while (!fs::is_empty(root / c.how / "Data/reports/dumps", ec) && !ec && std::chrono::steady_clock::now() - t < std::chrono::seconds(20)) Sleep(20);
        if (c.window) while (!fs::exists(root / c.how / "window.txt") && std::chrono::steady_clock::now() - t < std::chrono::seconds(20)) Sleep(20);
    }
    for (std::size_t i = 0; i < all.size(); ++i) {
        const std::string &how = all[i].how;
        const fs::path f = root / how;
        DWORD code = 0;
        GetExitCodeProcess(h[i], &code);
        CHECK(code != STILL_ACTIVE);
        std::vector<fs::path> cases;
        std::error_code ec;
        for (fs::directory_iterator it(f / "Data/reports", ec), end; !ec && it != end; it.increment(ec)) if (toUtf8(it->path().filename()).starts_with("case-")) cases.push_back(it->path());
        CHECK(fs::exists(f / "window.txt") == (all[i].window != nullptr));
        CHECK(cases.size() == (all[i].window ? 1u : 0u));
        if (!all[i].window || cases.empty()) continue;
        CHECK(text(f / "window.txt").starts_with(all[i].window));
        CrashWhere w;
        CHECK(readCase(cases[0], w) && w.app == "2.0.0-test");
        const std::string dump = text(cases[0] / "files/crash.dmp");
        CHECK(dump.starts_with("MDMP") == all[i].dump);
        // Снимок после чистки читается: регистры и имена библиотек на месте
        CHECK(!all[i].dump || threadsReadable(dump));
        CHECK(!all[i].dump || dump.find(std::string("n\0t\0d\0l\0l\0.\0d\0l\0l\0", 18)) != std::string::npos);
        for (const char *bad : {"gsk_planted", "ivan", "env_secret_987654", "sealed_key_4815", "wedding", "Привет"}) {
            std::string wide;
            for (const char16_t c : fromUtf8(bad).u16string()) { wide += char(c & 255); wide += char(c >> 8); }
            const bool planted = std::string(bad) == "gsk_planted";  // чужая строка в стеке, о которой никто не знает
            if (!planted) CHECK(dump.find(bad) == std::string::npos);
            const auto at = dump.find(wide);
            CHECK(at == std::string::npos);
            if (at != std::string::npos) {                   // что осталось и что вокруг: слова подставные, показать можно
                std::printf("      осталось «%s»:", bad);
                for (std::size_t k = at < 24 ? 0 : at - 24; k < std::min(dump.size(), at + wide.size() + 16); ++k) std::printf(" %02x", static_cast<unsigned char>(dump[k]));
                std::printf("\n");
            }
        }
        CHECK(text(cases[0] / "files/settings.json").find("gsk_") == std::string::npos);
        std::string journal;
        for (const auto &l : Log::files(cases[0] / "files")) journal += text(l);
        CHECK(journal.find("guard: ") != std::string::npos);
        if (how != "early") {
            CHECK(w.action == how && w.project == f / "wedding.lsub" && !w.id.empty());
            CHECK(journal.find("child.last") != std::string::npos || how == "saving");
            CHECK(fs::exists(cases[0] / "files/project/wedding.lsub"));
            // После падения всё восстанавливается
            Pending p;
            const bool pending = findPendingFor(f / "Data", f / "wedding.lsub", p);
            CHECK(pending || how == "saving" || how == "revive");
            if (pending) CHECK(recover(p, 100).error == Error::None);
            else CHECK(loadProject(f / "wedding.lsub").error == Error::None);
        }
        std::printf("%-10s 0x%08lX  дамп %4zu КБ  запуск сторожа %.4s мс\n", how.c_str(), code, dump.size() / 1024, text(f / "start.txt").c_str());
    }
    for (const HANDLE p : h) CloseHandle(p);
    std::error_code ec;
    if (!failed) fs::remove_all(root, ec); else std::printf("Остались файлы: %s\n", toUtf8(root).c_str());
    std::printf("Сторож: проверок %d, не прошло %d\n", total, failed);
    return failed != 0;
}
