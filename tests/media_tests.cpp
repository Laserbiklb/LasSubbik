// Чтение видео: ролики делаются тут же, номер кадра закодирован чёрными и белыми столбцами.
//   media_tests [--keep папка [--speed [номер видеокарты]]]
#include "engine.h"
#include "files.h"
#include "reader.h"
#include "subs.h"
extern "C" {
#include <libavutil/frame.h>
#include <libavutil/pixdesc.h>
}
#include <algorithm>
#include <atomic>
#include <thread>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <random>
#include <d3d11.h>
#include <wrl/client.h>

static std::atomic<int> failed = 0, total = 0;
#define CHECK(x) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
#define CHECKF(x, name) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s: %s\n", __FILE__, __LINE__, name, #x); } } while (0)
namespace fs = std::filesystem;
using namespace media;

// Номер кадра: 16 столбцов, младший разряд слева. −1 — картинка смазана
static int number(const Frame &frame) {
    const Frame f = frame.toCpu();
    if (!f) return -1;
    const AVFrame *a = f.av();
    const AVPixFmtDescriptor *p = av_pix_fmt_desc_get(AVPixelFormat(a->format));
    const AVComponentDescriptor &c = p->comp[p->flags & AV_PIX_FMT_FLAG_RGB ? 1 : 0];
    int n = 0;
    for (int i = 0; i < 16; ++i) {
        const int x = i * a->width / 16 + a->width / 32;
        const std::uint8_t *at = a->data[c.plane] + a->linesize[c.plane] * (a->height / 2) + x * c.step + c.offset;
        const int v = ((c.depth > 8 ? at[0] | at[1] << 8 : at[0]) >> c.shift & ((1 << c.depth) - 1)) * 255 / ((1 << c.depth) - 1);
        if (v > 100 && v < 150) return -1;
        if (v >= 150) n |= 1 << i;
    }
    return n;
}

struct Clip {
    const char *file, *args;     // args — после источника картинки
    int frames = 100;
    const char *before = "";     // перед источником
    const char *fps = "30";
    bool nvidia = false;         // делается кодировщиком NVIDIA: в облаке пропускается
};
static const char *kDraw = "geq=lum='if(mod(floor(N/pow(2,floor(X*16/W))),2),225,20)':cb=128:cr=128";
static const Clip clips[] = {
    {"h264.mp4", "-c:v libopenh264 -g 25 -b:v 2M"},
    {"h264.mkv", "-c:v libopenh264 -g 25 -b:v 2M", 100, "", "24000/1001"},
    {"h264.ts", "-c:v libopenh264 -g 25 -b:v 2M"},
    {"h264.flv", "-c:v libopenh264 -g 25 -b:v 2M"},
    {"h264-frag.mp4", "-c:v libopenh264 -g 25 -b:v 2M -movflags frag_keyframe+empty_moov"},
    {"hevc.mp4", "-c:v libkvazaar -kvazaar-params period=32,gop=8,qp=25,cpuid=0 -tag:v hvc1"},
    {"hevc.mkv", "-c:v libkvazaar -kvazaar-params period=32,gop=8,qp=25,cpuid=0", 100, "", "30000/1001"},
    {"vp9.webm", "-c:v libvpx-vp9 -deadline realtime -cpu-used 8 -g 40 -b:v 1M"},
    {"av1-10.mp4", "-pix_fmt yuv420p10le -c:v libsvtav1 -preset 12 -g 48 -crf 35"},
    {"hdr-pq.mkv", "-pix_fmt yuv420p10le -c:v libsvtav1 -preset 12 -g 48 -crf 35 -vf %DRAW%,setparams=range=tv:color_primaries=bt2020:color_trc=smpte2084:colorspace=bt2020nc"},
    {"mpeg2.ts", "-c:v mpeg2video -bf 2 -g 15 -b:v 4M"},
    {"mpeg2.mkv", "-c:v mpeg2video -bf 2 -g 15 -b:v 4M", 100, "", "25"},
    {"mjpeg.avi", "-pix_fmt yuvj420p -c:v mjpeg -q:v 3"},
    {"prores.mov", "-c:v prores_ks -profile:v 3", 60},
    {"prores4444.mov", "-pix_fmt yuva444p10le -c:v prores_ks -profile:v 4444", 40},
    {"alpha.webm", "-pix_fmt yuva420p -c:v libvpx-vp9 -deadline realtime -cpu-used 8 -g 40 -b:v 1M -auto-alt-ref 0", 60},
    {"phone.mp4", "-vf %DRAW%,setpts='PTS+0.4/30/TB*mod(N*7\\,3)' -fps_mode passthrough -enc_time_base 1/90000 -video_track_timescale 90000 -c:v libopenh264 -g 25 -b:v 2M"},
    {"one.png", "-frames:v 1 -update 1", 1},
    {"big.jpg", "-vf %DRAW%,scale=1920:1080:flags=neighbor,noise=alls=20:allf=t -frames:v 1 -update 1 -pix_fmt yuvj420p -q:v 1", 1},
    {"big.png", "-vf %DRAW%,scale=1920:1080:flags=neighbor,noise=alls=20:allf=t -frames:v 1 -update 1 -pix_fmt rgb24", 1},
    {"one.jpg", "-frames:v 1 -update 1 -pix_fmt yuvj444p", 1},
    {"h264-b.mp4", "-c:v h264_nvenc -bf 3 -b_ref_mode middle -g 60 -b:v 3M", 150, "", "30", true},
    {"h264-b.mkv", "-c:v h264_nvenc -bf 3 -g 60 -b:v 3M", 150, "", "60000/1001", true},
    {"hevc-hdr.mov", "-pix_fmt p010le -c:v hevc_nvenc -bf 2 -g 60 -b:v 3M -tag:v hvc1 -vf %DRAW%,setparams=range=tv:color_primaries=bt2020:color_trc=arib-std-b67:colorspace=bt2020nc", 120, "", "30", true},
};

