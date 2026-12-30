// Надпись на кадре: сверка по точкам с эталонами старой программы. caption_tests <папка> — сохранить пары «старая / новая / разница».
#include "caption.h"
#include "letterlook.h"
#include "captionform.h"
#include "engine.h"
#include "sheet.h"
#include "files.h"
#include <wincodec.h>
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace core;
using Microsoft::WRL::ComPtr;

static int total = 0, failed = 0;
#define CHECK(x) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
#define CHECKF(x, ...) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

struct Shot { int w = 0, h = 0; std::vector<float> dots; float *at(int x, int y) { return &dots[(std::size_t(y) * w + x) * 4]; } };      // умножены на прозрачность
static ComPtr<IWICImagingFactory> wic;
static bool readPng(const std::string &file, Shot &s) {
    ComPtr<IWICBitmapDecoder> d;
    ComPtr<IWICBitmapFrameDecode> f;
    ComPtr<IWICFormatConverter> c;
    if (FAILED(wic->CreateDecoderFromFilename(fromUtf8(file).c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &d)) || FAILED(d->GetFrame(0, &f)) || FAILED(wic->CreateFormatConverter(&c)) ||
        FAILED(c->Initialize(f.Get(), GUID_WICPixelFormat32bppPRGBA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) return false;
    UINT w, h;
    c->GetSize(&w, &h);
    std::vector<BYTE> b(std::size_t(w) * h * 4);
    c->CopyPixels(nullptr, w * 4, UINT(b.size()), b.data());
    s.w = int(w); s.h = int(h);
    s.dots.resize(b.size());
    for (std::size_t i = 0; i < b.size(); ++i) s.dots[i] = b[i] / 255.f;
    return true;
}
static void writePng(const std::string &file, int w, int h, const std::vector<BYTE> &bgr) {
    ComPtr<IWICStream> s;
    ComPtr<IWICBitmapEncoder> e;
    ComPtr<IWICBitmapFrameEncode> f;
    WICPixelFormatGUID p = GUID_WICPixelFormat24bppBGR;
    if (FAILED(wic->CreateStream(&s)) || FAILED(s->InitializeFromFilename(fromUtf8(file).c_str(), GENERIC_WRITE)) || FAILED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &e))) return;
    e->Initialize(s.Get(), WICBitmapEncoderNoCache);
    e->CreateNewFrame(&f, nullptr);
    f->Initialize(nullptr);
    f->SetSize(UINT(w), UINT(h));
    f->SetPixelFormat(&p);
    f->WritePixels(UINT(h), UINT(w * 3), UINT(bgr.size()), const_cast<BYTE *>(bgr.data()));
    f->Commit();
    e->Commit();
}

struct Card { ComPtr<ID3D11Device> device; ComPtr<ID3D11DeviceContext> context; std::unique_ptr<engine::Composer> composer; std::unique_ptr<engine::Captions> captions; };
static Shot drawn(Card &c, const RichText &t, const CueStyle &s, int w = 1920, int h = 1080, int less = 1, const Motion &m = {}) {
    const auto canvas = c.composer->canvas(w / less, h / less, true);
    CHECK(c.captions->draw(canvas, t, s, w, h, m));
    return {canvas.width, canvas.height, c.composer->read(canvas)};
}

