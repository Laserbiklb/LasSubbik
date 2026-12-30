// Раскладка надписей: целые знаки, эмодзи, переносы; на Windows — сверка чисел с эталонами старой программы.
#include "cuefile.h"
#include "cueplace.h"
#include "files.h"
#include "captiondrag.h"
#include "caret.h"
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
static Id plainCue(Project &p, std::int64_t at, const std::string &text) { const Id id = addCue(p, at, text); Cue c = *p.get<Cue>(id); c.style = {}; p.put(c); return id; }       // без своего вида, как из файла
static void stacking() {
    One f;
    Project p;
    CueStyle s = inter();
    { ProjectSettings n = *p.settings(); n.subs = toJson(s); p.put(n); }
    const Id a = plainCue(p, 0, "нижняя\nв две строки"), b = plainCue(p, 0, "верхняя"), c = plainCue(p, 0, "третья");
    const auto shown = [&] { return letters::shownAt(p, letters::cuesAt(p, kFlicks), kFlicks, f); };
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
    CHECK(shown().size() == 2);
}

// Правка мышью: рамка, захват, перенос с магнитом, размер, растяжение, своя рамка, поворот, несколько сразу
// Углы и сетка мышью: лист под мышью, ровная перспектива, линии во всех ключах
static void forms() {
    using H = letters::CaptionHit;
    const auto f = std::make_shared<One>();
    const auto near_ = [](double u, double v, double by = .05) { return std::abs(u - v) < by; };
    for (const double turn : {0., 25.}) for (const double wide : {100., 140.}) {
        Project p;
        CueStyle s = inter();
        s.turn = turn;
        s.wide = wide;
        s.offset = 400;
        { ProjectSettings n = *p.settings(); n.subs = toJson(s); p.put(n); }
        const Id a = plainCue(p, 0, "Проверим звук"), far = plainCue(p, 10 * kFlicks, "Потом");
        const auto form = [&](const Project &q) { const auto c = q.get<Cue>(a); const CueStyle x = styleAt(q, *c, 0); return letters::Form(letters::lay({c->text, {}}, x, 1920, 1080, *f), x); };
        const auto drag = [&](const Project &q, const H &h, double x, double y) { return letters::CaptionDrag(q, {a}, a, h, false, x, y, 0, f); };
        const letters::Form was = form(p);
        const auto c0 = was.corners();
        const FrameBox b0 = was.straight(), pad = was.straight(10);
        for (int i = 0; i < 4; ++i) CHECK(near_(c0[std::size_t(i)].x, b0.x[i]) && near_(c0[std::size_t(i)].y, b0.y[i]) && near_(was.corners(10)[std::size_t(i)].x, pad.x[i]) && near_(was.corners(10)[std::size_t(i)].y, pad.y[i]));
        // Угол идёт за мышью с того места, где взяли; остальные стоят; вид — только у этой реплики
        auto lean = drag(p, {H::Lean, 1}, c0[1].x + 4, c0[1].y - 3);
        const Project q = lean.to({c0[1].x + 64, c0[1].y - 43});
        const auto c1 = form(q).corners();
        CHECK(near_(c1[1].x, c0[1].x + 60) && near_(c1[1].y, c0[1].y - 40) && near_(c1[0].x, c0[0].x) && near_(c1[2].y, c0[2].y) && near_(c1[3].x, c0[3].x));
        CHECK(levelOf(q, *q.get<Cue>(a)) == Level::Cue && styleOf(q, *q.get<Cue>(far)).corners.isNull() && letters::leansEver(q, a) && !letters::leansEver(q, far));
        // Рамка перспективы — углы текста с полем
        CHECK(near_(form(q).box(0).x[1], c1[1].x) && form(q).box(8).x[1] != c1[1].x);
        // Согнутая: ручки — на самом тексте, угол идёт за мышью, остальные стоят, изгиб цел
        for (int shape = 1; shape < kBends; ++shape) for (const double power : {50., -40.}) {
            Project z = p;
            restyle(z, Level::Cue, {a}, [&](CueStyle &x) { x.bend = shape; x.bendPower = power; });
            const letters::Form bent = form(z);
            const auto k0 = bent.corners();
            const auto line = bent.edge();
            if (!line.empty()) for (std::size_t i = 0; i < 4; ++i) CHECK(near_(line[i].front().x, k0[i].x) && near_(line[i].front().y, k0[i].y) && near_(line[i].back().x, k0[(i + 1) % 4].x) && near_(line[i].back().y, k0[(i + 1) % 4].y));
            if (shape == int(Bend::Rise)) CHECK(!line.empty() && std::hypot(k0[0].x - c0[0].x, k0[0].y - c0[0].y) > 5);
            Project after = z;
            for (int i = 0; i < 4; ++i) {                      // углы один за другим: второй раз — уже под перспективой
                const auto k1 = form(after).corners();
                const double sx = (i == 0 || i == 3 ? -9. : 9.), sy = (i < 2 ? -7. : 7.);
                after = drag(after, {H::Lean, i}, k1[std::size_t(i)].x, k1[std::size_t(i)].y).to({k1[std::size_t(i)].x + sx, k1[std::size_t(i)].y + sy});
                const auto k2 = form(after).corners();
                for (int n = 0; n < 4; ++n) CHECKF(near_(k2[std::size_t(n)].x, k1[std::size_t(n)].x + (n == i ? sx : 0), .4) && near_(k2[std::size_t(n)].y, k1[std::size_t(n)].y + (n == i ? sy : 0), .4), "изгиб %d, угол %d, ручка %d", shape, i, n);
            }
            CHECK(form(after).leans() && form(after).bent() && styleOf(after, *after.get<Cue>(a)).bend == shape);
            const Project far_ = drag(z, {H::Lean, 1}, k0[1].x, k0[1].y).to({k0[1].x - 3000, k0[1].y + 3000});
            for (const auto &q1 : form(far_).corners()) CHECK(std::isfinite(q1.x) && std::abs(q1.x) < 1e5);
        }
        // Точка кадра — в лист и обратно
        { const letters::Point m = form(q).on({.3, .6}); const Spot u = form(q).under(m.x, m.y); CHECK(near_(u.x, .3, 1e-6) && near_(u.y, .6, 1e-6)); }
        // Ровная: вбок — сосед по верхней стороне навстречу; вниз — сосед по боковой
        if (!turn) {
            const auto even = form(lean.to({c0[1].x - 46, c0[1].y + 7, false, true, true})).corners();
            CHECK(near_(even[1].x, c0[1].x - 50) && near_(even[0].x, c0[0].x + 50) && near_(even[1].y, c0[1].y) && near_(even[0].y, c0[0].y));
            const auto up = form(lean.to({c0[1].x + 5, c0[1].y - 23, false, true, true})).corners();
            CHECK(near_(up[1].y, c0[1].y - 20) && near_(up[2].y, c0[2].y + 20) && near_(up[1].x, c0[1].x));
        }
        // Лист не выворачивается, сколько ни тяни
        for (const auto &[x, y] : {std::pair(-3000., 0.), {0., 3000.}, {-3000., 3000.}}) { const Project z = lean.to({c0[1].x + x, c0[1].y + y}); CHECK(form(z).leans()); }
        CHECK(same(lean.to({c0[1].x + 4, c0[1].y - 3}), p));
        // Сетка: узел и лист — ровно за мышью, и под перспективой
        for (const Project *base : {static_cast<const Project *>(&p), &q}) {
            const letters::Form w = form(*base);
            const letters::Point pin = w.pins()[3];
            const Project z = drag(*base, {H::Pin, 3}, pin.x, pin.y).to({pin.x + 20, pin.y - 35});
            CHECK(near_(form(z).pins()[3].x, pin.x + 20) && near_(form(z).pins()[3].y, pin.y - 35) && letters::bentEver(z, a) && near_(form(z).pins()[12].x, w.pins()[12].x));
            const letters::Point one = w.pins()[5];
            const Project y = drag(*base, {H::Pin, 5}, one.x, one.y).to({one.x, one.y + 30});
            CHECK(near_(form(y).pins()[5].y, one.y + 30) && near_(form(y).pins()[6].y, w.pins()[6].y));
            const letters::Point leaf = w.on({.62, .4});
            double u = 0, v = 0;
            CHECK(w.at(leaf.x, leaf.y, u, v) && near_(u, .62, 1e-4) && near_(v, .4, 1e-4) && !w.at(leaf.x, leaf.y - 900, u, v));
            const Project x = drag(*base, {H::Leaf, -1, .62, .4}, leaf.x, leaf.y).to({leaf.x - 15, leaf.y - 50});
            const letters::Point now = form(x).on(form(x).mesh().at(.62, .4));
            CHECK(near_(now.x, leaf.x - 15) && near_(now.y, leaf.y - 50));
            CHECK(form(x).lines().size() == 8 && form(x).lines()[0].size() == 49);
            // Изогнутая: рамка — вокруг всей формы, растёт от её середины
            const FrameBox g = form(x).box();
            auto grow = drag(x, {H::Corner, 2}, g.x[2], g.y[2]);
            const Project big = grow.to({g.cx + 1.5 * (g.x[2] - g.cx), g.cy + 1.5 * (g.y[2] - g.cy)});
            const FrameBox h = form(big).box();
            CHECK(near_(h.cx, g.cx, .5) && near_(h.cy, g.cy, .5) && near_(styleOf(big, *big.get<Cue>(a)).size, 84, .1));
        }
        // Линии: сразу во всех ключах, форма прежняя; ключ с другим устройством — ровный лист
        Project k = drag(p, {H::Leaf, -1, .5, .5}, 0, 0).to({10, -40});
        {
            Cue n = *k.get<Cue>(a);
            const Value flat = cueValue(CueStyle(), "mesh"), here = cueValue(styleOf(k, n), "mesh");
            Mesh other;
            other.split(.5, .5);
            CueStyle o;
            o.mesh = other.json();
            core::Row r;
            r.keys = {{0, here}, {kFlicks, flat}, {2 * kFlicks, cueValue(o, "mesh")}};
            n.keys.set("mesh", r);
            k.put(n);
            const auto bow = [&](const Project &z, std::int64_t at, double u, double v) { return Mesh(styleAt(z, *z.get<Cue>(a), at).mesh).at(u, v); };
            const Spot old = bow(k, 0, .5, .5), half = bow(k, kFlicks / 2, .3, .5);
            Project z = k;
            CHECK(letters::splitMesh(z, a, 0, .3, .7) && near_(bow(z, 0, .5, .5).y, old.y, 1e-4) && near_(bow(z, kFlicks / 2, .3, .5).y, half.y, 1e-4));
            const Mesh one(styleAt(z, *z.get<Cue>(a), 0).mesh);
            for (const std::int64_t t : {kFlicks / 2, kFlicks, 2 * kFlicks}) CHECK(sameLines(Mesh(styleAt(z, *z.get<Cue>(a), t).mesh), one));
            CHECK(!Mesh(styleAt(z, *z.get<Cue>(a), 2 * kFlicks).mesh).bent() && sameLines(Mesh(styleOf(z, *z.get<Cue>(a)).mesh), one));
            const Project held = z;
            CHECK(!letters::splitMesh(z, a, 0, .31, .69) && !letters::dropLine(z, a, 0, 0) && same(z, held));
            CHECK(letters::dropLine(z, a, 0, 3 * 7 + 3) && sameLines(Mesh(styleAt(z, *z.get<Cue>(a), kFlicks).mesh), Mesh()));
            CHECK(letters::straighten(z, a, true) && !letters::bentEver(z, a) && !z.get<Cue>(a)->keys.find("mesh") && !letters::straighten(z, a, true));
        }
        { Project z = q; CHECK(letters::straighten(z, a, false) && !letters::leansEver(z, a)); }
    }
}

