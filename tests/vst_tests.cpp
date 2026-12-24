// Плагины VST3 в отдельных процессах: поиск, хранение, звук на своём месте, правка на ходу, сбои, окно.
// Без ключей запускает все части сразу, на невидимых рабочих столах: на экране ничего не появляется.
//   vst_tests [--part N] [--real папка]    — папка с настоящими плагинами
#include "files.h"
#include "fit.h"
#include "plugscan.h"
#include "transport.h"
#include <windows.h>
#include <tlhelp32.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
namespace fs = std::filesystem;
using namespace sound;
using core::kFlicks, core::SoundFx;
using Wave = std::vector<float>;
static fs::path dir, probes, real;
static core::PluginList found;

template <class F> static bool until(F f, int ms = 15000) { for (const double end = nowClock() + ms; nowClock() < end; Sleep(2)) if (f()) return true; return f(); }
static bool close(double a, double b, double e = 1e-5) { return std::abs(a - b) <= e; }
static double differ(const Wave &a, const Wave &b, std::size_t from = 0) { double r = a.size() == b.size() ? 0 : 1e9; for (std::size_t i = from; i < std::min(a.size(), b.size()); ++i) r = std::max(r, double(std::abs(a[i] - b[i]))); return r; }
static Wave live(double seconds, unsigned seed = 3) {
    std::mt19937 g(seed);
    std::normal_distribution<float> d(0, .03f);
    Wave s(std::size_t(seconds * kRate) * 2);
    for (std::size_t i = 0; i < s.size(); ++i) { const double t = double(i / 2) / kRate; s[i] = d(g) + float((.05 + .3 * std::pow(std::sin(t * 2.3), 4)) * std::sin(t * (i & 1 ? 1300 : 900))); }
    return s;
}
static Wave tone(double seconds, double hz, double v) { Wave s; for (int i = 0; i < int(seconds * kRate); ++i) { const float x = float(v * std::sin(6.283185307 * hz * i / kRate)); s.push_back(x); s.push_back(x); } return s; }
static void wav(const char *name, const Wave &s) {
    const std::uint32_t bytes = std::uint32_t(s.size() * 4);
    std::string o;
    const auto put = [&](auto v) { o.append(reinterpret_cast<const char *>(&v), sizeof v); };
    o += "RIFF"; put(std::uint32_t(36 + bytes)); o += "WAVEfmt ";
    put(std::uint32_t(16)); put(std::uint16_t(3)); put(std::uint16_t(2)); put(std::uint32_t(kRate)); put(std::uint32_t(kRate * 8)); put(std::uint16_t(8)); put(std::uint16_t(32));
    o += "data"; put(bytes);
    o.append(reinterpret_cast<const char *>(s.data()), bytes);
    core::writeFile(dir / name, o);
}
static std::string numbers(double volume, double trouble) { std::string s(16, 0); std::memcpy(s.data(), &volume, 8); std::memcpy(s.data() + 8, &trouble, 8); return s; }
static double volumeOf(const core::PluginUse &u) { double v = -1; if (u.state.size() == 16) std::memcpy(&v, u.state.data(), 8); return v; }
static core::PluginUse probe(const char *name, double volume = .5, double trouble = 0) {
    for (const auto &x : found.effects()) if (x.effect->name == std::string("Probe ") + name) return {x.effect->cid, x.file->path, x.effect->name, x.effect->vendor, numbers(volume, trouble), {}};
    std::printf("[НЕТ] нет пробного плагина %s\n", name);
    ++failed;
    return {"00", "", name, "", {}, {}};
}
static core::Project project(double seconds = 6, const char *file = "live.wav") {
    core::Project p;
    core::Track t; t.id = {1, 1}; t.type = 1; p.put(t);
    core::Media m; m.id = {2, 1}; m.type = 1; m.path = core::toUtf8(dir / file); p.put(m);
    core::Clip c; c.id = {3, 1}; c.track = t.id; c.media = m.id; c.length = std::int64_t(seconds * kRate) * kSample; p.put(c);
    return p;
}
static const core::Id kClip{3, 1}, kTrack{1, 1}, kOut = core::ProjectSettings::kId;
static core::Project with(const core::Project &p, const core::Id &owner, std::initializer_list<core::PluginUse> all) { core::SoundChain c; for (const auto &u : all) core::addPlugin(c, u); return core::withChain(p, owner, c); }
// Как готовое видео: плагины ждут сколько нужно
static Wave film(const core::Project &p, double seconds, double from = 0, int block = 480) {
    Mixer m(true, std::make_shared<Plugs>(true));
    m.setProject(p);
    m.prepare(std::int64_t(from * kRate), std::int64_t((from + 10) * kRate));
    CHECK(m.plugs().wait({}));
    m.plugs().settle();
    Wave s(std::size_t(seconds * kRate) * 2);
    const int n = int(s.size() / 2);
    for (int i = 0; i < n; i += block) m.mix(std::int64_t(from * kRate) + i, s.data() + i * 2, std::min(block, n - i));
    CHECK(!m.plugs().failure());
    return s;
}
static int helpers() {                                         // сколько помощников у этого процесса
    int n = 0;
    const HANDLE h = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W e{sizeof e};
    for (BOOL ok = Process32FirstW(h, &e); ok; ok = Process32NextW(h, &e)) n += e.th32ParentProcessID == GetCurrentProcessId() && !_wcsicmp(e.szExeFile, L"LasSubbik2Plug.exe");
    CloseHandle(h);
    return n;
}

