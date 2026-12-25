// Составной клип: виды проекта, свернуть и распаковать.
#include "compound.h"
#include "frameindex.h"
#include "join.h"
#include "montage.h"
#include "speed.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace core;
static std::int64_t sec(double s) { return std::int64_t(std::llround(s * double(kFlicks))); }
static const Id V1{2, 1}, V2{2, 2}, A1{2, 3}, A2{2, 4}, S1{2, 5}, F{3, 1}, G{3, 2};
static const Id A{1, 1}, Aa{1, 2}, B{1, 3}, Ba{1, 4}, X{1, 5}, M{1, 6}, Q{1, 7};
template <class T = Clip> static T get(const Project &p, const Id &id) { const auto x = p.get<T>(id); return x ? *x : T{}; }

// Видео A (0–5) и B (5–8) со звуком, X сверху (2–4), музыка M (0–10), реплика Q (1–3)
static Project project() {
    Project p;
    ProjectSettings s; s.fpsNum = 25; s.rangeIn = sec(1); s.rangeOut = sec(9); p.put(s);
    const auto track = [&](const Id &id, TrackType t, const char *name, double order, bool main) { Track x; x.id = id; x.type = int(t); x.name = name; x.order = order; x.main = main; p.put(x); };
    track(S1, TrackType::Subs, "Субтитры 1", -2, true); track(V2, TrackType::Video, "Видео 2", -1, false); track(V1, TrackType::Video, "Видео 1", 0, true);
    track(A1, TrackType::Audio, "Голос", 1, true); track(A2, TrackType::Audio, "Музыка", 2, false);
    for (const Id &id : {F, G}) { Media m; m.id = id; m.path = id == F ? "a.mp4" : "m.mp3"; m.type = id == F ? 0 : 1; m.duration = sec(60); p.put(m); }
    const auto clip = [&](const Id &id, const Id &on, const Id &file, double at, double length, double in, int link) { Clip c; c.id = id; c.track = on; c.media = file; c.start = sec(at); c.length = sec(length); c.in = sec(in); if (link) c.link = {4, std::uint64_t(link)}; p.put(c); };
    clip(A, V1, F, 0, 5, 0, 1); clip(Aa, A1, F, 0, 5, 0, 1); clip(B, V1, F, 5, 3, 20, 2); clip(Ba, A1, F, 5, 3, 20, 2); clip(X, V2, F, 2, 2, 40, 0); clip(M, A2, G, 0, 10, 0, 0);
    Cue q; q.id = Q; q.track = S1; q.start = sec(1); q.end = sec(3); q.text = "Привет"; p.put(q);
    return p;
}
static int count(const Project &p) { return int(p.table(Kind::Clip).size() + p.table(Kind::Cue).size()); }

static void views() {
    const Project p = project();
    CHECK(!viewOf(p).whole && same(viewOf(p), p) && same(wholeOf(p), p));     // составных нет — вид и есть проект
    const Compounded c = compound(p, {B, X}, "Составной");
    CHECK(c.clip && c.project.whole && count(c.project) == 5);                // A, Aa, M, Q и сам составной
    const Project all = wholeOf(c.project);
    CHECK(!all.whole && count(all) == 8 && same(wholeOf(viewOf(all)), all));
    const Clip k = get(c.project, c.clip);
    CHECK(k.start == sec(2) && k.length == sec(6) && get<Media>(c.project, k.media).name == "Составной 1" && isCompound(c.project, k));
    const auto in = contentOf(c.project, k.media);
    CHECK(in && count(*in) == 3 && get(*in, X).start == 0 && get(*in, B).start == sec(3) && get(*in, Ba).start == sec(3) && in->settings()->rangeIn == -1 && projectEnd(*in) == sec(6));
    CHECK(get(*in, B).link == get(*in, Ba).link && get(*in, B).link);
    {   // Водяной знак и обложка — у всего ролика: внутри их нет, правка внутри их не теряет
        Project marked = all;
        ProjectSettings q = *marked.settings();
        q.mark = Json(Json::Object());
        q.mark.set("text", "@laserbik");
        marked.put(q);
        const Project inside = viewOf(marked, k.media);
        CHECK(inside.at && inside.settings()->mark.isNull() && wholeOf(inside).settings()->mark.dump() == q.mark.dump() && !viewOf(marked).settings()->mark.isNull());
    }
    // Правка внутри: снаружи цела, длина составного выросла
    Project e = *in;
    Clip z = get(e, B); z.start = sec(4); e.put(z);
    Clip fresh = z; fresh.id = {9, 9}; fresh.link = {}; fresh.start = sec(10); e.put(fresh);
    e.erase<Clip>(X);
    const Project w = wholeOf(e);
    CHECK(count(w) == 8 && get(w, {9, 9}).inside == k.media && !w.get<Clip>(X) && get<Media>(w, k.media).duration == sec(13) && w.settings()->rangeIn == sec(1) && get(w, c.clip).length == sec(6));
    // Вид, который обновляется сам
    Viewer v;
    CHECK(same(v.look(all, {}), viewOf(all)) && same(v.look(w, {}), viewOf(w)) && v.look(w, {}).whole);
    CHECK(same(v.look(w, k.media), viewOf(w, k.media)) && v.look(w, k.media).at == k.media);
    CHECK(same(v.look(all, k.media), *in) && same(v.look(p, {}), p) && !v.look(p, {}).whole);
    CHECK(same(v.look(all, {}), viewOf(all)));
}

