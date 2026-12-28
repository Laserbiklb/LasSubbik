// Рендер целиком: звук с кадрами в одном файле, обложка, замена прежнего, остановка, сбои и уборка после падения.
//   take_tests [--card]   — без ключа видеокарта не нужна: AV1 и VP9 процессором
#include "take.h"
#include "baker.h"
#include "decor.h"
#include "engine.h"
#include "ff.h"
#include "files.h"
#include "meter.h"
#include "sound.h"
#include "stage.h"
#include "fitmark.h"
#include "compound.h"
#include "still.h"
#include "cuestyle.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <dxgi1_6.h>
#include <fstream>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
namespace fs = std::filesystem;
using Microsoft::WRL::ComPtr;
using namespace core;
using namespace render;

static fs::path dir;
static bool card = false;
static player::Indexes *indexes = nullptr;

static bool ffmpeg(const std::string &args) {
    const std::string line = "\"" LAS_FFMPEG_EXE "\" -hide_banner -loglevel error -y " + args;
    std::wstring w(line.begin(), line.end());
    STARTUPINFOW si{sizeof si};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, w.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, dir.c_str(), &si, &pi)) return false;
    DWORD code = 1;
    if (WaitForSingleObject(pi.hProcess, 60000) == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code); else TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code == 0;
}

static bool device(ComPtr<ID3D11Device> &d, ComPtr<ID3D11DeviceContext> &c) {
    if (card) {                                            // первая настоящая, как у программы
        ComPtr<IDXGIFactory6> f;
        ComPtr<IDXGIAdapter1> a;
        DXGI_ADAPTER_DESC1 x;
        CreateDXGIFactory2(0, IID_PPV_ARGS(&f));
        return f->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&a)) == S_OK && SUCCEEDED(a->GetDesc1(&x)) && player::quietDevice(x.AdapterLuid, d, c);
    }
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &d, nullptr, &c))) return false;
    ComPtr<ID3D11Multithread> m;
    if (SUCCEEDED(c.As(&m))) m->SetMultithreadProtected(TRUE);
    return true;
}

// 60 кадров: вспышка и щелчок — на сороковом
static Project flash() {
    Project p;
    ProjectSettings s = *p.settings();
    s.width = 640; s.height = 360; s.fpsNum = 30; s.fpsDen = 1;
    p.put(s);
    Track t; t.id = {1, 1}; p.put(t);
    Track a; a.id = {1, 2}; a.type = int(TrackType::Audio); a.order = 1; p.put(a);
    const Grid g(p);
    const auto add = [&](std::uint64_t n, const char *file, MediaType type, const Id &track) {
        Media m; m.id = {2, n}; m.type = int(type); m.path = toUtf8(dir / file); p.put(m);
        Clip c; c.id = {3, n}; c.track = track; c.media = m.id; c.length = g.time(60); p.put(c);
    };
    add(1, "flash.mp4", MediaType::Video, t.id);
    add(2, "click.wav", MediaType::Audio, a.id);
    return p;
}
static TakeJob job(const Project &p, const char *name) {
    TakeJob j;
    j.project = p;
    j.setup.quick = true;
    if (!card) { j.setup.codec = RenderCodec::Av1; j.setup.cpu = true; }
    j.span = renderWhole(p);
    j.to = dir / "out" / fromUtf8(name);
    j.temp = dir / "temp";
    j.indexes = indexes;
    j.device = device;
    return j;
}
static bool empty(const fs::path &p) { std::error_code ec; return !fs::exists(p, ec) || fs::is_empty(p, ec); }
static int parts() { int n = 0; for (const auto &f : fs::directory_iterator(dir / "out")) n += f.path().extension() == L".part"; return n; }
static void text(const fs::path &p, const char *s) { std::ofstream(p, std::ios::binary) << s; }
static std::string text(const fs::path &p) { std::string s; readFile(p, s); return s; }

struct Seen { int frames = 0, lit = -1; double click = -1, first = -1, corner = -1; bool sound = false; };
static Seen see(const fs::path &file) {
    Seen r;
    auto x = std::make_shared<FrameIndex>();
    media::Reader reader;
    if (media::indexFile(file, *x) != media::Fail::None || reader.open(file) != media::Fail::None) return r;
    reader.setIndex(x);
    r.frames = x->size();
    const auto light = [](const media::Frame &f, int px, int py) { const AVFrame *v = f.av(); return double(v->data[0][py * v->linesize[0] + px]); };
    for (int i = 0; i < r.frames; ++i) {
        const media::Frame f = reader.read(i).toCpu();
        if (!f) return r;
        if (!i) { r.first = light(f, 320, 180); r.corner = light(f, 20, 180); }
        else if (r.lit < 0 && light(f, 320, 180) > 150) r.lit = i;
    }
    media::Sound s;
    r.sound = !reader.info().audio.empty() && s.open(file) == media::Fail::None;
    if (!r.sound) return r;
    const int n = r.frames * 1600;
    std::vector<float> v(std::size_t(n) * 2);
    s.read(0, v.data(), n);
    float top = .3f;
    for (int i = 0; i < n; ++i) if (std::abs(v[std::size_t(i) * 2]) > top) { top = std::abs(v[std::size_t(i) * 2]); r.click = i / 1600.; }
    return r;
}

