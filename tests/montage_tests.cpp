// Разрез, удаление со сдвигом, подрезка со сдвигом, буфер обмена, «Соединить».
#include "montage.h"
#include "frameindex.h"
#include "join.h"
#include "level.h"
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
static const Id kFilm{1, 1}, kSong{1, 2};

static void track(Project &p, int n, TrackType type, bool main = false) { Track t; t.id = T(n); t.type = int(type); t.order = n; t.main = main; t.name = "д" + std::to_string(n); p.put(t); }
static void lock(Project &p, int n) { Track t = *p.get<Track>(T(n)); t.locked = true; p.put(t); }
static void clip(Project &p, int n, int on, Id media, double start, double length, int link = 0, double in = 0) { Clip c; c.id = C(n); c.track = T(on); c.media = media; c.start = sec(start); c.length = sec(length); c.in = sec(in); if (link) c.link = {7, std::uint64_t(link)}; p.put(c); }
static void cue(Project &p, int n, double from, double to) { Cue q; q.id = C(n); q.track = T(1); q.start = sec(from); q.end = sec(to); q.text = "слова подряд"; p.put(q); }
static void mark(Project &p, int n, double at) { Marker m; m.id = {5, std::uint64_t(n)}; m.time = sec(at); p.put(m); }
// Видео встык 0–4, 4–8, 8–12 со звуком; реплики; маска поперёк; музыка на всё; маркеры
static Project base() {
    Project p;
    ProjectSettings s = *p.settings(); s.fpsNum = 25; p.put(s);
    track(p, 1, TrackType::Subs, true); track(p, 2, TrackType::Mask, true); track(p, 3, TrackType::Video); track(p, 4, TrackType::Video, true); track(p, 5, TrackType::Audio, true); track(p, 6, TrackType::Audio);
    Media m; m.id = kFilm; m.duration = sec(100); m.path = "ф.mp4"; p.put(m);
    m.id = kSong; m.type = 1; m.path = "м.mp3"; p.put(m);
    for (int i = 0; i < 3; ++i) { clip(p, 1 + i * 2, 4, kFilm, i * 4, 4, i + 1, 10 + i * 4); clip(p, 2 + i * 2, 5, kFilm, i * 4, 4, i + 1, 10 + i * 4); }
    cue(p, 11, 1, 2); cue(p, 12, 3, 5); cue(p, 13, 5.2, 7); cue(p, 14, 9, 10);
    Mask k; k.id = C(20); k.track = T(2); k.start = sec(2); k.end = sec(10); Row r; r.keys = {{sec(1), {{1}, {}}}, {sec(7), {{2}, {}}}}; k.keys.set("x", r); p.put(k);
    clip(p, 30, 6, kSong, 0, 12);
    mark(p, 1, 1); mark(p, 2, 6); mark(p, 3, 9);
    return p;
}
static double at(const Project &p, int n) { const auto x = pieceOf(p, C(n)); return x ? double(x->start) / double(kFlicks) : -1; }
static double till(const Project &p, int n) { const auto x = pieceOf(p, C(n)); return x ? double(x->end) / double(kFlicks) : -1; }
static bool near_(double a, double b) { return std::abs(a - b) < 1e-6; }
static bool clean(const Project &p) {
    for (const auto &r : rowsOf(p).rows) for (std::size_t i = 0; i < r->bars.size(); ++i) if (r->bars[i].start < 0 || r->bars[i].end <= r->bars[i].start || (i && r->bars[i].start < r->bars[i - 1].end)) return false;
    return true;
}
static std::string json(const Object &o) { return o.json().dump(); }
static int count(const Project &p) { return int(p.table(Kind::Clip).size() + p.table(Kind::Cue).size() + p.table(Kind::Mask).size()); }
static std::vector<double> marks(const Project &p) { std::vector<double> v; p.each<Marker>([&](const Marker &m) { v.push_back(double(m.time) / double(kFlicks)); }); std::sort(v.begin(), v.end()); return v; }