static WordLook word(const char *what, const char *value = "") {
    WordLook k;
    const std::string w = what;
    if (w == "color") k.color = value; else if (w == "under") k.under = true; else if (w == "strike") k.strike = true; else if (w == "italic") k.italic = true; else if (w == "bold") k.bold = true;
    else if (w == "face") k.face = value; else if (w == "back") { k.back = value; k.color = "#000000"; }
    return k;
}
static RichText textFor(const std::string &name, const std::string &s) {
    RichText t;
    const auto three = [&](const WordLook &a, const WordLook &b = {}) { t.add("Сначала ", {}); t.add("проверим", a); t.add(" ", {}); t.add("звук", b); return t; };
    if (name == "slovo_cvet") return three(word("color", "#ffd54a"));
    if (name == "slovo_kursiv") return three(word("italic"), word("bold"));
    if (name == "podcherknuto") return three(word("under"));
    if (name == "zacherknuto") return three(word("strike"));
    if (name.starts_with("podcherknuto_")) return three(word("under"), word("strike"));
    if (name == "marker") return three(word("back", "#ffd54a"));
    if (name == "slovo_shrift") return three(word("face", "Comic Sans MS"));
    t.text = s;
    return t;
}
static CueStyle styleFor(const Json &o) {
    CueStyle s;
    const auto num = [&](const char *n, double &v) { v = o[n].toDouble(v); };
    const auto yes = [&](const char *n, bool &v) { v = o[n].toBool(v); };
    const auto str = [&](const char *n, std::string &v) { if (!o[n].isNull()) v = o[n].toString(); };
    str("font", s.face); num("size", s.size); yes("bold", s.bold); yes("italic", s.italic); str("color", s.color); yes("vertical", s.column);
    num("letter_spacing", s.letters); num("line_spacing", s.lines); num("scale_y", s.high); num("scale_x", s.wide);
    yes("outline_on", s.outline.on); num("outline", s.outline.width); str("outline_color", s.outline.color);
    yes("shadow", s.shadow); num("shadow_offset", s.shadowShift); num("shadow_blur", s.shadowBlur);
    str("shadow_color", s.shadowColor);
    if (s.shadowColor.size() == 7) s.shadowColor += "bf";
    yes("box", s.box); str("box_color", s.boxColor); num("box_opacity", s.boxOpacity); num("box_pad", s.boxPad); num("box_radius", s.boxRadius);
    yes("glow", s.glow); str("glow_color", s.glowColor); num("glow_strength", s.glowPower); num("glow_size", s.glowWidth);
    num("rotation", s.turn); num("offset_x", s.side); num("margin", s.offset); num("box_w", s.frameWide); num("box_h", s.frameHigh); num("opacity", s.opacity);
    const auto two = [&](const char *on, const char *to, const char *angle, Gradient &g, const std::string &first, const char *usual) {
        if (!o[on].toBool(false)) return;
        std::string second = usual;
        str(to, second);
        turnOn(g, first, second);
        num(angle, g.angle);
    };
    two("grad_on", "grad_color", "grad_angle", s.gradient, s.color, "#ffd400");
    two("outline_grad_on", "outline_grad_color", "outline_grad_angle", s.outline.gradient, s.outline.color, "#ff3b8a");
    return s;
}

// Вид анимации по прежнему имени
static void animFor(const Json &o, CueStyle &s) {
    static const char *const moves[] = {"none", "fade", "zoom_in", "zoom_out", "spring", "slide_up", "slide_down", "slide_left", "slide_right", "spin", "blur", "type", "letters", "words", "cursor", "drop", "scatter", "shuffle", "neon", "punch",
                                        "wipe", "wipe_left", "wipe_up", "wipe_down", "wipe_mid", "fall", "lift"};
    static const char *const around[] = {"none", "pulse", "shake", "swing", "bounce", "spin", "float", "wave", "jitter", "blink", "glow", "rainbow", "neon", "colors"};
    for (int i = 0; i < 27; ++i) { if (o["anim_in"].toString() == moves[i]) s.in = i; if (o["anim_out"].toString() == moves[i]) s.out = i; }
    for (int i = 0; i < 14; ++i) if (o["anim_loop"].toString() == around[i]) s.loop = i;
}

// Разница на сером фоне, в шагах из 255: средняя по краскам и доля заметно других точек
struct Far { double mean = 0, share = 0; int worst = 0; };
static Far compare(Shot &now, Shot &was, int x0, int y0, const std::string &to, bool cut = false) {
    const int pad = 6, l = std::max(0, x0 - pad), t = std::max(0, y0 - pad), r = std::min(now.w, x0 + was.w + pad), b = std::min(now.h, y0 + was.h + pad);
    Far f;
    double sum = 0;
    long long touched = 0, bad = 0, edge = 0;      // cut — строка среза шторки не в счёт: старая резала по целой точке, здесь край сглажен
    std::vector<BYTE> out(std::size_t(r - l) * (b - t) * 3 * 3);
    for (int y = t; y < b; ++y) { const long long had = bad; for (int x = l; x < r; ++x) {
        const float none[4]{};
        const bool in = x >= x0 && y >= y0 && x < x0 + was.w && y < y0 + was.h;
        const float *p = now.at(x, y), *q = in ? was.at(x - x0, y - y0) : none;
        int most = 0;
        for (int i = 0; i < 3; ++i) {
            const double back = .5, a = p[i] + back * (1 - p[3]), z = q[i] + back * (1 - q[3]);
            const int d = int(std::lround(std::abs(a - z) * 255));
            most = std::max(most, d);
            sum += d;
            const std::size_t w = std::size_t(r - l);
            const auto put = [&](int row, double v) { out[((std::size_t(y - t) + std::size_t(row) * (b - t)) * w + (x - l)) * 3 + std::size_t(2 - i)] = BYTE(std::clamp(v, 0., 255.)); };
            put(0, z * 255); put(1, a * 255); put(2, d * 4.);
        }
        if (p[3] > 0 || q[3] > 0) ++touched;
        bad += most > 24;
        f.worst = std::max(f.worst, most);
    } edge = std::max(edge, bad - had); }
    if (cut) bad -= edge;
    f.mean = sum / 3 / double(std::max(1ll, touched));
    f.share = double(bad) / double(std::max(1ll, touched));
    if (!to.empty()) writePng(to, r - l, (b - t) * 3, out);
    return f;
}

