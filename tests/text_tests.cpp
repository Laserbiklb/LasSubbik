// Раскладка надписей: целые знаки, эмодзи, переносы; на Windows — сверка чисел с эталонами старой программы.
#include "cuefile.h"
#include "cueplace.h"
#include "files.h"
#include "captiondrag.h"
#include "unicode.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace core;

static int total = 0, failed = 0;
#define CHECK(x) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
#define CHECKF(x, ...) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

// Один шрифт из папки программы: раскладка проверяется и там, где шрифтов Windows нет
struct One : letters::Fonts {
    std::optional<letters::FontFile> find(const letters::FontWish &w) override { if (w.family != "Inter") return {}; letters::FontFile f; f.path = std::string(LAS_FONTS) + (w.bold ? "/Inter-Bold.ttf" : "/Inter-Regular.ttf"); f.slanted = w.italic; return f; }
    std::optional<letters::FontFile> fallback(std::u32string_view, const letters::FontWish &) override { return {}; }
};

static void units() {
    const auto list = [](const char *s) { std::string r; const auto u = decode(s); for (const letters::Sign &g : letters::signs(u)) { r += std::to_string(g.to - g.from); if (g.emoji) r += 'e'; r += ' '; } return r; };
    CHECK(list("аб") == "1 1 " && list("и\xCC\x86о") == "2 1 ");
    CHECK(list("👍🏽👩‍🚀🇺🇦") == "2e 3e 2e " && list("❤️❤★") == "2e 1 1 " && list("1️⃣1") == "3e 1 ");
    CHECK(list("🇺🇦🇷") == "2e 1 " && list("👨‍👩‍👧😀") == "5e 1e " && list("한\r\n") == "1 2 ");
    CHECK(letters::splits(U' ') && !letters::splits(0xA0) && letters::splits(U'\t'));
}

static CueStyle inter() { CueStyle s; s.face = "Inter"; return s; }
static std::vector<std::string> rows(const letters::Laid &l) { std::vector<std::string> r; for (const auto &x : l.rows) r.push_back(x.text); return r; }