// Изгиб: рамка, перевод в сетку, выбор формы, стопка реплик
static void bent() {
    const auto f = std::make_shared<One>();
    Project p;
    { ProjectSettings n = *p.settings(); n.subs = toJson(inter()); p.put(n); }
    const Id a = plainCue(p, 0, "Проверим звук"), b = plainCue(p, 0, "Второй");
    const auto style = [&](const Project &q, const Id &id, std::int64_t t = 0) { return styleAt(q, *q.get<Cue>(id), t); };
    const auto laid = [&](const Project &q, const Id &id, std::int64_t t = 0) { return letters::lay({q.get<Cue>(id)->text, {}}, style(q, id, t), 1920, 1080, *f); };
    const auto form = [&](const Project &q, const Id &id, std::int64_t t = 0) { return letters::Form(laid(q, id, t), style(q, id, t)); };
    const auto near_ = [](double u, double v, double by = .05) { return std::abs(u - v) < by; };
    Project q = p;
    bool replaced = true;
    CHECK(letters::chooseBend(q, Level::Cue, {a}, {}, int(Bend::Arc), &replaced) && !replaced && style(q, a).bend == 1 && style(q, a).bendPower == 50 && !style(q, b).bend && letters::bentEver(q, a));
    // Рамка вокруг дуги: низ на месте, верх выше, шире прежней
    const letters::Bounds flat = laid(q, a).frame, arc = letters::bentFrame(laid(q, a), style(q, a));
    CHECK(near_(arc.bottom, flat.bottom) && arc.top < flat.top - 50 && arc.left < flat.left - 10 && near_(form(q, a).box().h, arc.bottom - arc.top, 1.5));
    // Другая форма силу не трогает
    { Project z = q; restyle(z, Level::Cue, {a}, [](CueStyle &s) { s.bendPower = -30; }); CHECK(letters::chooseBend(z, Level::Cue, {a}, {}, int(Bend::Wave)) && style(z, a).bendPower == -30 && style(z, a).bend == 4 && letters::chooseBend(z, Level::Cue, {a}, {}, 0) && !letters::bentEver(z, a)); }
    // В сетку — та же форма
    {
        Project z = q;
        CHECK(letters::unbend(z, a, *f) && !style(z, a).bend && !letters::unbend(z, a, *f) && form(z, a).bent());
        for (const auto &[u, v] : {std::pair(.1, .2), {.5, .9}, {.95, .4}}) { const Spot m = form(q, a).mesh().at(u, v), n = form(z, a).mesh().at(u, v); CHECK(near_(m.x, n.x, 1e-4) && near_(m.y, n.y, 1e-4)); }
        CHECK(letters::chooseBend(z, Level::Cue, {a}, {}, int(Bend::Flag), &replaced) && replaced && style(z, a).mesh.isNull() && style(z, a).bend == 5);
        Project y = q;
        CHECK(letters::straighten(y, a, true) && !letters::bentEver(y, a) && !form(y, a).bent());
    }
    // Тянут сетку у изогнутой: сначала перевод, точка — за мышью
    {
        const auto w = form(q, a);
        const letters::Point pin = w.pins()[3];
        letters::CaptionDrag d(q, {a}, a, {letters::CaptionHit::Pin, 3}, false, pin.x, pin.y, 0, f);
        const Project z = d.to({pin.x + 20, pin.y - 35});
        CHECK(!style(z, a).bend && near_(form(z, a).pins()[3].x, pin.x + 20, .1) && near_(form(z, a).pins()[3].y, pin.y - 35, .1) && near_(form(z, a).pins()[12].y, w.pins()[12].y, .1));
    }
    // С ключами: сила плавно, форма — сразу; в сетке — по ключу на каждый
    {
        Project z = q;
        Cue n = *z.get<Cue>(a);
        CueStyle s;
        core::Row power, shape;
        for (const auto &[t, v] : {std::pair(std::int64_t(0), 0.), {kFlicks, 80.}}) { s.bendPower = v; power.keys.push_back({t, cueValue(s, "bendPower")}); }
        shape.blend = cueBlend("bend");
        for (const auto &[t, v] : {std::pair(std::int64_t(0), 1), {kFlicks, 2}}) { s.bend = v; shape.keys.push_back({t, cueValue(s, "bend")}); }
        n.keys.set("bendPower", power);
        n.keys.set("bend", shape);
        z.put(n);
        CHECK(near_(style(z, a, kFlicks / 2).bendPower, 40) && style(z, a, kFlicks / 2).bend == 1 && style(z, a, kFlicks).bend == 2);
        const Spot end = form(z, a, kFlicks).mesh().at(.5, .5);
        CHECK(letters::unbend(z, a, *f) && z.get<Cue>(a)->keys.find("mesh")->keys.size() == 2 && !z.get<Cue>(a)->keys.find("bend") && !z.get<Cue>(a)->keys.find("bendPower"));
        CHECK(!form(z, a, 0).bent() && near_(form(z, a, kFlicks).mesh().at(.5, .5).y, end.y, 1e-4) && form(z, a, kFlicks / 2).bent());
        CHECK(letters::chooseBend(z, Level::Cue, {a}, {}, 3, &replaced) && replaced && !z.get<Cue>(a)->keys.find("mesh"));
    }
    // Стопка: следующая реплика встаёт над верхом дуги, а не над прежней рамкой
    {
        Project z = p;
        letters::chooseBend(z, Level::All, {}, {}, int(Bend::Arch));
        const auto all = letters::shownAt(z, letters::cuesAt(z, 0), 0, *f);
        CHECK(all.size() == 2);
        if (all.size() == 2) {
            const letters::Bounds low = letters::bentFrame(letters::lay(all[0].text, all[0].style, 1920, 1080, *f), all[0].style), high = letters::bentFrame(letters::lay(all[1].text, all[1].style, 1920, 1080, *f), all[1].style);
            CHECK(near_(high.bottom, low.top, .5));
        }
    }
}