static void folding() {
    const Project p = project();
    // Место — верхняя из дорожек, с которых взяли; занята — выше
    Compounded c = compound(p, {A, B}, "Составной");
    CHECK(get(c.project, c.clip).track == V1 && get(c.project, c.clip).start == 0 && count(c.project) == 4);
    c = compound(p, {A, X}, "Составной");
    CHECK(get(c.project, c.clip).track == V2);
    c = compound(p, {A, Q}, "Составной");                  // реплика уходит внутрь; X мешает только на своей дорожке
    CHECK(get(c.project, c.clip).track == V1 && !c.project.get<Cue>(Q) && c.project.get<Track>(S1));
    c = compound(p, {Q}, "Составной");                     // над видео: ниже его закрыло бы
    CHECK(c.project.get<Track>(get(c.project, c.clip).track)->order < 0 && get(c.project, c.clip).track != V2);
    CHECK(!compound(p, {}, "Составной").clip);
    // Второй получает следующий номер, внутри может лежать другой
    c = compound(p, {A}, "Составной");
    const Compounded two = compound(c.project, {c.clip, B}, "Составной");
    const Id outer = get(two.project, two.clip).media, inner = get(c.project, c.clip).media;
    CHECK(get<Media>(two.project, outer).name == "Составной 2" && holds(two.project, outer, inner) && !holds(two.project, inner, outer) && holds(two.project, inner, inner));
    CHECK(contentOf(two.project, outer) && contentOf(*contentOf(two.project, outer), inner) && count(*contentOf(*contentOf(two.project, outer), inner)) == 2);
    CHECK(renameCompound(c.project, inner, "Заставка") && get<Media>(c.project, inner).name == "Заставка" && !renameCompound(c.project, inner, "") && !renameCompound(c.project, F, "Нет"));
    // Переход к клипу, который остался снаружи, пропадает; между своими — остаётся
    Project j = p;
    setJoin(j, A, JoinType::Slide);
    c = compound(j, {A}, "Составной");
    CHECK(!get(*contentOf(c.project, get(c.project, c.clip).media), A).joinTo);
    c = compound(j, {A, B}, "Составной");
    CHECK(get(*contentOf(c.project, get(c.project, c.clip).media), A).joinTo == B);
    // Разрезать можно: обе половины смотрят в одно содержимое
    Project cut = c.project;
    CHECK(cutPiece(cut, c.clip, sec(3)) == Cut::Done && count(cut) == 5);
}

static void sounds() {
    Project p = project();
    Track v = get<Track>(p, A1); v.volume = .5; v.balance = 20; p.put(v);
    Track m = get<Track>(p, A2); m.duck.under = A1; m.solo = true; p.put(m);
    // Настройки дорожек — внутрь, «тихнет под» — под новую
    Compounded c = compound(p, {A, B, M}, "Составной");
    Project in = *contentOf(c.project, get(c.project, c.clip).media);
    Track voice, music;
    in.each<Track>([&](const Track &t) { if (t.name == "Голос") voice = t; if (t.name == "Музыка") music = t; });
    CHECK(voice.volume == .5 && voice.balance == 20 && voice.origin == A1 && music.duck.under == voice.id && !music.solo && c.parted.empty());
    // Ведущая ушла внутрь — приглушать нечем
    c = compound(p, {A, B}, "Составной");
    CHECK(c.parted.size() == 1 && c.parted[0].first == "Музыка" && c.parted[0].second == "Голос");
    c = compound(p, {M}, "Составной");
    CHECK(get(c.project, c.clip).track == A2);             // только звук с одной дорожки — на ней, внутри без настроек
    in = *contentOf(c.project, get(c.project, c.clip).media);
    in.each<Track>([&](const Track &t) { CHECK(t.volume == 1 && !t.duck.under && t.origin == A2); });
    Project q = p;
    ungroup(q, {A});
    c = compound(q, {Aa, M}, "Составной");
    CHECK(get<Track>(c.project, get(c.project, c.clip).track).type == int(TrackType::Audio) && get(c.project, c.clip).track != A1 && get(c.project, c.clip).track != A2 && c.project.get<Clip>(A));
}