static fs::path dir;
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
static bool make(const Clip &c) {
    std::string a = c.args;
    if (const auto at = a.find("%DRAW%"); at != std::string::npos) a.replace(at, 6, kDraw);
    else a = std::string("-vf ") + kDraw + " " + a;
    if (a.find("-pix_fmt") == std::string::npos) a = "-pix_fmt " + std::string(std::strstr(c.args, "prores") ? "yuv422p10le " : "yuv420p ") + a;
    const bool ok = ffmpeg(std::string(c.before) + " -f lavfi -i color=black:s=320x192:r=" + c.fps + " -frames:v " + std::to_string(c.frames) + " " + a + " " + c.file);
    std::error_code e;
    if (!ok) fs::remove(dir / c.file, e);                  // обрывок не должен сойти за ролик
    return ok;
}
// Независимые дела — по нескольку сразу
template <class F> static void together(std::size_t n, unsigned threads, F f) {
    std::atomic<std::size_t> next = 0;
    std::vector<std::jthread> pool;
    for (unsigned t = 0; t < threads; ++t) pool.emplace_back([&] { for (std::size_t i; (i = next++) < n;) f(i); });
}
static std::shared_ptr<core::FrameIndex> indexOf(const fs::path &p, Fail want = Fail::None) {
    auto x = std::make_shared<core::FrameIndex>();
    const Fail f = indexFile(p, *x);
    CHECKF(f == want, core::toUtf8(p.filename()).c_str());
    return x;
}

static void exact(const Clip &c, ID3D11Device *gpu) {
    const auto x = indexOf(dir / c.file);
    core::FrameIndex slow;                                 // короткий путь через таблицу даёт то же самое
    CHECKF(indexFile(dir / c.file, slow, {}, {}, false) == Fail::None && slow == *x, c.file);
    CHECKF(x->size() == c.frames, c.file);
    if (x->size() != c.frames) { std::printf("      кадров %d вместо %d\n", x->size(), c.frames); return; }
    Reader r;
    CHECKF(r.open(dir / c.file, gpu) == Fail::None, c.file);
    r.setIndex(x);
    int wrong = 0, first = -1;
    const auto look = [&](int i) {
        const Frame f = r.read(i);
        const int n = f ? number(f) : -2;
        if (n != i || f.index != i || f.damaged) { if (!wrong++) { first = i; std::printf("      %s: кадр %d, а пришёл %d%s\n", c.file, i, n, f.damaged ? ", испорчен" : ""); std::printf("      %s\n", r.detail().c_str()); } }
    };
    for (int i = 0; i < c.frames; ++i) look(i);
    CHECKF(!wrong, c.file);
    CHECKF(r.decoded() <= c.frames + 20, c.file);         // подряд — без лишней работы
    std::mt19937 rnd(5);
    for (int i = 0; i < 60; ++i) look(int(rnd() % unsigned(c.frames)));
    for (int i = c.frames - 1; i >= std::max(0, c.frames - 40); --i) look(i);
    look(0);
    look(c.frames - 1);
    CHECKF(!wrong, c.file);
    std::printf("  %-14s %s\n", c.file, r.decoder().c_str());
}