static void cutting() {
    Project p = base();
    std::vector<Id> right;
    CHECK(cutPiece(p, C(3), sec(5.01), &right) == Cut::Done && right.size() == 2 && near_(till(p, 3), 5) && near_(till(p, 4), 5) && clean(p));
    const Clip a = *p.get<Clip>(C(3)), b = *p.get<Clip>(right[0]), s = *p.get<Clip>(right[1]);
    CHECK(b.start == sec(5) && b.start + b.length == sec(8) && b.in == sec(15) && a.link == Id{7, 2} && b.link && b.link == s.link && !(b.link == a.link));
    CHECK(s.fadeIn == sec(.01) && p.get<Clip>(C(4))->fadeOut == sec(.01));
    // Реплика: слова целиком у обеих половин; маска: ключи у обеих, движение то же
    right.clear();
    CHECK(cutPiece(p, C(12), sec(4), &right) == Cut::Done && p.get<Cue>(right[0])->text == "слова подряд" && p.get<Cue>(C(12))->text == "слова подряд");
    right.clear();
    const auto value = [&](const Id &id, double t) { const auto m = p.get<Mask>(id); return valueAt(*m->keys.find("x"), sec(t) - m->start).n[0]; };
    const double was = value(C(20), 6);
    CHECK(cutPiece(p, C(20), sec(5), &right) == Cut::Done && near_(value(right[0], 6), was) && near_(value(right[0], 5), value(C(20), 5)));
    // У самого края нельзя; у одиночного звука — до отсчёта
    p = base();
    CHECK(cutPiece(p, C(3), sec(4), nullptr) == Cut::Close && cutPiece(p, C(3), sec(4.01), nullptr) == Cut::Close && cutPiece(p, C(3), sec(9), nullptr) == Cut::Nothing && same(p, base()));
    CHECK(cutPiece(p, C(3), sec(4.04), nullptr) == Cut::Done && cutPiece(p, C(30), 14700 * 9 + 60) == Cut::Done && p.get<Clip>(C(30))->length == 14700 * 9);
    // Запертая пара не режется; правая половина ни с чем не сцеплена
    p = base();
    lock(p, 5);
    right.clear();
    CHECK(cutPiece(p, C(3), sec(6), &right) == Cut::Done && right.size() == 1 && !p.get<Clip>(right[0])->link && near_(till(p, 4), 8) && cutPiece(p, C(4), sec(6)) == Cut::Nothing);
    // Ctrl+B: выделенное под курсором; не под курсором — ничего; ничего не выделено — верхнее видимое видео
    p = base();
    CHECK(cutAt(p, {C(1), C(11)}, sec(6)) == Cut::Nothing && count(p) == count(base()));
    CHECK(cutAt(p, {C(3), C(4), C(13)}, sec(6)) == Cut::Done && count(p) == count(base()) + 3);
    clip(p, 40, 3, kFilm, 0, 2);
    CHECK(cutAt(p, {}, sec(1)) == Cut::Done && near_(till(p, 40), 1) && near_(till(p, 1), 4));
    { Track t = *p.get<Track>(T(3)); t.visible = false; p.put(t); }
    CHECK(cutAt(p, {}, sec(1.5)) == Cut::Done && near_(till(p, 1), 1.52));
    // Скорость и ход назад: кадр в каждом месте прежний
    for (const bool back : {false, true}) for (const auto &[n, d] : {std::pair{1, 1}, {5, 2}, {1, 3}}) {
        p = base();
        Clip c = *p.get<Clip>(C(3));
        c.link = {}; c.speedNum = n; c.speedDen = d; c.reversed = back; c.out = c.in + scaled(c.length, n, d);
        p.put(c);
        right.clear();
        CHECK(cutPiece(p, C(3), sec(5.6), &right) == Cut::Done);
        bool good = true;
        for (double t = 4.02; t < 8; t += .04) { const Clip &h = *p.get<Clip>(sec(t) < sec(5.6) ? C(3) : right[0]); good = good && std::abs(insideFile(h, sec(t)) - insideFile(c, sec(t))) < 20; }
        CHECK(good);
    }
    // Переход: разрез внутри убирает, правее — остаётся у правой половины
    p = base();
    CHECK(setJoin(p, C(1), JoinType::Dissolve) && setJoin(p, C(3), JoinType::Wipe));
    Project q = p;
    right.clear();
    cutPiece(q, C(3), sec(6), &right);
    CHECK(q.get<Clip>(C(1))->joinTo == C(3) && !q.get<Clip>(C(3))->joinTo && q.get<Clip>(right[0])->joinTo == C(5));
    q = p;
    cutPiece(q, C(3), sec(4.12));
    CHECK(!q.get<Clip>(C(1))->joinTo);
}