int main(int argc, char **argv) {
    SetConsoleOutputCP(CP_UTF8);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    CHECK(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))));
    const std::string shots = argc > 1 ? argv[1] : "";
    if (!shots.empty()) CreateDirectoryW(fromUtf8(shots).c_str(), nullptr);
    // --warp — рисует процессор, как в облаке: видеокарта свободна
    bool soft = argc > 2 && !std::strcmp(argv[2], "--warp");
    Card c;
    for (const D3D_DRIVER_TYPE k : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) if (!c.device && !(soft && k == D3D_DRIVER_TYPE_HARDWARE)) D3D11CreateDevice(nullptr, k, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &c.device, nullptr, &c.context), soft = k == D3D_DRIVER_TYPE_WARP;
    // В облаке «видеокартой» называется программная от Microsoft: рисует тоже процессор
    if (ComPtr<IDXGIDevice> dx; c.device && SUCCEEDED(c.device.As(&dx))) {
        ComPtr<IDXGIAdapter> card;
        DXGI_ADAPTER_DESC about{};
        if (SUCCEEDED(dx->GetAdapter(&card)) && SUCCEEDED(card->GetDesc(&about)) && about.VendorId == 0x1414) soft = true;
    }
    c.composer = std::make_unique<engine::Composer>(c.device.Get(), c.context.Get());
    const auto fonts = letters::systemFonts();
    c.captions = std::make_unique<engine::Captions>(c.device.Get(), c.context.Get(), fonts);
    std::string bytes;
    Json all;
    CHECK(readFile(fromUtf8(LAS_ETALON "/etalon.json"), bytes) == Error::None && Json::parse(bytes, all));
    int seen = 0;
    for (const auto &[name, k] : all["cases"].object()) {
        const Json &own = k["own"];
        // Чего ещё нет или что решено делать иначе: точечные шрифты, чужие размеры
        if (name.starts_with("tochechny") || name == "slovo_krupno" || name == "ramka_nizkaya" || name == "znaki" || name == "chuzhie_bukvy" || name == "stolbik") continue;
        CueStyle s = styleFor(own);
        Motion m;
        const bool anim = name.starts_with("anim");
        if (anim) {
            animFor(k["style"], s);
            CHECK(animated(s));
            m = motionAt(s, timingOf(s, k["length"].toDouble()), k["at"].toDouble());
            // Старая округляла числа движения — здесь так же, чтобы сверять рисунок, а не округление
            const auto round = [](double &v, double by) { v = std::round(v * by) / by; };
            round(m.scale, 1000); round(m.dx, 10); round(m.dy, 10); round(m.turn, 100); round(m.blur, 100); round(m.open, 10000); round(m.alpha, 100);
            if (m.spell != Spell::Jitter && m.spell != Spell::Colors) round(m.value, 1000);
            if (m.glow >= 0) round(m.glow, 1);
            if (k["place"].isNull()) {                           // у старой в этот миг ещё пусто
                Shot x = drawn(c, textFor(name, k["text"].toString()), s, 1920, 1080, 1, m);
                double sum = 0;
                for (int y = 0; y < x.h; ++y) for (int q = 0; q < x.w; ++q) sum += x.at(q, y)[3];
                CHECKF(sum < 50, "%s: видно %.1f точек", name.c_str(), sum);
                continue;
            }
        }
        if (!fonts->known(s.face)) continue;
        s.wear = own["wear"].toDouble();
        s.wearSeed = int(own["wear_seed"].toInt());
        s.corners = own["warp"];
        if (own["mesh"].isArray()) {                             // этот эталон записан ещё в точках кадра, у нас — доли рамки
            const auto f = letters::lay(textFor(name, k["text"].toString()), s, 1920, 1080, *fonts).frame;
            Json::Array a;
            for (std::size_t i = 0; i < 32; ++i) a.push_back(own["mesh"].array()[i].toDouble() / (i % 2 ? f.bottom - f.top : f.right - f.left));
            s.mesh = a;
        }
        if (s.letters) s.side -= s.letters / 2;                  // старая ставила строку левее на пол-интервала
        Shot was, now = drawn(c, textFor(name, k["text"].toString()), s, 1920, 1080, 1, m);
        if (!readPng(std::string(LAS_ETALON) + "/" + name + ".png", was)) { CHECKF(false, "%s: нет картинки", name.c_str()); continue; }
        const Far f = compare(now, was, int(k["place"].array()[0].toInt()), int(k["place"].array()[1].toInt()), shots.empty() ? "" : shots + "/" + name + ".png", name.find("wipe_up") != name.npos || name.find("wipe_down") != name.npos);
        ++seen;
        std::printf("  %-26s средняя %.2f, заметно других %.2f %%, худшая %d\n", name.c_str(), f.mean, f.share * 100, f.worst);
        // Эмодзи — другой ширины и из новой Windows; у остальных отличия — точность обводки: старая считала её приближённо
        // Наклонное процессор берёт мягче, чем видеокарта: резкость листа сверяется на ней
        const bool leaf = soft && (name == "perspektiva" || name == "setka");
        if (!name.starts_with("emodzi")) CHECKF((f.mean < (leaf ? 4.5 : 2.5) || name.find("wipe") != name.npos) && f.share < (leaf ? .055 : anim ? .03 : .021), "%s: не похоже на эталон", name.c_str());
    }
    CHECK(seen > 120 && c.captions->error() == S_OK && c.composer->error() == S_OK);
    // Готовое берётся из запаса; прозрачность — одним слоем
    const int made = c.captions->made();
    CueStyle s;
    RichText t{"Звук", {}};
    Shot a = drawn(c, t, s);
    s.opacity = 50;
    Shot b = drawn(c, t, s);
    CHECK(c.captions->made() == made + 1);
    double off = 0;
    for (std::size_t i = 0; i < a.dots.size(); ++i) off = std::max(off, double(std::abs(a.dots[i] / 2 - b.dots[i])));
    CHECK(off < .002);
    // ---- эффекты букв
    {
        const RichText big{"НО", {}};
        CueStyle o;
        o.size = 300;
        o.shadow = false;
        o.outline.on = false;
        o.color = "#808080";
        const auto look = [&](const char *name, const CueStyle &x, const RichText &r) {
            Shot q = drawn(c, r, x);
            if (!shots.empty()) {
                std::vector<BYTE> b(std::size_t(q.w) * q.h * 3);
                for (int y = 0; y < q.h; ++y) for (int i = 0; i < q.w; ++i) for (int j = 0; j < 3; ++j) { const float *p = q.at(i, y); b[(std::size_t(y) * q.w + i) * 3 + std::size_t(2 - j)] = BYTE(std::clamp((p[j] + .35f * (1 - p[3])) * 255, 0.f, 255.f)); }
                writePng(shots + "/эффект_" + name + ".png", q.w, q.h, b);
            }
            return q;
        };
        const auto diff = [](Shot &x, Shot &y) { double most = 0; for (std::size_t i = 0; i < x.dots.size(); ++i) most = std::max(most, double(std::abs(x.dots[i] - y.dots[i]))); return most; };
        const auto area = [](Shot &x) { double n = 0; for (std::size_t i = 3; i < x.dots.size(); i += 4) n += x.dots[i]; return n; };
        Shot bare = look("ничего", o, big);
        // Точка в левой ножке «Н»: её края и середина
        int row = -1, from = 0, to = 0;
        for (int y = 0; y < bare.h && row < 0; ++y) for (int x = 0; x < bare.w; ++x) if (bare.at(x, y)[3] > .99f) { row = y + 60; break; }
        while (bare.at(from, row)[3] < .99f) ++from;
        for (to = from; bare.at(to + 1, row)[3] > .99f;) ++to;
        const int mid = (from + to) / 2;
        CHECKF(row > 0 && to - from > 30, "ножка %d…%d, строка %d", from, to, row);
        // Не рисуются при нулях
        for (const auto &off_ : std::vector<std::function<void(CueStyle &)>>{[](CueStyle &x) { x.innerGlow = true; x.innerGlowPower = 0; }, [](CueStyle &x) { x.innerGlow = true; x.innerGlowWidth = 0; }, [](CueStyle &x) { x.innerShadow = true; x.innerShadowShift = x.innerShadowBlur = 0; },
                [](CueStyle &x) { x.bevel = true; x.bevelSize = 0; }, [](CueStyle &x) { x.volume = true; x.volumeDepth = 0; }, [](CueStyle &x) { x.second.on = true; x.second.width = 0; }}) { CueStyle x = o; off_(x); Shot q = drawn(c, big, x); CHECK(diff(q, bare) < 1e-6); }
        // Свечение внутри: край светлее, середина прежняя; форма букв та же
        CueStyle x = o;
        x.innerGlow = true;
        Shot q = look("свечение", x, big);
        CHECKF(q.at(from, row)[0] > .6f && std::abs(q.at(mid, row)[0] - bare.at(mid, row)[0]) < .01f, "свечение: %.3f %.3f", q.at(from, row)[0], q.at(mid, row)[0]);
        CHECK(std::abs(area(q) - area(bare)) < 1);
        // Внутренняя тень — у края, который ближе к свету: слева и сверху; свет справа — справа
        for (const double blur : {0., 5.}) {
            x = o;
            x.innerShadow = true;
            x.innerShadowShift = 10;
            x.innerShadowBlur = blur;
            q = look(blur > 0 ? "тень_внутрь" : "тень_внутрь_чёткая", x, big);
            CHECKF(q.at(from + 2, row)[0] < .3f && q.at(to - 2, row)[0] > .45f, "тень внутрь %.0f: %.3f %.3f", blur, q.at(from + 2, row)[0], q.at(to - 2, row)[0]);
            x.light = 0;
            q = drawn(c, big, x);
            CHECK(q.at(from + 2, row)[0] > .45f && q.at(to - 2, row)[0] < .3f);
        }
        // Выпуклость: к свету светлее, от света темнее, середина ровная
        x = o;
        x.bevel = true;
        x.bevelSize = 12;
        q = look("выпуклость", x, big);
        CHECKF(q.at(from + 5, row)[0] > .55f && q.at(to - 5, row)[0] < .45f && std::abs(q.at(mid, row)[0] - bare.at(mid, row)[0]) < .01f, "выпуклость: %.3f %.3f %.3f", q.at(from + 5, row)[0], q.at(mid, row)[0], q.at(to - 5, row)[0]);
        // Объём: уходит вправо вниз ровно на глубину, буквы сверху целы
        x = o;
        x.volume = true;
        x.volumeDepth = 40;
        x.light = 180;
        q = look("объём_вбок", x, big);
        CHECKF(q.at(to + 30, row)[3] > .99f && q.at(to + 45, row)[3] < .01f && std::abs(q.at(mid, row)[0] - bare.at(mid, row)[0]) < .01f && std::abs(q.at(to + 30, row)[0] - .2f) < .01f, "бок: %.3f %.3f", q.at(to + 30, row)[3], q.at(to + 45, row)[3]);
        // Площадь боков у «Н» от отрезка к отрезку без дыр: край точный
        x.color = "#80808080";                     // сквозь полупрозрачные буквы бока не видны
        q = drawn(c, big, x);
        CHECKF(std::abs(q.at(mid, row)[3] - 128 / 255.f) < .01f, "сквозь буквы: %.3f", q.at(mid, row)[3]);
        // Две обводки: вторая — снаружи первой; без первой — вокруг букв; под полупрозрачной первой её нет
        x = o;
        x.outline = {true, 10, "#ff0000", {}};
        x.second = {true, 10, "#00ff00", {}};
        q = look("две_обводки", x, big);
        CHECK(q.at(from - 5, row)[0] > .99f && q.at(from - 5, row)[1] < .01f && q.at(from - 15, row)[1] > .99f && q.at(from - 15, row)[0] < .01f && q.at(from - 24, row)[3] < .01f);
        x.outline.color = "#ff000080";
        q = drawn(c, big, x);
        CHECKF(q.at(from - 5, row)[1] < .01f && std::abs(q.at(from - 5, row)[3] - 128 / 255.f) < .01f, "под первой: %.3f %.3f", q.at(from - 5, row)[1], q.at(from - 5, row)[3]);
        x.outline.on = false;
        q = drawn(c, big, x);
        CHECK(q.at(from - 5, row)[1] > .99f && q.at(from - 14, row)[3] < .01f);
        // Четыре обводки: каждая вокруг прежней; выключенная места не занимает
        x.outline = {true, 5, "#ff0000", {}};
        x.second = {true, 5, "#00ff00", {}};
        x.rings = {{true, 5, "#0000ff", {}}, {false, 50, "#ffffff", {}}, {true, 5, "#ffff00", {}}};
        q = look("четыре_обводки", x, big);
        CHECK(q.at(from - 3, row)[0] > .99f && q.at(from - 8, row)[1] > .99f && q.at(from - 8, row)[0] < .01f && q.at(from - 13, row)[2] > .99f && q.at(from - 13, row)[1] < .01f && q.at(from - 18, row)[0] > .99f && q.at(from - 18, row)[1] > .99f && q.at(from - 18, row)[2] < .01f && q.at(from - 24, row)[3] < .01f);
        x.rings.clear();
        // У одного слова своя обводка: красная, а у остальных — чёрная; тень — только у строки
        {
            core::Project one;
            core::Cue cue; cue.id = core::Id::make(); cue.text = "НН"; one.put(cue);
            CueStyle line = o;
            line.outline = {true, 10, "#0000ff", {}};
            core::restyleLetters(one, cue.id, 0, 2, line, [](CueStyle &z) { z.outline.color = "#ff0000"; });
            Shot two = drawn(c, core::richOf(*one.get<core::Cue>(cue.id)), line);
            double red = 0, blue = 0, both = 0;
            for (int i = 0; i < two.w; ++i) for (int j = 0; j < two.h; ++j) { const float *w = two.at(i, j); if (w[3] < .9f) continue; red += w[0] > .9f && w[2] < .1f; blue += w[2] > .9f && w[0] < .1f; both += std::abs(w[0] - .5f) < .06f && std::abs(w[2] - .5f) < .06f; }
            CHECKF(red > 200 && blue > 200 && both > 200 && std::abs(red - blue) < .35 * (red + blue), "красных %.0f, синих %.0f, белых %.0f", red, blue, both);
        }
        // Всё вместе, со словом своего цвета, поворотом и перспективой
        x = o;
        x.size = 150;
        x.color = "#ffb020";
        x.outline = {true, 6, "#401000", {}};
        x.second = {true, 5, "#ffffff", {}};
        x.innerGlow = x.innerShadow = x.bevel = x.volume = x.shadow = x.glow = true;
        x.shadowBlur = 20;
        x.volumeDepth = 24;
        x.glowColor = "#21c8e6";
        x.edge = CueStyle::Center;
        x.offset = 0;
        const RichText three = textFor("slovo_cvet", "");
        q = look("всё", x, three);
        x.turn = 12;
        look("всё_поворот", x, three);
        x.turn = 0;
        x.corners = Json::Array{Json(-60.), Json(-40.), Json(80.), Json(50.), Json(120.), Json(60.), Json(-100.), Json(20.)};
        look("всё_перспектива", x, three);
        x.corners = {};
        Mesh bend;
        bend.pull(.5, .5, {0, -.8});
        bend.pull(0, 1, {0, .4});
        x.mesh = bend.json();
        look("всё_сетка", x, three);
        x.mesh = {};
        x.wear = 45;
        look("всё_потёртость", x, three);
        // Изгиб: все формы, плашка, маркер, подчёркивание, эмодзи
        {
            RichText r{"Изгиб 😀 как в\nPhotoshop", {}};
            CueStyle y;
            y.size = 90;
            y.edge = CueStyle::Center;
            y.offset = 0;
            y.outline = {true, 6, "#401000", {}};
            y.color = "#ffb020";
            y.box = true;
            y.boxColor = "#2050a0";
            y.boxOpacity = 60;
            y.boxRadius = 30;
            const char *names[]{"", "дуга", "арка", "выпуклость", "волна", "флаг", "рыбий_глаз", "надувание", "сжатие", "скручивание", "подъём"};
            for (int i = 1; i < kBends; ++i) for (const bool up : {false, true}) {
                y.bend = i;
                y.bendPower = up ? -30 : 40;
                y.bendUpright = up;
                Shot z = look((std::string("изгиб_") + names[i] + (up ? "_верт" : "")).c_str(), y, r);
                CHECKF(area(z) > 20000, "%s: пусто", names[i]);
                // Всё нарисованное — внутри согнутой рамки с полем плашки
                const auto l = letters::lay(r, y, z.w, z.h, *fonts);
                letters::Bounds in = letters::bentFrame(l, y);
                CHECKF(l.emojis.size() == 1 && in.right > in.left, "%s: рамка", names[i]);
                double left = 1e9, right = -1e9;
                for (int yy = 0; yy < z.h; yy += 2) for (int xx = 0; xx < z.w; ++xx) if (z.at(xx, yy)[3] > .02f) { left = std::min(left, double(xx)); right = std::max(right, double(xx)); }
                CHECKF(left > std::max(0., in.left - 90) - 1 && right < std::min(double(z.w), in.right + 90) + 1, "%s: %.0f…%.0f при рамке %.0f…%.0f", names[i], left, right, in.left, in.right);
            }
            // Как сетка той же формы, только края точнее; сила 0 — ровная до точки
            CueStyle plain;
            plain.size = 120;
            plain.edge = CueStyle::Center;
            plain.offset = 0;
            plain.shadow = plain.outline.on = false;
            Shot flat = drawn(c, big, plain);
            plain.bend = 4;
            plain.bendPower = 0;
            Shot zero = drawn(c, big, plain);
            CHECK(diff(flat, zero) == 0);
            for (int i = 1; i < kBends; ++i) {
                plain.bend = i;
                plain.bendPower = 45;
                plain.mesh = {};
                Shot bow = drawn(c, big, plain);
                CueStyle g = plain;
                g.bend = 0;
                g.mesh = letters::bendOf(letters::lay(big, plain, bow.w, bow.h, *fonts), plain).json();
                Shot sheet = drawn(c, big, g);
                const double a1 = area(bow), a2 = area(sheet);
                double off_ = 0;
                for (std::size_t q_ = 3; q_ < bow.dots.size(); q_ += 4) off_ += std::abs(bow.dots[q_] - sheet.dots[q_]);
                CHECKF(std::abs(a1 - a2) < a1 * .02 && off_ < a1 * .06, "%s: площадь %.0f и %.0f, разница %.0f", names[i], a1, a2, off_);
            }
            // Вместе со всеми эффектами, перспективой и шторкой
            y.bend = int(Bend::Arc);
            y.bendPower = 40;
            y.bendUpright = false;
            y.innerGlow = y.innerShadow = y.bevel = y.volume = y.glow = true;
            y.volumeDepth = 14;
            y.wear = 0;
            look("изгиб_все_эффекты", y, r);
            y.corners = Json::Array{Json(-60.), Json(-40.), Json(80.), Json(50.), Json(120.), Json(60.), Json(-100.), Json(20.)};
            look("изгиб_перспектива", y, r);
            y.corners = {};
            y.innerGlow = y.innerShadow = y.bevel = y.volume = y.glow = false;
            Motion one;
            one.open = .5;
            one.from = Enter::WipeMiddle;
            Shot half = drawn(c, r, y, 1920, 1080, 1, one), whole = drawn(c, r, y);
            CHECKF(area(half) > area(whole) * .3 && area(half) < area(whole) * .7, "шторка: %.0f из %.0f", area(half), area(whole));
            CHECK(c.captions->error() == S_OK);
        }
        // Лист почти ровный — картинка почти та же: резкость не теряется
        x = {};
        Shot straight = drawn(c, t, x);
        for (const bool mesh : {false, true}) {
            CueStyle y = x;
            Mesh one;
            one.off[5] = {1e-5, 0};
            if (mesh) y.mesh = one.json(); else y.corners = Json::Array{Json(.01), Json(0.), Json(0.), Json(0.), Json(0.), Json(0.), Json(0.), Json(0.)};
            Shot z = drawn(c, t, y);
            double sum = 0, n = 0, worst = 0;
            for (std::size_t i = 0; i < z.dots.size(); i += 4) if (straight.dots[i + 3] > 0 || z.dots[i + 3] > 0) { const double d = std::abs(z.dots[i] - straight.dots[i]); sum += d; ++n; worst = std::max(worst, d); }
            std::printf("  почти ровный лист (%s): средняя %.2f, худшая %.0f из 255\n", mesh ? "сетка" : "перспектива", sum / n * 255, worst * 255);
            CHECK(sum / n * 255 < 3);
        }
        // Шторка и анимации на листе; за спину не заглядывает
        x.corners = Json::Array{Json(-200.), Json(0.), Json(200.), Json(0.), Json(0.), Json(0.), Json(0.), Json(0.)};
        Motion w;
        w.open = .5;
        w.from = int(Enter::Wipe) ? Enter::Wipe : w.from;
        Shot full_ = drawn(c, t, x), some = drawn(c, t, x, 1920, 1080, 1, w);
        CHECKF(area(some) > area(full_) * .3 && area(some) < area(full_) * .7, "шторка: %.0f из %.0f", area(some), area(full_));
        // Наложения: на сером кадре — по формулам W3C
        const float back = .3f;
        for (int kind = 0; kind < 5; ++kind) {
            CueStyle y = o;
            y.color = "#cc3366";
            y.blend = kind;
            const auto canvas = c.composer->canvas(1920, 1080, true);
            const float grey[4]{back, back, back, 1};
            c.context->ClearRenderTargetView(canvas.target.Get(), grey);
            CHECK(c.captions->draw(canvas, big, y, 1920, 1080));
            Shot z{canvas.width, canvas.height, c.composer->read(canvas)};
            for (int j = 0; j < 3; ++j) {
                const double cs = std::array{204, 51, 102}[std::size_t(j)] / 255., cb = back, d = cb <= .25 ? ((16 * cb - 12) * cb + 4) * cb : std::sqrt(cb);
                const double want = kind == 0 ? cs : kind == 1 ? cs * cb : kind == 2 ? 2 * cb * cs : kind == 3 ? (cs <= .5 ? cb - (1 - 2 * cs) * cb * (1 - cb) : cb + (2 * cs - 1) * (d - cb)) : cb + cs - cb * cs;
                CHECKF(std::abs(z.at(mid, row)[j] - want) < .004 && std::abs(z.at(5, 5)[j] - back) < .004, "наложение %d, краска %d: %.3f вместо %.3f", kind, j, z.at(mid, row)[j], want);
            }
        }
        // Скорость со всем сразу
        x = {};
        x.innerGlow = x.innerShadow = x.bevel = x.volume = x.second.on = true;
        for (const bool mesh : {false, true}) for (const int h : {1080, 2160}) {
            if (mesh) x.mesh = bend.json();
            c.captions->hurry(true);
            c.composer->finish();
            const double t0 = engine::nowMs();
            for (int i = 0; i < 20; ++i) { x.size = 56 + i * .01; c.captions->draw(c.composer->canvas(h * 16 / 9, h, true), {"Сначала проверим звук,\nа потом запишем голос", {}}, x, h * 16 / 9, h, {}, true); }
            c.composer->finish();
            c.captions->hurry(false);
            std::printf("  все эффекты%s, %d: %.2f мс\n", mesh ? " и сетка" : "", h, (engine::nowMs() - t0) / 20);
        }
    }
    // Скорость
    s = {};
    for (const int h : {1080, 2160}) {
        c.composer->finish();
        const double t0 = engine::nowMs();
        for (int i = 0; i < 20; ++i) { s.size = 56 + i * .01; c.captions->draw(c.composer->canvas(h * 16 / 9, h, true), {"Сначала проверим звук,\nа потом запишем голос", {}}, s, h * 16 / 9, h); }
        c.composer->finish();
        std::printf("  новая надпись, %d: %.2f мс\n", h, (engine::nowMs() - t0) / 20);
    }
    // Анимация: каждый кадр новый, а запас готовых цел
    for (const auto &[what, now] : {std::pair{"всплытие", int(Enter::Up)}, {"размытие", int(Enter::Blur)}, {"по буквам", int(Enter::Letters)}, {"шторка", int(Enter::Wipe)}, {"радуга", -int(Around::Rainbow)}})
        for (const int h : {1080, 2160}) {
            s = {};
            (now > 0 ? s.in : s.loop) = std::abs(now);
            const auto canvas = c.composer->canvas(h * 16 / 9, h, true);
            c.composer->finish();
            const double t0 = engine::nowMs();
            for (int i = 0; i < 20; ++i) c.captions->draw(canvas, {"Сначала проверим звук,\nа потом запишем голос", {}}, s, h * 16 / 9, h, motionAt(s, timingOf(s, 3000), i * 18.));
            c.composer->finish();
            std::printf("  %s, %d: %.2f мс на кадр\n", what, h, (engine::nowMs() - t0) / 20);
        }
    s = {};
    const int before = c.captions->made();
    c.captions->draw(c.composer->canvas(3840, 2160, true), t, s, 3840, 2160);
    s.in = int(Enter::Up);
    for (int i = 0; i < 60; ++i) c.captions->draw(c.composer->canvas(3840, 2160, true), t, s, 3840, 2160, motionAt(s, timingOf(s, 3000), i));
    s.in = 0;
    c.captions->draw(c.composer->canvas(3840, 2160, true), t, s, 3840, 2160);
    CHECK(c.captions->made() == before + 61);
    // «Плавно» — только прозрачность: рисуется один раз. Невидимая — вовсе нет
    s.in = int(Enter::Fade);
    const int fade = c.captions->made();
    for (int i = 0; i < 10; ++i) c.captions->draw(c.composer->canvas(3840, 2160, true), t, s, 3840, 2160, motionAt(s, timingOf(s, 3000), i * 20.));
    CHECK(c.captions->made() == fade + 1);
    // Подчёркивание, маркер и эмодзи приходят вместе со своими буквами
    {
        RichText r;
        r.add("Раз ", {});
        r.add("два", word("back", "#ffd54a"));
        r.add(" три 😀", word("under"));
        s = {};
        s.in = int(Enter::Type);
        const auto ink = [&](double k) { Shot x = drawn(c, r, s, 1920, 1080, 1, motionAt(s, {1000, 300, 3000}, k * 1000 - 20)); int right = 0; for (int y = 0; y < x.h; ++y) for (int q = 0; q < x.w; ++q) if (x.at(q, y)[3] > .01f) right = std::max(right, q); return right; };
        const int one = ink(.25), two = ink(.55), e = ink(.85), z = ink(1);
        CHECKF(one < two && two < e && e < z && one > 0, "по буквам: %d %d %d %d", one, two, e, z);
    }
    std::printf("Надписи: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
