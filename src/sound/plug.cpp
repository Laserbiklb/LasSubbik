#include "plug.h"
#include "../plug/link.h"
#include "base64.h"
#include "files.h"
#include <algorithm>
#include <array>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <semaphore>
#include <thread>

namespace sound {
namespace {
constexpr int kTape = 96000, kSlip = 480;              // две секунды; 10 мс
constexpr int kMisses = 5;                             // подряд
constexpr double kLoadWait = 60000, kFilmWait = 60000, kLeast = 5;
std::counting_semaphore<8> g_starts(4);                // сразу запускаются четыре: проект с десятком плагинов не должен занять весь процессор

std::mutex g_hostLock;
std::filesystem::path g_host;

struct Handle {
    HANDLE h = nullptr;
    Handle() = default;
    explicit Handle(HANDLE x) : h(x) {}
    Handle(Handle &&o) noexcept : h(std::exchange(o.h, nullptr)) {}
    Handle &operator=(Handle &&o) noexcept { std::swap(h, o.h); return *this; }
    ~Handle() { close(); }
    void close() { if (h) CloseHandle(std::exchange(h, nullptr)); }
};

// Программа закрылась как угодно — помощники закрываются вместе с ней
HANDLE family() {
    static const HANDLE job = [] {
        const HANDLE j = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION x{};
        x.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(j, JobObjectExtendedLimitInformation, &x, sizeof x);
        return j;
    }();
    return job;
}

std::wstring hex(HANDLE h) { wchar_t s[24]; swprintf_s(s, L"%llx", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(h))); return s; }

// Помощнику достаются только названные ручки
Handle launch(const std::wstring &args, std::vector<HANDLE> give, DWORD *pid = nullptr) {
    const std::wstring exe = Plug::host().wstring();
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 2, 0, &size);
    std::vector<char> room(size);
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof si;
    si.StartupInfo.dwFlags = STARTF_FORCEOFFFEEDBACK;
    si.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(room.data());
    if (!InitializeProcThreadAttributeList(si.lpAttributeList, 2, 0, &size)) return {};
    HANDLE job = family();
    UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, give.data(), give.size() * sizeof(HANDLE), nullptr, nullptr);
    UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, &job, sizeof job, nullptr, nullptr);
    static const bool named = [] { return SetEnvironmentVariableW(L"LASSUBBIK_PARENT", std::to_wstring(GetCurrentProcessId()).c_str()) != 0; }();
    (void)named;
    // Наследуются только на этот миг: чужие процессы программы не должны держать наши трубы открытыми
    static std::mutex one;
    std::lock_guard g(one);
    for (const HANDLE h : give) SetHandleInformation(h, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    std::wstring line = L"\"" + exe + L"\" " + args;
    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW, nullptr, nullptr, &si.StartupInfo, &pi);
    for (const HANDLE h : give) SetHandleInformation(h, HANDLE_FLAG_INHERIT, 0);
    DeleteProcThreadAttributeList(si.lpAttributeList);
    if (!ok) return {};
    CloseHandle(pi.hThread);
    if (pid) *pid = pi.dwProcessId;
    return Handle(pi.hProcess);
}

bool same(const std::shared_ptr<const core::PluginUse> &a, const std::shared_ptr<const core::PluginUse> &b) { return a == b || (a && b && *a == *b); }
}  // namespace

double nowClock() {
    static const double f = [] { LARGE_INTEGER x; QueryPerformanceFrequency(&x); return 1000. / double(x.QuadPart); }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return double(t.QuadPart) * f;
}

void Plug::setHost(std::filesystem::path exe) { std::lock_guard g(g_hostLock); g_host = std::move(exe); }
std::filesystem::path Plug::host() {
    std::lock_guard g(g_hostLock);
    if (g_host.empty()) {
        wchar_t s[32768];
        GetModuleFileNameW(nullptr, s, DWORD(std::size(s)));
        g_host = std::filesystem::path(s).parent_path() / L"LasSubbik2Plug.exe";
    }
    return g_host;
}