static void laying() {
    One f;
    CueStyle s = inter();
    letters::Laid l = letters::lay({"Сначала  проверим\tзвук\n\n вот так ", {}}, s, 1920, 1080, f);
    CHECK((rows(l) == std::vector<std::string>{"Сначала проверим звук", "вот так"}) && l.letters.size() == 25 && l.scale == 1);
    CHECK(std::abs(l.frame.bottom - 1020) < 1e-9 && std::abs((l.rows[0].x + l.rows[0].width / 2) - 960) < 1e-9 && std::abs((l.rows[1].x + l.rows[1].width / 2) - 960) < 1e-9);
    CHECK(letters::lay({" \n ", {}}, s, 1920, 1080, f).empty() && letters::lay({"", {}}, s, 1920, 1080, f).empty());
    // Размер — от меньшей стороны: в 4K и в вертикальном кадре та же доля
    const double w = letters::lay({"Звук", {}}, s, 1920, 1080, f).rows[0].width;
    CHECK(std::abs(letters::lay({"Звук", {}}, s, 3840, 2160, f).rows[0].width - 2 * w) < .1 && std::abs(letters::lay({"Звук", {}}, s, 1080, 1920, f).rows[0].width - w) < 1e-9);
    // Край: «Верх» и «Центр»
    placeAt(s, CueStyle::Top);
    CHECK(std::abs(letters::lay({"а\nб", {}}, s, 1920, 1080, f).frame.top - 60) < 1e-9);
    placeAt(s, CueStyle::Center);
    l = letters::lay({"а\nб", {}}, s, 1920, 1080, f);
    CHECK(std::abs(l.frame.top + l.frame.bottom - 1080) < 1e-9);
    // Интервал: после последней буквы его нет; строка остаётся по центру
    s = inter();
    s.letters = 10;
    CHECK(std::abs(letters::lay({"Звук", {}}, s, 1920, 1080, f).rows[0].width - w - 30) < .2);
    // Слово шире строки делится, неразрывный пробел не рвёт
    s = inter();
    s.frameWide = 300;
    l = letters::lay({"Электрификация", {}}, s, 1920, 1080, f);
    std::string all;
    for (const auto &r : l.rows) { all += r.text; CHECK(r.width <= 300); }
    CHECK(l.rows.size() > 1 && all == "Электрификация" && std::abs(l.frame.right - l.frame.left - 300) < 1e-9);
    CHECK(rows(letters::lay({"раз два три", {}}, s, 1920, 1080, f)).size() == 2 && rows(letters::lay({"раз два\xC2\xA0три", {}}, s, 1920, 1080, f))[1] == "два\xC2\xA0три");
    // Своя высота: буквы мельче, пока не влезут
    s.frameHigh = 90;
    l = letters::lay({"Эта длинная реплика не помещается", {}}, s, 1920, 1080, f);
    CHECK(l.px < 56 && l.rows.back().base < 1020 && std::abs(l.frame.bottom - l.frame.top - 90) < 1e-9);
    // «Столбиком»: пробел — пустая строка
    s = inter();
    s.column = true;
    l = letters::lay({"да нет", {}}, s, 1920, 1080, f);
    CHECK(l.rows.size() == 6 && l.rows[2].text.empty() && l.rows[2].width == 0);
    // Оформление слов: куски, пробел между — общий; крупное слово раздвигает строки
    s = inter();
    RichText t;
    WordLook red, big;
    red.color = "#ff0000"; red.under = true;
    big.size = 200;
    t.add("раз", red); t.add(" ", {}); t.add("два", red); t.add(" три\n", {}); t.add("четыре", big);
    l = letters::lay(t, s, 1920, 1080, f);
    CHECK(l.pieces.size() == 3 && l.pieces[0].look == red && l.rows[0].text == "раз два три" && l.rows[1].base - l.rows[0].base > l.lineHigh * 1.5 && l.pieces[2].px == 112);
    CHECK(letters::boundsOf(letters::outlineOf(l, 0)).right <= l.pieces[1].x + 1 && letters::boundsOf(letters::outlineOf(l)).right > l.pieces[1].x);
    // Скорость: перенос большой реплики
    std::string big_;
    for (int i = 0; i < 60; ++i) big_ += "слово" + std::to_string(i) + (i % 7 ? " " : ", ");
    const std::int64_t t0 = nowMs();
    for (int i = 0; i < 20; ++i) letters::lay({big_, {}}, s, 1920, 1080, f);
    std::printf("  60 слов: %.2f мс\n", double(nowMs() - t0) / 20);
}