static void scanning() {
    const fs::path a = dir / "a", b = dir / "b";
    fs::create_directories(a / "sub");
    fs::create_directories(b / "Bundle.vst3" / "Contents" / "x86_64-win");
    fs::create_directories(b / "Old.vst3" / "Contents" / "x86-win");
    fs::copy_file(probes / "Probe.vst3", a / "sub" / fs::path(L"Проба.vst3"));
    fs::copy_file(probes / "ProbeCrash.vst3", a / "Crash.vst3");
    fs::copy_file(probes / "ProbeHang.vst3", a / "Hang.vst3");
    fs::copy_file(probes / "Probe.vst3", b / "Bundle.vst3" / "Contents" / "x86_64-win" / "Bundle.vst3");
    core::writeFile(a / "Junk.vst3", "просто текст");
    core::writeFile(a / "readme.txt", "мимо");
    { std::string pe(256, 0); pe[0] = 'M'; pe[1] = 'Z'; pe[60] = 64; std::memcpy(pe.data() + 64, "PE\0\0\x4c\x01", 6); core::writeFile(a / "Small.vst3", pe); }
    int last = -1, most = 0, calls = 0;
    const auto look = [&](const core::PluginList &known, int wait = 4000) { last = -1; most = 0; calls = 0; return scanPlugins(known, {a, b, dir / "none"}, {}, [&](int n, int m, const core::PluginList &) { CHECK(n == last + 1); last = n; most = m; ++calls; }, wait); };
    const auto r = look({});
    const auto why = [&](const core::PluginList &l, const char *name) { for (const auto &f : l.files) if (core::fromUtf8(f.path).filename() == fs::path(name)) return f.why; return std::string("нет"); };
    CHECK(r.files.size() == 7 && last == 5 && most == 5);
    CHECK(why(r, "Crash.vst3") == "crash" && why(r, "Hang.vst3") == "time" && why(r, "Junk.vst3") == "module" && why(r, "Small.vst3") == "bits" && why(r, "Old.vst3") == "bits" && why(r, "Bundle.vst3").empty());
    CHECK(r.failed().size() == 5);
    const auto all = r.effects();
    CHECK(all.size() == 10 && std::none_of(all.begin(), all.end(), [](const auto &x) { return x.effect->name == "Probe Synth"; }));     // синтезатор не показывается
    CHECK(all.size() == 10 && all[0].effect->vendor == "Laserbik" && all[0].effect->cid.size() == 32 && all[0].effect->kind.starts_with("Fx"));
    // Не изменилось — не проверяется, и упавшие тоже; изменился один — проверяется он один
    CHECK(look(r).files == r.files && most == 0);
    fs::last_write_time(a / "Junk.vst3", fs::file_time_type::clock::now() + std::chrono::hours(1));
    look(r);
    CHECK(most == 1);
    fs::remove(a / "Crash.vst3");
    CHECK(why(look(r), "Crash.vst3") == "нет");
    // Остановили: прежнее остаётся
    std::stop_source stop;
    stop.request_stop();
    CHECK(scanPlugins(r, {a, b}, stop.get_token()).files.size() == 7);
    // Список на диске
    CHECK(r.save(dir / "list.json") == core::Error::None && core::PluginList::load(dir / "list.json").files == r.files);
    core::writeFile(dir / "bad.json", "{oops");
    CHECK(core::PluginList::load(dir / "bad.json").files.empty() && core::PluginList::load(dir / "no.json").files.empty());
    CHECK(!r.pathOf(all[0].effect->cid).empty() && r.pathOf("ff").empty());
    CHECK(!pluginFolders().empty() && until([] { return helpers() == 0; }));
}

static void storing() {
    core::PluginUse u{"AB", "C:/a.vst3", "Имя", "Кто", std::string("\0\1\2\xff настройки", 20), {}};
    core::SoundChain c;
    core::addSound(c, SoundFx::Gain);
    const int id = core::addPlugin(c, u);
    core::Json j;
    CHECK(core::Json::parse(core::chainJson(c).dump(), j) && core::parseChain(j) == c);
    const int copy = core::copySound(c, id);
    CHECK(copy == 3 && *core::soundOf(c, copy)->plugin == u && !core::setOf(c[1]) && !core::useSet(c[1], core::SoundSet::Usual));
    CHECK(core::Json::parse(R"([{"id":1,"type":"vst3"},{"id":2,"type":"vst3","cid":"77","state":"*"}])", j));
    const auto r = core::parseChain(j);
    CHECK(r.size() == 1 && r[0].plugin && r[0].plugin->cid == "77" && r[0].plugin->state.empty());
    core::Project p = core::withChain(project(), kTrack, c);
    auto n = std::make_shared<core::PluginUse>(u);
    n->state = "новое";
    CHECK(core::chainOf(core::withPlugin(p, kTrack, id, n), kTrack)[1].plugin->state == "новое");
    CHECK(core::chainOf(core::withPlugin(p, kTrack, 55, n), kTrack) == c && core::chainOf(core::withPlugin(p, kTrack, 1, n), kTrack) == c);
}

