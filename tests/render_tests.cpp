// Правила рендера: сочетания, размер и число кадров, пресеты, имя файла, прикидки
#include "beforerender.h"
#include "compound.h"
#include "decor.h"
#include "effect.h"
#include "join.h"
#include "picturecode.h"
#include "richtext.h"
#include "render.h"
#include "untouched.h"
#include <cmath>
#include <cstdio>

using namespace core;
static int total = 0, failed = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
static std::int64_t sec(double s) { return std::int64_t(std::llround(s * double(kFlicks))); }
static RenderCan card() { RenderCan c; c.maker = RenderMaker::Nvenc; c.h264 = {true, false, 4096}; c.h265 = {true, true, 8192}; return c; }
static Project project(int w, int h, std::int64_t num, std::int64_t den, double seconds) {
    Project p;
    ProjectSettings s; s.width = w; s.height = h; s.fpsNum = num; s.fpsDen = den; p.put(s);
    Cue c; c.id = {1, 1}; c.end = Grid(num, den).snap(sec(seconds)); c.text = "а"; p.put(c);
    return p;
}

static void pairs() {
    const RenderCan can = card();
    RenderSetup s;
    CHECK(renderFit(s, can, 1920, 1080) == s && !s.cpu);
    s.box = RenderBox::WebM; s.ten = true;
    RenderSetup f = renderFit(s, can, 1920, 1080);
    CHECK(f.codec == RenderCodec::Vp9 && f.sound == RenderSound::Opus && f.cpu && f.ten);
    s.clear = true; s.codec = RenderCodec::Vp9;
    f = renderFit(s, can, 1920, 1080);
    CHECK(f.clear && !f.ten);                                  // прозрачный VP9 — только 8 бит
    s.box = RenderBox::Mkv;
    f = renderFit(s, can, 1920, 1080);
    CHECK(!f.clear && f.ten && f.codec == RenderCodec::Vp9);
    s.box = RenderBox::Mov; s.codec = RenderCodec::ProRes4444; s.quick = true; s.ten = false;
    f = renderFit(s, can, 1920, 1080);
    CHECK(f.clear && f.ten && f.cpu && !f.quick && f.sound == RenderSound::Aac);
    s = {}; s.ten = true;
    CHECK(!renderFit(s, can, 1920, 1080).ten);                 // у H.264 десяти бит нет
    s.codec = RenderCodec::H265;
    CHECK(renderFit(s, can, 1920, 1080).ten && !renderFit(s, can, 1920, 1080).cpu);
    RenderCan old = can; old.h265.ten = false;
    CHECK(renderGpu(s, old, 1920, 1080) == GpuNo::Ten && renderFit(s, old, 1920, 1080).cpu);
    s = {};
    CHECK(renderGpu(s, can, 5120, 2880) == GpuNo::Size && renderFit(s, can, 5120, 2880).cpu);
    s.codec = RenderCodec::Av1;
    CHECK(renderGpu(s, can, 1920, 1080) == GpuNo::Codec && renderGpu({}, RenderCan{}, 100, 100) == GpuNo::Codec);
    // Каждый формат: любой набор приводится к возможному, второй раз ничего не меняет, запись и чтение без потерь
    for (int b = 0; b < 4; ++b) for (int c = 0; c < 6; ++c) for (int a = 0; a < 3; ++a) for (int bits = 0; bits < 16; ++bits) {
        RenderSetup x;
        x.box = RenderBox(b); x.codec = RenderCodec(c); x.sound = RenderSound(a);
        x.cpu = bits & 1; x.quick = bits & 2; x.ten = bits & 4; x.clear = bits & 8; x.subs = bits & 1;
        const RenderSetup y = renderFit(x, can, 1920, 1080);
        const auto cs = renderCodecs(y.box); const auto as = renderSounds(y.box);
        Json j;
        const bool read = Json::parse(renderJson(y).dump(), j);
        if (!(renderFit(y, can, 1920, 1080) == y && std::count(cs.begin(), cs.end(), y.codec) && std::count(as.begin(), as.end(), y.sound) &&
              (!y.clear || renderCanClear(y.box, y.codec)) && (y.cpu || renderGpu(y, can, 1920, 1080) == GpuNo::Fine) && read && renderSetup(j) == y)) CHECK(false);
    }
    ++total;
    CHECK(renderSetup(Json{}) == RenderSetup{});
}