static void unfolding() {
    const Project p = project();
    Compounded c = compound(p, {A, B, X, Q}, "Составной");
    Unpacked u = unpack(c.project, c.clip);
    CHECK(u.result == Unpacked::Result::Done && !u.lost && u.pieces.size() == 6 && !u.project.whole && count(u.project) == 7);
    const auto at = [&](const Project &q, const Id &track, double t) { Clip r; q.each<Clip>([&](const Clip &k) { if (k.track == track && k.start <= sec(t) && k.start + k.length > sec(t)) r = k; }); return r; };
    CHECK(at(u.project, V1, 1).start == 0 && at(u.project, V1, 6).start == sec(5) && at(u.project, V1, 6).in == sec(20) && at(u.project, V2, 3).in == sec(40) && at(u.project, A1, 6).link == at(u.project, V1, 6).link && at(u.project, V1, 6).link);
    int cues = 0;
    u.project.each<Cue>([&](const Cue &q) { ++cues; CHECK(q.track == S1 && q.start == sec(1) && q.end == sec(3)); });
    CHECK(cues == 1);
    // Подрезанный: лишнее внутри остаётся за краем
    Project s = c.project;
    shiftEdge(s, c.clip, true, sec(1));
    shiftEdge(s, c.clip, false, -sec(1));
    u = unpack(s, c.clip);
    CHECK(at(u.project, V1, 2).start == sec(1) && at(u.project, V1, 2).in == sec(1) && at(u.project, V1, 6).length == sec(2));
    // Вдвое быстрее и назад
    const Id one[]{c.clip};
    s = setPace(c.project, one, {{2, 1}, false, true}).project;
    CHECK(get(s, c.clip).length == sec(4));
    u = unpack(s, c.clip);
    CHECK(at(u.project, V1, 1).length == sec(2.5) || std::abs(at(u.project, V1, 1).length - sec(2.5)) <= sec(.04));
    CHECK(at(u.project, V1, 1).speedNum == 2 * at(u.project, V1, 1).speedDen);
    s = setPace(c.project, one, {{1, 1}, true, true}).project;
    u = unpack(s, c.clip);
    CHECK(at(u.project, V1, 1).reversed && at(u.project, V1, 1).in == sec(20) && at(u.project, V1, 1).length == sec(3) && at(u.project, V1, 5).in == 0);
    s = setPace(c.project, one, {{10, 1}, false, true}).project;
    { s = viewOf(wholeOf(s)); Project in = *contentOf(s, get(s, c.clip).media); Clip k = get(in, A); k.speedNum = 2; k.out = sec(10); in.put(k); s = viewOf(wholeOf(in)); }
    CHECK(unpack(s, c.clip).result == Unpacked::Result::Fast);
    // Прежняя дорожка занята — новая с её настройками
    s = c.project;
    { Clip k; k.id = {7, 7}; k.track = V2; k.media = F; k.start = sec(1); k.length = sec(5); s.put(k); }
    if (get(s, c.clip).track == V2) { Clip k = get(s, c.clip); k.track = V1; s.put(k); }
    u = unpack(s, c.clip);
    CHECK(u.result == Unpacked::Result::Done && at(u.project, V2, 3).id == Id{7, 7});
    // Нахлёстов нет
    std::map<Id, std::vector<std::pair<std::int64_t, std::int64_t>>> rows;
    u.project.each<Clip>([&](const Clip &k) { rows[k.track].push_back({k.start, k.start + k.length}); });
    for (auto &[id, l] : rows) { std::sort(l.begin(), l.end()); for (std::size_t i = 1; i < l.size(); ++i) CHECK(l[i].first >= l[i - 1].second); }
    { Clip k = get(c.project, c.clip); k.volume = .3; s = c.project; s.put(k); }
    CHECK(unpack(s, c.clip).lost && unpack(p, A).result == Unpacked::Result::Nothing);
}

