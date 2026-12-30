// Правка таймлайна мышью: перенос, копия, подрезка, магнит, запертые дорожки, случайные правки.
#include "arrange.h"
#include "frameindex.h"
#include "join.h"
#include "cross.h"
#include "cuestyle.h"
#include "presets.h"
#include "soundfx.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <random>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace core;
static std::int64_t sec(double s) { return std::int64_t(s * double(kFlicks) + (s < 0 ? -.5 : .5)); }
static Id T(int n) { return {2, std::uint64_t(n)}; }
static Id C(int n) { return {3, std::uint64_t(n)}; }
static const Id kFilm{1, 1}, kSong{1, 2}, kPic{1, 3};

static void track(Project &p, int n, TrackType type, bool main = false, bool locked = false) { Track t; t.id = T(n); t.type = int(type); t.order = n; t.main = main; t.locked = locked; t.name = "д" + std::to_string(n); p.put(t); }
static void clip(Project &p, int n, int on, Id media, double start, double length, int link = 0, double in = 0) { Clip c; c.id = C(n); c.track = T(on); c.media = media; c.start = sec(start); c.length = sec(length); c.in = sec(in); if (link) c.link = {7, std::uint64_t(link)}; p.put(c); }
static Project base() {                        // 25 кадров; 1 — реплики, 2 — маски, 3 и 4 — видео, 5 и 6 — звук
    Project p;
    ProjectSettings s = *p.settings(); s.fpsNum = 25; p.put(s);
    track(p, 1, TrackType::Subs, true); track(p, 2, TrackType::Mask, true); track(p, 3, TrackType::Video); track(p, 4, TrackType::Video, true); track(p, 5, TrackType::Audio, true); track(p, 6, TrackType::Audio);
    Media m; m.id = kFilm; m.duration = sec(20); m.path = "ф.mp4"; p.put(m);
    m.id = kSong; m.type = 1; m.duration = sec(100); p.put(m);
    m.id = kPic; m.type = 2; m.duration = 0; p.put(m);
    clip(p, 1, 4, kFilm, 0, 4, 1); clip(p, 2, 5, kFilm, 0, 4, 1);
    clip(p, 3, 4, kFilm, 10, 5, 2, 4); clip(p, 4, 5, kFilm, 10, 5, 2, 4);
    clip(p, 5, 6, kSong, 2, 6, 0, 10);
    Cue q; q.id = C(6); q.track = T(1); q.start = sec(1); q.end = sec(3); p.put(q);
    Mask k; k.id = C(7); k.track = T(2); k.start = sec(1); k.end = sec(5); p.put(k);
    return p;
}
static double at(const Project &p, int n) { const auto x = pieceOf(p, C(n)); return x ? double(x->start) / double(kFlicks) : -1; }
static double till(const Project &p, int n) { const auto x = pieceOf(p, C(n)); return x ? double(x->end) / double(kFlicks) : -1; }
static bool on(const Project &p, int n, int t) { const auto x = pieceOf(p, C(n)); return x && x->track == T(t); }
static bool near_(double a, double b) { return std::abs(a - b) < 1e-6; }
static bool clean(const Project &p) {          // на дорожках ничего не перекрывается, всё от нуля
    for (const auto &r : rowsOf(p).rows) for (std::size_t i = 0; i < r->bars.size(); ++i) if (r->bars[i].start < 0 || r->bars[i].end <= r->bars[i].start || (i && r->bars[i].start < r->bars[i - 1].end)) return false;
    return true;
}
static Move::Where where(double by, int row, bool copy = false, double reach = 0) { Move::Where w; w.by = sec(by); w.row = row; w.copy = copy; w.reach = sec(reach); return w; }