// Звук на своём месте на всех трёх уровнях; то же, что своим расчётом
static void placing() {
    const core::Project p = project();
    Mixer simple(true);
    simple.setProject(p);
    Wave plain(kRate * 5 * 2);
    simple.mix(0, plain.data(), kRate * 5);
    CHECK(differ(film(p, 5), plain) < 1e-6);
    for (const core::Id &owner : {kClip, kTrack, kOut}) {
        CHECK(differ(film(with(p, owner, {probe("Plain")}), 5), plain) < 1e-6);
        CHECK(differ(film(with(p, owner, {probe("Late"), probe("Plain")}), 5, 0, 777), plain) < 1e-6);      // 1000 отсчётов возмещены
        CHECK(differ(film(with(p, owner, {probe("Late")}), 2, 2), Wave(plain.begin() + 4 * kRate, plain.begin() + 8 * kRate)) < 1e-6);
    }
    Wave loud = plain;
    for (float &x : loud) x *= 1.5f;
    CHECK(differ(film(with(p, kClip, {probe("Plain", .75)}), 5), loud) < 1e-6);
    // Между своими эффектами: шумодав и ограничитель со своими задержками вокруг плагина
    core::SoundChain c;
    core::addPlugin(c, probe("Late"));
    core::addSound(c, SoundFx::Limiter);
    core::addPlugin(c, probe("Late"));
    core::setSound(c[1], 0, 0);
    CHECK(differ(film(core::withChain(p, kTrack, c), 5), plain) < 1e-5);
    // Плагин умеет только моно
    const Wave mono = film(with(p, kClip, {probe("Mono")}), 5);
    double d = 0;
    for (std::size_t i = 0; i < mono.size(); i += 2) d = std::max({d, double(std::abs(mono[i] - mono[i + 1])), double(std::abs(mono[i] - (plain[i] + plain[i + 1]) / 2))});
    CHECK(d < 1e-6);
    // Выключенный: мимо, но с той же задержкой
    c = {};
    core::addPlugin(c, probe("Late", 0));
    c[0].on = false;
    CHECK(differ(film(core::withChain(p, kTrack, c), 5), plain) < 1e-6);
    // Нет на этом компьютере, не загрузился, отказался: звук мимо, настройки целы, имена названы
    core::PluginUse none = probe("Plain", 0);
    none.path = "C:/no/such.vst3";
    none.name = "Пропавший";
    const Measured m = measure(with(p, kTrack, {none, probe("CrashesAtStart"), probe("Refuses")}), 0, 2 * kFlicks), clean = measure(p, 0, 2 * kFlicks);
    CHECK(m.lufs && clean.lufs && close(*m.lufs, *clean.lufs, .001) && m.without.size() == 3 && !m.broken && clean.without.empty());
    // Переехал: находится по номеру
    Plugs::setFinder([](const std::string &cid) { return found.pathOf(cid); });
    none = probe("Plain", 1);
    none.path = "C:/no/such.vst3";
    for (float &x : loud) x *= 4 / 3.f;
    CHECK(differ(film(with(p, kTrack, {none}), 5), loud) < 1e-6);
    Plugs::setFinder({});
}

// Плагин падает и зависает посреди готового видео
static void breaking() {
    const core::Project p = project();
    const auto t = nowClock();
    Measured m = measure(with(p, kTrack, {probe("Crashes", .5, 1)}), 0, 5 * kFlicks);
    CHECK(m.broken && m.broken->owner == kTrack && m.broken->id == 1 && m.broken->name == "Probe Crashes" && !m.broken->hung && !m.stopped && !m.lufs);
    CHECK(nowClock() - t < 10000);
    // Завис: остановка действует сразу, минуты не ждёт
    std::stop_source stop;
    std::jthread later([&] { Sleep(1500); stop.request_stop(); });
    const auto t2 = nowClock();
    m = measure(with(p, kTrack, {probe("Hangs", .5, 1)}), 0, 5 * kFlicks, stop.get_token());
    CHECK(m.stopped && !m.broken && nowClock() - t2 < 5000);
    const Fitted f = fitClip(with(p, kClip, {probe("Crashes", .5, 1)}), kClip);
    CHECK(f.result == Fitted::Result::Broken && f.broken);
    // «Громкость −14» с плагином в цепочке
    const Fitted g = fitClip(with(p, kClip, {probe("Late", .25)}), kClip);
    CHECK(g.result == Fitted::Result::Done && close(g.lufs, kGoal, .11));
    core::Project q = p;
    q.put(g.clip);
    const Measured h = measure(q, 0, 6 * kFlicks);
    CHECK(h.lufs && close(*h.lufs, kGoal, .15));
    CHECK(until([] { return helpers() == 0; }));               // никто не остался
}

