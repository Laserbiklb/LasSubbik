// Правила рендера: сочетания, размер и число кадров, пресеты, имя файла, прикидки
#include "render.h"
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

int main() {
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