static void sizes() {
    {                                                      // «Свой…»
        RenderSetup s; s.size = RenderSize::Own; s.ownW = 1000; s.ownH = 1000;
        const RenderFrame f = renderFrame(s, 1920, 1080);
        CHECK(f.w == 1000 && f.h == 1000 && f.picW == 1000 && f.picH == 562 && f.bars());
        Json j; Json::parse(renderJson(s).dump(), j);
        CHECK(renderSetup(j) == s);
        s.ownW = 3; CHECK(renderFit(s, RenderCan{}, 1920, 1080).size == RenderSize::Project);
        std::int64_t n = 0, d = 0;
        renderRate(23.976, n, d); CHECK(n == 24000 && d == 1001);
        renderRate(59.94, n, d); CHECK(n == 60000 && d == 1001);
        renderRate(24, n, d); CHECK(n == 24 && d == 1);
        renderRate(12.5, n, d); CHECK(n == 25 && d == 2);
        renderRate(999, n, d); CHECK(n == 240 && d == 1);
    }
    CHECK(renderFrame(RenderSize::Project, 1919, 1081) == RenderFrame{1918, 1080, 0, 0, 1918, 1080});
    CHECK(renderFrame(RenderSize::P1080, 1080, 1920) == RenderFrame{1080, 1920, 0, 0, 1080, 1920});     // меньшая сторона, а не высота
    CHECK(renderFrame(RenderSize::P720, 1920, 1080) == RenderFrame{1280, 720, 0, 0, 1280, 720});
    CHECK(renderFrame(RenderSize::P2160, 1080, 1080) == RenderFrame{2160, 2160, 0, 0, 2160, 2160});
    const RenderFrame tall = renderFrame(RenderSize::Tall, 1920, 1080);
    CHECK(tall == RenderFrame{1080, 1920, 0, 656, 1080, 608} && tall.bars());      // «Картинка 1080×608»
    CHECK(!renderFrame(RenderSize::Hd, 3840, 2160).bars());
    CHECK(!renderFrame(RenderSize::Hd, 1918, 1080).bars());    // поле меньше 2 точек — на весь кадр
    const RenderFrame square = renderFrame(RenderSize::Hd, 1000, 1000);
    CHECK(square == RenderFrame{1920, 1080, 420, 0, 1080, 1080});
    for (int w = 100; w < 4000; w += 37) for (const RenderSize s : {RenderSize::Hd, RenderSize::Uhd, RenderSize::Tall, RenderSize::P1440, RenderSize::Project}) {
        const RenderFrame f = renderFrame(s, w, 1080);
        if (f.x % 2 || f.y % 2 || f.picW % 2 || f.picH % 2 || f.w % 2 || f.h % 2 || f.x + f.picW > f.w || f.y + f.picH > f.h || f.picW < 2 || f.picH < 2) CHECK(false);
    }
    ++total;
    CHECK(!renderSizeFits(RenderSize::P2160, RenderCodec::H264, 16000, 1000) && renderSizeFits(RenderSize::Project, RenderCodec::H264, 16000, 1000));
}

static void clocks() {
    Project p = project(1920, 1080, 30000, 1001, 84);
    const Grid g(p);
    RenderSetup s;
    RenderClock c = renderClock(p, s, renderWhole(p));
    CHECK(c.frames == g.nearest(projectEnd(p)) && c.num == 30000 && c.time(100) == g.time(100));
    s.fpsNum = 60;
    c = renderClock(p, s, renderWhole(p));
    CHECK(c.frames == std::llround(double(projectEnd(p)) / double(kFlicks) * 60) && c.time(60) == kFlicks);
    CHECK(!renderPart(p));
    ProjectSettings o = *p.settings(); o.rangeIn = g.time(100); o.rangeOut = g.time(400); p.put(o);
    s.fpsNum = 0;
    CHECK(renderPart(p) && renderPart(p)->part && renderClock(p, s, *renderPart(p)).frames == 300 && renderClock(p, s, *renderPart(p)).time(0) == g.time(100));
    o.rangeOut = sec(1000); p.put(o);
    CHECK(renderPart(p)->to == projectEnd(p));
    o.rangeOut = -1; p.put(o);
    CHECK(renderPart(p)->to == projectEnd(p) && renderPart(p)->from == g.time(100));
    o.rangeIn = projectEnd(p) - sec(.05); p.put(o);
    CHECK(!renderPart(p));                                     // короче 0,1 с
    RenderClock one = renderClock(p, s, {0, 1, false});
    CHECK(one.frames == 1);
}