static void moving() {
    const Project p = base();
    const Rows rows = rowsOf(p);
    Move m(p, rows, {}, C(1), sec(9.08));
    // Вместе со своим звуком, по кадрам
    CHECK(near_(at(m.to(where(4.01, 3)).project, 1), 4) && near_(at(m.now().project, 2), 4) && m.changed() && m.now().pieces.size() == 2);
    // Занято — кто мешает, уступает: видео — на дорожку ниже, а сцеплённому звуку находится другая. Соседи по звуку стоят
    {
        const Project d = (m.to(where(8, 3)), m.drop());
        CHECK(near_(at(d, 1), 8) && on(d, 1, 4) && near_(at(d, 3), 10) && !on(d, 3, 4) && near_(at(d, 2), 8) && !on(d, 2, 5) && on(d, 4, 5) && clean(d));
        // Задели только краем, а магнит включён — чужой не двигается
        CHECK(on(m.to(where(6.1, 3, false, .5)).project, 3, 4) && clean(m.now().project));
    }
    {   // Как на снимке: видео подняли на другую дорожку и двигают, а звук зажат соседями
        Project z = p;
        clip(z, 11, 5, kFilm, 4, 4);
        Move k(z, rowsOf(z), {}, C(1), 0);
        const Project d = (k.to(where(2, 2)), k.drop());
        CHECK(on(d, 1, 3) && near_(at(d, 1), 2) && near_(at(d, 2), 2) && !on(d, 2, 5) && on(d, 11, 5) && near_(at(d, 11), 4) && clean(d));
        // Вернули обратно — звук опять на своей дорожке
        CHECK(on(k.to(where(0, 3)).project, 2, 5) && !k.changed());
    }
    CHECK(near_(at(m.to(where(-5, 3)).project, 1), 0) && !m.changed());
    // На другую видеодорожку: звук едет только по времени
    CHECK(on(m.to(where(1, 2)).project, 1, 3) && on(m.now().project, 2, 5) && near_(at(m.now().project, 1), 1) && near_(at(m.now().project, 2), 1));
    CHECK(clean(m.drop()));
    // Магнит: край к курсору, к концу другого клипа, к нулю; жёлтая линия
    CHECK(near_(at(m.to(where(5.2, 3, false, .5)).project, 1), 5.08) && m.now().caught == sec(9.08));                  // конец к курсору
    CHECK(near_(at(m.to(where(5.7, 3, false, .5)).project, 1), 6) && m.now().caught == sec(10));                 // встык к соседу
    CHECK(near_(at(m.to(where(.3, 3, false, .5)).project, 1), 0) && m.now().caught == sec(0));
    CHECK(near_(at(m.to(where(.3, 3)).project, 1), .32) && !m.now().caught);
    // Магнит тянет на занятое — пробуется без него
    Project q = p;
    clip(q, 8, 3, kFilm, 6, 2);
    Move over(q, rowsOf(q), {}, C(5), 0);
    CHECK(near_(at(over.to(where(4.03, 5, false, .2)).project, 5), 6));
    // Одиночный звук: крупно — до отсчёта, мелко — до кадра
    Move::Where w = where(0, 5);
    w.by = 14700 * 7 + 40;
    w.fine = true;
    CHECK(pieceOf(over.to(w).project, C(5))->start == sec(2) + 14700 * 7);
    w.fine = false;
    CHECK(pieceOf(over.to(w).project, C(5))->start == sec(2));
    // Звук к краю звука посреди кадра — точно; видео — на ближайший кадр
    q = p;
    { Clip c = *q.get<Clip>(C(5)); c.start = sec(6) + 14700 * 5; q.put(c); }
    Move v(q, rowsOf(q), {}, C(1), sec(500));
    CHECK(near_(at(v.to(where(1.99, 3, false, .1)).project, 1), 2) && v.now().caught == sec(6) + 14700 * 5);
    clip(q, 9, 6, kSong, 16, 1);
    Move a(q, rowsOf(q), {}, C(9), sec(500));
    CHECK(pieceOf(a.to(where(-3.98, 5, false, .1)).project, C(9))->start == sec(12) + 14700 * 5);
}