// Яркость точки в долях, 0–255
static int light(const Frame &f, double x, double y, int plane = 0) {
    const Frame c = f.toCpu();
    if (!c) return -1;
    const AVPixFmtDescriptor *p = av_pix_fmt_desc_get(AVPixelFormat(c.av()->format));
    const AVComponentDescriptor &k = p->comp[plane];
    const std::uint8_t *at = c.av()->data[k.plane] + c.av()->linesize[k.plane] * int(y * c.av()->height) + int(x * c.av()->width) * k.step + k.offset;
    return ((k.depth > 8 ? at[0] | at[1] << 8 : at[0]) >> k.shift & ((1 << k.depth) - 1)) * 255 / ((1 << k.depth) - 1);
}
static bool opened(Reader &r, const fs::path &p, ID3D11Device *gpu = nullptr) {
    auto x = std::make_shared<core::FrameIndex>();
    if (r.open(p, gpu) != Fail::None || indexFile(p, *x) != Fail::None) return false;
    r.setIndex(x);
    return true;
}
static void put(const char *name, const std::string &data) { CHECKF(core::writeFile(dir / core::fromUtf8(name), data) == core::Error::None, name); }

static void turned() {
    // Угол белый слева сверху. Что должно быть видно, решает сам ffmpeg.exe: его картинка сверяется с нашей меткой
    struct { const char *how; int turn; bool mirror; } const all[] = {
        {"-display_rotation 90", 270, false}, {"-display_rotation -90", 90, false}, {"-display_rotation 180", 180, false},
        {"-display_hflip", 0, true}, {"-display_rotation 90 -display_hflip", 0, false}};
    CHECK(ffmpeg("-f lavfi -i color=black:s=320x192:r=30 -frames:v 3 -vf geq=lum='if(lt(X,W/2)*lt(Y,H/2),225,if(lt(Y,H/2),120,20))':cb=128:cr=128 -c:v libopenh264 -b:v 2M corner.mp4"));
    together(std::size(all), 3, [&](std::size_t i) {
        const std::string n = "turn" + std::to_string(i);
        CHECKF(ffmpeg(std::string(all[i].how) + " -i corner.mp4 -c copy " + n + ".mp4") && ffmpeg("-i " + n + ".mp4 -frames:v 1 -update 1 " + n + ".png"), all[i].how);
        Reader a, b;
        CHECKF(opened(a, dir / (n + ".mp4")) && opened(b, dir / (n + ".png")), all[i].how);
        const Info &v = a.info();
        const Frame f = a.read(0), g = b.read(0);
        CHECKF(v.showWidth == b.info().width && v.showHeight == b.info().height, all[i].how);
        if (i < 4) CHECKF(v.turn == all[i].turn && v.mirror == all[i].mirror, all[i].how);
        bool same = true;
        for (const double x : {.25, .75}) for (const double y : {.25, .75}) {
            // точка на экране → точка в файле: назад по повороту, потом отражение
            double fx = x, fy = y;
            if (v.turn == 90) { fx = y; fy = 1 - x; } else if (v.turn == 180) { fx = 1 - x; fy = 1 - y; } else if (v.turn == 270) { fx = 1 - y; fy = x; }
            if (v.mirror) fx = 1 - fx;
            same = same && std::abs((light(f, fx, fy) - 16) * 255 / 219 - light(g, x, y)) < 12;
        }
        CHECKF(same, all[i].how);
    });
}