static void presets() {
    const RenderCan can = card();
    const RenderSetup y = renderPreset(BuiltIn::YouTube, can, 1920, 1080), k = renderPreset(BuiltIn::YouTube4K, can, 1920, 1080);
    CHECK(y.size == RenderSize::Hd && y.quality == RenderQuality::High && y.norm == RenderNorm::Net && y.codec == RenderCodec::H264 && !y.cpu && !y.fpsNum);
    CHECK(k.codec == RenderCodec::H265 && k.size == RenderSize::Uhd);
    RenderCan old = can; old.h265.on = false;
    CHECK(renderPreset(BuiltIn::YouTube4K, old, 1920, 1080).codec == RenderCodec::H264);
    CHECK(renderPreset(BuiltIn::Telegram, can, 1920, 1080).size == RenderSize::P720 && renderPreset(BuiltIn::Telegram, can, 640, 360).size == RenderSize::Project);
    CHECK(renderPreset(BuiltIn::Shorts, can, 1920, 1080).size == RenderSize::Tall);
    RenderSetup s = y; s.subs = false;
    CHECK(renderSame(s, y));
    s.quick = true;
    CHECK(!renderSame(s, y));
    CHECK(renderNumber(RenderMaker::Cpu, RenderCodec::H264, RenderQuality::High) == 17 && renderNumber(RenderMaker::Nvenc, RenderCodec::H265, RenderQuality::Small) == 28);
    CHECK(renderNumber(RenderMaker::Amf, RenderCodec::Av1, RenderQuality::Usual) == 124 && renderNumber(RenderMaker::Cpu, RenderCodec::Av1, RenderQuality::Usual) == 30);
}

static void names() {
    CHECK(renderName("  инте:рвью?.mp4 ") == "интервью" && renderName("ролик.MOV") == "ролик" && renderName("a.b") == "a.b");
    CHECK(renderName("...") == "" && renderName(".mp4") == "mp4" && renderName("") == "");
    CHECK(renderName("con") == "con_" && renderName("NUL.mp4") == "NUL_" && renderName("com7") == "com7_" && renderName("com0") == "com0" && renderName("console") == "console" && renderName("aux.x") == "aux_.x");
    CHECK(renderSuffix(RenderBox::WebM) == ".webm");
    std::string s; for (int i = 0; i < 242; ++i) s += "ы";
    CHECK(renderNameFits(s, RenderBox::Mp4) && !renderNameFits(s + "ы", RenderBox::Mp4) && !renderNameFits(s, RenderBox::WebM));
    CHECK(renderPartName("ролик", true) == "ролик_отрезок" && renderPartName("ролик_отрезок", true) == "ролик_отрезок" && renderPartName("ролик_отрезок", false) == "ролик" && renderPartName("ролик", false) == "ролик");
}

static void guesses() {
    Project p = project(1920, 1080, 30, 1, 100);
    RenderJob j;
    j.frame = renderFrame(j.setup.size, 1920, 1080);
    j.clock = renderClock(p, j.setup, renderWhole(p));
    RenderLessons l;
    const double bits = .085 * std::pow(2, 2 / 6.), plain = 1920. * 1080 * 3000 * bits / 8;
    CHECK(std::abs(renderVideoBytes(j) - plain) < 1 && std::abs(renderBytes(j, l) - plain - 4e6) < 1);
    CHECK(!renderTime(j, l).known && std::abs(renderTime(j, l).seconds - (1 + 3000 * 2.0736 * .002)) < 1e-9);
    renderLearnSize(l, j, plain * .5 + 4e6);
    CHECK(std::abs(renderBytes(j, l) - plain * .5 - 4e6) < 1);
    renderLearnSize(l, j, plain + 4e6);
    CHECK(std::abs(renderBytes(j, l) - plain * .8 - 4e6) < 1); // 0,4 × прежнее + 0,6 × новое
    renderLearnSpeed(l, j, 2);
    CHECK(!renderTime(j, l).known);                            // короче 3 с не учит
    renderLearnSpeed(l, j, 21);
    CHECK(renderTime(j, l).known && std::abs(renderTime(j, l).seconds - 21) < 1e-9);
    RenderJob quick = j; quick.setup.quick = true;
    CHECK(!renderTime(quick, l).known && std::abs(renderVideoBytes(quick) / renderVideoBytes(j) - 1.33) < 1e-9);
    RenderJob cpu = j; cpu.setup.cpu = true;
    CHECK(!renderTime(cpu, l).known && renderBytes(cpu, l) > renderBytes(j, l));
    Json text;
    CHECK(Json::parse(l.json().dump(), text) && RenderLessons::read(text).size == l.size && RenderLessons::read(text).speed == l.speed);
    RenderJob pro = j; pro.setup.codec = RenderCodec::ProRes4444;
    CHECK(std::abs(renderVideoBytes(pro) - 330e6 / 8 * 100) < 1);
    const auto size = [](double mega) { return renderShownSize(mega * 1048576); };
    CHECK(size(.2).value == 1 && size(17.4).value == 17 && size(83).value == 85 && !size(83).giga && size(1250).giga && size(1250).value == 1.2 && size(1023).giga);
    const auto time = [](double s) { const ShownTime t = renderShownTime(s); return t.hours * 10000 + t.minutes * 100 + t.seconds; };
    CHECK(time(1) == 5 && time(42) == 40 && time(58) == 100 && time(150) == 300 && time(5400) == 13000 && time(3590) == 10000);
}