static void lanes_() {
    const Project p = base();
    const Rows rows = rowsOf(p);
    // Маска над субтитрами: своя дорожка на этой высоте
    Move m(p, rows, {}, C(7), 0);
    Arranged r = m.to(where(2, 0));
    CHECK(r.line == 0 && r.rows.rows.size() == rows.rows.size() && near_(at(r.project, 7), 3));
    Project d = m.drop();
    const Rows after = rowsOf(d);
    CHECK(after.rows.size() == 7 && after.rows[0]->bars.size() == 1 && after.rows[0]->bars[0].id == C(7) && after.rows[0]->track->type == int(TrackType::Mask) && after.rows[0]->track->name == "Маски 2");
    Move::Where w = where(0, 0);
    w.lower = true;
    CHECK(m.to(w).line == 1);
    {   // Ctrl отпустили там, где клип не встаёт: копии нет, всё как до тяги
        Project z = p;
        clip(z, 9, 3, kFilm, 10, 60);
        Move k(z, rowsOf(z), {}, C(1), 0);
        const std::size_t n = z.table(Kind::Clip).size();
        CHECK(k.to(where(-1000, 3, true)).project.table(Kind::Clip).size() >= n);
        const Arranged back = k.to(where(30, 3));
        CHECK(back.project.table(Kind::Clip).size() == n);
    }
    // Звук нельзя поднять к видео, а картинку опустить к звуку: встают на границе
    Move s(p, rows, {}, C(5), 0);
    CHECK(s.to(where(0, 2)).line == 4 && rowsOf(s.drop()).rows[4]->bars.size() == 1);
    Move c(p, rows, {}, C(6), 0);
    CHECK(c.to(where(0, 5)).line == 4);
    // Последний клип ушёл с неосновной дорожки — дорожки больше нет; с настройками — остаётся
    Project q = p;
    clip(q, 8, 3, kFilm, 6, 2);
    Move e(q, rowsOf(q), {}, C(8), 0);
    CHECK(on(e.to(where(0, 3)).project, 8, 4) && rowsOf(e.drop()).rows.size() == 5);
    Move f(p, rows, {}, C(5), 0);
    CHECK(on(f.to(where(14, 4)).project, 5, 5) && rowsOf(f.drop()).rows.size() == 5);
    { Track t = *q.get<Track>(T(6)); t.volume = .5; q.put(t); }
    Move g(q, rowsOf(q), {}, C(5), 0);
    g.to(where(14, 4));
    CHECK(rowsOf(g.drop()).rows.size() == 6);
    // Выше всех: у каждого вида своя новая дорожка наверху группы
    Move up(p, rows, {C(1), C(6)}, C(1), 0);
    CHECK(up.to(where(1, -1)).line == 2 && clean(up.now().project));
    d = up.drop();
    const Rows u = rowsOf(d);
    CHECK(u.rows[0]->bars.size() == 1 && u.rows[0]->bars[0].id == C(6) && near_(at(d, 1), 1) && near_(at(d, 2), 1) && clean(d));
    // Несколько клипов переходят на другую дорожку вместе, их звук — только по времени
    Move two(p, rows, {C(1), C(3)}, C(1), 0);
    CHECK(on(two.to(where(2, 2)).project, 1, 3) && on(two.now().project, 3, 3) && on(two.now().project, 2, 5) && near_(at(two.now().project, 3), 12) && near_(at(two.now().project, 4), 12) && clean(two.drop()));
    {   // Несколько реплик — на новую дорожку между видео и звуком: на одну, а прежняя остаётся пустой
        Project z = p;
        Cue more = *z.get<Cue>(C(6)); more.id = C(10); more.start = sec(4); more.end = sec(6); z.put(more);
        Move k(z, rowsOf(z), {C(6), C(10)}, C(6), 0);
        CHECK(k.to(where(0, 4)).line == 4 && k.now().rows.rows.size() == rowsOf(z).rows.size());
        const Rows r2 = rowsOf(k.drop());
        CHECK(r2.rows.size() == 7 && r2.rows[4]->track->type == int(TrackType::Subs) && r2.rows[4]->bars.size() == 2 && r2.rows[0]->bars.empty());
        // Последний клип с неосновной дорожки — на новую: прежняя тоже остаётся
        Move o(z, rowsOf(z), {}, C(5), 0);
        o.to(where(0, 2));
        CHECK(rowsOf(o.drop()).rows.size() == 7);
        // Стояли на разных дорожках — так и едут: нижнему дорожки не хватило, для него новая
        Project y = p;
        clip(y, 8, 3, kFilm, 0, 4);
        Move v(y, rowsOf(y), {C(8), C(1)}, C(8), 0);
        CHECK(on(v.to(where(0, 3)).project, 8, 4) && !on(v.now().project, 1, 4) && !on(v.now().project, 1, 3) && clean(v.drop()));
    }
    // Запертая: туда нельзя, оттуда не берётся, пара на ней стоит
    q = p;
    { Track t = *q.get<Track>(T(5)); t.locked = true; q.put(t); }
    Move l(q, rowsOf(q), {}, C(1), 0);
    CHECK(near_(at(l.to(where(2, 3)).project, 1), 2) && near_(at(l.now().project, 2), 0));
    CHECK(apart(l.drop()) == std::map<Id, int>{{C(1), -50}} && apart(p).empty());
    CHECK(on(Move(q, rowsOf(q), {}, C(5), 0).to(where(14, 4)).project, 5, 6));
    CHECK(prune(q, {C(1), C(2), C(6), {9, 9}}) == Picked{C(1), C(6)} && everything(q).size() == 5 && everything(p).size() == 7);
    Move none(q, rowsOf(q), {}, C(2), 0);
    none.to(where(5, 4));
    CHECK(!none.changed() && same(none.drop(), q));
}