static void whole() {
    auto j = job(flash(), "Ролик.mp4");
    int last = 0, steps = 0; bool grows = true; TakeStep step = TakeStep::Sound;
    j.progress = [&](const TakeNow &n) { grows = grows && n.percent >= last && n.step >= step; last = n.percent; step = n.step; ++steps; };
    const TakeResult r = takeAll(j);
    CHECK(r.fail == TakeFail::None && r.file == j.to && r.renamed == Renamed::No && r.sounded && !r.noCover && !r.restarts && r.damaged.empty());
    CHECK(grows && last == 100 && steps >= 60 && r.film.bytes == fs::file_size(j.to) && r.seconds > 0);
    const Seen v = see(j.to);
    CHECK(v.frames == 60 && v.lit == 40 && std::abs(v.click - 40) < .2);
    CHECK(empty(j.temp) && !parts());

    // Прежний файл заменяется только в самом конце
    text(j.to, "прежний");
    j.replace = true;
    bool kept = true;
    j.progress = [&](const TakeNow &n) { if (n.percent < 100) kept = kept && text(j.to) == "прежний"; };
    CHECK(takeAll(j).fail == TakeFail::None && kept && fs::file_size(j.to) > 1000);

    // Без звука в проекте звуковой дорожки нет
    Project p = flash();
    p.erase<Clip>({3, 2});
    const auto quiet = job(p, "Немой.mp4");
    CHECK(!takeAll(quiet).sounded && see(quiet.to).frames == 60 && !see(quiet.to).sound);
}

static void cover() {
    Project p = flash();
    Media m; m.id = {2, 9}; m.type = int(MediaType::Image); m.path = toUtf8(dir / "cover.png"); p.put(m);
    setCover(p, {true, m.id, true});
    auto j = job(p, "Обложка.mp4");
    TakeResult r = takeAll(j);
    Seen v = see(j.to);
    std::printf("  обложка: %d кадров, середина %.0f, край %.0f, вспышка %d, щелчок %.2f\n", v.frames, v.first, v.corner, v.lit, v.click);
    // Квадратная белая картинка в широком кадре: по бокам чёрное; вспышка и щелчок — на кадр позже
    CHECK(r.fail == TakeFail::None && !r.noCover && v.frames == 61 && v.first > 225 && std::abs(v.corner - 16) <= 3 && v.lit == 41 && std::abs(v.click - 41) < .2);
    j = job(p, "Отрезок.mp4");                             // у отрезка обложки нет
    j.span = {Grid(p).time(30), Grid(p).time(60), true};
    r = takeAll(j);
    v = see(j.to);
    CHECK(r.fail == TakeFail::None && !r.noCover && v.frames == 30 && v.lit == 10 && std::abs(v.click - 10) < .2);
    for (const char *path : {"nothing.png", "broken.png"}) {
        m.path = toUtf8(dir / path);
        p.put(m);
        j = job(p, "Без обложки.mp4");
        j.replace = true;
        r = takeAll(j);
        v = see(j.to);
        CHECK(r.fail == TakeFail::None && r.noCover && v.frames == 60 && v.lit == 40 && std::abs(v.click - 40) < .2);
    }
}

static void stopping() {
    for (const TakeStep at : {TakeStep::Sound, TakeStep::Film}) {
        std::stop_source stop;
        auto j = job(flash(), "Стоп.mp4");
        text(j.to, "прежний");
        j.replace = true;
        double asked = 0;
        j.progress = [&](const TakeNow &n) { if (n.step == at && (at == TakeStep::Sound || n.done == 5)) { asked = engine::nowMs(); stop.request_stop(); } };
        const TakeResult r = takeAll(j, stop.get_token());
        const double took = engine::nowMs() - asked;
        std::printf("  остановка: %.0f мс\n", took);
        CHECK(r.fail == TakeFail::Stopped && took < 1000 && text(j.to) == "прежний" && empty(j.temp) && !parts());
    }
}