// Одновременные реплики: верхняя дорожка поднимается над нижней, у «Верх» — опускается
static void stacking() {
    One f;
    Project p;
    CueStyle s = inter();
    { ProjectSettings n = *p.settings(); n.subs = toJson(s); p.put(n); }
    const Id a = addCue(p, 0, "нижняя\nв две строки"), b = addCue(p, 0, "верхняя"), c = addCue(p, 0, "третья");
    const auto shown = [&] { return letters::shownAt(p, letters::cuesAt(p, kFlicks), f); };
    const auto place = [&](const letters::Shown &x) { return letters::lay(x.text, x.style, 1920, 1080, f).frame; };
    auto r = shown();
    CHECK(r.size() == 3 && r[0].cue->id == a && r[1].cue->id == b && r[2].cue->id == c && letters::cuesAt(p, 3 * kFlicks).empty());
    CHECK(r[0].style.offset == 60 && std::abs(place(r[1]).bottom - place(r[0]).top) < 1e-6 && std::abs(place(r[2]).bottom - place(r[1]).top) < 1e-6);
    restyle(p, Level::All, {}, [](CueStyle &x) { placeAt(x, CueStyle::Top); });
    r = shown();
    CHECK(std::abs(place(r[0]).top - 60) < 1e-6 && std::abs(place(r[1]).top - place(r[0]).bottom) < 1e-6 && std::abs(place(r[2]).top - place(r[1]).bottom) < 1e-6);
    restyle(p, Level::All, {}, [](CueStyle &x) { placeAt(x, CueStyle::Center); });
    r = shown();
    CHECK(std::abs(place(r[1]).bottom - place(r[0]).top) < 1e-6);
    // Со своим видом стоит, где поставили; с другим местом — тоже
    restyle(p, Level::Cue, {b}, [](CueStyle &x) { x.italic = true; });
    r = shown();
    CHECK(std::abs(place(r[1]).bottom + place(r[1]).top - 1080) < 1e-6 && place(r[2]).bottom <= place(r[1]).top + 1e-6);
    { Track t = *p.get<Track>(p.get<Cue>(a)->track); t.visible = false; p.put(t); }
    // 30 000 реплик: список готовится раз, спросить — почти даром
    Project big;
    const Id lane = big.get<Cue>(addCue(big, 0, "а"))->track;
    for (int i = 1; i < 30000; ++i) { Cue q; q.id = {9, std::uint64_t(i)}; q.track = lane; q.start = i * 3 * kFlicks; q.end = q.start + 2 * kFlicks; q.text = "б"; big.put(q); }
    const letters::CueTimes times(big);
    int seen = 0;
    const std::int64_t t0 = nowMs();
    for (int i = 0; i < 100000; ++i) seen += int(times.at(std::int64_t(i % 30000) * 3 * kFlicks + kFlicks).size());
    CHECK(seen == 100000 && nowMs() - t0 < 1000);
    CHECK(shown().size() == 2 && !letters::codeOf(p, letters::cuesAt(p, 0)).empty());
}