// Программа упала, не успев ничего закрыть: помощник закрывается сам
static void orphan(const wchar_t *self) {
    const fs::path note = dir / "pid.txt";
    std::wstring line = L"\"" + std::wstring(self) + L"\" --part 90 --note \"" + note.wstring() + L"\"";
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    CHECK(CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi));
    CHECK(WaitForSingleObject(pi.hProcess, 30000) == WAIT_OBJECT_0);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    std::string text;
    core::readFile(note, text);
    const DWORD pid = DWORD(std::atoi(text.c_str()));
    CHECK(pid);
    CHECK(until([&] {
        const HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid);
        const bool gone = !h || WaitForSingleObject(h, 0) == WAIT_OBJECT_0;
        if (h) CloseHandle(h);
        return gone;
    }, 5000));
}
static void die(const fs::path &note) {
    Plugs all;
    all.want(with(project(), kTrack, {probe("Plain")}), 0);
    all.wait({});
    core::writeFile(note, std::to_string(all.process(kTrack, 1)));
    std::error_code ec;
    fs::remove_all(dir, ec);
    TerminateProcess(GetCurrentProcess(), 0);
}

// Завис в готовом видео и никто не остановил: через минуту
static void minute() {
    const auto t = nowClock();
    const Measured m = measure(with(project(), kTrack, {probe("Hangs", .5, 1)}), 0, kFlicks);
    CHECK(m.broken && m.broken->hung && nowClock() - t > 59000 && nowClock() - t < 66000);
}

struct Hand : Output {
    Fill fill;
    bool on = false;
    double heard = 0;
    Wave all;
    std::mutex m;
    void start(Fill f) override { std::lock_guard g(m); fill = std::move(f); all.clear(); heard = 0; on = true; }
    void stop() override { std::lock_guard g(m); on = false; }
    double position() const override { return heard; }
    std::string text() const override { return "проверка"; }
    void pull(int n) { std::lock_guard g(m); if (!on) return; const std::size_t at = all.size(); all.resize(at + std::size_t(n) * 2); fill(all.data() + at, n); heard = double(all.size() / 2); }
};
struct Stand {                                                 // просмотр без устройства, звук забирается в ровном темпе
    Hand *h;
    std::unique_ptr<Transport> t;
    std::mutex lock;
    std::vector<PlugEvent> events;
    Stand() {
        auto o = std::make_unique<Hand>();
        h = o.get();
        t = std::make_unique<Transport>(std::move(o));
        t->onPlug = [this](const PlugEvent &e) { std::lock_guard g(lock); events.push_back(e); };
    }
    int count(auto f) { std::lock_guard g(lock); return int(std::count_if(events.begin(), events.end(), f)); }
    bool ready(const core::Id &o, int id = 1, PlugState s = PlugState::Ready) { return until([&] { const auto i = t->mixer().plugs().info(o, id); return i && i->state == s; }); }
    void start(std::int64_t from = 0) { t->play(from); until([&] { return h->on; }); }
    void run(double seconds, auto each) { for (const double from = nowClock(); nowClock() - from < seconds * 1000;) { while (double(h->all.size() / 2) < (nowClock() - from) * 48 + double(m_was)) { h->pull(480); each(); } Sleep(2); } m_was = h->all.size() / 2; }
    void run(double seconds) { run(seconds, [] {}); }
    double step(std::size_t from) { double r = 0; for (std::size_t i = std::max<std::size_t>(from, 1); i < h->all.size() / 2; ++i) for (int c = 0; c < 2; ++c) r = std::max(r, std::abs(double(h->all[i * 2 + c]) - h->all[i * 2 - 2 + c])); return r; }
    double loud(std::size_t back) { double r = 0; for (std::size_t i = h->all.size() - back * 2; i < h->all.size(); ++i) r = std::max(r, double(std::abs(h->all[i]))); return r; }
    std::size_t m_was = 0;
};
static constexpr double kStep = .3 * 6.283185307 * 100 / 48000;      // наибольший шаг тона 100 Гц силой 0,3