// Буфер обмена: в тот же проект, в другой, внутрь самого себя
static void copying() {
    const Project p = project();
    const Compounded inner = compound(p, {A}, "Составной");
    const Compounded c = compound(inner.project, {inner.clip, B}, "Составной");
    const Id media = get(c.project, c.clip).media;
    const Clipboard board = copyOut(c.project, {c.clip});
    CHECK(board.part.whole && board.part.table(Kind::Clip).size() == 1 && board.part.get<Media>(F));
    Pasted r = pasteIn(c.project, board, sec(20));
    CHECK(r.pieces.size() == 1 && get(r.project, *r.pieces.begin()).media == media && r.project.whole && count(wholeOf(r.project)) == count(wholeOf(c.project)) + 1);
    // Другой проект: приехало всё, что внутри, и вложенное тоже
    Project other;
    Track t; t.id = {8, 1}; t.main = true; other.put(t);
    r = pasteIn(other, board, 0);
    const Project w = wholeOf(r.project);
    CHECK(r.pieces.size() == 1 && r.project.whole && w.table(Kind::Clip).size() == 6 && w.get<Media>(F));      // сам, вложенный, A, Aa, B, Ba
    const auto in = contentOf(r.project, media);
    CHECK(in && in->table(Kind::Clip).size() == 3 && contentOf(*in, get(inner.project, inner.clip).media));
    CHECK(same(viewOf(w), r.project));
    // Внутрь самого себя нельзя, ни прямо, ни через вложенный
    CHECK(pasteIn(*contentOf(c.project, media), board, 0).pieces.empty());
    CHECK(pasteIn(*contentOf(c.project, get(inner.project, inner.clip).media), board, 0).pieces.empty());
    const Clipboard plain = copyOut(p, {X});
    CHECK(pasteIn(*contentOf(c.project, media), plain, 0).pieces.size() == 1);
    // Скорость меняется, как у видео, а подрезать можно до края содержимого
    const Id one[]{c.clip};
    CHECK(get(setPace(c.project, one, {{1, 2}, false, true}).project, c.clip).length == 2 * get(c.project, c.clip).length);
    Trim trim(c.project, rowsOf(c.project), {c.clip}, c.clip, false, 0);
    trim.to(sec(50), 0, false);
    CHECK(!trim.changed());
}

// Миг внутри и снаружи: клип, вынесенный наружу, показывает то же место файла
static void carrying() {
    std::mt19937 g(4);
    const auto f = [&](double a, double b) { return std::uniform_real_distribution<>(a, b)(g); };
    int bad = 0;
    for (int n = 0; n < 20000; ++n) {
        Clip i, o;
        i.in = sec(f(0, 10)); i.start = sec(f(0, 5)); i.length = sec(f(.5, 5)); i.speedNum = std::int64_t(f(10, 1000)); i.speedDen = 100; i.reversed = g() % 2;
        i.out = i.in + scaled(i.length, i.speedNum, i.speedDen);
        o.in = sec(f(0, 3)); o.start = sec(f(0, 100)); o.length = sec(f(1, 10)); o.speedNum = std::int64_t(f(10, 1000)); o.speedDen = 100; o.reversed = g() % 2;
        o.out = o.in + scaled(o.length, o.speedNum, o.speedDen);
        const Clip c = carried(i, o);
        const std::int64_t t = c.start + std::int64_t(f(.05, .95) * double(c.length));
        const std::int64_t want = insideFile(i, insideFile(o, t)), got = insideFile(c, t);
        bad += std::abs(want - got) > kFlicks / 5000 || std::abs(outside(o, insideFile(o, t)) - t) > kFlicks / 5000;
    }
    CHECK(!bad);
}

// Свернуть и распаковать — ролик прежний; на большом проекте правка вида быстрая
static void big() {
    Project p = project();
    for (int n = 0; n < 20000; ++n) { Cue q; q.id = Id::make(); q.track = S1; q.start = sec(20 + n); q.end = sec(20.8 + n); p.put(q); }
    const Compounded c = compound(p, {A, B}, "Составной");
    const Project all = wholeOf(c.project);
    Viewer v;
    v.look(all, {});
    Project e = v.look(all, {});
    Clip k = get(e, c.clip); k.volume = .5; e.put(k);
    const auto t = std::chrono::steady_clock::now();
    const Project w = wholeOf(e);
    const Project &now = v.look(w, {});
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
    std::printf("  20 000 реплик и составной: одна правка вида %.2f мс\n", ms);
    CHECK(get(now, c.clip).volume == .5 && ms < 30);
}

int main() {
#ifdef _WIN32
    std::system("chcp 65001 >nul");
#endif
    views(); folding(); sounds(); unfolding(); copying(); carrying(); big();
    std::printf("Составной клип: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