static void copying() {
    const Project p = base();
    const Rows rows = rowsOf(p);
    Move m(p, rows, {}, C(1), sec(900));
    Arranged r = m.to(where(5, 3, true));
    CHECK(r.project.table(Kind::Clip).size() == 7 && near_(at(r.project, 1), 0) && r.pieces.size() == 2 && clean(r.project));
    std::vector<Clip> fresh;
    for (const Id &id : r.pieces) fresh.push_back(*r.project.get<Clip>(id));
    CHECK(fresh.size() == 2 && fresh[0].link && fresh[0].link == fresh[1].link && !(fresh[0].link == Id{7, 1}) && fresh[0].start == sec(5));
    // Номера копий не меняются от движения к движению
    CHECK(m.to(where(5.4, 3, true)).pieces == r.pieces);
    // Легла поверх себя — на свободную дорожку; поверх чужого — нельзя
    r = m.to(where(1, 3, true));
    int up = 0;
    for (const Id &id : r.pieces) up += r.project.get<Clip>(id)->track == T(3);
    CHECK(up == 1 && clean(r.project) && near_(at(r.project, 1), 0));
    const auto before = m.now().pieces;
    m.to(where(9, 3, true));
    CHECK(m.now().pieces == before && clean(m.now().project));
    // Половина пары: сцепки у копии нет
    Project q = p;
    { Track t = *q.get<Track>(T(5)); t.locked = true; q.put(t); }
    Move h(q, rowsOf(q), {}, C(1), 0);
    r = h.to(where(5, 3, true));
    CHECK(r.pieces.size() == 1 && !r.project.get<Clip>(*r.pieces.begin())->link);
    // Свободной дорожки нет — появится новая
    Move c(p, rows, {}, C(6), 0);
    r = c.to(where(1, 0, true));
    CHECK(r.line == 0 && rowsOf(c.drop()).rows.size() == 7 && clean(c.drop()));
    // Отпустили Ctrl на ходу — снова перенос
    CHECK(near_(at(c.to(where(1, 0)).project, 6), 2) && c.now().project.table(Kind::Cue).size() == 1);
}

static void trimming() {
    Project p = base();
    { Clip c = *p.get<Clip>(C(3)); Row r; r.keys = {{sec(1), {{1}, {}}}, {sec(3), {{2}, {}}}}; c.keys.set("size", r); p.put(c); }
    const Rows rows = rowsOf(p);
    // Левый край: пара вместе, ключи на своих местах, начало в файле едет
    Trim l(p, rows, {}, C(3), true, sec(900));
    Arranged r = l.to(sec(1.01), 0, false);
    const Clip c = *r.project.get<Clip>(C(3));
    CHECK(near_(at(r.project, 3), 11) && near_(at(r.project, 4), 11) && near_(till(r.project, 3), 15) && c.in == sec(5) && c.keys.find("size")->keys[0].at == 0 && r.edge == sec(11));
    CHECK(near_(at(l.to(-sec(9), 0, false).project, 3), 6));                // начало файла: было 4 секунды запаса
    CHECK(near_(at(l.to(sec(9), 0, false).project, 3), 14.88));              // не короче 0,1 с, по кадрам
    CHECK(same(l.to(0, 0, false).project, p) && !l.changed());
    // Правый: сосед, конец файла, последний кадр в просмотре
    Trim a(p, rows, {}, C(1), false, sec(900));
    CHECK(near_(till(a.to(sec(50), 0, false).project, 1), 10) && near_(till(a.now().project, 2), 10) && a.now().edge == sec(9.96));
    Trim b(p, rows, {}, C(3), false, sec(900));
    CHECK(near_(till(b.to(sec(50), 0, false).project, 3), 26));              // файл 20 с, взят с 4-й
    // Магнит, в том числе к курсору
    Trim k(p, rows, {}, C(1), false, sec(7) + 777);
    CHECK(near_(till(k.to(sec(2.9), sec(.3), false).project, 1), 7) && k.now().caught == sec(7) + 777);
    CHECK(near_(till(k.to(sec(4.1), sec(.3), false).project, 1), 8) && k.now().caught == sec(8));      // конец музыки
    // Одиночный звук — до отсчёта
    Trim s(p, rows, {}, C(5), true, sec(900));
    CHECK(pieceOf(s.to(14700 * 3 + 5000, 0, true).project, C(5))->start == sec(2) + 14700 * 3 && s.now().project.get<Clip>(C(5))->in == sec(10) + 14700 * 3);
    // Картинка и маска — без предела файла
    Project q = p;
    clip(q, 8, 3, kPic, 5, 2);
    CHECK(near_(till(Trim(q, rowsOf(q), {}, C(8), false, 0).to(sec(100), 0, false).project, 8), 107) && near_(at(Trim(q, rowsOf(q), {}, C(7), true, 0).to(-sec(100), 0, false).project, 7), 0));
    // Несколько: у всех на столько же, предел — самый тесный
    Trim m(p, rows, {C(1), C(3)}, C(1), false, sec(900));
    CHECK(near_(till(m.to(sec(2), 0, false).project, 1), 6) && near_(till(m.now().project, 3), 17) && near_(till(m.now().project, 4), 17));
    CHECK(near_(till(m.to(sec(50), 0, false).project, 1), 10) && near_(till(m.now().project, 3), 21));
    // Пара заперта: не мешает и не меняется
    { Track t = *q.get<Track>(T(5)); t.locked = true; q.put(t); clip(q, 9, 5, kSong, 4, 1); }
    CHECK(near_(till(Trim(q, rowsOf(q), {}, C(1), false, sec(900)).to(sec(3), 0, false).project, 1), 7) && near_(till(q, 2), 4));
    // Клип короче 0,1 с можно только удлинить
    clip(q, 10, 3, kFilm, 20, .04);
    CHECK(near_(till(Trim(q, rowsOf(q), {}, C(10), false, 0).to(-sec(1), 0, false).project, 10), 20.04) && near_(till(Trim(q, rowsOf(q), {}, C(10), false, 0).to(sec(1), 0, false).project, 10), 21.04));
}