// Копия не уходит на скрытую дорожку: на видео её не увидеть
static void hiddenLane() {
    for (const bool seen : {true, false}) {
        Project p;
        const auto lane = [&](int n, bool on) { Track t; t.id = {2, std::uint64_t(n)}; t.type = int(TrackType::Image); t.order = n; t.visible = on; p.put(t); return t.id; };
        const Id high = lane(1, seen), low = lane(2, true);
        Clip c; c.id = {3, 1}; c.track = low; c.length = sec(2); p.put(c);
        const Pasted d = duplicate(p, {c.id});
        CHECK(d.pieces.size() == 1);
        for (const Id &id : d.pieces) CHECK((d.project.get<Clip>(id)->track == high) == seen);
    }
}

// Дырка закрывается, только если над ней и под ней ничего чужого; остальное удаление не трогает
static void neighbours() {
    const Project full = base();
    Erased e = erase(full, {C(3)}, {});
    CHECK(!pieceOf(e.project, C(3)) && !pieceOf(e.project, C(4)) && !e.shifted && near_(at(e.project, 5), 8));
    CHECK(pieceOf(e.project, C(13)) && near_(till(e.project, 12), 5) && near_(at(e.project, 14), 9) && near_(till(e.project, 30), 12) && e.project.table(Kind::Mask).size() == 1 && count(e.project) == count(full) - 2);
    e = erase(full, {C(1)}, {});
    CHECK(pieceOf(e.project, C(11)) && near_(at(e.project, 3), 4) && !e.shifted);
    // Копия — на то же время, видео и его звук снова пара
    const Pasted d = duplicate(full, {C(3)});
    CHECK(d.pieces.size() == 2 && clean(d.project));
    Id link;
    for (const Id &id : d.pieces) { const auto c = d.project.get<Clip>(id); CHECK(c && c->start == sec(4) && c->length == sec(4) && c->link && !(c->link == full.get<Clip>(C(3))->link) && (!link || link == c->link)); link = c->link; }
    for (const Id &id : d.pieces) if (const auto t = d.project.get<Track>(d.project.get<Clip>(id)->track); t->type == int(TrackType::Video)) CHECK(t->order < full.get<Track>(T(4))->order);
}

static void erasing() {
    Project p_ = base();                                       // без субтитров, маски и музыки: закрывать дырку ничто не мешает
    for (const int n : {11, 12, 13, 14}) p_.erase<Cue>(C(n));
    p_.erase<Mask>(C(20));
    p_.erase<Clip>(C(30));
    const Project p = p_;
    // Середина: всё правее подъехало, лежавшее над куском ушло, края подрезаны
    Erased e = erase(p, {C(3)}, {});
    CHECK(near_(at(e.project, 5), 4) && near_(at(e.project, 6), 4) && !pieceOf(e.project, C(3)) && !pieceOf(e.project, C(4)) && e.shifted == sec(4) && clean(e.project));
    CHECK((marks(e.project) == std::vector<double>{1, 5}));
    CHECK(e.moved(sec(2)) == sec(2) && e.moved(sec(6)) == sec(4) && e.moved(sec(10)) == sec(6));
    // Выключено — дырка остаётся
    e = erase(p, {C(3)}, {false, false});
    CHECK(near_(at(e.project, 5), 8) && !e.shifted);
    // Место занято другим видео — тоже
    Project q = p;
    clip(q, 40, 3, kFilm, 5, 1);
    CHECK(near_(at(erase(q, {C(3)}, {}).project, 5), 8) && near_(at(erase(q, {C(40)}, {}).project, 5), 8));
    // Начало: к нулю; только «Сдвигать к началу»
    e = erase(p, {C(1)}, {false, true});
    CHECK(near_(at(e.project, 3), 0) && e.shifted == sec(4));
    CHECK(near_(at(erase(p, {C(1)}, {false, false}).project, 3), 4));
    // Несколько: справа налево
    e = erase(p, {C(1), C(5)}, {});
    CHECK(near_(at(e.project, 3), 0) && e.shifted == sec(8) && clean(e.project));
    e = erase(p, {C(1), C(3), C(5)}, {});
    CHECK(!e.project.table(Kind::Cue).size() && !e.project.table(Kind::Mask).size() && e.shifted == sec(12));
    // Запертое стоит и не режется
    q = base();
    lock(q, 1); lock(q, 5);
    e = erase(q, {C(3), C(13)}, {});                           // запертая реплика на этом месте осталась — дырка тоже
    CHECK(near_(at(e.project, 13), 5.2) && near_(at(e.project, 4), 4) && near_(at(e.project, 6), 8) && near_(at(e.project, 5), 8) && !e.shifted);
}