static void pace() {
    RenderPace p;
    CHECK(p.percent() == 0 && !p.left());
    p.add(100, 0);
    p.add(100.5, .05);
    CHECK(!p.left());                                          // ещё рано судить
    for (int i = 1; i <= 10; ++i) p.add(100 + i, i * .05);
    CHECK(p.percent() == 50 && p.left() && std::abs(*p.left() - 10) < .01);
    for (int i = 1; i <= 12; ++i) p.add(110 + i, .5 + i * .01);      // стал медленнее: важны последние десять секунд
    CHECK(p.left() && std::abs(*p.left() - 38) < 1);
    p.restart();
    p.add(130, 0);
    CHECK(p.percent() == 62 && !p.left());                     // начался сначала — назад не идёт
    p.add(131, 1);
    CHECK(p.percent() == 99);                                  // сто — только у готового файла
}

// Что нужно ролику: только видимое и слышимое в его отрезке, на любой глубине составных
static void needs() {
    Project p;
    ProjectSettings s; s.width = 1920; s.height = 1080; s.fpsNum = 30; s.fpsDen = 1;
    const auto track = [&](std::uint64_t n, TrackType t, const char *name, double order) { Track x; x.id = {1, n}; x.type = int(t); x.name = name; x.order = order; p.put(x); return x.id; };
    const Id subs = track(1, TrackType::Subs, "Субтитры", 0), pics = track(2, TrackType::Image, "Картинки", 1), film = track(3, TrackType::Video, "Видео", 2),
             voice = track(4, TrackType::Audio, "Голос", 3), music = track(5, TrackType::Audio, "Музыка", 4);
    const auto media = [&](std::uint64_t n, MediaType t, const char *path) { Media m; m.id = {2, n}; m.type = int(t); m.path = path; m.duration = sec(100); p.put(m); return m.id; };
    const Id one = media(1, MediaType::Video, "one.mp4"), two = media(2, MediaType::Video, "two.mp4"), pic = media(3, MediaType::Image, "a.png"), song = media(4, MediaType::Audio, "song.mp3"),
             cube = media(5, MediaType::Cube, "look.cube"), face = media(6, MediaType::Image, "cover.png");
    const auto clip = [&](std::uint64_t n, Id t, Id m, double from, double to) { Clip c; c.id = {3, n}; c.track = t; c.media = m; c.start = sec(from); c.length = sec(to - from); p.put(c); return c; };
    clip(1, film, one, 0, 4);
    Clip second = clip(2, film, two, 4, 8);
    Clip said = clip(3, voice, one, 0, 4);
    clip(4, voice, two, 4, 8);
    clip(5, music, song, 0, 8);
    clip(6, pics, pic, 6, 8);
    Effect look = usualEffect(EffectType::Cube); look.id = 1; look.file = cube.text(); second.effects = {look}; p.put(second);
    const auto plug = [](const char *cid, bool on = true) { SoundEffect e; e.id = 1; e.type = SoundFx::Plugin; e.on = on; PluginUse u; u.cid = cid; u.name = cid; e.plugin = std::make_shared<PluginUse>(u); return e; };
    said.sounds = {plug("reverb")}; p.put(said);
    Track m = *p.get<Track>(music); m.sounds = {plug("echo", false), plug("wide")}; SoundEffect quiet = usualSound(SoundFx::Denoise); quiet.id = 3; m.sounds.push_back(quiet); p.put(m);
    s.sounds = {plug("master")}; p.put(s);
    CueStyle st; st.face = "Montserrat";
    Cue c; c.id = {4, 1}; c.track = subs; c.start = 0; c.end = sec(1); c.text = "раз"; c.style = toJson(st); p.put(c);
    st.face = "Lobster"; c.id = {4, 2}; c.start = sec(5); c.end = sec(6); c.style = toJson(st);
    WordLook w; w.face = "Comfortaa"; c.words = toJson(std::vector<WordSpan>{{0, 2, w}}); p.put(c);
    const auto paths = [](const RenderNeeds &n) { std::set<std::string> r; for (const Media &x : n.files) r.insert(x.path); return r; };
    const auto plugs = [](const RenderNeeds &n) { std::string r; for (const auto &x : n.plugins) r += x.name + "@" + x.track + " "; return r; };
    using Set = std::set<std::string>;

    RenderNeeds n = renderNeeds(p, 0, sec(8), true, true);
    CHECK(paths(n) == Set{"one.mp4", "two.mp4", "a.png", "song.mp3", "look.cube"} && n.files.size() == 5);      // видео и его звук — один файл
    CHECK(n.fonts == Set{"Montserrat", "Lobster", "Comfortaa"});
    CHECK(plugs(n) == "reverb@Голос wide@Музыка master@ " || plugs(n) == "wide@Музыка reverb@Голос master@ ");    // выключенный не нужен
    CHECK(n.deaf == std::vector<std::string>{"Музыка"} && !n.solo && !n.cover);
    // Отрезок
    n = renderNeeds(p, 0, sec(2), true, false);
    CHECK(paths(n) == Set{"one.mp4", "song.mp3"} && n.fonts == Set{"Montserrat"});
    CHECK(renderNeeds(p, 0, sec(2), false, false).fonts.empty());              // субтитры в картинку не идут
    n = renderNeeds(p, sec(4), sec(5), true, false);
    CHECK(paths(n) == Set{"two.mp4", "song.mp3", "look.cube"} && plugs(n).find("reverb") == std::string::npos && n.fonts.empty());
    // Скрытое и выключенное
    Project q = p;
    for (const Id &id : {pics, film, subs}) { Track t = *q.get<Track>(id); t.visible = false; q.put(t); }
    for (const Id &id : {voice, music}) { Track t = *q.get<Track>(id); t.muted = true; q.put(t); }
    n = renderNeeds(q, 0, sec(8), true, false);
    CHECK(n.files.empty() && n.fonts.empty() && n.plugins.empty() && n.deaf.empty());
    q = p;
    { Clip x = *q.get<Clip>({3, 5}); x.off = true; q.put(x); Track t = *q.get<Track>(voice); t.solo = true; q.put(t); }
    n = renderNeeds(q, 0, sec(8), true, false);
    CHECK(!paths(n).contains("song.mp3") && n.solo && plugs(n).find("wide") == std::string::npos);
    // Переход показывает соседа раньше его начала
    q = p;
    { Clip x = *q.get<Clip>({3, 2}); x.in = sec(10); q.put(x); }
    CHECK(setJoin(q, {3, 1}, JoinType{}, sec(1)));
    n = renderNeeds(q, sec(3.6), sec(3.9), true, false);
    CHECK(paths(n).contains("two.mp4") && paths(n).contains("look.cube"));
    CHECK(!paths(renderNeeds(p, sec(3.6), sec(3.9), true, false)).contains("two.mp4"));
    // Обложка и знак
    q = p;
    Cover k; k.on = true; setCover(q, k);
    CHECK(renderNeeds(q, 0, sec(8), true, true).cover && renderNeeds(q, 0, sec(8), true, true).coverPath.empty() && !renderNeeds(q, 0, sec(8), true, false).cover);
    k.media = face; setCover(q, k);
    CHECK(renderNeeds(q, 0, sec(8), true, true).coverPath == "cover.png" && !paths(renderNeeds(q, 0, sec(8), true, true)).contains("cover.png"));
    WaterMark mark = markOf(q); mark.on = true; mark.text = "я"; mark.style.face = "Pacifico"; setMark(q, mark);
    CHECK(renderNeeds(q, 0, sec(1), false, false).fonts == Set{"Pacifico"});
    // Внутри составного — только та часть, что видна снаружи
    const Compounded in = compound(viewOf(p), {{3, 1}, {3, 2}, {3, 3}, {3, 4}, {3, 6}, {4, 1}, {4, 2}}, "Составной");
    CHECK(in.clip);
    if (in.clip) {
        n = renderNeeds(in.project, 0, sec(8), true, false);
        CHECK(paths(n) == Set{"one.mp4", "two.mp4", "a.png", "song.mp3", "look.cube"} && n.fonts == Set{"Montserrat", "Lobster", "Comfortaa"});
        CHECK(plugs(n).find("reverb@") != std::string::npos && plugs(n).find("master@ ") != std::string::npos);
        n = renderNeeds(in.project, 0, sec(2), true, false);
        CHECK(paths(n) == Set{"one.mp4", "song.mp3"} && n.fonts == Set{"Montserrat"});
    }
}