// Правка мышью: рамка, захват, перенос с магнитом, размер, растяжение, своя рамка, поворот, несколько сразу
static void dragging() {
    using H = letters::CaptionHit;
    const auto f = std::make_shared<One>();
    Project p;
    CueStyle s = inter();
    { ProjectSettings n = *p.settings(); n.subs = toJson(s); p.put(n); }
    const Id a = addCue(p, 0, "Проверим звук"), far = addCue(p, 10 * kFlicks, "Потом");
    const auto style = [&](const Project &q, const Id &id) { return styleOf(q, *q.get<Cue>(id)); };
    const auto box = [&](const Project &q, const Id &id) { const auto all = letters::shownAt(q, letters::cuesAt(q, q.get<Cue>(id)->start), *f); for (const auto &x : all) if (x.cue->id == id) return letters::captionBox(x, 1920, 1080, *f); return FrameBox{}; };
    const auto drag = [&](const Project &q, const Picked &who, H::What what, int corner, bool shift, double x, double y) { return letters::CaptionDrag(q, who, a, {what, corner}, shift, x, y, 0, f); };
    const auto near_ = [](double u, double v, double by = .01) { return std::abs(u - v) < by; };
    const FrameBox b = box(p, a);
    CHECK(near_(b.cx, 960) && near_(b.y[2], 1020) && b.w > 200 && b.x[0] < b.x[1]);
    // Захват: ручка поворота, угол, сторона, тело, полоса к ручке, мимо
    const auto hit = [&](double x, double y) { return letters::captionHit(b, 1920, 1080, x, y, 9, 22); };
    CHECK(hit(960, b.y[0] - 22).what == H::Turn && hit(b.x[2] + 8, b.y[2] + 8).corner == 2 && hit(b.x[1] + 3, b.cy).what == H::Side && hit(b.x[1] + 3, b.cy).corner == 1 && hit(960, b.cy).what == H::Body && hit(960, b.y[0] - 10).what == H::Body && hit(960, b.y[0] - 60).what == H::None && hit(b.x[1] + 12, b.cy).what == H::None);
    // Перенос меняет общий вид; магнит по середине; Shift — одна ось
    { auto d = drag(p, {a}, H::Body, -1, false, 900, 1000); const Project q = d.to({1000, 800}); CHECK(near_(box(q, a).cx, 1060) && near_(box(q, a).cy, b.cy - 200) && levelOf(q, *q.get<Cue>(a)) == Level::All && style(q, far).side == 100 && !d.lineX());
      d.to({905, 700}); CHECK(d.lineX() && near_(box(d.now(), a).cx, 960)); d.to({905, 700, false, false}); CHECK(!d.lineX() && near_(box(d.now(), a).cx, 965));
      d.to({1000, 1040, true}); CHECK(near_(box(d.now(), a).cy, b.cy) && near_(box(d.now(), a).cx, 1060)); d.to({1300, 1000 - (b.cy - 540) + 6}); CHECK(d.lineY() && near_(box(d.now(), a).cy, 540));
      d.to({900, 1000}); CHECK(same(d.now(), p)); }
    // «Верх» и «Центр»: сдвиг в ту же сторону, куда мышь
    for (const auto e : {CueStyle::Top, CueStyle::Center}) { Project q = p; restyle(q, Level::All, {}, [&](CueStyle &x) { placeAt(x, e); }); const double was = box(q, a).cy; auto d = drag(q, {a}, H::Body, -1, false, 0, 0); CHECK(near_(box(d.to({60, 70, false, false}), a).cy, was + 70)); }
    // Размер — от середины, низ стоит
    { auto d = drag(p, {a}, H::Corner, 1, false, b.x[1], b.y[1]); const Project q = d.to({b.cx + 2 * (b.x[1] - b.cx), b.cy + 2 * (b.y[1] - b.cy)}); CHECK(near_(style(q, a).size, 112) && near_(box(q, a).y[2], b.y[2])); d.to({b.cx, b.cy}); CHECK(near_(style(d.now(), a).size, .1)); }
    // Shift + угол: ширина и высота букв; верхний держит низ, нижний — верх, и у повёрнутой
    for (const double turn : {0., 30.}) {
        Project q = p;
        restyle(q, Level::All, {}, [&](CueStyle &x) { x.turn = turn; x.offset = 400; });
        const FrameBox w = box(q, a);
        const auto side = [](const FrameBox &x, int i) { const int k = (i + 1) % 4; return std::pair((x.x[i] + x.x[k]) / 2, (x.y[i] + x.y[k]) / 2); };
        auto top = drag(q, {a}, H::Corner, 1, true, w.x[1], w.y[1]);
        const auto [mx, my] = side(w, 2);
        const FrameBox n = box(top.to({mx + 2 * (w.x[1] - mx), my + 2 * (w.y[1] - my)}), a);
        CHECK(near_(style(top.now(), a).wide, 200, .1) && near_(style(top.now(), a).high, 200, .1) && near_(side(n, 2).first, mx, .1) && near_(side(n, 2).second, my, .1));
        auto low = drag(q, {a}, H::Corner, 2, true, w.x[2], w.y[2]);
        const auto [tx, ty] = side(w, 0);
        const FrameBox z = box(low.to({tx + 1.5 * (w.x[2] - tx), ty + 1.5 * (w.y[2] - ty)}), a);
        CHECK(near_(style(low.now(), a).high, 150, .1) && near_(side(z, 0).first, tx, .1) && near_(side(z, 0).second, ty, .1));
        // Сторона: своя ширина, противоположная стоит; с Shift — ширина букв
        const auto [rx, ry] = side(w, 1);
        const double ux = (w.x[1] - w.x[0]) / w.w, uy = (w.y[1] - w.y[0]) / w.w;
        auto right = drag(q, {a}, H::Side, 1, false, rx, ry);
        const FrameBox r = box(right.to({rx + 100 * ux, ry + 100 * uy}), a);
        CHECK(near_(r.w, w.w + 100, .1) && near_(style(right.now(), a).frameWide, w.w + 100, .1) && near_(side(r, 3).first, side(w, 3).first, .1) && near_(side(r, 3).second, side(w, 3).second, .1));
        right.to({rx - 5000 * ux, ry - 5000 * uy});
        CHECK(near_(style(right.now(), a).frameWide, 30));
        auto wide = drag(q, {a}, H::Side, 1, true, rx, ry);
        CHECK(near_(box(wide.to({rx + w.w * ux, ry + w.w * uy}), a).w, 2 * w.w, .5) && near_(style(wide.now(), a).wide, 200, .1) && style(wide.now(), a).frameWide == 0);
        auto up = drag(q, {a}, H::Side, 0, false, tx, ty);
        const FrameBox u = box(up.to({tx + 80 * uy, ty - 80 * ux}), a);
        CHECK(near_(u.h, w.h + 80, .1) && near_(side(u, 2).second, side(w, 2).second, .1));
        Project back = up.now();
        CHECK(!letters::resetSide(back, a, true) && letters::resetSide(back, a, false) && style(back, a).frameHigh == 0);
    }
    // Поворот: прилипает к ровному, Shift — по 15°
    { auto d = drag(p, {a}, H::Turn, -1, false, b.cx, b.cy - 100); const auto at = [&](double deg, bool step) { const double r = (deg - 90) * 3.14159265358979 / 180; return style(d.to({b.cx + 100 * std::cos(r), b.cy + 100 * std::sin(r), step}), a).turn; }; CHECK(near_(at(40, false), 40) && at(2, false) == 0 && near_(at(40, true), 45) && near_(at(-170, false), -170)); }
    // Две на одном месте: взятая получает свой вид и едет одна
    {
        Project q = p;
        const Id over = addCue(q, 0, "Верхняя");
        const FrameBox w = box(q, over);
        letters::CaptionDrag d(q, {over}, over, {H::Body, -1}, false, 0, 0, 0, f);
        CHECK(d.parted() && near_(box(d.to({50, -90, false, false}), over).cy, w.cy - 90) && levelOf(d.now(), *d.now().get<Cue>(over)) == Level::Cue && near_(box(d.now(), a).cy, b.cy));
        // Обе выбраны: едут вместе, каждая со своей копией, общий вид прежний
        letters::CaptionDrag both(q, {a, over}, a, {H::Body, -1}, false, 0, 0, 0, f);
        const Project z = both.to({40, -200, false, false});
        CHECK(!both.parted() && near_(box(z, a).cx, 1000));
        CHECK(near_(box(z, over).cy, w.cy - 200) && near_(box(z, a).cy, b.cy - 200) && style(z, far).side == 0);
        letters::CaptionDrag grow(q, {a, over}, a, {H::Corner, 1}, false, b.x[1], b.y[1], 0, f);
        grow.to({b.cx + 1.5 * (b.x[1] - b.cx), b.cy + 1.5 * (b.y[1] - b.cy)});
        CHECK(near_(style(grow.now(), over).size, 84, .1));
        // Запертая не двигается
        { Track t = *q.get<Track>(q.get<Cue>(over)->track); t.locked = true; q.put(t); }
        letters::CaptionDrag shut(q, {over}, over, {H::Body, -1}, false, 0, 0, 0, f);
        CHECK(same(shut.to({50, 50}), q));
    }
    Project q = p;
    CHECK(letters::nudge(q, {a}, a, 0, 0, -10, f) && style(q, a).offset == 70 && !letters::nudge(q, {a}, a, 5 * kFlicks, 1, 0, f));
}