// Живёт, пока нужен плагину или своим потокам
struct Plug::Life {
    std::string path;
    bool offline = false;
    Say say;
    std::atomic<PlugState> state{PlugState::Loading};
    std::atomic<int> delay{0}, epoch{0};
    std::atomic<bool> window{false}, quit{false};
    std::atomic<DWORD> pid{0};
    Handle map, go, back, process, timer;              // process меняется один раз, до Ready
    plug::Shared *shared = nullptr;

    std::mutex lock;
    std::condition_variable wake;
    std::string why;
    std::deque<std::pair<plug::Say, core::Json>> box;  // что сказать помощнику
    double limit = 0;                                  // когда надоест ждать загрузки
    std::shared_ptr<const core::PluginUse> given, now; // в проекте; у самого плагина
    std::vector<std::shared_ptr<const core::PluginUse>> mine;    // плагин сказал сам, проект ещё не ответил
    std::int64_t number = 0;                           // которая посылка настроек последняя

    ~Life() { if (shared) UnmapViewOfFile(shared); }
    void tell(plug::Say what, core::Json j) { { std::lock_guard g(lock); box.emplace_back(what, std::move(j)); } wake.notify_all(); }
    void event(Event e) { if (!quit && say) say(e); }
    // Из какого состояния — туда; первый победил
    bool turn(PlugState from, PlugState to, const char *reason = "") {
        { std::lock_guard g(lock); if (!state.compare_exchange_strong(from, to)) return false; why = reason; }
        event({Kind::State, {}});
        return true;
    }
    static core::Json stateJson(const core::PluginUse &u) {
        core::Json j{core::Json::Object()};
        j.set("state", core::toText64(u.state));
        j.set("view", core::toText64(u.view));
        return j;
    }
    static void listen(std::shared_ptr<Life> me);
    static void talk(std::shared_ptr<Life> me, Handle to);
};

void Plug::Life::listen(std::shared_ptr<Life> me) {
    Life &l = *me;
    g_starts.acquire();
    bool held = true;
    const auto let = [&] { if (std::exchange(held, false)) g_starts.release(); };
    Handle in, out, hisIn, hisOut;
    if (!l.quit) {
        CreatePipe(&hisIn.h, &out.h, nullptr, 1 << 16);
        CreatePipe(&in.h, &hisOut.h, nullptr, 1 << 16);
        DWORD pid = 0;
        Handle p = launch(L"--run " + hex(l.map.h) + L" " + hex(l.go.h) + L" " + hex(l.back.h) + L" " + hex(hisIn.h) + L" " + hex(hisOut.h), {l.map.h, l.go.h, l.back.h, hisIn.h, hisOut.h}, &pid);
        hisIn.close();
        hisOut.close();
        if (!p.h) { let(); l.turn(PlugState::Loading, PlugState::Failed, "start"); return; }
        core::Json j;
        {
            std::lock_guard g(l.lock);
            l.process = std::move(p);
            l.limit = nowClock() + kLoadWait;
            j = stateJson(*l.given);
            j.set("path", l.path);
            j.set("cid", l.given->cid);
            j.set("offline", l.offline);
            l.box.emplace_front(plug::Say::Load, std::move(j));
        }
        l.pid = pid;
        std::thread(talk, me, std::move(out)).detach();
    }
    plug::Say what;
    core::Json j;
    while (in.h && plug::hear(in.h, what, j)) {
        const auto newDelay = [&] { l.delay = int(std::clamp<std::int64_t>(j["delay"].toInt(), 0, plug::kRate * 10)); ++l.epoch; };
        if (what == plug::Say::Ready) {
            let();
            newDelay();
            l.window = j["window"].toBool();
            l.turn(PlugState::Loading, PlugState::Ready);
        } else if (what == plug::Say::Failed) {
            let();
            l.turn(PlugState::Loading, PlugState::Failed, j["why"].toString().c_str());
            break;
        } else if (what == plug::Say::Delay) {
            newDelay();
            l.event({Kind::State, {}});
        } else if (what == plug::Say::Changed) {
            auto u = std::make_shared<core::PluginUse>();
            {
                std::lock_guard g(l.lock);
                // Разминулись: проект уже прислал другие настройки (отмена, другой проект), эти устарели
                if (j["number"].toInt() != l.number) continue;
                *u = *l.now;
                u->state = core::fromText64(j["state"].toString()).value_or(std::string());
                u->view = core::fromText64(j["view"].toString()).value_or(std::string());
                l.now = u;
                l.mine.push_back(u);
                if (l.mine.size() > 64) l.mine.erase(l.mine.begin());
            }
            l.event({Kind::Changed, u});
        } else if (what == plug::Say::Closed) l.event({Kind::Closed, {}, int(j["x"].toInt()), int(j["y"].toInt()), j["hand"].toBool()});
    }
    let();
    if (l.turn(PlugState::Loading, PlugState::Failed, "crash")) {}
    else l.turn(PlugState::Ready, PlugState::Crashed, "crash");
    l.quit = true;                                     // больше говорить не о чем
    l.wake.notify_all();
}