static void looks() {
    // Метки цвета и точек
    const auto info = [](const char *n) { Reader r; CHECKF(r.open(dir / n) == Fail::None, n); return r.info(); };
    Info i = info("hdr-pq.mkv");
    CHECK((i.color == Color{Matrix::Bt2020, Curve::Pq, true, false}) && i.bits == 10 && i.codec == "av1");
    if (fs::exists(dir / "hevc-hdr.mov")) { i = info("hevc-hdr.mov"); CHECK((i.color == Color{Matrix::Bt2020, Curve::Hlg, true, false}) && i.bits == 10); }
    i = info("h264.mkv");
    CHECK(i.color.matrix == Matrix::Bt601 && i.color.curve == Curve::Sdr && i.fpsNum == 24000 && i.fpsDen == 1001 && !i.alpha && !i.still && i.audio.empty());
    CHECK(guessMatrix(1280, 536) == Matrix::Bt709 && guessMatrix(720, 576) == Matrix::Bt601 && guessMatrix(608, 1080) == Matrix::Bt709);
    CHECK(info("mjpeg.avi").color.full && info("one.png").color.matrix == Matrix::Rgb && info("one.png").still && info("one.jpg").still);
    CHECK(info("alpha.webm").alpha && info("prores4444.mov").alpha && !info("prores.mov").alpha);
    CHECK(ffmpeg("-f lavfi -i color=black:s=720x576:r=25 -frames:v 10 -vf setdar=16/9,setfield=tff -c:v mpeg2video -flags +ilme+ildct wide.ts"));
    i = info("wide.ts");
    CHECK(i.width == 720 && i.showWidth == 1024 && i.showHeight == 576);
    Reader r;
    CHECK(opened(r, dir / "wide.ts") && r.read(0) && r.info().interlaced);
    // Прозрачность доходит до кадра: слева видно, справа — нет
    together(3, 3, [&](std::size_t k) {
        const char *how[] = {"-pix_fmt yuva420p -c:v libvpx-vp9 -auto-alt-ref 0 a.webm", "-pix_fmt yuva444p10le -c:v prores_ks -profile:v 4444 a.mov", "-pix_fmt rgba -frames:v 1 -update 1 a.png"};
        const char *name[] = {"a.webm", "a.mov", "a.png"};
        CHECKF(ffmpeg(std::string("-f lavfi -i color=black:s=320x192:r=30 -frames:v 5 -vf format=yuva444p,geq=lum=128:cb=128:cr=128:a='if(lt(X,W/2),255,0)' ") + how[k]), name[k]);
        Reader a;
        CHECKF(opened(a, dir / name[k]), name[k]);
        const Frame f = a.read(0);
        CHECKF(a.info().alpha && light(f, .25, .5, 3) > 250 && light(f, .75, .5, 3) < 5, name[k]);
    });
}

// Субтитры внутри видео: какие дорожки есть и что в них. Ноль — первая картинка, а не начало файла
static void subs() {
    { std::ofstream(dir / "in.srt", std::ios::binary) << "1\n00:00:00,500 --> 00:00:01,250\n<i>Первая</i>\nстрока\n\n2\n00:00:01,500 --> 00:00:01,900\nВторая\n"; }
    { std::ofstream(dir / "in.ass", std::ios::binary) << "[Script Info]\nScriptType: v4.00+\n\n[V4+ Styles]\nFormat: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\nStyle: Default,Arial,20,&H00FFFFFF,&H000000FF,&H00000000,&H00000000,-1,0,0,0,100,100,0,0,1,2,2,2,10,10,10,1\n\n[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\nDialogue: 0,0:00:00.50,0:00:01.25,Default,,0,0,0,,Да, {\\b0}вот\n"; }
    CHECK(ffmpeg("-i h264.mp4 -i in.srt -i in.ass -i in.srt -map 0:v -map 1 -map 2 -map 3 -c:v copy -c:s:0 srt -c:s:1 ass -c:s:2 webvtt -metadata:s:s:0 language=rus -metadata:s:s:1 language=eng -metadata:s:s:1 title=Signs -output_ts_offset 5 subs.mkv"));
    CHECK(ffmpeg("-i h264.mp4 -i in.srt -map 0:v -map 1 -c:v copy -c:s mov_text subs.mp4"));
    Reader r;
    CHECK(opened(r, dir / "subs.mkv") && r.info().subs.size() == 3);
    if (r.info().subs.size() != 3) return;
    const auto s = r.info().subs;
    CHECK(s[0].text && !s[0].ass && s[0].language == "rus" && s[1].ass && s[1].title == "Signs" && s[2].text);
    const auto track = [&](const char *file, int stream) { RawTrack t; double part = 0; CHECKF(readSubs(dir / file, stream, t, {}, [&](double p) { part = p; }) == Fail::None && part > 0.5, file); return core::readTrack(t.cues, t.kind, t.header); };
    const auto almost = [](std::int64_t a, std::int64_t b) { return std::abs(a - b) <= 2; };
    for (const int k : {0, 2}) {
        const auto f = track("subs.mkv", s[std::size_t(k)].stream);
        CHECK(f.cues.size() == 2 && f.cues[0].text.text == "Первая\nстрока" && f.cues[0].text.at(0).italic && almost(f.cues[0].start, 500) && almost(f.cues[0].end, 1250) && almost(f.cues[1].start, 1500));
    }
    const auto a = track("subs.mkv", s[1].stream);
    CHECK(a.cues.size() == 1 && a.cues[0].text.text == "Да, вот" && a.cues[0].text.at(0).bold && !a.cues[0].text.at(a.cues[0].text.text.size() - 1).bold && almost(a.cues[0].start, 500) && almost(a.cues[0].end, 1250));
    Reader m;
    CHECK(opened(m, dir / "subs.mp4") && m.info().subs.size() == 1);
    if (m.info().subs.size() == 1) { const auto f = track("subs.mp4", m.info().subs[0].stream); CHECK(f.cues.size() == 2 && f.cues[0].text.text == "Первая\nстрока" && almost(f.cues[0].start, 500) && almost(f.cues[1].end, 1900)); }
    // Остановили; не та дорожка
    std::stop_source stop;
    stop.request_stop();
    RawTrack t;
    CHECK(readSubs(dir / "subs.mkv", s[0].stream, t, stop.get_token()) == Fail::Stopped && readSubs(dir / "subs.mkv", 0, t, {}) == Fail::NotMedia && readSubs(dir / "нет.mkv", 0, t, {}) == Fail::NotFound);
}