static void rippling() {
    const Project p = base();
    const Rows rows = rowsOf(p);
    // Правый край длиннее: всё правее отодвинулось, пересекающие разрезаны
    Ripple r(p, rows, C(3), false, 0);
    Project q = r.to(sec(1.01), 0).project;
    CHECK(near_(till(q, 3), 9) && near_(till(q, 4), 9) && near_(at(q, 5), 9) && near_(at(q, 14), 10) && near_(at(q, 13), 5.2) && clean(q) && (marks(q) == std::vector<double>{1, 6, 10}));
    CHECK(q.table(Kind::Mask).size() == 2 && r.moved(sec(8)) == sec(9) && r.moved(sec(7)) == sec(7));
    // Короче: подъехало; пересекающие лишились куска
    q = r.to(-sec(1), 0).project;
    CHECK(near_(till(q, 3), 7) && near_(at(q, 5), 7) && near_(at(q, 14), 8) && clean(q));
    double song = 0;
    q.each<Clip>([&](const Clip &c) { if (c.track == T(6)) song += double(c.length) / double(kFlicks); });
    CHECK(near_(song, 11) && r.now().edge == sec(6.96));
    // Не дальше, чем пускают клипы слева: реплика 13 кончается на 7, 14 начинается на 9
    CHECK(near_(till(r.to(-sec(3.5), 0).project, 3), 6) && clean(r.now().project));
    CHECK(same(r.to(0, 0).project, p) && !r.changed());
    // Левый край: клип на месте, меняется его начало в файле, всё правее едет
    Ripple l(p, rows, C(3), true, 0);
    q = l.to(sec(.8), 0).project;
    CHECK(near_(at(q, 3), 4) && near_(till(q, 3), 7.2) && q.get<Clip>(C(3))->in == sec(14.8) && near_(at(q, 5), 7.2) && near_(at(q, 13), 4.4) && clean(q));
    q = l.to(-sec(2), 0).project;
    CHECK(near_(at(q, 3), 4) && near_(till(q, 3), 10) && q.get<Clip>(C(3))->in == sec(12) && near_(at(q, 5), 10) && near_(at(q, 13), 7.2) && clean(q));
    // Запертые стоят
    Project k = p;
    lock(k, 1); lock(k, 6);
    q = Ripple(k, rowsOf(k), C(3), false, 0).to(sec(2), 0).project;
    CHECK(near_(at(q, 14), 9) && q.get<Clip>(C(30))->length == sec(12) && near_(at(q, 5), 10));
    // Магнит — к курсору
    Ripple g(p, rows, C(3), false, sec(6.5));
    CHECK(near_(till(g.to(-sec(1.4), sec(.3)).project, 3), 6.48) && g.now().caught == sec(6.5));
    // Одиночный звук сдвигает остальное на целые кадры
    Project a = p;
    clip(a, 41, 6, kSong, 20, 2); clip(a, 42, 6, kSong, 23, 2);
    q = Ripple(a, rowsOf(a), C(41), false, 0).to(sec(.333), 0).project;
    CHECK(near_(at(q, 42), 23.32));
}