static void names() {
    const fs::path to = dir / "out" / L"Имя.mp4", part = dir / "out" / L"Имя.mp4.part", second = dir / "out" / L"Имя (2).mp4";
    Renamed why;
    const auto clear = [&] { std::error_code ec; for (const auto &f : {to, part, second}) fs::remove(f, ec); };
    const auto fresh = [&](const char *old) { clear(); text(part, "новый"); if (old) text(to, old); };
    fresh(nullptr);
    CHECK(settle(part, to, false, {}, why) == to && why == Renamed::No && text(to) == "новый");
    fresh("чужой");                                        // появился уже во время рендера
    CHECK(settle(part, to, false, {}, why) == second && why == Renamed::Appeared && text(to) == "чужой" && text(second) == "новый");
    fresh("прежний");
    CHECK(settle(part, to, true, {}, why) == to && why == Renamed::No && text(to) == "новый" && !fs::exists(part));
    fresh("прежний");                                      // открыт в плеере
    HANDLE h = CreateFileW(to.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(settle(part, to, true, {}, why) == second && why == Renamed::Busy);
    CloseHandle(h);
    CHECK(text(to) == "прежний");
    fresh("в проекте");
    CHECK(settle(part, to, true, [&](const fs::path &p) { return p == to; }, why) == second && why == Renamed::Used && text(to) == "в проекте");
    fresh(nullptr);                                        // сам новый файл не отдают
    h = CreateFileW(part.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(settle(part, to, false, {}, why).empty() && text(part) == "новый");
    CloseHandle(h);
    // Чужой .part рядом рендер не трогает
    clear();
    text(part, "чужой");
    CHECK(takeAll(job(flash(), "Имя.mp4")).fail == TakeFail::None && text(part) == "чужой" && see(to).frames == 60);
    clear();
}

static void trouble() {
    // Видеодрайвер перезапустился: один раз сначала, второй — ошибка. Процент назад не идёт
    int calls = 0, last = 0; bool grows = true;
    auto j = job(flash(), "Сбой.mp4");
    j.replace = true;
    j.progress = [&](const TakeNow &n) { grows = grows && n.percent >= last; last = n.percent; };
    const auto sick = [&](FilmFail f, int times) {
        calls = last = 0;
        return [&, f, times](const FilmJob &x, std::stop_token s) {
            if (calls++ >= times) return makeFilm(x, s);
            for (int i = 1; i <= 30; ++i) x.progress(i);
            text(x.to, "недоделано");
            FilmResult r; r.fail = f; return r;
        };
    };
    j.film = sick(FilmFail::Device, 1);
    TakeResult r = takeAll(j);
    CHECK(r.fail == TakeFail::None && r.restarts == 1 && calls == 2 && grows && last == 100 && see(j.to).frames == 60);
    j.film = sick(FilmFail::Device, 9);
    r = takeAll(j);
    CHECK(r.fail == TakeFail::Device && calls == 2 && !parts());
    // Видеокарта не справилась: AV1 умеет процессор, H.264 без ffmpeg.exe — нет
    j.setup.codec = RenderCodec::Av1;
    j.setup.cpu = false;
    j.film = sick(FilmFail::Encoder, 1);
    r = takeAll(j);
    CHECK(r.fail == TakeFail::None && r.cpuInstead && r.restarts == 1 && r.film.encoder == "libsvtav1");
    j.setup.codec = RenderCodec::H264;
    j.film = sick(FilmFail::NoMaker, 9);
    r = takeAll(j);
    CHECK(r.fail == TakeFail::Encoder && r.cpuCould && calls == 1 && !parts());
    // Предложили скачать: отменили рендер, не скачалось, скачалось — сначала и процессором
    int offers = 0;
    std::optional<fs::path> given;
    j.film = sick(FilmFail::NoMaker, 9);
    j.fetch = [&](std::stop_token) { ++offers; return given; };
    r = takeAll(j);
    CHECK(offers == 1 && r.fail == TakeFail::Stopped && calls == 1 && !parts());
    given = fs::path();
    j.film = sick(FilmFail::NoMaker, 9);
    r = takeAll(j);
    CHECK(offers == 2 && r.fail == TakeFail::Encoder && r.cpuCould && calls == 1 && !parts());
    if (fs::exists(LAS_CODER_EXE)) {
        given = LAS_CODER_EXE;
        j.film = sick(FilmFail::NoMaker, 1);
        r = takeAll(j);
        CHECK(offers == 3 && r.fail == TakeFail::None && r.cpuInstead && r.restarts == 1 && r.film.encoder == "libx264" && see(j.to).frames == 60);
    }
    j.fetch = {};
    j.film = sick(FilmFail::Full, 9);
    r = takeAll(j);
    CHECK(r.fail == TakeFail::Full && r.file == j.to && !parts() && fs::exists(j.to) && empty(j.temp));

    // Плагин не загрузился: спрашиваем один раз, до кадров; отказ — остановка
    {
        Project g = flash();
        std::vector<Track> sounding;
        g.each<Track>([&](const Track &t) { if (t.type == int(TrackType::Audio)) sounding.push_back(t); });
        CHECK(!sounding.empty());
        for (Track &t : sounding) { PluginUse u; u.cid = "00000000000000000000000000000001"; u.name = "Нет такого"; addPlugin(t.sounds, u); g.put(t); }
        for (const bool yes : {true, false}) {
            int asks = 0, films = 0;
            j = job(g, yes ? "Согласны.mp4" : "Отказ.mp4");
            j.agree = [&](const std::vector<std::string> &n, std::stop_token) { ++asks; CHECK(n == std::vector<std::string>{"Нет такого"} && !films); return yes; };
            const auto real = j.film;
            j.film = [&](const FilmJob &f, std::stop_token st) { ++films; return real(f, st); };
            r = takeAll(j);
            CHECK(asks == 1 && films == int(yes) && r.fail == (yes ? TakeFail::None : TakeFail::Stopped) && fs::exists(j.to) == yes && !parts());
            CHECK(!yes || r.sound.without == std::vector<std::string>{"Нет такого"});
        }
    }

    // Диска или папки нет
    j = job(flash(), "Нет.mp4");
    j.to = dir / "nowhere" / "x.mp4";
    CHECK(takeAll(j).fail == TakeFail::Disk);
    // Файла не было с самого начала — чёрное и тишина; пропал посреди — ошибка с его именем
    Project p = flash();
    Media m = *p.get<Media>({2, 1}); m.path = toUtf8(dir / "lost.mp4"); p.put(m);
    j = job(p, "Чёрное.mp4");
    CHECK(takeAll(j).fail == TakeFail::None && see(j.to).lit == -1);
    fs::copy_file(dir / "flash.mp4", dir / "lost.mp4");
    j = job(p, "Вынули.mp4");
    j.progress = [&](const TakeNow &n) { if (n.step == TakeStep::Film && !n.done) { std::error_code ec; fs::remove(dir / "lost.mp4", ec); } };
    r = takeAll(j);
    CHECK(r.fail == TakeFail::Source && r.source == m.path && !fs::exists(j.to) && !parts());
    // Испорченное место в файле рендер не останавливает
    std::string s = text(dir / "noise.mp4");
    CHECK(s.size() > 200000);
    if (s.size() > 200000) std::memset(s.data() + s.size() / 2, 0x55, 20000);
    writeFile(dir / "hurt.mp4", s);
    m.path = toUtf8(dir / "hurt.mp4"); p.put(m);
    j = job(p, "Битый.mp4");
    r = takeAll(j);
    std::printf("  испорченных кадров: %d\n", r.damaged.empty() ? 0 : r.damaged[0].second);
    CHECK(r.fail == TakeFail::None && r.damaged.size() == 1 && r.damaged[0].first == m.path && r.damaged[0].second > 0 && r.damaged[0].second < 60 && see(j.to).frames == 60);
}

static void crash() {
    const fs::path temp = dir / "temp", part = dir / "out" / L"Упал.mp4.part", own = dir / "out" / L"Моё.txt", live = dir / "out" / L"Идёт.mp4.part";
    fs::create_directories(temp);
    text(part, "x"); text(own, "x"); text(live, "x"); text(temp / "render-1-1.f32", "x");
    text(temp / "render-1-1.todo", (toUtf8(part) + "\n" + toUtf8(own) + "\n" + toUtf8(temp / "render-1-1.f32") + "\n").c_str());
    text(temp / "render-2-1.todo", (toUtf8(live) + "\n").c_str());
    const HANDLE h = CreateFileW((temp / "render-2-1.todo").c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    sweepTemps(temp);
    CHECK(!fs::exists(part) && fs::exists(own) && !fs::exists(temp / "render-1-1.f32") && !fs::exists(temp / "render-1-1.todo"));
    CHECK(fs::exists(live) && fs::exists(temp / "render-2-1.todo"));       // этот рендер ещё идёт
    CloseHandle(h);
    sweepTemps(temp);
    CHECK(!fs::exists(live) && empty(temp));
    sweepTemps(dir / "nothing");
    // Во время рендера пометка на месте, и чужая уборка его не ломает
    auto j = job(flash(), "Уборка.mp4");
    j.progress = [&](const TakeNow &n) { if (n.done == 5) sweepTemps(temp); };
    CHECK(takeAll(j).fail == TakeFail::None && see(j.to).frames == 60 && empty(temp));
}

// Без пересжатия: сжатые кадры в готовом — те же, что в исходнике
struct Packed { std::vector<std::string> data; std::vector<std::int64_t> pts, dts; };
static Packed packed(const fs::path &file) {
    Packed r;
    media::FormatPtr f;
    if (media::openFile(file, f, nullptr) < 0) return r;
    const int v = av_find_best_stream(f.get(), AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    for (media::PacketPtr p(av_packet_alloc()); av_read_frame(f.get(), p.get()) >= 0; av_packet_unref(p.get()))
        if (p->stream_index == v) { r.data.emplace_back(reinterpret_cast<const char *>(p->data), std::size_t(p->size)); r.pts.push_back(p->pts); r.dts.push_back(p->dts); }
    return r;
}
// Кадр готового ролика — точка в точку кадр исходника
static bool exact(const fs::path &was, int from, const fs::path &now, int count) {
    auto x = std::make_shared<FrameIndex>(), y = std::make_shared<FrameIndex>();
    media::Reader a, b;
    if (media::indexFile(was, *x) != media::Fail::None || media::indexFile(now, *y) != media::Fail::None || a.open(was) != media::Fail::None || b.open(now) != media::Fail::None || y->size() != count) return false;
    a.setIndex(x);
    b.setIndex(y);
    for (int i = 0; i < count; ++i) {
        const media::Frame p = a.read(from + i), q = b.read(i);
        if (!p || !q || q.damaged) return false;
        for (int l = 0; l < 360; ++l) if (std::memcmp(p.av()->data[0] + l * p.av()->linesize[0], q.av()->data[0] + l * q.av()->linesize[0], 640)) { std::printf("  кадр %d не тот\n", i); return false; }
        if (i && std::abs(y->time(i) - y->time(0) - Grid(30, 1).time(i)) > kFlicks / 900) return false;
    }
    return true;
}
static Project plain(const char *file, int in = 0, int frames = 60) {
    Project p = flash();
    Media m = *p.get<Media>({2, 1}); m.path = toUtf8(dir / file); p.put(m);
    Clip c = *p.get<Clip>({3, 1}); c.in = Grid(p).time(in); c.length = Grid(p).time(frames); p.put(c);
    c = *p.get<Clip>({3, 2}); c.length = Grid(p).time(frames); p.put(c);
    return p;
}
static TakeJob copyJob(const Project &p, const char *name, RenderCodec codec = RenderCodec::H264) {
    TakeJob j = job(p, name);
    j.setup = {};
    j.setup.codec = codec;
    j.span = renderWhole(p);
    j.film = [](const FilmJob &, std::stop_token) { FilmResult r; r.fail = FilmFail::Stuck; return r; };        // обычный рендер здесь не нужен
    j.device = [](ComPtr<ID3D11Device> &, ComPtr<ID3D11DeviceContext> &) { return false; };
    return j;
}

// Кадр на точку меньше чётного, как у роликов из некоторых программ: 639 × 359. Полоски по краю быть не должно
static void uneven() {
    CHECK(ffmpeg("-f lavfi -i color=white:s=640x360:r=30 -frames:v 60 -c:v libopenh264 -g 25 -b:v 2M even.mp4"));
    std::string s = text(dir / "even.mp4");
    const std::size_t at = s.find("avc1", s.find("stsd"));
    CHECK(at != std::string::npos && at + 32 < s.size());
    if (at == std::string::npos || at + 32 >= s.size()) return;
    const char size[] = {2, 127, 1, 103};                      // ширина и высота в описании дорожки
    s.replace(at + 28, 4, size, 4);
    std::ofstream(dir / "uneven.mp4", std::ios::binary) << s;
    media::Reader seen;
    CHECK(seen.open(dir / "uneven.mp4") == media::Fail::None && seen.info().width == 639 && seen.info().height == 359);
    Project p = flash();
    Media m = *p.get<Media>({2, 1});
    m.path = toUtf8(dir / "uneven.mp4");
    p.put(m);
    auto j = job(p, "Нечётный.mp4");
    CHECK(takeAll(j).fail == TakeFail::None);
    auto x = std::make_shared<FrameIndex>();
    media::Reader r;
    CHECK(media::indexFile(j.to, *x) == media::Fail::None && r.open(j.to) == media::Fail::None && r.info().width == 640 && r.info().height == 360);
    r.setIndex(x);
    const media::Frame f = r.read(30).toCpu();
    CHECK(bool(f));
    if (!f) return;
    const AVFrame *v = f.av();
    const auto dot = [&](int px, int py) { return int(v->data[0][py * v->linesize[0] + px]); };
    const int mid = dot(320, 180);
    for (const auto &[px, py] : {std::pair{0, 180}, {639, 180}, {320, 0}, {320, 359}, {0, 0}, {639, 359}}) {
        if (std::abs(dot(px, py) - mid) > 3) std::printf("    край %d, %d: %d вместо %d\n", px, py, dot(px, py), mid);
        CHECK(std::abs(dot(px, py) - mid) <= 3);
    }
}

static void original() {
    const std::string tags = " -vf setparams=color_primaries=bt709:color_trc=bt709:colorspace=bt709:range=tv";
    CHECK(ffmpeg("-i flash.mp4 -c copy -bsf:v h264_metadata=colour_primaries=1:transfer_characteristics=1:matrix_coefficients=1:video_full_range_flag=0 plain.mp4"));
    CHECK(ffmpeg("-i plain.mp4 -c copy plain.mkv") && ffmpeg("-i plain.mp4 -c copy plain.ts") && ffmpeg("-i flash.mp4 -c copy -bsf:v h264_metadata=colour_primaries=5:transfer_characteristics=6:matrix_coefficients=5 old.mp4"));
    CHECK(ffmpeg("-display_rotation 90 -i plain.mp4 -c copy turned.mp4"));

    // Целиком, со своим звуком: ни один байт картинки не изменился
    for (const char *from : {"plain.mp4", "plain.mkv", "plain.ts"}) for (const RenderBox box : {RenderBox::Mp4, RenderBox::Mov, RenderBox::Mkv}) {
        auto j = copyJob(plain(from), box == RenderBox::Mp4 ? "Копия.mp4" : box == RenderBox::Mov ? "Копия.mov" : "Копия.mkv");
        j.setup.box = box;
        j.replace = true;
        const TakeResult r = takeAll(j);
        const Seen v = see(j.to);
        const bool good = r.fail == TakeFail::None && r.copied && !r.restarts && v.frames == 60 && v.lit == 40 && std::abs(v.click - 40) < .2 && exact(dir / from, 0, j.to, 60);
        if (!good) std::printf("  %s -> %s: сбой %d, взято %d, %s, кадров %d, вспышка %d, щелчок %.2f\n", from, toUtf8(j.to.filename()).c_str(), int(r.fail), int(r.copied), r.film.detail.c_str(), v.frames, v.lit, v.click);
        CHECK(good);
        if (std::string(from) == "plain.mp4" && box == RenderBox::Mp4) CHECK(packed(j.to).data == packed(dir / from).data);
        CHECK(!parts());
    }
    // Отрезок с опорного кадра (каждый 25-й) — берётся, с соседнего — нет
    auto j = copyJob(plain("plain.mp4"), "Кусок.mp4");
    j.span = {Grid(30, 1).time(25), Grid(30, 1).time(55), true};
    TakeResult r = takeAll(j);
    Seen v = see(j.to);
    CHECK(r.copied && v.frames == 30 && v.lit == 15 && std::abs(v.click - 15) < .2 && exact(dir / "plain.mp4", 25, j.to, 30));
    const auto can = [&](const Project &p, RenderSetup s = {}, RenderSpan span = {}) { return originalOf(p, s, span.part ? span : renderWhole(p), *indexes).has_value(); };
    CHECK(can(plain("plain.mp4")) && can(plain("plain.mp4", 25, 20)) && !can(plain("plain.mp4", 26, 20)) && !can(plain("plain.mp4"), {}, {Grid(30, 1).time(24), Grid(30, 1).time(55), true}));
    const auto size = originalOf(plain("plain.mp4"), {}, renderWhole(plain("plain.mp4")), *indexes);
    double real = 0;
    for (const auto &d : packed(dir / "plain.mp4").data) real += double(d.size());
    std::printf("  прикидка %.0f, на деле %.0f\n", size ? size->bytes : 0, real);
    CHECK(size && size->frames == 60 && size->bytes > real * .8 && size->bytes < real * 1.25);

    // Файл не подходит: другой цвет, поворот, кодек, размер, частота
    RenderSetup s;
    CHECK(!can(plain("old.mp4")) && !can(plain("turned.mp4")) && !can(plain("нет такого.mp4")));
    s.codec = RenderCodec::H265;
    CHECK(!can(plain("plain.mp4"), s));
    s = {}; s.fpsNum = 25;
    CHECK(!can(plain("plain.mp4"), s));
    s = {}; s.size = RenderSize::P720;
    CHECK(!can(plain("plain.mp4"), s));
    { Project p = plain("plain.mp4"); ProjectSettings o = *p.settings(); o.width = 480; p.put(o); CHECK(!can(p)); }

    // Готовое не сошлось — обычный рендер, прежнего куска не остаётся
    int copies = 0, films = 0;
    j = copyJob(plain("plain.mp4"), "Заново.mp4");
    const auto broken = [&](FilmFail f) { return [&, f](const FilmJob &, const Original &, std::stop_token) { ++copies; FilmResult x; x.fail = f; return x; }; };
    j.copy = broken(FilmFail::Encoder);
    j.device = device;
    j.film = [&](const FilmJob &f, std::stop_token) { ++films; text(f.to, "готово"); CHECK(!f.setup.cpu); FilmResult x; x.frames = 60; return x; };
    j.setup.cpu = true;                                    // процессор, а ffmpeg.exe нет: сначала видеокарта
    r = takeAll(j);
    CHECK(r.fail == TakeFail::None && !r.copied && r.cardInstead && r.restarts == 1 && copies == 1 && films == 1);
    j.replace = true;
    j.copy = broken(FilmFail::Full);
    CHECK(takeAll(j).fail == TakeFail::Full && films == 1);
    Original wrong = *size;                                // обманутый исходник ловит проверка готового
    wrong.first = 25;
    wrong.frames = 40;
    FilmJob f;
    f.setup = {}; f.frame = {640, 360, 640, 360}; f.clock = {30, 1, 0, 40}; f.to = dir / "out" / "Обман.mp4";
    CHECK(copyFilm(f, wrong).fail == FilmFail::Encoder && !fs::exists(f.to));
    std::stop_source stop;
    stop.request_stop();
    CHECK(copyFilm(f, *size, stop.get_token()).fail == FilmFail::Stopped && !fs::exists(f.to));

    // Кадры с опережением (B-кадры) есть только у x264 и x265: на ПК, в облаке их нет
    if (!fs::exists(LAS_CODER_EXE)) return;
    const auto x264 = [&](const std::string &args, const char *to) {
        const std::string line = std::string("\"") + LAS_CODER_EXE + "\" -hide_banner -loglevel error -y -i flash.mp4 -an" + tags + " " + args + " " + to;
        std::wstring w(line.begin(), line.end());
        STARTUPINFOW si{sizeof si};
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(nullptr, w.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, dir.c_str(), &si, &pi)) return false;
        DWORD code = 1;
        if (WaitForSingleObject(pi.hProcess, 60000) == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return code == 0;
    };
    CHECK(x264("-c:v libx264 -bf 3 -g 20 -sc_threshold 0 -x264-params open-gop=0:b-adapt=0", "b264.mp4"));
    CHECK(x264("-c:v libx264 -bf 3 -g 20 -sc_threshold 0 -x264-params open-gop=1:b-adapt=0", "open264.mkv"));
    CHECK(x264("-c:v libx265 -tag:v hvc1 -bf 3 -g 20 -x265-params open-gop=1:keyint=20:min-keyint=20:scenecut=0:b-adapt=0:log-level=none", "b265.mp4"));
    CHECK(x264("-c:v libx264 -pix_fmt yuv420p10le", "ten.mp4") && !can(plain("ten.mp4")));
    for (const auto &[file, codec] : {std::pair{"b264.mp4", RenderCodec::H264}, {"open264.mkv", RenderCodec::H264}, {"b265.mp4", RenderCodec::H265}}) {
        int taken = 0, refused = 0;
        for (const auto &[from, count] : {std::pair{0, 60}, {20, 40}, {20, 20}, {0, 41}, {0, 40}, {0, 38}, {0, 39}, {20, 21}}) {
            const Project p = plain(file, from, count);
            j = copyJob(p, "Б.mp4", codec);
            j.replace = true;
            if (!can(p, j.setup)) { ++refused; continue; }
            r = takeAll(j);
            const bool good = r.copied && exact(dir / file, from, j.to, count);
            if (!good) std::printf("  %s с %d, %d кадров: сбой %d, %s\n", file, from, count, int(r.fail), r.film.detail.c_str());
            CHECK(good);
            const Packed out = packed(j.to);
            bool order = !out.dts.empty();
            for (std::size_t i = 0; i < out.dts.size(); ++i) order = order && out.dts[i] <= out.pts[i] && (!i || out.dts[i] > out.dts[i - 1]);
            CHECK(order);
            ++taken;
        }
        std::printf("  %s: взято %d, отказано %d\n", file, taken, refused);
        CHECK(taken >= 3 && refused >= 1);
    }
}

// «Сохранить кадр…»: то же, что попадёт в ролик, в размере проекта
struct Taken { int w = 0, h = 0; std::vector<std::uint32_t> dots; std::uint32_t at(int x, int y) const { return dots[std::size_t(y) * std::size_t(w) + std::size_t(x)]; } };
static Taken taken(const Project &p, std::int64_t frame, bool clear = false) {
    player::Still still(*indexes, []() -> std::optional<LUID> {
        ComPtr<ID3D11Device> d;
        ComPtr<ID3D11DeviceContext> c;
        ComPtr<IDXGIDevice> x;
        ComPtr<IDXGIAdapter> a;
        DXGI_ADAPTER_DESC about{};
        if (!device(d, c) || FAILED(d.As(&x)) || FAILED(x->GetAdapter(&a)) || FAILED(a->GetDesc(&about))) return {};
        return about.AdapterLuid;
    });
    player::Still::Shot s;
    s.project = p;
    s.time = Grid(p).time(frame);
    s.captions = s.mark = s.film = true;
    s.clear = clear;
    std::mutex lock;
    std::condition_variable wake;
    bool ready = false;
    Taken r;
    still.ask(std::move(s), [&](int w, int h, std::vector<std::uint32_t> dots) { std::lock_guard g(lock); r = {w, h, std::move(dots)}; ready = true; wake.notify_all(); });
    std::unique_lock g(lock);
    if (!wake.wait_for(g, std::chrono::seconds(40), [&] { return ready; })) std::printf("  кадр не пришёл\n");
    if (r.w <= 0) std::printf("  кадр не вышел: %d\n", r.h);
    return r;
}
static void frames() {
    const Project p = flash();
    const Taken dark = taken(p, 39), lit = taken(p, 40), end = taken(p, 500);
    CHECK(dark.w == 640 && dark.h == 360 && lit.w == 640 && end.w == 640);
    if (dark.w != 640 || lit.w != 640 || end.w != 640) return;
    const auto light = [](std::uint32_t v) { return int(v >> 8 & 255); };
    std::printf("  до вспышки %d, вспышка %d, конец %d\n", light(dark.at(320, 180)), light(lit.at(320, 180)), light(end.at(320, 180)));
    CHECK(light(lit.at(320, 180)) > 230 && light(dark.at(320, 180)) < 20 && light(end.at(320, 180)) < 20 && lit.at(5, 5) >> 24 == 255);

    // Уменьшенный клип: вокруг пусто. Полупрозрачный — цвет прежний, меняется только прозрачность
    Project q = p;
    Clip c = *q.get<Clip>({3, 1}); c.size = .5; c.opacity = .5; q.put(c);
    const Taken solid = taken(q, 40), clear = taken(q, 40, true);
    CHECK(solid.w == 640 && clear.w == 640);
    if (solid.w != 640 || clear.w != 640) return;
    std::printf("  пусто %08x и %08x, полупрозрачный %08x и %08x\n", solid.at(5, 5), clear.at(5, 5), solid.at(320, 180), clear.at(320, 180));
    CHECK(solid.at(5, 5) == 0xff000000u && clear.at(5, 5) == 0);
    CHECK(solid.at(320, 180) >> 24 == 255 && light(solid.at(320, 180)) < 160);
    CHECK(std::abs(int(clear.at(320, 180) >> 24) - 128) <= 1 && std::abs(light(clear.at(320, 180)) - light(lit.at(320, 180))) <= 2);

    // Надпись и водяной знак — на кадре
    const auto differ = [](const Taken &a, const Taken &b) { int n = 0; for (std::size_t i = 0; i < a.dots.size() && i < b.dots.size(); ++i) n += a.dots[i] != b.dots[i]; return n; };
    q = p;
    Track t; t.id = {1, 3}; t.type = int(TrackType::Subs); t.order = -1; q.put(t);
    Cue u; u.id = {4, 1}; u.track = t.id; u.start = 0; u.end = Grid(q).time(60); u.text = "Привет"; q.put(u);
    CHECK(differ(taken(q, 39), dark) > 200);
    q = p;
    WaterMark m = markOf(q); m.on = true; m.text = "Знак"; setMark(q, m);
    CHECK(differ(taken(q, 39), dark) > 50);
    // Файла нет — чёрное место, как в просмотре, а не ошибка
    q = p;
    Media lost = *q.get<Media>({2, 1}); lost.path = toUtf8(dir / "пропал.mp4"); q.put(lost);
    const Taken none = taken(q, 40);
    CHECK(none.w == 640 && none.at(320, 180) == 0xff000000u);
}

// Добавленный файл ещё ждёт громкости: в ролик она попадает, проект рендер не меняет
static double loudness(const fs::path &file) {
    media::Sound s;
    if (s.open(file) != media::Fail::None) return 0;
    sound::Loudness l(true);
    std::vector<float> v(96000);
    for (int i = 0; i < 2; ++i) { s.read(i * 48000, v.data(), 48000); l.add(v.data(), 48000); }
    return l.whole().value_or(-70);
}
static void fits() {
    const auto put = [](const char *file, bool wait) {
        Project p = flash();
        Media m = *p.get<Media>({2, 2}); m.path = toUtf8(dir / file); m.duration = 2 * kFlicks; p.put(m);
        Clip c = *p.get<Clip>({3, 2}); if (wait) c.fit = {9, 1}; p.put(c);
        return p;
    };
    const auto store = std::make_shared<sound::FitStore>();
    const auto take = [&](const Project &p, const char *name, bool replace = true) { auto j = job(p, name); j.replace = replace; j.fits = store; const TakeResult r = takeAll(j); return std::pair{r, loudness(j.to)}; };
    const auto [a, plain_] = take(put("quiet.wav", false), "Как было.mp4");
    int doing = 0;
    auto j = job(put("quiet.wav", true), "К норме.mp4");
    j.fits = store;
    j.progress = [&](const TakeNow &n) { doing += n.step == TakeStep::Sound && n.sound == sound::Doing::Fit; };
    const TakeResult b = takeAll(j);
    const double now = loudness(j.to);
    std::printf("  было %.1f, стало %.1f LUFS\n", plain_, now);
    CHECK(a.fail == TakeFail::None && a.fitted.empty() && plain_ < -25 && b.fail == TakeFail::None && b.fitted == std::set<Id>{{9, 1}} && b.unfit.empty() && std::abs(now + 14) < .4 && doing == 1);
    // Измеренное помнится; запертая дорожка не меняется
    CHECK(std::abs(take(put("quiet.wav", true), "К норме.mp4").second + 14) < .4 && store->measured() == 1);
    Project locked = put("quiet.wav", true);
    Track t = *locked.get<Track>({1, 2}); t.locked = true; locked.put(t);
    const auto [c, same_] = take(locked, "Заперта.mp4");
    CHECK(c.fitted.empty() && std::abs(same_ - plain_) < .2);
    // Внутри составного — так же, и сам составной в ролике виден и слышен
    {
        const Compounded in = compound(viewOf(put("quiet.wav", true)), {{3, 1}, {3, 2}}, "Составной");
        CHECK(in.clip && in.project.whole && soundsIn(in.project));
        const auto [e, loud] = take(in.project, "Составной.mp4");
        const Seen v = see(e.file);
        CHECK(e.fail == TakeFail::None && e.sounded && e.fitted == std::set<Id>{{9, 1}} && std::abs(loud + 14) < .4 && v.frames == 60 && v.lit == 40);
    }
    // Тишина — ничего не меняется и не жалуется
    const auto [d, none] = take(put("silent.wav", true), "Тишина.mp4");
    CHECK(d.fail == TakeFail::None && d.fitted.empty() && d.unfit.empty() && none <= -69);
    // Остановка посреди измерения; ждущий второй уходит сразу
    std::stop_source stop;
    auto k = job(put("click.wav", true), "Стоп.mp4");
    k.progress = [&](const TakeNow &n) { if (n.sound == sound::Doing::Fit) stop.request_stop(); };
    CHECK(takeAll(k, stop.get_token()).fail == TakeFail::Stopped && !fs::exists(k.to));
    // Двое просят один файл — меряет один
    sound::FitStore both;
    const Media m = *put("quiet.wav", true).get<Media>({2, 2});
    { std::jthread one([&] { both.of(m); }), two([&] { both.of(m); }); }
    CHECK(both.measured() == 1 && std::abs(both.of(m).lufs + 14) < .2);
}

int main(int argc, char **argv) {
    SetConsoleOutputCP(CP_UTF8);
    _putenv_s("SVT_LOG", "1");
    card = argc > 1 && !std::strcmp(argv[1], "--card");
    dir = fs::temp_directory_path() / ("lassubbik-take-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir / "out");
    CHECK(ffmpeg("-f lavfi -i color=black:s=640x360:r=30 -vf \"geq=lum='if(eq(N,40),225,20)':cb=128:cr=128\" -frames:v 60 -c:v libopenh264 -g 25 -b:v 2M flash.mp4"));
    CHECK(ffmpeg("-f lavfi -i testsrc2=s=640x360:r=30 -vf noise=alls=60:allf=t -frames:v 60 -c:v libopenh264 -g 15 -b:v 8M noise.mp4"));
    CHECK(ffmpeg("-f lavfi -i aevalsrc=\"between(n\\,64000\\,64003)*0.9|between(n\\,64000\\,64003)*0.9:s=48000:d=2\" -c:a pcm_f32le click.wav"));
    CHECK(ffmpeg("-f lavfi -i color=white:s=300x300 -frames:v 1 cover.png"));
    CHECK(ffmpeg("-f lavfi -i sine=f=700:r=48000:d=2,volume=-12dB -ac 2 -c:a pcm_f32le quiet.wav") && ffmpeg("-f lavfi -i anullsrc=r=48000:cl=stereo -t 2 -c:a pcm_f32le silent.wav"));
    text(dir / "broken.png", "не картинка");
    {
        player::Indexes shared;
        indexes = &shared;
        const std::pair<const char *, void (*)()> all[] = {{"громкость", fits}, {"кадр", frames}, {"нечётный кадр", uneven}, {"без пересжатия", original}, {"целиком", whole}, {"обложка", cover}, {"остановка", stopping}, {"имя", names}, {"сбои", trouble}, {"уборка", crash}};
        for (const auto &[name, f] : all) { const double t = engine::nowMs(); f(); std::printf("%s: %.1f с\n", name, (engine::nowMs() - t) / 1000); }
        indexes = nullptr;
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("Рендер целиком: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