static void times() {
    // Звук позже картинки, две дорожки с языками, начало файла не с нуля
    CHECK(ffmpeg("-i h264.mp4 -itsoffset 0.5 -f lavfi -t 2 -i sine=440 -f lavfi -t 2 -i sine=880 -map 0 -map 1 -map 2 -c:v copy -c:a aac -metadata:s:a:0 language=rus -metadata:s:a:1 language=eng -output_ts_offset 5 sound.mkv"));
    Reader r;
    CHECK(opened(r, dir / "sound.mkv"));
    const Info &i = r.info();
    CHECK(i.audio.size() == 2 && i.audio[0].language == "rus" && i.audio[1].language == "eng" && i.audio[0].rate == 44100 && i.audio[0].channels == 1);
    if (i.audio.size() == 2) CHECK(std::abs(i.audio[0].start - i.audio[1].start - core::kFlicks / 2) < core::kFlicks / 200);
    const auto x = indexOf(dir / "sound.mkv");
    CHECK(x->size() == 100 && std::abs(x->time(0)) < core::kFlicks / 20 && number(r.read(57)) == 57);
    // Крупные файлы: указатель из таблицы — тот же, что из полного чтения, вместе с опорными кадрами
    struct { const char *name, *args; bool nvidia; } const big[] = {
        {"big264.mp4", "-c:v libopenh264 -g 10 -b:v 60M", false}, {"big265.mp4", "-c:v libkvazaar -kvazaar-params period=16,gop=8,qp=15,cpuid=0,preset=ultrafast", false},
        {"bigvp9.mp4", "-c:v libvpx-vp9 -deadline realtime -cpu-used 8 -g 10 -b:v 60M", false}, {"bigav1.mp4", "-c:v libsvtav1 -preset 13 -g 16 -crf 10", false},
        {"bign264.mov", "-c:v h264_nvenc -bf 3 -g 10 -b:v 60M", true}, {"bign265.mp4", "-c:v hevc_nvenc -bf 2 -g 10 -b:v 60M", true}};
    together(std::size(big), 3, [&](std::size_t n) {
        const auto &g = big[n];
        if (g.nvidia && !fs::exists(dir / "h264-b.mp4")) return;
        CHECKF(ffmpeg(std::string("-f lavfi -i testsrc2=s=960x544:r=30 -vf noise=alls=60:allf=t -frames:v 50 -pix_fmt yuv420p ") + g.args + " " + g.name), g.name);
        core::FrameIndex fast, slow;
        CHECKF(indexFile(dir / g.name, fast) == Fail::None && indexFile(dir / g.name, slow, {}, {}, false) == Fail::None, g.name);
        CHECKF(fast == slow && fast.size() == 50 && fast.keys() >= 3 && fs::file_size(dir / g.name) > 1'000'000, g.name);
    });
    // Обрезано без пересжатия: файл хранит лишние кадры в начале, показывать их нельзя
    for (const char *from : {"h264.mp4", "h264-b.mp4"}) {
        if (!fs::exists(dir / from)) continue;
        const std::string cut = std::string("cut-") + from;
        CHECKF(ffmpeg("-ss 1.1 -i " + std::string(from) + " -c copy " + cut), from);
        const auto c = indexOf(dir / cut);
        Reader q;
        CHECKF(opened(q, dir / cut), from);
        const int all = std::strstr(from, "-b") ? 150 : 100;
        CHECKF(c->size() == all - 33 && c->time(0) == 0, from);
        bool good = true;
        for (const int k : {0, 1, 2, 40, 5, c->size() - 1, 0}) good = good && number(q.read(k)) == k + 33;
        CHECKF(good, from);
    }
}