static void same() {
    Project p;
    ProjectSettings s; s.width = 1920; s.height = 1080; s.fpsNum = 30; s.fpsDen = 1; p.put(s);
    Track t; t.id = {1, 1}; p.put(t);
    for (const auto &[n, type] : {std::pair{2, TrackType::Subs}, {3, TrackType::Image}, {4, TrackType::Mask}, {5, TrackType::Drawing}, {6, TrackType::Video}, {7, TrackType::Audio}}) { Track x; x.id = {1, std::uint64_t(n)}; x.type = int(type); x.order = -n; p.put(x); }
    Media m; m.id = {2, 1}; m.path = "a.mp4"; m.duration = sec(20); p.put(m);
    Media pic; pic.id = {2, 2}; pic.type = int(MediaType::Image); pic.path = "a.png"; p.put(pic);
    Clip c; c.id = {3, 1}; c.track = t.id; c.media = m.id; c.length = sec(10); c.in = sec(2); p.put(c);
    const auto ok = [](const Project &x, RenderSetup o = {}) { return untouched(x, o, renderWhole(x)).has_value(); };
    const auto with = [&](auto o) { Project x = p; x.put(o); return ok(x); };
    const auto clip = [&](auto f) { Clip x = c; f(x); return with(x); };
    const auto setup = [&](auto f) { RenderSetup o; f(o); return ok(p, o); };
    const RenderSpan part{sec(3), sec(5), true};
    const auto u = untouched(p, {}, renderWhole(p));
    CHECK(u && u->media.path == "a.mp4" && u->clip->id == c.id && untouched(p, {}, part));

    // Настройки рендера
    CHECK(setup([](RenderSetup &o) { o.codec = RenderCodec::H265; o.quality = RenderQuality::High; o.cpu = o.quick = true; o.norm = RenderNorm(1); }));
    CHECK(!setup([](RenderSetup &o) { o.codec = RenderCodec::Av1; }) && !setup([](RenderSetup &o) { o.quality = RenderQuality::Small; }));
    CHECK(!setup([](RenderSetup &o) { o.ten = true; }) && !setup([](RenderSetup &o) { o.clear = true; }));

    // Сам клип
    CHECK(!clip([](Clip &x) { x.speedNum = 2; }) && !clip([](Clip &x) { x.reversed = true; }) && !clip([](Clip &x) { x.off = true; }));
    CHECK(!clip([](Clip &x) { x.size = 1.1; }) && !clip([](Clip &x) { x.turn = 1; }) && !clip([](Clip &x) { x.x = .1; }) && !clip([](Clip &x) { x.opacity = .9; }) && !clip([](Clip &x) { x.left = .1; }));
    CHECK(!clip([](Clip &x) { x.joinTo = {3, 9}; }) && !clip([](Clip &x) { x.start = sec(1); }));
    Effect e = usualEffect(EffectType(0)); e.id = 1;
    CHECK(!clip([&](Clip &x) { x.effects = {e}; }));
    e.on = false;
    CHECK(clip([&](Clip &x) { x.effects = {e}; }));        // выключенный эффект ничего не меняет
    { Clip x = c; x.media = pic.id; CHECK(!with(x)); }

    // Два клипа: весь ролик — нет, отрезок внутри одного — да, через стык — нет
    Project two = p;
    Clip next = c; next.id = {3, 2}; next.start = sec(10); two.put(next);
    CHECK(!ok(two) && untouched(two, {}, part) && !untouched(two, {}, {sec(9), sec(11), true}));
    Clip into = next; into.joinTo = c.id; two.put(into);
    CHECK(!untouched(two, {}, part));
    // Клип короче отрезка: в конце пусто
    CHECK(!untouched(p, {}, {sec(9), sec(11), true}));

    // Поверх что-то есть: на другой дорожке, а на скрытой и вне отрезка — не мешает
    const auto over = [&](auto o, std::uint64_t track) {
        o.track = {1, track};
        Project x = p, hidden, later;
        x.put(o);
        hidden = x;
        Track y = *x.get<Track>(o.track); y.visible = false; hidden.put(y);
        later = x;
        return !untouched(x, {}, part) && untouched(hidden, {}, part) && untouched(later, {}, {sec(6), sec(8), true}) && !ok(x);
    };
    Clip top = c; top.id = {3, 5}; top.start = sec(4); top.length = sec(1);
    CHECK(over(top, 6));
    top.media = pic.id;
    CHECK(over(top, 3));
    Cue q; q.id = {4, 1}; q.start = sec(4); q.end = sec(5); q.text = "а";
    CHECK(over(q, 2));
    q.track = {1, 2};
    { Project x = p; x.put(q); RenderSetup o; o.subs = false; CHECK(ok(x, o)); }      // надписи в картинку не идут
    q.text.clear();
    CHECK(with(q));
    Mask k; k.id = {5, 1}; k.start = sec(4); k.end = sec(5);
    CHECK(over(k, 4));
    Drawing d; d.id = {6, 1}; d.start = sec(4); d.end = sec(5); d.track = {1, 5};
    CHECK(with(d));                                        // пустой рисунок
    d.strokes = std::make_shared<const Strokes>(Strokes{Stroke{}});
    CHECK(over(d, 5));
    Clip song = c; song.id = {3, 6}; song.track = {1, 7};
    CHECK(with(song));

    // Знак и обложка
    Project x = p;
    WaterMark w = markOf(x); w.on = true; w.text = "Знак"; setMark(x, w);
    CHECK(!ok(x));
    x = p;
    setCover(x, {true, pic.id, true});
    CHECK(!ok(x) && untouched(x, {}, part));
}