// Скорость и ход назад: кадр под каждым мигом тот же, что до подрезки
static void speeds() {
    for (const bool back : {false, true}) for (const auto &[num, den] : {std::pair{1, 1}, {3, 2}, {1, 4}, {7, 3}}) {
        Project p = base();
        Clip c = *p.get<Clip>(C(3));
        c.link = {}; c.speedNum = num; c.speedDen = den; c.reversed = back; c.in = sec(4); c.length = sec(4); c.out = c.in + scaled(c.length, num, den);
        p.put(c);
        p.erase<Clip>(C(4));
        for (const bool left : {true, false}) for (const double by : {.6, 1.44, -1.}) {
            Trim t(p, rowsOf(p), {}, C(3), left, sec(900));
            const Project q = t.to(sec(by), 0, false).project;
            const Clip n = *q.get<Clip>(C(3));
            bool good = true;
            for (double x = 10.02; x < 14; x += .04) if (sec(x) >= n.start && sec(x) < n.start + n.length) good = good && std::abs(insideFile(n, sec(x)) - insideFile(c, sec(x))) < 20;
            CHECK(good && n.length > 0 && n.in >= 0 && pieceEnd(n) <= sec(20) + 20);
            // Туда и обратно — как было
            Trim u(q, rowsOf(q), {}, C(3), left, sec(900));
            const Clip o = *u.to(left ? c.start - n.start : c.start + c.length - n.start - n.length, 0, false).project.get<Clip>(C(3));
            CHECK(o.start == c.start && o.length == c.length && std::abs(o.in - c.in) < 20 && std::abs(pieceEnd(o) - pieceEnd(c)) < 20);
        }
    }
}

static void joins_() {
    Project p = base();
    clip(p, 8, 4, kFilm, 4, 6, 0, 2);
    CHECK(setJoin(p, C(1), JoinType::Dissolve));
    // Сосед уехал — перехода нет тем же шагом
    Move m(p, rowsOf(p), {}, C(1), 0);
    m.to(where(0, 2));
    CHECK(!m.drop().get<Clip>(C(1))->joinTo && p.get<Clip>(C(1))->joinTo);
    Trim t(p, rowsOf(p), {}, C(8), true, 0);
    t.to(sec(1), 0, false);
    CHECK(!t.drop().get<Clip>(C(1))->joinTo);
    // Рамка и порядок
    const Rows r = rowsOf(p);
    CHECK(inFrame(r, 0, 5, sec(0), sec(2)) == Picked{C(1), C(2), C(6), C(7)} && inFrame(r, 3, 3, sec(5), sec(12)) == Picked{C(3), C(8)} && inFrame(r, -4, 99, sec(50), sec(60)).empty());
}