void Plug::Life::talk(std::shared_ptr<Life> me, Handle to) {
    Life &l = *me;
    for (;;) {
        std::pair<plug::Say, core::Json> x;
        {
            std::unique_lock g(l.lock);
            while (!l.quit && l.box.empty()) {
                if (l.state != PlugState::Loading) { l.wake.wait(g); continue; }
                const double left = l.limit - nowClock();
                if (left <= 0) {
                    g.unlock();
                    if (l.turn(PlugState::Loading, PlugState::Failed, "time")) TerminateProcess(l.process.h, 1);
                    g.lock();
                    continue;
                }
                l.wake.wait_for(g, std::chrono::duration<double, std::milli>(std::min(left, 1000.)));
            }
            if (l.quit) break;
            x = std::move(l.box.front());
            l.box.pop_front();
        }
        if (!plug::say(to.h, x.first, x.second)) break;
    }
    // Плагину даётся время прибраться. Отключённого за медлительность не ждём
    if (l.state == PlugState::Ready || l.state == PlugState::Failed) plug::say(to.h, plug::Say::Quit);
    to.close();
    if (WaitForSingleObject(l.process.h, l.state == PlugState::Ready ? 3000 : 200) != WAIT_OBJECT_0) TerminateProcess(l.process.h, 1);
}

Plug::Plug(std::shared_ptr<const core::PluginUse> use, const std::string &path, bool offline, Say say) : m_life(std::make_shared<Life>()), m_offline(offline), m_tape(kTape * 2) {
    Life &l = *m_life;
    l.path = path;
    l.offline = offline;
    l.say = std::move(say);
    l.given = l.now = std::move(use);
    if (path.empty()) { l.state = PlugState::Missing; return; }
    l.map = Handle(CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(plug::Shared), nullptr));
    l.go = Handle(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    l.back = Handle(CreateEventW(nullptr, FALSE, FALSE, nullptr));
    l.timer = Handle(CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS));
    if (!l.timer.h) l.timer = Handle(CreateWaitableTimerW(nullptr, FALSE, nullptr));
    l.shared = l.map.h ? static_cast<plug::Shared *>(MapViewOfFile(l.map.h, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(plug::Shared))) : nullptr;
    if (!l.shared || !l.go.h || !l.back.h || !l.timer.h) { l.state = PlugState::Failed; l.why = "start"; return; }
    l.shared->version = plug::kVersion;
    std::thread(Life::listen, m_life).detach();
}
Plug::~Plug() { { std::lock_guard g(m_life->lock); m_life->quit = true; } m_life->wake.notify_all(); }

PlugState Plug::state() const { return m_life->state; }
std::string Plug::why() const { std::lock_guard g(m_life->lock); return m_life->why; }
int Plug::delay() const { return m_life->delay; }
int Plug::epoch() const { return m_life->epoch; }
bool Plug::hasWindow() const { return m_life->window; }
unsigned long Plug::process() const { return m_life->pid; }