static void going() {
    const core::Project p = project(60, "low.wav");
    const auto state = [](const PlugEvent &e) { return e.what.kind == Plug::Kind::State; };
    {   // Добавили на ходу: пока грузится — мимо, потом сам включился. Крутим, выключаем, двигаем соседей, убираем — ни щелчка, ни провала
        Stand s;
        s.t->setProject(p);
        s.start();
        s.run(.3);
        s.t->setProject(with(p, kTrack, {probe("Plain", .25)}));
        s.run(1.5);
        CHECK(s.ready(kTrack) && close(s.loud(4800), .15, .002) && s.count(state) >= 1);
        const std::size_t was = s.h->all.size() / 2;
        int k = 0;
        s.run(3, [&] {
            if (++k % 5) return;
            core::SoundChain c;
            if (k % 60 < 30) core::addSound(c, SoundFx::Gain);
            if (k % 60 < 30) core::setSound(c[0], 0, -6 + 6 * std::sin(k / 7.));
            core::addPlugin(c, probe("Plain", .25 + .2 * std::sin(k / 9.)));
            c.back().id = 1;
            if (c.size() > 1) c[0].id = 5;
            if (k % 100 > 70) c.back().on = false;
            s.t->setProject(core::withChain(p, kTrack, c));
        });
        std::printf("  правка на ходу: шаг волны до %.4f (ровный звук — до %.4f), провалов %d\n", s.step(was), kStep * 1.5, s.t->gaps());
        // Ручка внутри плагина меняется ступенькой раз в 10 мс: это его дело, здесь важны стыки
        CHECK(s.step(was) < .05 && s.t->gaps() == 0);
        s.t->setProject(p);
        s.run(.5);
        CHECK(close(s.loud(4800), .3, .002) && until([] { return helpers() == 0; }));
        s.t->stop();
    }
    {   // Эхо: правка перед плагином не обрывает его хвост
        Stand s;
        core::SoundChain c;
        core::addSound(c, SoundFx::Gain);
        core::addPlugin(c, probe("Echo"));
        s.t->setProject(core::withChain(p, kTrack, c));
        CHECK(s.ready(kTrack, 2));
        s.start();
        s.run(2);
        const double before = s.loud(4800);
        const std::size_t was = s.h->all.size() / 2;
        for (int i = 0; i < 20; ++i) { core::setSound(c[0], 0, i % 2 ? 0 : -.5); s.t->setProject(core::withChain(p, kTrack, c)); s.run(.03); }
        s.run(.3);
        std::printf("  эхо: до правок %.3f, после %.3f, шаг волны до %.4f\n", before, s.loud(4800), s.step(was));
        CHECK(before > .5 && s.loud(4800) > before * .9 && s.step(was) < kStep * 2.6 * 1.3 && s.t->gaps() == 0);
        s.t->stop();
    }
}

static void troubles() {
    const core::Project p = project(60, "low.wav");
    {   // Не успевает: пять срывов подряд — отключён, звук не прерывается
        Stand s;
        s.t->setProject(with(p, kTrack, {probe("Slow", .25, .4)}));
        CHECK(s.ready(kTrack));
        s.start();
        s.run(3);
        const auto i = s.t->mixer().plugs().info(kTrack, 1);
        std::printf("  медленный: срывов %d, провалов %d\n", s.count([](const PlugEvent &e) { return e.what.kind == Plug::Kind::Late; }), s.t->gaps());
        CHECK(i && i->state == PlugState::Slow && i->why == "slow" && s.t->gaps() == 0 && close(s.loud(4800), .3, .002));
        CHECK(s.count([](const PlugEvent &e) { return e.what.kind == Plug::Kind::Late; }) >= 5 && s.count([](const PlugEvent &e) { return e.state == PlugState::Slow; }) >= 1);
        // Стало легче — «Попробовать снова» с последними настройками
        s.t->setProject(with(p, kTrack, {probe("Slow", .25, 0)}));
        s.t->mixer().plugs().retry(kTrack, 1);
        CHECK(s.ready(kTrack));
        s.run(1);
        CHECK(close(s.loud(4800), .15, .002));
        s.t->stop();
    }
    {   // Задумывается на 4 мс из 10: успевает
        Stand s;
        s.t->setProject(with(p, kTrack, {probe("Slow", .25, .04)}));
        CHECK(s.ready(kTrack));
        s.start();
        s.run(2);
        CHECK(s.t->mixer().plugs().info(kTrack, 1)->state == PlugState::Ready && s.t->gaps() == 0 && close(s.loud(4800), .15, .002));
        s.t->stop();
    }
    for (const char *name : {"Crashes", "Hangs"}) {            // упал и завис на ходу
        Stand s;
        s.t->setProject(with(p, kOut, {probe(name, .25, 0)}));
        CHECK(s.ready(kOut));
        s.start();
        s.run(1);
        CHECK(close(s.loud(4800), .15, .002));
        const std::size_t was = s.h->all.size() / 2;
        s.t->setProject(with(p, kOut, {probe(name, .25, 1)}));
        s.run(1.5);
        const auto i = s.t->mixer().plugs().info(kOut, 1);
        std::printf("  %s: шаг волны до %.4f, провалов %d\n", name, s.step(was), s.t->gaps());
        CHECK(i && i->state == (*name == 'C' ? PlugState::Crashed : PlugState::Slow) && s.t->gaps() == 0 && close(s.loud(4800), .3, .002) && s.step(was) < kStep * 1.6);
        s.t->stop();
    }
    {   // Убили снаружи, не играя
        Stand s;
        s.t->setProject(with(p, kTrack, {probe("Plain")}));
        CHECK(s.ready(kTrack));
        const HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, s.t->mixer().plugs().process(kTrack, 1));
        TerminateProcess(h, 7);
        CloseHandle(h);
        CHECK(s.ready(kTrack, 1, PlugState::Crashed));
        s.t->mixer().plugs().retry(kTrack, 1);
        CHECK(s.ready(kTrack));
    }
    {   // Задержка сменилась на ходу: звук остаётся на месте
        Stand s;
        const core::Project q = project(60, "low.wav");
        s.t->setProject(with(q, kTrack, {probe("Shifty", .5, 0)}));
        CHECK(s.ready(kTrack));
        s.start();
        s.run(1);
        s.t->setProject(with(q, kTrack, {probe("Shifty", .5, .5)}));
        CHECK(until([&] { s.h->pull(480); Sleep(9); const auto i = s.t->mixer().plugs().info(kTrack, 1); return i && i->delay == 2400; }, 5000));
        for (int i = 0; i < 80; ++i) { s.h->pull(480); Sleep(9); }
        double d = 0;
        const Wave same = tone(60, 100, .3);
        for (std::size_t i = s.h->all.size() - 9600; i < s.h->all.size(); ++i) d = std::max(d, double(std::abs(s.h->all[i] - same[i])));
        CHECK(d < 1e-3);
        s.t->stop();
    }
    {   // Много клипов: держатся ближайшие, остальные закрыты
        core::Project q = p;
        for (int i = 0; i < 40; ++i) { core::Clip c = *p.get<core::Clip>(kClip); c.id = {4, std::uint64_t(i + 1)}; c.start = i * kFlicks; c.length = kFlicks; core::addPlugin(c.sounds, probe("Plain")); q.put(c); }
        q.erase<core::Clip>(kClip);
        Plugs all;
        all.want(q, 0);
        CHECK(all.info({4, 1}, 1) && all.info({4, 32}, 1) && !all.info({4, 33}, 1));
        all.want(q, 39 * kFlicks);
        CHECK(!all.info({4, 1}, 1) && all.info({4, 40}, 1) && all.info({4, 9}, 1) && !all.info({4, 8}, 1));
    }
    CHECK(until([] { return helpers() == 0; }));
}