static void broken(ID3D11Device *gpu) {
    std::string s;
    CHECK(core::readFile(dir / "h264.mp4", s) == core::Error::None && s.size() > 5000);
    core::FrameIndex x;
    Reader r;
    CHECK(r.open(dir / "нет такого.mp4") == Fail::NotFound && indexFile(dir / "нет такого.mp4", x) == Fail::NotFound);
    put("пусто.mp4", "");
    put("текст.mp4", "Это не видео, а просто текст. Это не видео, а просто текст.");
    put("чужой.mp4", "#EXTM3U\n#EXT-X-TARGETDURATION:4\n#EXTINF:4,\nh264.ts\n#EXT-X-ENDLIST\n");
    put("обрыв.mp4", s.substr(0, s.size() / 2));           // таблица в конце файла не записалась
    for (const char *n : {"пусто.mp4", "текст.mp4", "чужой.mp4", "обрыв.mp4"}) CHECKF(r.open(dir / core::fromUtf8(n)) == Fail::NotMedia && !r.read(0), n);
    CHECK(ffmpeg("-f lavfi -t 1 -i sine=440 -c:a aac song.m4a") && r.open(dir / "song.m4a") == Fail::NoVideo && r.info().audio.size() == 1);
    // Имя, которое похоже на шаблон, и русские буквы
    fs::copy_file(dir / "h264.mp4", dir / core::fromUtf8("Ролик №1 %d #2.mp4"), fs::copy_options::overwrite_existing);
    CHECK(opened(r, dir / core::fromUtf8("Ролик №1 %d #2.mp4")) && number(r.read(42)) == 42);
    // Файл занят другой программой
    HANDLE h = CreateFileW((dir / "h264.ts").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(r.open(dir / "h264.ts") == Fail::Busy);
    CloseHandle(h);
    // Оборванный TS читается до обрыва
    CHECK(core::readFile(dir / "h264.ts", s) == core::Error::None);
    put("обрыв.ts", s.substr(0, s.size() / 2 + 77));
    CHECK(opened(r, dir / core::fromUtf8("обрыв.ts")) && number(r.read(10)) == 10);
    // Испорчена середина: программа не падает, на каждый номер есть картинка, целые куски — точные
    const char *files[] = {"h264.mp4", "h264.mkv", "h264.ts", "hevc.mp4", "vp9.webm", "av1-10.mp4", "mpeg2.ts", "prores.mov", "alpha.webm", "h264-b.mp4"};
    std::atomic<int> marked = 0;
    together(std::size(files) * 2, 3, [&](std::size_t n) {
        const char *name = files[n / 2];
        ID3D11Device *d = n % 2 ? gpu : nullptr;
        if ((n % 2 && !gpu) || !fs::exists(dir / name)) return;
        std::string b;
        CHECKF(core::readFile(dir / name, b) == core::Error::None, name);
        std::mt19937 rnd(3);
        for (std::size_t i = b.size() * 45 / 100; i < b.size() * 52 / 100; ++i) if (rnd() % 3 == 0) b[i] = char(rnd());
        const std::string bad = "bad" + std::to_string(n) + fs::path(name).extension().string();
        put(bad.c_str(), b);
        Reader q;
        CHECKF(opened(q, dir / bad, d), name);
        const auto y = indexOf(dir / bad);
        int empty = 0, first = 0, tail = 0;
        for (int i = 0; i < y->size(); ++i) {
            const Frame f = q.read(i);
            if (!f) { ++empty; continue; }
            if (f.damaged) ++marked;
            if (i < 20) first += !f.damaged && number(f) == i;
            if (i >= y->size() - 4) tail += !f.damaged && number(f) >= 0;
        }
        CHECKF(empty == 0 && first == 20 && tail == 4, name);
        if (empty || first != 20 || tail != 4) std::printf("      %s, %s: пустых %d, начало %d, конец %d из %d; %s\n", name, d ? "видеокарта" : "процессор", empty, first, tail, y->size(), q.detail().c_str());
        const Frame again = q.read(3);
        CHECKF(again && number(again) == 3, name);
    });
    CHECK(marked > 20);
    std::printf("  испорченных кадров помечено: %d\n", marked.load());
    // Отмена
    std::stop_source stop;
    stop.request_stop();
    CHECK(indexFile(dir / "h264.mkv", x, stop.get_token()) == Fail::Stopped);
    CHECK(opened(r, dir / "h264.mkv") && !r.read(50, stop.get_token()) && number(r.read(50)) == 50 && number(r.read(51)) == 51);
}

static void onCard(ID3D11Device *gpu) {
    // Видеокарта такого не умеет — читает процессор, без ошибки
    CHECK(make({"vp9-444.webm", "-pix_fmt yuv444p -c:v libvpx-vp9 -deadline realtime -cpu-used 8 -b:v 1M", 20}));
    CHECK(make({"small.mp4", "-s 34x34 -c:v libopenh264 -b:v 1M", 10}));
    Reader r;
    CHECK(opened(r, dir / "vp9-444.webm", gpu) && number(r.read(7)) == 7);
    std::printf("  4:4:4 — %s\n", r.decoder().c_str());
    CHECK(opened(r, dir / "small.mp4", gpu) && r.read(3));
    std::printf("  34×34 — %s\n", r.decoder().c_str());
    // Кадр годится шейдеру прямо из памяти декодера
    CHECK(opened(r, dir / "h264.mp4", gpu));
    std::vector<Frame> held;
    for (int i = 0; i < Reader::kHold; ++i) held.push_back(r.read(i * 13));
    bool good = true;
    for (int i = 0; i < Reader::kHold; ++i) good = good && number(held[std::size_t(i)]) == i * 13;
    CHECK(good);
    if (r.onGpu() && held[0].onGpu()) {
        auto *t = reinterpret_cast<ID3D11Texture2D *>(held[0].av()->data[0]);
        D3D11_TEXTURE2D_DESC td;
        t->GetDesc(&td);
        D3D11_SHADER_RESOURCE_VIEW_DESC sd{DXGI_FORMAT_R8_UNORM, D3D11_SRV_DIMENSION_TEXTURE2DARRAY};
        sd.Texture2DArray = {0, 1, UINT(reinterpret_cast<std::intptr_t>(held[0].av()->data[1])), 1};
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> v;
        CHECK(td.Format == DXGI_FORMAT_NV12 && td.BindFlags & D3D11_BIND_SHADER_RESOURCE && SUCCEEDED(gpu->CreateShaderResourceView(t, &sd, &v)));
        // Набрали лишнего — пусто, без падения; отпустили — читается дальше
        bool ended = false;
        for (int i = 0; i < 60 && !ended; ++i) { held.push_back(r.read(i)); ended = !held.back(); }
        held.clear();
        const int a = number(r.read(30)), b = number(r.read(31));
        CHECK(ended && a == 30 && b == 31 && r.onGpu());
        std::printf("  лишнее в запасе: пусто %d, потом %d %d, %s; %s\n", ended, a, b, r.decoder().c_str(), r.detail().c_str());
    }
}

// Скорость: --speed, на ролике NVIDIA
static void speed(ID3D11Device *gpu, bool cpu) {
    struct { const char *name, *args; } const all[] = {
        {"1080p60 H.264", "-f lavfi -i testsrc2=s=1920x1080:r=60 -t 20 -pix_fmt yuv420p -c:v h264_nvenc -bf 3 -g 120 -b:v 30M s1.mp4"},
        {"4K30 H.265 10 бит", "-f lavfi -i testsrc2=s=3840x2160:r=30 -t 20 -pix_fmt p010le -c:v hevc_nvenc -bf 2 -g 60 -b:v 60M -tag:v hvc1 s2.mp4"},
        {"4K30 H.265 в MKV", "-i s2.mp4 -c copy s3.mkv"}};
    int n = 0;
    for (const auto &a : all) {
        ++n;
        const std::string file = "s" + std::to_string(n) + (n == 3 ? ".mkv" : ".mp4");
        if (!fs::exists(dir / file)) CHECKF(ffmpeg(a.args), a.name);
        double t = engine::nowMs();
        const auto x = indexOf(dir / file);
        std::printf("%s, %.0f МБ, кадров %d: указатель %.1f мс", a.name, double(fs::file_size(dir / file)) / 1e6, x->size(), engine::nowMs() - t);
        for (ID3D11Device *d : {gpu, static_cast<ID3D11Device *>(nullptr)}) {
            if (!d && !cpu) continue;
            Reader r;
            t = engine::nowMs();
            CHECKF(r.open(dir / file, d) == Fail::None, a.name);
            r.setIndex(x);
            r.read(0);
            std::printf("\n  %s, запас %d: открыть и первый кадр %.0f мс", r.decoder().c_str(), r.surfaces(), engine::nowMs() - t);
            t = engine::nowMs();
            const int k = std::min(x->size() - 1, 300);
            for (int i = 1; i <= k; ++i) r.read(i);
            std::printf(", подряд %.0f к/с", k * 1000 / (engine::nowMs() - t));
            std::vector<double> jump, back;
            std::mt19937 rnd(1);
            for (int i = 0; i < (d ? 40 : 12); ++i) {
                const int to = int(rnd() % unsigned(x->size() - 1)) + 1;
                t = engine::nowMs(); r.read(to); jump.push_back(engine::nowMs() - t);
                t = engine::nowMs(); r.read(to - 1); back.push_back(engine::nowMs() - t);
            }
            std::sort(jump.begin(), jump.end());
            std::sort(back.begin(), back.end());
            std::printf(", раскодировано на прыжок с шагом %d, прыжок %.0f мс (худший %.0f), шаг назад %.0f мс (худший %.0f)", (r.decoded() - k) / int(jump.size()), jump[jump.size() / 2], jump.back(), back[back.size() / 2], back.back());
        }
        std::printf("\n");
    }
}

int main(int argc, char **argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const bool keep = argc > 2 && !std::strcmp(argv[1], "--keep");
    dir = keep ? fs::path(argv[2]) : fs::temp_directory_path() / ("LasMedia" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);

    using Microsoft::WRL::ComPtr;
    // Все настоящие видеокарты: на ноутбуке это и мощная, и встроенная
    struct Card { ComPtr<ID3D11Device> device; std::wstring name; bool nvidia; };
    std::vector<Card> cards;
    ComPtr<IDXGIFactory6> factory;
    if (SUCCEEDED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)))) {
        ComPtr<IDXGIAdapter1> adapter;
        for (UINT i = 0; factory->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter)) == S_OK; ++i) {
            DXGI_ADAPTER_DESC1 ad{};
            adapter->GetDesc1(&ad);
            ComPtr<ID3D11Device> d;
            if (!(ad.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) &&
                SUCCEEDED(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &d, nullptr, nullptr)))
                cards.push_back({d, ad.Description, ad.VendorId == 0x10DE});
        }
    }
    const ComPtr<ID3D11Device> gpu = cards.empty() ? nullptr : cards[0].device;
    const bool nvidia = std::any_of(cards.begin(), cards.end(), [](const Card &c) { return c.nvidia; });
    if (argc > 3 && !std::strcmp(argv[3], "--speed")) { for (const Card &c : cards) if (argc < 5 || &c - cards.data() == std::atoi(argv[4])) { std::printf("== %ls\n", c.name.c_str()); speed(c.device.Get(), &c == &cards[0]); } return failed ? 1 : 0; }
    std::vector<const Clip *> use;
    for (const Clip &c : clips) if (!c.nvidia || nvidia) use.push_back(&c);
    double t = engine::nowMs();
    together(use.size(), 4, [&](std::size_t i) { CHECKF(fs::exists(dir / use[i]->file) || make(*use[i]), use[i]->file); });
    std::printf("Ролики готовы: %.0f мс\n", engine::nowMs() - t);
    t = engine::nowMs();
    std::printf("Процессор:\n");
    const auto all = [&](ID3D11Device *d, unsigned threads) { together(use.size(), threads, [&](std::size_t i) { if (fs::exists(dir / use[i]->file)) exact(*use[i], d); }); };
    all(nullptr, 3);
    std::printf("  за %.0f мс\n", engine::nowMs() - t);
    t = engine::nowMs();
    for (const Card &c : cards) {
        t = engine::nowMs();
        std::printf("Видеокарта, %ls:\n", c.name.c_str());
        all(c.device.Get(), 3);                                 // три читателя на одном устройстве — как дорожки в просмотре
        std::printf("  за %.0f мс\n", engine::nowMs() - t);
    }
    t = engine::nowMs();
    std::printf("Особые случаи:\n");
    turned();
    looks();
    times();
    subs();
    broken(gpu.Get());
    for (const Card &c : cards) onCard(c.device.Get());
    std::printf("  за %.0f мс\n", engine::nowMs() - t);
    if (!keep) { std::error_code e; fs::remove_all(dir, e); }
    std::printf("Чтение видео: проверок %d, не прошло %d\n", total.load(), failed.load());
    return failed ? 1 : 0;
}