// Участки и их коды: код меняется только у того, что задела правка
static void pieces() {
    Project p;
    ProjectSettings o; o.width = 640; o.height = 360; o.fpsNum = 30000; o.fpsDen = 1001; p.put(o);
    const Grid g(p);
    RenderSetup s;
    const auto cut = [&](RenderSpan x, RenderSetup q = {}) { return renderPieces(renderClock(p, q, x), x.part); };
    // Подряд, без дыр, и граница — первый кадр после пяти секунд
    auto l = cut({0, g.time(700), false});
    std::int64_t at = 0;
    for (const auto &x : l) { CHECK(x.from == at && x.count > 0 && x.fits && (!at || (g.time(at) >= std::int64_t(&x - l.data()) * sec(5) && g.time(at - 1) < std::int64_t(&x - l.data()) * sec(5)))); at += x.count; }
    CHECK(at == 700 && l.size() == 5);
    // Отрезок: середина — те же участки, края свои
    const auto m = cut({g.time(100), g.time(400), true});
    CHECK(m.size() == 3 && !m[0].fits && m[1].fits && !m[2].fits && m[1].from + 100 == l[1].from && m[1].count == l[1].count);
    RenderSetup slow; slow.fpsNum = 24;
    CHECK(cut({g.time(101), g.time(400), true}, slow) == (std::vector<RenderPiece>{{0, renderClock(p, slow, {g.time(101), g.time(400), true}).frames, false}}));

    const auto track = [&](std::uint64_t n, TrackType t) { Track x; x.id = {1, n}; x.type = int(t); x.order = double(n); p.put(x); return x.id; };
    const Id film = track(1, TrackType::Video), subs = track(2, TrackType::Subs), voice = track(3, TrackType::Audio);
    for (std::uint64_t n : {1, 2}) { Media x; x.id = {2, n}; x.path = n == 1 ? "a.mp4" : "b.mp4"; x.duration = sec(100); p.put(x); }
    const auto clip = [&](std::uint64_t n, Id t, std::uint64_t f, std::int64_t a, std::int64_t b) { Clip c; c.id = {3, n}; c.track = t; c.media = {2, f}; c.start = g.time(a); c.length = g.time(b) - g.time(a); p.put(c); };
    clip(1, film, 1, 0, 290); clip(2, film, 2, 290, 620); clip(3, voice, 1, 0, 620);      // четыре участка и кусочек, стык внутри второго
    Cue q; q.id = {4, 1}; q.track = subs; q.start = g.time(320); q.end = g.time(400); q.text = "раз"; p.put(q);
    std::string b = "2", font = "1";
    const Stamp files = [&](const std::string &f) { return f == "a.mp4" ? std::string("1") : b; }, faces = [&](const std::string &) { return font; };
    const auto codes = [&](const Project &x, RenderSetup y = {}) {
        const RenderClock c = renderClock(x, y, renderWhole(x));
        std::vector<std::string> r;
        for (const auto &z : renderPieces(c, false)) r.push_back(pieceCode(x, y, c, z.from, z.count, files, faces));
        return r;
    };
    const auto was = codes(p);
    CHECK(was.size() == 5 && was == codes(p) && std::none_of(was.begin(), was.end(), [](const auto &x) { return x.empty(); }));
    // Какие участки изменились: «01000»
    const auto diff = [&](const std::vector<std::string> &now) { std::string r; for (std::size_t i = 0; i < std::max(now.size(), was.size()); ++i) r += i < now.size() && i < was.size() && now[i] == was[i] ? '0' : '1'; return r; };
    const auto with = [&](auto x) { Project y = p; y.put(x); return diff(codes(y)); };
    Cue c = q; c.text = "два"; CHECK(with(c) == "00100");
    c = q; c.words = toJson(std::vector<WordSpan>{{0, 1, [] { WordLook w; w.face = "Lobster"; return w; }()}}); CHECK(with(c) == "00100");
    c = q; c.start = g.time(290); CHECK(with(c) == "01100");
    c = q; c.original = "one"; c.byHand = true; CHECK(with(c) == "00000");     // на картинку не влияет
    Clip k = *p.get<Clip>({3, 2}); k.opacity = .5; CHECK(with(k) == "01111");
    k = *p.get<Clip>({3, 1}); k.effects = {usualEffect(EffectType::Grain)}; CHECK(with(k) == "11000");
    k = *p.get<Clip>({3, 3}); k.volume = .1; CHECK(with(k) == "00000");
    k = *p.get<Clip>({3, 2}); k.length -= g.time(1); CHECK(with(k) == "00001");      // ролик короче на кадр
    Track t = *p.get<Track>(subs); t.visible = false; CHECK(with(t) == "00100");
    t = *p.get<Track>(film); t.visible = false; CHECK(with(t) == "11111");
    t = *p.get<Track>(film); t.name = "Другое"; CHECK(with(t) == "00000");
    font = "2"; CHECK(diff(codes(p)) == "00100"); font = "1";                  // шрифт поменяли
    b = "3"; CHECK(diff(codes(p)) == "01111");
    b = ""; { const auto n = codes(p); CHECK(!n[0].empty() && n[1].empty() && n[4].empty()); } b = "2";      // файл пропал
    RenderSetup y; y.subs = false; CHECK(diff(codes(p, y)) == "00100");
    y = {}; y.clear = true; CHECK(diff(codes(p, y)) == "11111");
    y = {}; y.size = RenderSize::P1080; CHECK(diff(codes(p, y)) == "11111");
    y = {}; y.sound = RenderSound::Opus; y.norm = RenderNorm::Net; CHECK(diff(codes(p, y)) == "00000");
    // Знак на месте от длины ролика не зависит, а ходящий из угла в угол — зависит
    const auto marked = [&](bool corners, bool shorter) { Project z = p; WaterMark w = markOf(z); w.on = true; w.text = "я"; w.corners = corners; setMark(z, w); if (shorter) { Clip e = *z.get<Clip>({3, 2}); e.length -= g.time(1); z.put(e); e = *z.get<Clip>({3, 3}); e.length -= g.time(1); z.put(e); } return codes(z); };
    CHECK(diff(marked(false, false)) == "11111");
    { const auto x = marked(false, false), z = marked(false, true); CHECK(std::equal(x.begin(), x.begin() + 4, z.begin()) && x[4] != z[4]); }
    CHECK(marked(true, false)[2] != marked(false, false)[2]);
    // Отрезок берёт те же участки
    const RenderClock part = renderClock(p, {}, {g.time(100), g.time(500), true}), full = renderClock(p, {}, renderWhole(p));
    const auto in = renderPieces(part, true), all = renderPieces(full, false);
    CHECK(in[1].fits && pieceCode(p, {}, part, in[1].from, in[1].count, files, faces) == was[1] && all[1].count == in[1].count);
    // Пустое место — чёрное, а не пропажа
    Project z = p; z.erase<Clip>({3, 1}); CHECK(diff(codes(z)) == "11000" && !codes(z)[0].empty());
    // Внутри составного: правка надписи внутри меняет только свой участок
    const Compounded boxed = compound(viewOf(p), {{3, 1}, {3, 2}, {4, 1}}, "Составной");
    CHECK(boxed.clip);
    if (boxed.clip) {
        const auto one = codes(boxed.project);
        Project w = wholeOf(boxed.project);
        Cue inner = *w.get<Cue>({4, 1}); inner.text = "три"; w.put(inner);
        const auto two = codes(viewOf(w));
        std::string d; for (std::size_t i = 0; i < one.size(); ++i) d += one[i] == two[i] && !one[i].empty() ? '0' : '1';
        CHECK(d == "00100");
    }
}

int main() {
    pieces();
    same();
    needs();
    pairs();
    sizes();
    clocks();
    presets();
    names();
    guesses();
    pace();
    std::printf("Правила рендера: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