static void dragging() {
    using H = letters::CaptionHit;
    const auto f = std::make_shared<One>();
    Project p;
    CueStyle s = inter();
    { ProjectSettings n = *p.settings(); n.subs = toJson(s); p.put(n); }
    const Id a = plainCue(p, 0, "Проверим звук"), far = plainCue(p, 10 * kFlicks, "Потом");
    const auto style = [&](const Project &q, const Id &id) { return styleOf(q, *q.get<Cue>(id)); };
    const auto box = [&](const Project &q, const Id &id) { const auto all = letters::shownAt(q, letters::cuesAt(q, q.get<Cue>(id)->start), q.get<Cue>(id)->start, *f); for (const auto &x : all) if (x.cue->id == id) return letters::captionBox(x, 1920, 1080, *f); return FrameBox{}; };
    const auto drag = [&](const Project &q, const Picked &who, H::What what, int corner, bool shift, double x, double y) { return letters::CaptionDrag(q, who, a, {what, corner}, shift, x, y, 0, f); };
    const auto near_ = [](double u, double v, double by = .01) { return std::abs(u - v) < by; };
    const FrameBox b = box(p, a);
    CHECK(near_(b.cx, 960) && near_(b.y[2], 1020) && b.w > 200 && b.x[0] < b.x[1]);
    // Захват: ручка поворота, угол, сторона, тело, полоса к ручке, мимо
    const auto hit = [&](double x, double y) { return letters::captionHit(b, 1920, 1080, x, y, 9, 22); };
    CHECK(!letters::captionHit(b, 1920, 1080, 6, 1074, 0, 0).what && !letters::captionHit(b, 1920, 1080, 6, 6, 0, 0).what);      // без ручек: мимо — это мимо
    CHECK(hit(960, b.y[0] - 22).what == H::Turn && hit(b.x[2] + 8, b.y[2] + 8).corner == 2 && hit(b.x[1] + 3, b.cy).what == H::Side && hit(b.x[1] + 3, b.cy).corner == 1 && hit(960, b.cy).what == H::Body && hit(960, b.y[0] - 10).what == H::Body && hit(960, b.y[0] - 60).what == H::None && hit(b.x[1] + 12, b.cy).what == H::None);
    {   // Надпись ушла за левый край: ручки у края, стороны и середина — где сама надпись
        FrameBox own = b, held = b;
        for (const int i : {0, 3}) { own.x[i] = -300; held.x[i] = 8; }
        const auto at = [&](double x, double y) { return letters::captionHit(held, 1920, 1080, x, y, 9, 22, &own); };
        CHECK(at(8, b.y[0]).what == H::Corner && at(2, b.cy).what == H::Body && at(12, b.cy).what == H::Body && at(100, b.y[0]).what == H::Side);
    }
    // Едет за маской: рамка — там, где её видно, и на экране всё идёт за мышью
    {
        Project q = p;
        const Id lead = addMask(q, {MaskForm::Rect, {.375, .375}, {.625, .625}, {}}, 0);
        CHECK(lead && bindTo(q, {a}, lead, 0));
        placeMask(q, lead, "place", {{.45, .4}, {}}, 0);
        placeMask(q, lead, "size", {{.375, .375}, {}}, 0);
        turnMask(q, lead, 20, 0);
        const FrameBox w = box(q, a);
        const Ride r = rideNow(q, q.get<Cue>(a)->bind, 0);
        CHECK(near_(w.w, b.w * 1.5, .1) && near_(w.turn, 20) && near_(w.cx, r.plane(b.cx, b.cy).x) && near_(w.cy, r.plane(b.cx, b.cy).y));
        { auto d = drag(q, {a}, H::Body, -1, false, w.cx, w.cy); const FrameBox z = box(d.to({w.cx + 50, w.cy - 30}), a); CHECK(near_(z.cx, w.cx + 50, .1) && near_(z.cy, w.cy - 30, .1) && !d.lineX()); }
        { auto d = drag(q, {a}, H::Body, -1, false, w.cx, w.cy); const FrameBox z = box(d.to({w.cx + 50, w.cy - 30, true}), a); CHECK(near_(z.cx, w.cx + 50, .1) && near_(z.cy, w.cy, .1)); }
        { auto d = drag(q, {a}, H::Corner, 2, false, w.x[2], w.y[2]); const FrameBox z = box(d.to({w.cx + (w.x[2] - w.cx) * 1.2, w.cy + (w.y[2] - w.cy) * 1.2}), a); CHECK(near_(z.w, w.w * 1.2, 2) && near_(z.turn, 20)); }
        { auto d = drag(q, {a}, H::Turn, -1, false, w.cx + 100, w.cy); CHECK(near_(std::remainder(box(d.to({w.cx, w.cy + 100}), a).turn, 360), 110, .1)); }
        { Project z = q; CHECK(letters::nudge(z, {a}, a, 0, 10, 0, f) && near_(box(z, a).cx, w.cx + 10, .1) && near_(box(z, a).cy, w.cy, .1)); }
        { auto d = letters::CaptionDrag(p, {a}, a, {H::Body, -1}, false, w.cx, w.cy, 0, f, false, r); d.to({w.cx + 50, w.cy - 30}); auto shown = letters::shownAt(d.now(), letters::cuesAt(d.now(), 0), 0, *f); shown[0].ride = r; const FrameBox z = letters::captionBox(shown[0], 1920, 1080, *f); CHECK(near_(z.cx, w.cx + 50, .1) && near_(z.cy, w.cy - 30, .1)); }
    }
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
        const Id over = plainCue(q, 0, "Верхняя");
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

// Курсор ввода прямо в надписи: между буквами, на пробелах, по строкам, вместе с поворотом
static void carets() {
    One f;
    CueStyle s = inter();
    const core::RichText t{"Да нет\nвот", {}};
    const letters::Laid l = letters::lay(t, s, 1920, 1080, f);
    const letters::CaretMap m(t, l, s);
    const auto x = [&](std::size_t b) { return m.caret(b)->top.x; };
    CHECK(!m.empty() && x(0) < x(2) && x(2) < x(4) && x(4) < x(5) && x(5) < x(7) && x(7) < x(11));
    CHECK(m.caret(0)->bottom.y > m.caret(0)->top.y + l.px * .5 && m.caret(12)->top.y > m.caret(0)->top.y + l.px * .5);       // вторая строка ниже
    CHECK(m.caret(18, " ")->top.x > m.caret(18)->top.x && m.caret(18, "\n")->top.y > m.caret(18)->top.y);      // набранное в конце
    for (const std::size_t b : {0u, 2u, 5u, 7u, 9u, 12u, 14u, 18u}) { const auto c = *m.caret(b); CHECK(m.at({(c.top.x + c.bottom.x) / 2, (c.top.y + c.bottom.y) / 2}) == b); }
    CHECK(m.marks(0, 4).size() == 1 && m.marks(0, t.text.size()).size() == 2 && m.marks(3, 3).empty());
    s.turn = 90;
    const letters::CaretMap turned(t, letters::lay(t, s, 1920, 1080, f), s);
    CHECK(turned.caret(4)->top.y > turned.caret(0)->top.y + 5 && std::abs(turned.caret(4)->top.x - turned.caret(0)->top.x) < 1);
    s.turn = 0; s.bend = 1; s.bendPower = 60;
    const letters::CaretMap curved(t, letters::lay(t, s, 1920, 1080, f), s);
    CHECK(curved.marks(0, 11).size() > 3 && curved.at(curved.caret(7)->bottom) == 7);
}

int main() {
#ifdef _WIN32
    std::system("chcp 65001 >nul");
#endif
    units(); laying(); stacking(); bent(); dragging(); forms();
#ifdef _WIN32
    etalon(*letters::systemFonts());
#endif
    carets();
    std::printf("Раскладка надписей: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