static void clipboard() {
    const Project p = base();
    Clipboard c = copyOut(p, {C(3), C(13)});
    CHECK(!c.empty() && c.start == sec(4) && c.part.table(Kind::Clip).size() == 2 && copyOut(p, {}).empty());
    Pasted r = pasteIn(p, c, sec(20.01));
    CHECK(r.pieces.size() == 3 && clean(r.project) && rowsOf(r.project).rows.size() == 6);
    int video = 0;
    Id link;
    for (const Id &id : r.pieces) {
        const auto x = *pieceOf(r.project, id);
        if (x.track == T(4)) { ++video; CHECK(x.start == sec(20) && x.end == sec(24)); link = x.link; }
        if (x.kind == Kind::Cue) CHECK(near_(double(x.start) / double(kFlicks), 21.2) && x.track == T(1));
    }
    CHECK(video == 1 && link && !(link == Id{7, 2}));
    // Занято: видео — на верхнюю свободную; звук — на новую, раз и музыка занята
    r = pasteIn(p, c, sec(2));
    CHECK(clean(r.project) && std::any_of(r.pieces.begin(), r.pieces.end(), [&](const Id &id) { return pieceOf(r.project, id)->track == T(3); }) && rowsOf(r.project).rows.size() == 8);
    // Половина пары
    Project q = p;
    lock(q, 5);
    r = pasteIn(q, copyOut(q, {C(3)}), sec(30));
    CHECK(r.pieces.size() == 1 && !r.project.get<Clip>(*r.pieces.begin())->link && !(r.project.get<Clip>(*r.pieces.begin())->track == T(5)));
    // Переход едет вместе с обоими клипами
    q = p;
    setJoin(q, C(1), JoinType::Dissolve);
    r = pasteIn(q, copyOut(q, {C(1), C(3)}), sec(30));
    int joins = 0;
    for (const Id &id : r.pieces) if (const auto k = r.project.get<Clip>(id); k && k->joinTo) { ++joins; CHECK(r.pieces.contains(k->joinTo)); }
    CHECK(joins == 1);
    CHECK(!pasteIn(q, copyOut(q, {C(1)}), sec(30)).project.table(Kind::Clip).size() == 0);
    // Другой проект: файлы и дорожки приезжают, частота кадров другая
    Project other;
    { ProjectSettings s = *other.settings(); s.fpsNum = 30; other.put(s); }
    r = pasteIn(other, copyOut(p, everything(p)), sec(1));
    CHECK(int(r.pieces.size()) == count(p) && clean(r.project) && r.project.table(Kind::Media).size() == 2);
    const Grid g(r.project);
    bool grid = true, files = true;
    for (const Id &id : r.pieces) { const auto x = *pieceOf(r.project, id); grid = grid && g.snap(x.start) == x.start && g.snap(x.end) == x.end; if (const auto k = r.project.get<Clip>(id)) files = files && r.project.get<Media>(k->media); }
    CHECK(grid && files);
    // Тот же файл под другим номером второй раз не добавляется
    Media m = *p.get<Media>(kFilm); m.id = {1, 77};
    Project has; has.put(m);
    r = pasteIn(has, copyOut(p, {C(1)}), 0);
    CHECK(r.project.table(Kind::Media).size() == 1 && r.project.get<Clip>(*r.pieces.begin())->media == m.id);
}

static void groups() {
    Project p = base();
    CHECK(!canGroup(p, {C(1)}) && !canGroup(p, {C(1), C(2)}) && canGroup(p, {C(1), C(11)}) && canUngroup(p, {C(1)}) && !canUngroup(p, {C(11)}));
    group(p, {C(1), C(11)});
    CHECK(p.get<Clip>(C(1))->group && p.get<Clip>(C(1))->group == p.get<Clip>(C(2))->group && p.get<Cue>(C(11))->group == p.get<Clip>(C(1))->group);
    CHECK((together(p, {C(11)}) == Picked{C(1), C(2), C(11)}) && !canGroup(p, {C(1), C(11)}));
    // Двигаются вместе, режутся порознь, копия — своя группа
    Move m(p, rowsOf(p), {}, C(11), 0);
    CHECK(near_(at(m.to([] { Move::Where w; w.by = sec(20); w.row = 0; return w; }()).project, 1), 20) && near_(at(m.now().project, 2), 20));
    Pasted r = pasteIn(p, copyOut(p, {C(11)}), sec(30));
    Id mark_;
    bool one = true;
    for (const Id &id : r.pieces) { const auto x = *pieceOf(r.project, id); if (mark_) one = one && x.group == mark_; mark_ = x.group; }
    CHECK(r.pieces.size() == 3 && one && mark_ && !(mark_ == p.get<Clip>(C(1))->group));
    Project q = p;
    CHECK(cutPiece(q, C(1), sec(1.4)) == Cut::Done && near_(till(q, 11), 2) && near_(till(q, 2), 1.4));
    // Остался один — метки нет
    q = erase(p, {C(1), C(2), C(11)}, {false, false}).project;
    CHECK(!pieceOf(q, C(1)));
    q = p;
    lock(q, 4); lock(q, 5);
    ungroup(p, {C(1)});
    CHECK(!p.get<Clip>(C(1))->group && !p.get<Clip>(C(1))->link && !p.get<Clip>(C(2))->link && !p.get<Cue>(C(11))->group);
    CHECK(near_(at(erase(p, {C(1)}, {false, false}).project, 2), 0));
}