// Что бы ни делали мышью, клипы не перекрываются, запертое стоит, а возврат мыши на место возвращает всё
static void chaos() {
    std::mt19937 g(11);
    bool good = true, was = true;
    double worst = 0;
    for (int round = 0; round < 60 && good; ++round) {
        Project p = base();
        for (int i = 20; i < 80; ++i) { const double s = double(g() % 4000) / 25, l = double(3 + g() % 100) / 25; const int t = 3 + int(g() % 4); Project q = p; clip(q, i, t, t < 5 ? kFilm : kSong, s, l, 0, 1); if (clean(q)) p = q; }
        if (round % 3 == 0) { Track t = *p.get<Track>(T(3 + int(g() % 4))); t.locked = true; p.put(t); }
        const Rows rows = rowsOf(p);
        const Picked all = everything(p);
        Picked s;
        for (const Id &id : all) if (g() % 6 == 0) s.insert(id);
        const Id grabbed = *std::next(all.begin(), std::ptrdiff_t(g() % all.size()));
        Move m(p, rows, s, grabbed, sec(5));
        Trim t(p, rows, s, grabbed, g() % 2, sec(5));
        for (int i = 0; i < 40; ++i) {
            const auto t0 = std::chrono::steady_clock::now();
            const Project a = m.to(where(double(int(g() % 8000)) / 50 - 60, int(g() % 7) - 1, g() % 4 == 0, g() % 2 ? .3 : 0)).project, d = m.drop();
            const Project b = t.to(sec(double(int(g() % 2000)) / 100 - 10), g() % 2 ? sec(.3) : 0, false).project;
            worst = std::max(worst, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
            good = good && clean(a) && clean(d) && clean(b);
            if (good != was) { was = good; std::printf("  не чисто: перенос %d, итог %d, подрезка %d\n", clean(a), clean(d), clean(b)); }
            p.each<Clip>([&](const Clip &c) { if (p.get<Track>(c.track)->locked) good = good && d.get<Clip>(c.id) == p.get<Clip>(c.id) && b.get<Clip>(c.id) == p.get<Clip>(c.id); });
        }
        const bool back = same(t.to(0, 0, false).project, p);
        if (!good || !back) std::printf("  раунд %d, назад %d\n", round, back);
        good = good && back;
    }
    std::printf("  случайные правки: движение мыши до %.2f мс\n", worst);
    CHECK(good);
    // Большой проект
    Project p = base();
    for (int i = 0; i < 30000; ++i) { Cue q; q.id = {4, std::uint64_t(i)}; q.track = T(1); q.start = sec(10 + i); q.end = q.start + sec(.5); p.put(q); }
    const Rows rows = rowsOf(p);
    auto t0 = std::chrono::steady_clock::now();
    Move m(p, rows, {}, {4, 500}, 0);
    const double take = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    double one = 1e9;                              // лучший из трёх: заминка занятой машины — не наша медлительность
    for (int again = 0; again < 3; ++again) {
        t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 50; ++i) m.to(where(.01 * i, 0, false, .1));
        one = std::min(one, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 50);
    }
    t0 = std::chrono::steady_clock::now();
    Move every(p, rows, everything(p), {4, 500}, 0);
    every.to(where(1, 0, false, .1));
    std::printf("  30 000 реплик: взять %.1f мс, движение %.2f мс; двигать все сразу %.0f мс\n", take, one, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    CHECK(take < 100 && one < 10);
    t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 10; ++i) every.to(where(1 + .1 * i, 0, false, .1));
    std::printf("  все 30 000 сразу: движение %.1f мс\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 10);
}

// Пресеты: настройки переходят на другой кусок, время и файл — нет
static void presets() {
    Project p = base();
    Clip a = *p.get<Clip>(C(5));
    a.volume = .5; a.fadeIn = sec(1); addSound(a.sounds, SoundFx::Compressor);
    p.put(a);
    CHECK(presetKind(p, C(5)) == PresetKind::Sound && presetKind(p, C(1)) == PresetKind::Video && presetKind(p, C(6)) == PresetKind::Text && presetKind(p, T(6)) == PresetKind::Track && !presetKind(p, T(3)) && !presetKind(p, C(7)));
    const Json set = presetOf(p, C(5));
    const Clip was = *p.get<Clip>(C(4));
    CHECK(usePreset(p, {C(4), C(1), C(6)}, PresetKind::Sound, set));
    const Clip now = *p.get<Clip>(C(4));
    CHECK(now.volume == .5 && now.fadeIn == sec(1) && now.sounds == a.sounds && now.start == was.start && now.length == was.length && now.media == was.media && p.get<Clip>(C(1))->volume == 1);
    CHECK(!usePreset(p, {C(4)}, PresetKind::Sound, set));
    // Обычные настройки тоже переносятся: эффект и громкость снимаются
    Project q = base();
    CHECK(usePreset(p, {C(4)}, PresetKind::Sound, presetOf(q, C(4))) && p.get<Clip>(C(4))->sounds.empty() && p.get<Clip>(C(4))->volume == 1);
    // На запертую дорожку не ставится; дорожка целиком
    { Track t = *p.get<Track>(T(5)); t.locked = true; p.put(t); }
    CHECK(!usePreset(p, {C(4)}, PresetKind::Sound, set));
    { Track t = *p.get<Track>(T(6)); t.volume = .25; p.put(t); t = *p.get<Track>(T(5)); t.locked = false; p.put(t); }
    CHECK(usePreset(p, {T(5)}, PresetKind::Track, presetOf(p, T(6))) && p.get<Track>(T(5))->volume == .25 && p.get<Track>(T(5))->name != p.get<Track>(T(6))->name);
    // Видео и текст
    { Clip c = *p.get<Clip>(C(1)); c.size = 2; c.x = 30; p.put(c); }
    { Clip k = *p.get<Clip>(C(3)); Row r; r.keys = {{sec(1), {{1}, {}}}, {sec(2), {{2}, {}}}}; k.keys.set("size", r); p.put(k); }     // точки прежних настроек вели бы новые
    CHECK(usePreset(p, {C(3)}, PresetKind::Video, presetOf(p, C(1))) && p.get<Clip>(C(3))->keys.empty() && p.get<Clip>(C(3))->size == 2 && p.get<Clip>(C(3))->x == 30);
    Cue c = *p.get<Cue>(C(6)); CueStyle s = styleOf(p, c); s.size = 90; c.style = toJson(s); p.put(c);
    Cue d = c; d.id = C(10); d.start = sec(5); d.end = sec(6); d.style = {}; d.text = "другая"; p.put(d);
    CHECK(usePreset(p, {C(10)}, PresetKind::Text, presetOf(p, C(6))) && styleOf(p, *p.get<Cue>(C(10))).size == 90 && p.get<Cue>(C(10))->text == "другая");
}

// Тянут ниже всех строк — новая дорожка внизу, и её видно сразу; за звук с видео — видео без места уходит вверх
static void sinking() {
    const Project p = base();
    const Rows rows = rowsOf(p);
    const int n = int(rows.rows.size());
    Move m(p, rows, {}, C(5), sec(9.08));
    m.to(where(1, n));
    CHECK(m.now().line < 0 && int(m.now().rows.rows.size()) == n + 1 && m.now().rows.rows.back()->bars.size() == 1 && near_(at(m.now().project, 5), 3));
    const Project d = m.drop();
    CHECK(rowsOf(d).rows.back()->track->type == int(TrackType::Audio) && rowsOf(d).rows.back()->bars.size() == 1 && rowsOf(d).rows.back()->bars[0].id == C(5) && clean(d));
    {   // взяли звук видео: вниз уходит он, видео — на своём месте
        Move a(p, rows, {}, C(2), sec(9.08));
        a.to(where(0, n));
        const Project q = a.drop();
        CHECK(!on(q, 2, 5) && on(q, 1, 4) && near_(at(q, 1), 0) && rowsOf(q).rows.back()->bars[0].id == C(2) && clean(q));
    }
    {   // видео вниз — под свои дорожки, но над звуком
        Move v(p, rows, {}, C(1), sec(9.08));
        v.to(where(0, n));
        const Rows r = rowsOf(v.drop());
        int video = -1, sound = -1;
        for (int i = 0; i < int(r.rows.size()); ++i) { for (const Bar &b : r.rows[std::size_t(i)]->bars) if (b.id == C(1)) video = i; if (sound < 0 && r.rows[std::size_t(i)]->track->type == int(TrackType::Audio)) sound = i; }
        CHECK(video >= 0 && video == sound - 1 && clean(v.now().project));
    }
    {   // тянут за звук туда, где видео занято: перекрёстного затухания нет, видео — на дорожке выше и видно
        Move a(p, rows, {}, C(2), sec(9.08));
        a.to(where(8, 4));
        const Project q = a.drop();
        bool any = false;
        q.each<Clip>([&](const Clip &c) { any = any || c.joinTo; });
        CHECK(!any && near_(at(q, 2), 8) && near_(at(q, 1), 8) && !on(q, 1, 4) && clean(q));
        const double mine = q.get<Track>(q.get<Clip>(C(1))->track)->order, was = q.get<Track>(T(4))->order;
        CHECK(mine < was);
        bool seen = false;
        for (const auto &row : a.now().rows.rows) for (const Bar &b : row->bars) seen = seen || (b.id == C(1) && row->track->id == q.get<Clip>(C(1))->track);
        CHECK(seen);
    }
}

// Звук без видео кладут краем на соседний — перекрёстное затухание; вместе с видео — по-прежнему на другую дорожку
static void crossing() {
    const Project p = base();
    const Rows rows = rowsOf(p);
    Move m(p, rows, {}, C(5), sec(9.08));
    m.to(where(0, 4));                                     // 2…8 с ложится на 0…4 с
    const Project d = m.drop();
    const auto x = crossOf(d, *d.get<Clip>(C(2)));
    CHECK(on(d, 5, 5) && x && x->right == C(5) && near_(double(x->at) / double(kFlicks), 3) && near_(double(x->length) / double(kFlicks), 2) && clean(d));
    CHECK(near_(till(d, 2), 3) && near_(at(d, 5), 3) && d.get<Clip>(C(5))->in == sec(11) && m.now().line < 0);
    CHECK(crossAt(d, *d.get<Clip>(C(5)), false) && !crossAt(d, *d.get<Clip>(C(5)), true) && at(d, 1) == 0 && near_(till(d, 1), 4));
    // Звучат как до переноса: каждый — на своём полном месте
    const auto w = heardWider(d);
    CHECK(w.size() == 2 && w.at(C(2))->length == sec(4) && w.at(C(5))->start == sec(2) && w.at(C(5))->length == sec(6) && w.at(C(5))->in == sec(10) && w.at(C(2))->fadeOut == sec(2) && w.at(C(5))->fadeIn == sec(2));
    // Увели обратно в той же тяге — всё как было
    CHECK(!crossOf(m.to(where(6, 4)).project, *m.now().project.get<Clip>(C(2))) && near_(till(m.now().project, 2), 4));
    // Целиком внутри соседнего — это не наложение краем
    { Project q = p; Clip c = *q.get<Clip>(C(5)); c.length = sec(1); q.put(c); Move k(q, rowsOf(q), {}, C(5), sec(9.08)); k.to(where(-1, 4)); CHECK(!crossOf(k.now().project, *k.now().project.get<Clip>(C(2)))); }
    // Кнопкой: сколько есть звука за краями; сосед ушёл — затухания нет
    {
        Project q = d;
        CHECK(setCross(q, C(2), sec(1)) && crossOf(q, *q.get<Clip>(C(2)))->length == sec(1));
        CHECK(setCross(q, C(2), sec(60)) && crossOf(q, *q.get<Clip>(C(2)))->length <= sec(3));
        Clip c = *q.get<Clip>(C(5)); c.start += sec(1); q.put(c);
        settleJoins(q);
        CHECK(!q.get<Clip>(C(2))->joinTo);
    }
    // Кусок ускорили: за краем файла осталось меньше — затухание короче или его нет
    {
        Project q = d;
        Media f = *q.get<Media>(kFilm); f.duration = sec(4); q.put(f);
        CHECK(near_(double(crossOf(q, *q.get<Clip>(C(2)))->length) / double(kFlicks), 2));
        f.duration = sec(3.5); q.put(f);
        CHECK(near_(double(crossOf(q, *q.get<Clip>(C(2)))->length) / double(kFlicks), 1));
        f.duration = sec(3); q.put(f);
        CHECK(!crossOf(q, *q.get<Clip>(C(2))));
    }
    // Разрез одной записи сводится по прямой: по мощности середина стала бы громче. Копия двух — с переходом
    {
        Project q = base();
        clip(q, 21, 6, kSong, 20, 4, 0, 10); clip(q, 22, 6, kSong, 24, 4, 0, 14);
        CHECK(setCross(q, C(21), sec(1)));
        CHECK(heardWider(q).at(C(21))->fadeOutShape == Fade::Even && heardWider(d).at(C(2))->fadeOutShape == Fade::Smooth);
        Move k(q, rowsOf(q), {C(21), C(22)}, C(21), sec(9.08));
        k.to(where(20, 5, true));
        const Project two = k.drop();
        int joined = 0;
        two.each<Clip>([&](const Clip &c) { if (const auto j = crossOf(two, c)) { ++joined; CHECK(j->length == sec(1)); } });
        CHECK(joined == 2 && clean(two));
    }
    // Дорожка голоса опустела, а под неё тихнет музыка — остаётся
    for (const bool duck : {false, true}) {
        Project q = base();
        if (duck) { Track t = *q.get<Track>(T(5)); t.duck.under = T(6); q.put(t); }
        Move k(q, rowsOf(q), {}, C(5), sec(9.08));
        k.to(where(14, 4));
        const Project r = k.drop();
        CHECK(on(r, 5, 5) && bool(r.get<Track>(T(6))) == duck);
    }
    // Видео со звуком едет на занятое место — звук уходит на другую дорожку
    { Move v(p, rows, {}, C(1), sec(9.08)); v.to(where(8, 3)); const Project q = v.drop(); bool any = false; q.each<Clip>([&](const Clip &c) { any = any || c.joinTo; }); CHECK(!any && !on(q, 2, 5)); }
}

int main() {
#ifdef _WIN32
    std::system("chcp 65001 >nul");
#endif
    moving(); lanes_(); copying(); trimming(); speeds(); joins_(); presets(); sinking(); crossing(); chaos();
    std::printf("Перенос и подрезка: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