void Plug::give(const std::shared_ptr<const core::PluginUse> &use) {
    Life &l = *m_life;
    std::lock_guard g(l.lock);
    if (!use || same(use, l.given)) return;
    l.given = use;
    // Проект повторил то, что сказал сам плагин: ручку уже могли увести дальше, назад её не дёргаем
    const auto i = std::find_if(l.mine.begin(), l.mine.end(), [&](const auto &x) { return same(x, use); });
    if (i != l.mine.end()) { l.mine.erase(l.mine.begin(), i + 1); return; }
    if (same(use, l.now)) return;
    l.now = use;
    l.mine.clear();
    if (l.state == PlugState::Loading && !l.process.h) return;       // загрузится сразу с этим
    core::Json j = Life::stateJson(*use);
    j.set("number", ++l.number);
    l.box.emplace_back(plug::Say::State, std::move(j));
    l.wake.notify_all();
}
void Plug::show(const std::string &title, const core::Json &place) {
    core::Json j = place.isObject() ? place : core::Json(core::Json::Object());
    j.set("title", title);
    if (const DWORD pid = m_life->pid) AllowSetForegroundWindow(pid);
    m_life->tell(plug::Say::Show, std::move(j));
}
void Plug::hide() { m_life->tell(plug::Say::Hide, core::Json(core::Json::Object())); }

// ---------------------------------------------------------------- звук

void Plug::pass(int epoch, std::int64_t at, float *s, int count, const float *dry) {
    if (epoch != m_life->epoch) { std::memcpy(s, dry, std::size_t(count) * 8); return; }     // задержка сменилась: до пересборки цепочки — мимо
    if (epoch != m_epoch) { m_epoch = epoch; m_fresh = true; }
    int done = 0;
    if (!m_fresh && at < m_front && at >= m_front - kTape + plug::kMax) {
        // Правка выше по цепочке возвращает звук чуть назад, а плагин назад не умеет: до достигнутого места — готовое
        done = int(std::min<std::int64_t>(count, m_front - at));
        const float in[2]{s[done * 2 - 2], s[done * 2 - 1]};
        for (int i = 0; i < done; ++i) { const std::size_t k = std::size_t((at + i) % kTape + kTape) % kTape * 2; s[i * 2] = m_tape[k]; s[i * 2 + 1] = m_tape[k + 1]; }
        if (at + done == m_front) { for (int c = 0; c < 2; ++c) m_slipIn[c] = m_lastIn[c] - in[c]; m_slipInLeft = m_slipIn[0] != 0 || m_slipIn[1] != 0 ? kSlip : 0; }
    } else if (m_fresh || at != m_front) {
        m_fresh = false;
        m_reset = true;
        m_front = at;
        m_since = 0;
        m_misses = 0;
        m_slipInLeft = m_slipOutLeft = 0;
        m_wet = true;
        std::fill(m_tape.begin(), m_tape.end(), 0.f);
    }
    while (done < count) {
        const int n = std::min(count - done, plug::kMax);
        float *x = s + done * 2;
        // Новый звук подхватывает прежний без ступеньки
        const auto smooth = [](float *y, int m, float *slip, int &left) { for (int i = 0; i < m && left; ++i, --left) for (int c = 0; c < 2; ++c) y[i * 2 + c] += slip[c] * float(left) / float(kSlip); };
        smooth(x, n, m_slipIn, m_slipInLeft);
        m_lastIn[0] = x[n * 2 - 2];
        m_lastIn[1] = x[n * 2 - 1];
        const bool wet = exchange(x, x, n, m_front);
        if (!wet) std::memcpy(x, dry + done * 2, std::size_t(n) * 8);
        if (wet != m_wet) { m_wet = wet; for (int c = 0; c < 2; ++c) m_slipOut[c] = m_lastOut[c] - x[c]; m_slipOutLeft = m_since ? kSlip : 0; }
        smooth(x, n, m_slipOut, m_slipOutLeft);
        m_lastOut[0] = x[n * 2 - 2];
        m_lastOut[1] = x[n * 2 - 1];
        for (int i = 0; i < n; ++i) { const std::size_t k = std::size_t((m_front + i) % kTape + kTape) % kTape * 2; m_tape[k] = x[i * 2]; m_tape[k + 1] = x[i * 2 + 1]; }
        m_front += n;
        m_since += n;
        done += n;
    }
}