// Случайные правки подряд: ничего не перекрывается, запертое стоит, видео и звук не расходятся
static void chaos() {
    std::mt19937 g(17);
    bool good = true;
    for (int round = 0; round < 80 && good; ++round) {
        Project p = base();
        for (int i = 50; i < 90; ++i) { Project q = p; const double s = double(g() % 1500) / 25, l = double(3 + g() % 80) / 25; if (i % 3) clip(q, i, 3 + int(g() % 4), kFilm, s, l, 0, 5); else cue(q, i, s, s + l); if (clean(q)) p = q; }
        const int shut = round % 4 ? 0 : 1 + int(g() % 6);
        if (shut) lock(p, shut);
        for (int step = 0; step < 12 && good; ++step) {
            const Project was = p;
            const Picked all = everything(p);
            if (all.empty()) break;
            const Id one = *std::next(all.begin(), std::ptrdiff_t(g() % all.size()));
            Picked some;
            for (const Id &id : all) if (g() % 8 == 0) some.insert(id);
            const std::int64_t t = sec(double(g() % 1500) / 25);
            const int what = int(g() % 7);
            if (what == 0) cutPiece(p, one, t);
            else if (what == 1) cutAt(p, some, t);
            else if (what == 2) p = erase(p, some, {g() % 2 == 0, g() % 2 == 0}).project;
            else if (what == 3) { Ripple r(p, rowsOf(p), one, g() % 2, t); r.to(sec(double(int(g() % 400)) / 50 - 4), g() % 2 ? sec(.2) : 0); p = r.drop(); }
            else if (what == 4) p = pasteIn(p, copyOut(p, some), t).project;
            else if (what == 5) p = duplicate(p, some).project;
            else if (g() % 2) group(p, some);
            else ungroup(p, some);
            good = clean(p);
            if (shut) was.each<Clip>([&](const Clip &c) { if (c.track == T(shut)) good = good && p.get<Clip>(c.id) && json(*p.get<Clip>(c.id)) == json(c); });
            if (shut != 4 && shut != 5) good = good && apart(p).empty();
            if (!good) std::printf("  раунд %d, шаг %d, правка %d, заперта %d, чисто %d, разошлись %zu\n", round, step, what, shut, clean(p), apart(p).size());
        }
    }
    CHECK(good);
    // Часовой проект
    Project p = base();
    for (int i = 0; i < 30000; ++i) { Cue q; q.id = {4, std::uint64_t(i)}; q.track = T(1); q.start = sec(20 + i); q.end = q.start + sec(.5); p.put(q); }
    const auto t0 = std::chrono::steady_clock::now();
    p.erase<Cue>(C(12)); p.erase<Cue>(C(13)); p.erase<Mask>(C(20)); p.erase<Clip>(C(30));       // чужого на этом месте нет — дырка закрывается
    const Erased e = erase(p, {C(3)}, {});
    std::printf("  30 000 реплик: удалить кусок и сдвинуть всё правее — %.0f мс\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    CHECK(e.shifted == sec(4));
}

int main() {
#ifdef _WIN32
    std::system("chcp 65001 >nul");
#endif
    cutting(); hiddenLane(); neighbours(); erasing(); rippling(); clipboard(); groups(); chaos();
    std::printf("Разрез и сдвиг: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