[[maybe_unused]] static RichText marked(const std::string &s) { const CueFile f = readCues("1\n00:00:01,000 --> 00:00:02,000\n" + s + "\n"); return f.cues.empty() ? RichText{s, {}} : f.cues[0].text; }

// Свой шрифт и размер слов из файлов не читаются, поэтому задаются здесь
static RichText sample(const std::string &name, const std::string &s) {
    RichText t;
    WordLook a, b;
    if (name == "slovo_shrift") { a.face = "Comic Sans MS"; t.add("Сначала ", {}); t.add("проверим", a); t.add(" звук", {}); }
    else if (name == "slovo_krupno") { a.size = 160; b.size = 60; t.add("Сначала ", {}); t.add("проверим", a); t.add(" звук,\nа потом ", {}); t.add("запишем", b); t.add(" голос", {}); }
    else return marked(s);
    return t;
}

[[maybe_unused]] static void etalon(letters::Fonts &fonts) {
    std::string bytes;
    Json all;
    CHECK(readFile(fromUtf8(LAS_ETALON "/etalon.json"), bytes) == Error::None && Json::parse(bytes, all));
    // Ширина каждой буквы
    for (const auto &[name, letters] : all["advances"].object()) {
        const std::string family = name.substr(0, name.find('|'));
        if (!fonts.known(family)) { std::printf("  нет шрифта %s\n", family.c_str()); continue; }
        const auto face = fonts.face({family, name.back() == '1', false});
        int bad = 0;
        double worst = 0;
        std::string where;
        for (const auto &[what, value] : letters.object()) {
            double w = 0;
            for (const letters::Placed &g : face->shape(decode(what), 56)) w += g.advance;
            if (const double d = std::abs(w - value.toDouble()); d > .002) { ++bad; if (d > worst) { worst = d; where = what; } }
        }
        CHECKF(worst <= 1.01 / 64, "%s: другая ширина у %d, больше всего у «%s» — на %.4f", name.c_str(), bad, where.c_str(), worst);
        if (bad) std::printf("  %s: %d ширин расходятся, до %.4f\n", name.c_str(), bad, worst);
    }
    // Строки, места и рамка
    const auto close = [](double a, double b, double by) { return std::abs(a - b) <= by; };
    int seen = 0;
    for (const auto &[name, c] : all["cases"].object()) {
        if (name.starts_with("anim") || !c["lines"].isArray() || name.starts_with("tochechny")) continue;
        CueStyle s;
        const Json &from = c["own"];
        if (!from["font"].isNull()) s.face = from["font"].toString();
        s.size = from["size"].toDouble(56);
        s.bold = from["bold"].toBool(true);
        s.italic = from["italic"].toBool(false);
        s.letters = from["letter_spacing"].toDouble(0);
        s.lines = from["line_spacing"].toDouble(100);
        s.column = from["vertical"].toBool(false);
        s.frameWide = from["box_w"].toDouble(0);
        s.frameHigh = from["box_h"].toDouble(0);
        s.offset = from["margin"].toDouble(60);
        s.side = from["offset_x"].toDouble(0);
        if (!fonts.known(s.face)) continue;
        const letters::Laid l = letters::lay(sample(name, c["text"].toString()), s, 1920, 1080, fonts);
        const auto &lines = c["lines"].array();
        ++seen;
        CHECKF(l.rows.size() == lines.size(), "%s: строк %d вместо %d", name.c_str(), int(l.rows.size()), int(lines.size()));
        if (l.rows.size() != lines.size()) continue;
        // Старая округляла размер букв до точки; эмодзи делала «жирными»; значки ★ ♥ и чужие буквы теперь из других шрифтов
        const bool fit = s.frameHigh > 0, sign = name == "znaki" || name == "chuzhie_bukvy" || name.starts_with("emodzi"), sized = name == "slovo_krupno";      // старая округляла размер до точки
        for (std::size_t i = 0; i < lines.size(); ++i) {
            const double w = (c["widths"].array()[i].toDouble() - s.letters) * (fit ? l.px / c["pixel"].toDouble() : 1), b = c["bases"].array()[i].toDouble();
            CHECKF(l.rows[i].text == lines[i].toString() || s.column, "%s: строка «%s» вместо «%s»", name.c_str(), l.rows[i].text.c_str(), lines[i].toString().c_str());
            CHECKF(close(l.rows[i].width, w, fit ? 1 : sized ? 4 : sign ? 26 : .05), "%s: ширина %.4f вместо %.4f", name.c_str(), l.rows[i].width, w);
            CHECKF(close(l.rows[i].base, b, fit ? 1.5 : sized ? 1 : .001), "%s: линия %.4f вместо %.4f", name.c_str(), l.rows[i].base, b);
        }
    }
    std::printf("  сверено надписей: %d\n", seen);
    CHECK(seen > 30);
}

int main() {
#ifdef _WIN32
    std::system("chcp 65001 >nul");
#endif
    units(); laying(); stacking(); dragging();
#ifdef _WIN32
    etalon(*letters::systemFonts());
#endif
    std::printf("Раскладка надписей: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