static HWND window(unsigned long pid) {
    HWND r = nullptr;
    std::pair<unsigned long, HWND *> x{pid, &r};
    EnumWindows([](HWND h, LPARAM l) -> BOOL {
        auto &y = *reinterpret_cast<std::pair<unsigned long, HWND *> *>(l);
        DWORD p = 0;
        wchar_t name[64]{};
        GetWindowThreadProcessId(h, &p);
        GetClassNameW(h, name, 64);
        if (p == y.first && !wcscmp(name, L"LasSubbik2Plugin") && IsWindowVisible(h)) *y.second = h;
        return TRUE;
    }, reinterpret_cast<LPARAM>(&x));
    return r;
}

// Окно плагина и то, что в нём крутят. Рабочий стол невидимый
static void windows() {
    core::Project p = with(project(60, "low.wav"), kTrack, {probe("Plain", .5)});
    Stand s;
    s.t->setProject(p);
    CHECK(s.ready(kTrack) && s.t->mixer().plugs().info(kTrack, 1)->window);
    Sleep(500);
    const auto changed = [](const PlugEvent &e) { return e.what.kind == Plug::Kind::Changed; };
    CHECK(s.count(changed) == 0);                              // загрузка — не правка человека
    const unsigned long pid = s.t->mixer().plugs().process(kTrack, 1);
    core::Json place{core::Json::Object()};
    place.set("x", 120);
    place.set("y", 90);
    s.t->mixer().plugs().show(kTrack, 1, "Probe Plain — дорожка «Голос»", place);
    HWND h = nullptr;
    CHECK(until([&] { return (h = window(pid)) != nullptr; }, 5000));
    if (!h) return;
    wchar_t title[128]{};
    GetWindowTextW(h, title, 128);
    RECT r{}, c{};
    GetWindowRect(h, &r);
    GetClientRect(h, &c);
    CHECK(!wcscmp(title, L"Probe Plain — дорожка «Голос»") && r.left == 120 && r.top == 90 && c.right == 320 && c.bottom == 200);
    HWND v = nullptr;
    CHECK(until([&] { return (v = FindWindowExW(h, nullptr, L"LasProbeView", nullptr)) != nullptr; }, 3000));
    // Покрутили: приходит новое состояние, один раз; проект его повторяет — плагину ничего не навязывается
    SendMessageW(v, WM_LBUTTONDOWN, 0, MAKELPARAM(80, 50));
    CHECK(until([&] { return s.count(changed) == 1; }, 3000));
    std::shared_ptr<const core::PluginUse> now;
    { std::lock_guard g(s.lock); for (const auto &e : s.events) if (changed(e)) now = e.what.use; }
    CHECK(now && close(volumeOf(*now), .25) && now->path == probe("Plain").path);
    const core::Project before = p;
    if (now) p = core::withPlugin(p, kTrack, 1, now);
    s.t->setProject(p);
    // Отмена возвращает и сам плагин, а он не отвечает на это новой правкой
    s.start();
    s.run(.6);
    const Wave quarter(s.h->all.end() - 9600, s.h->all.end());
    s.t->setProject(before);
    s.run(1);
    CHECK(s.count(changed) == 1);
    double a = 0, b = 0;
    for (const float x : quarter) a = std::max(a, double(std::abs(x)));
    b = s.loud(4800);
    CHECK(a > 0 && b > a);
    s.t->stop();
    // Размер: плагин меняет сам и человек
    SendMessageW(v, WM_RBUTTONDOWN, 0, 0);
    GetClientRect(h, &c);
    CHECK(c.right == 400 && c.bottom == 260);
    SetWindowPos(h, nullptr, 0, 0, 700, 500, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    GetClientRect(h, &c);
    GetClientRect(v, &r);
    CHECK(until([&] { GetClientRect(v, &r); return r.right == c.right && r.bottom == c.bottom && c.right > 600; }, 2000));
    PostMessageW(h, WM_CLOSE, 0, 0);
    CHECK(until([&] { return s.count([](const PlugEvent &e) { return e.what.kind == Plug::Kind::Closed && e.what.byHand && e.what.x == 120 && e.what.y == 90; }) == 1; }, 3000) && !window(pid));
    s.t->mixer().plugs().show(kTrack, 1, "Снова", place);
    CHECK(until([&] { return window(pid) != nullptr; }, 5000));
    s.t->mixer().plugs().hide(kTrack, 1);
    CHECK(until([&] { return !window(pid); }, 5000));
    s.t->mixer().plugs().show(kTrack, 1, "Снова", place);
    CHECK(until([&] { return window(pid) != nullptr; }, 5000));
    // Удалили эффект при открытом окне
    s.t->setProject(project());
    CHECK(until([] { return helpers() == 0; }));
    // У плагина нет окна
    s.t->setProject(with(project(), kTrack, {probe("Mono")}));
    CHECK(s.ready(kTrack) && !s.t->mixer().plugs().info(kTrack, 1)->window);
}

static void speed() {
    core::Project p;
    for (int i = 1; i <= 12; ++i) {
        core::Track t; t.id = {1, std::uint64_t(i)}; t.type = 1; t.order = i; p.put(t);
        core::Media m; m.id = {2, std::uint64_t(i)}; m.type = 1; m.path = core::toUtf8(dir / "live.wav"); p.put(m);
        core::Clip c; c.id = {3, std::uint64_t(i)}; c.track = t.id; c.media = m.id; c.length = 6 * kFlicks; p.put(c);
        p = with(p, t.id, {probe("Plain")});
    }
    Mixer m(true, std::make_shared<Plugs>(true));
    const double t0 = nowClock();
    m.setProject(p);
    m.prepare(0, 10 * kRate);
    m.plugs().wait({});
    m.plugs().settle();
    const double t1 = nowClock();
    Wave s(960);
    for (int i = 0; i < 500; ++i) m.mix(i * 480, s.data(), 480);
    std::printf("  12 плагинов: загрузка %.0f мс, 1 с звука — %.0f мс\n", t1 - t0, (nowClock() - t1) / 5);
    CHECK(!m.plugs().failure() && (nowClock() - t1) / 5 < 500);
}

// Снимок окна с невидимого рабочего стола
static void shot(HWND h, const fs::path &to) {
    RECT r;
    GetWindowRect(h, &r);
    const int w = r.right - r.left, n = r.bottom - r.top;
    const HDC screen = GetDC(nullptr), dc = CreateCompatibleDC(screen);
    BITMAPINFO b{};
    b.bmiHeader = {sizeof(BITMAPINFOHEADER), w, n, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    void *bits = nullptr;
    const HBITMAP m = CreateDIBSection(dc, &b, DIB_RGB_COLORS, &bits, nullptr, 0);
    const HGDIOBJ old = SelectObject(dc, m);
    PrintWindow(h, dc, 2);
    GdiFlush();
    BITMAPFILEHEADER f{0x4D42, DWORD(54 + w * n * 4), 0, 0, 54};
    std::string o(reinterpret_cast<const char *>(&f), sizeof f);
    o.append(reinterpret_cast<const char *>(&b.bmiHeader), sizeof b.bmiHeader);
    o.append(static_cast<const char *>(bits), std::size_t(w) * std::size_t(n) * 4);
    core::writeFile(to, o);
    SelectObject(dc, old);
    DeleteObject(m);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
}

// Настоящий чужой плагин
static void genuine() {
    if (real.empty()) { std::printf("  настоящих плагинов нет: пропущено\n"); return; }
    const double t = nowClock();
    const auto list = scanPlugins({}, {real}, {});
    std::printf("  поиск %.0f мс, найдено %zu, не загрузилось %zu\n", nowClock() - t, list.effects().size(), list.failed().size());
    CHECK(!list.effects().empty() && list.failed().empty());
    for (const auto &x : list.effects()) {
        const core::PluginUse u{x.effect->cid, x.file->path, x.effect->name, x.effect->vendor, {}, {}};
        const core::Project q = with(project(), kTrack, {u});
        const Wave a = film(q, 5), plain = film(project(), 5);
        double most = 0;
        for (const float y : a) most = std::max(most, double(std::abs(y)));
        Stand s;
        s.t->setProject(q);
        const bool ready = s.ready(kTrack);
        const auto i = s.t->mixer().plugs().info(kTrack, 1);
        s.start();
        s.run(2);
        const auto after = s.t->mixer().plugs().info(kTrack, 1);
        std::printf("  %s (%s, %s): задержка %d, пик %.2f, отличие от звука без него %.2f, провалов %d, окно %d\n", x.effect->name.c_str(), x.effect->vendor.c_str(), x.effect->version.c_str(), i ? i->delay : -1, most, differ(a, plain), s.t->gaps(), i && i->window);
        CHECK(s.count([](const PlugEvent &e) { return e.what.kind == Plug::Kind::Changed; }) == 0);    // сам по себе проект не меняет
        CHECK(ready && after && after->state == PlugState::Ready && s.t->gaps() == 0 && most > .1 && most < 4 && differ(a, plain) > .01);
        s.t->stop();
        s.t->mixer().plugs().show(kTrack, 1, x.effect->name, {});
        const unsigned long pid = s.t->mixer().plugs().process(kTrack, 1);
        CHECK(!i || !i->window || until([&] { return window(pid) != nullptr; }, 5000));
        Sleep(300);
        if (wchar_t to[MAX_PATH]; GetEnvironmentVariableW(L"LAS_SHOTS", to, MAX_PATH)) shot(window(pid), fs::path(to) / (x.effect->name + ".bmp"));
        s.t->setProject(project());
        CHECK(until([] { return helpers() == 0; }));
    }
}

int wmain(int argc, wchar_t **argv) {
    SetConsoleOutputCP(CP_UTF8);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);     // размеры окон — в точках экрана
    wchar_t self[MAX_PATH * 4];
    GetModuleFileNameW(nullptr, self, DWORD(std::size(self)));
    probes = fs::path(self).parent_path() / "plugins";
    int part = -1;
    fs::path note;
    for (int i = 1; i + 1 < argc; ++i) if (!wcscmp(argv[i], L"--note")) note = argv[i + 1];
    for (int i = 1; i + 1 < argc; ++i) { if (!wcscmp(argv[i], L"--part")) part = _wtoi(argv[i + 1]); if (!wcscmp(argv[i], L"--real")) real = argv[i + 1]; }
    constexpr int kParts = 9;
    if (part < 0) {
        std::vector<HANDLE> run;
        std::vector<HDESK> desks;
        for (const DWORD n : {STD_OUTPUT_HANDLE, STD_ERROR_HANDLE}) SetHandleInformation(GetStdHandle(n), HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
        for (int i = 0; i < kParts; ++i) {
            // Проверки воспроизведения меряют время: им нужен свободный процессор
            if (i >= 5) WaitForMultipleObjects(DWORD(run.size()), run.data(), TRUE, 120000);
            const std::wstring desk = L"LasSubbik2Vst" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(i);
            desks.push_back(CreateDesktopW(desk.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr));
            if (!desks.back()) { std::printf("[НЕТ] рабочий стол для проверки: %lu\n", GetLastError()); return 1; }
            std::wstring line = L"\"" + std::wstring(self) + L"\" --part " + std::to_wstring(i) + (real.empty() ? L"" : L" --real \"" + real.wstring() + L"\"");
            STARTUPINFOW si{sizeof si};
            std::wstring name = desk;
            si.lpDesktop = name.data();
            si.dwFlags = STARTF_USESTDHANDLES;
            si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
            si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
            PROCESS_INFORMATION pi{};
            if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi)) return 1;
            CloseHandle(pi.hThread);
            run.push_back(pi.hProcess);
        }
        int bad = 0;
        for (int i = 0; i < kParts; ++i) {
            DWORD code = 1;
            if (WaitForSingleObject(run[std::size_t(i)], 120000) != WAIT_OBJECT_0) { std::printf("[НЕТ] часть %d зависла\n", i); TerminateProcess(run[std::size_t(i)], 1); }
            else if (GetExitCodeProcess(run[std::size_t(i)], &code); code > 1) std::printf("[НЕТ] часть %d оборвалась, код %08lx\n", i, code);
            bad |= code != 0;
        }
        return bad;
    }
    dir = fs::temp_directory_path() / ("lassubbik-vst-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    wav("live.wav", live(6));
    wav("low.wav", tone(60, 100, .3));
    const NoDust clean;
    if (part != 0) found = scanPlugins({}, {probes}, {}, {}, part == 0 ? 60000 : 3000);
    switch (part) {
    case 0: scanning(); storing(); break;
    case 1: placing(); break;
    case 2: breaking(); orphan(self); break;
    case 90: die(note); break;
    case 3: minute(); break;
    case 4: windows(); break;
    case 5: going(); break;
    case 6: troubles(); break;
    case 7: speed(); break;
    case 8: genuine(); break;
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("Плагины VST3, часть %d: проверок %d, не прошло %d\n", part, total, failed);
    std::fflush(stdout);
    return failed ? 1 : 0;
}