bool Plug::exchange(const float *in, float *out, int count, std::int64_t at) {
    Life &l = *m_life;
    if (l.state != PlugState::Ready) return false;
    const double start = nowClock();
    const HANDLE cancel = m_patience && m_patience->cancel ? m_patience->cancel.get() : nullptr;
    const auto wait = [&] {                            // дождаться последнего спрошенного куска
        const double until = m_offline ? start + kFilmWait : std::max(m_patience ? m_patience->until : 0, start + kLeast);
        while (l.shared->done != l.shared->asked) {
            const double left = until - nowClock();
            if (left <= 0) return false;
            LARGE_INTEGER t;
            t.QuadPart = -std::max<LONGLONG>(1, LONGLONG(left * 10000));
            SetWaitableTimer(l.timer.h, &t, 0, nullptr, nullptr, FALSE);
            const HANDLE all[]{l.back.h, l.process.h, l.timer.h, cancel};
            const DWORD r = WaitForMultipleObjects(cancel ? 4 : 3, all, FALSE, INFINITE);
            if (r == WAIT_OBJECT_0 + 1) { l.turn(PlugState::Ready, PlugState::Crashed, "crash"); return false; }
            if (r == WAIT_OBJECT_0 + 3 || r == WAIT_FAILED) return false;
        }
        return true;
    };
    const auto miss = [&] {
        if (l.state != PlugState::Ready) return false;
        if (cancel && WaitForSingleObject(cancel, 0) == WAIT_OBJECT_0) return false;
        if (m_offline) { if (l.turn(PlugState::Ready, PlugState::Hung, "time")) TerminateProcess(l.process.h, 1); return false; }
        // Разгон после пуска идёт быстрее настоящего времени: за него не отключают
        if (!m_patience || !m_patience->strict || m_since < plug::kRate / 2) return false;
        l.event({Kind::Late, {}});
        if (++m_misses >= kMisses && l.turn(PlugState::Ready, PlugState::Slow, "slow")) TerminateProcess(l.process.h, 1);
        return false;
    };
    if (m_busy) {                                      // ответ на прошлый кусок опоздал: сам он уже не нужен
        if (!wait()) return miss();
        m_busy = false;
    }
    plug::Shared &x = *l.shared;
    x.count = count;
    x.place = at;
    x.flags = (m_reset ? plug::Shared::Fresh : 0u) | (m_offline ? plug::Shared::Offline : 0u);
    std::memcpy(x.in, in, std::size_t(count) * 8);
    m_reset = false;
    m_busy = true;
    ++x.asked;
    SetEvent(l.go.h);
    if (!wait()) return miss();
    m_busy = false;
    m_misses = 0;
    std::memcpy(out, x.out, std::size_t(count) * 8);
    return true;
}

// ---------------------------------------------------------------- проверка файла

Checked checkPlugin(const std::filesystem::path &file, const std::atomic<bool> &stop, int wait) {
    Handle in, his;
    CreatePipe(&in.h, &his.h, nullptr, 1 << 20);
    Handle p = launch(L"--check \"" + file.wstring() + L"\" " + hex(his.h), {his.h});
    his.close();
    if (!p.h) return {"start", {}};
    Checked r{"crash", {}};
    std::thread reader([&] {
        plug::Say what;
        core::Json j;
        if (!plug::hear(in.h, what, j)) return;
        r.why = j["why"].toString();
        r.effects = j["effects"];
    });
    const double until = nowClock() + wait;
    bool late = false;
    while (WaitForSingleObject(p.h, 50) == WAIT_TIMEOUT)
        if ((late = nowClock() > until) || stop) { TerminateProcess(p.h, 1); break; }
    reader.join();
    if (late && r.why == "crash") r.why = "time";
    return r;
}

}  // namespace sound
