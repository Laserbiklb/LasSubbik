// «Отделить голос от музыки»: что разделяется, куда встаёт, как режется, копируется и повторяется, что слышат автосубтитры.
#include "autosubs.h"
#include "compound.h"
#include "files.h"
#include "history.h"
#include "montage.h"
#include "placing.h"
#include "soundpick.h"
#include "splitting.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace core;
static std::int64_t sec(double s) { return std::int64_t(s * double(kFlicks)); }
static constexpr std::int64_t kRate = 48000;
static const Id V{2, 1}, A{2, 2}, B{2, 3}, F{1, 1}, Va{3, 1}, Aa{3, 2}, L{5, 1};
static const SplitFiles kFiles{splitFolder() + "ф.flac", splitFolder() + "г.flac"};

static Project film() {
    Project p;
    const auto track = [&](const Id &id, TrackType type, double order) { Track t; t.id = id; t.type = int(type); t.order = order; t.main = !(id == B); t.name = id == B ? "Музыка" : "Дорожка"; p.put(t); };
    track(V, TrackType::Video, 0); track(A, TrackType::Audio, 10); track(B, TrackType::Audio, 20);
    Media m; m.id = F; m.type = int(MediaType::Video); m.path = "a.mp4"; m.print = "aa"; m.size = 7; m.duration = sec(100); p.put(m);
    Clip c; c.id = Va; c.track = V; c.media = F; c.start = sec(4); c.in = sec(30); c.length = sec(10); c.link = L; p.put(c);
    c.id = Aa; c.track = A; c.volume = .5; c.off = true; c.fadeIn = sec(1); c.channels = Channels::Left; c.stream = 1; c.levels = {{sec(31), .5}, {sec(35), 1}}; p.put(c);
    return p;
}
template <class T, class F> static Project with(Project p, const Id &id, F f) { T x = *p.get<T>(id); f(x); p.put(x); return p; }
static std::vector<Clip> all(const Project &p, bool voice) { std::vector<Clip> r; p.each<Clip>([&](const Clip &c) { const EditStep *s = splitOf(c.edits); if (s && s->voice == voice) r.push_back(c); }); std::sort(r.begin(), r.end(), [](const Clip &a, const Clip &b) { return a.start < b.start; }); return r; }
static Project done(Project p, const Id &clip, SplitFiles files = kFiles) { const auto j = splitJob(p, clip); Id track; CHECK(j && placeSplit(p, *j, files, track, "Голос (оригинал)")); return p; }

static void placed() {
    const Project p = film();
    const auto j = splitJob(p, Aa);
    CHECK(j && j->was.size() == 1 && j->base.empty() && j->channels == Channels::Left && j->stream == 1 && j->part == Span{20 * kRate, 50 * kRate} && !j->pair.empty());
    CHECK(!splitJob(p, Va) && canSplit(p, Va) == SplitCan::Nothing);
    CHECK(canSplit(with<Track>(p, A, [](Track &t) { t.locked = true; }), Aa) == SplitCan::Locked);
    const Project q = done(p, Aa);
    const auto back = q.get<Clip>(Aa);
    const auto voices = all(q, true);
    CHECK(voices.size() == 1);
    if (voices.size() != 1) return;
    const Clip &v = voices[0];
    // Настройки — у фона, у голоса всё обычное
    CHECK(back->volume == .5 && back->off && back->fadeIn == sec(1) && back->levels.size() == 2 && back->channels == Channels::Both && back->stream == 0 && back->content == SoundKind::Music && back->link == L && back->track == A);
    CHECK(v.volume == 1 && !v.off && v.fadeIn == 0 && v.levels.empty() && v.content == SoundKind::Voice && v.link == L && v.start == sec(4) && v.in == sec(30) && v.length == sec(10));
    CHECK(back->edits.size() == 1 && back->edits[0].file == kFiles.back && v.edits[0].file == kFiles.voice && back->edits[0].pair == v.edits[0].pair && v.edits[0].channels == Channels::Left && v.edits[0].stream == 1);
    const auto t = q.get<Track>(v.track);
    CHECK(t && t->name == "Голос (оригинал)" && t->muted && t->order > 10 && t->order < 20 && !t->main);
    CHECK(coveredBySplit(v, 100 * kRate) && coveredBySplit(*back, 100 * kRate));
    CHECK((soundsOf(q, together(q, {Va}), Va) == std::vector<Id>{Aa}));                       // у видео настраивается фон
    // Записано и прочитано так же
    CHECK(parseEdits(editsJson(v.edits)) == v.edits);
    // Пока считали, клип подрезали — ничего не ставится; громкость менять можно
    Id track;
    Project cut = with<Clip>(p, Aa, [](Clip &c) { c.length -= sec(1); }), loud = with<Clip>(p, Aa, [](Clip &c) { c.volume = .9; });
    const Project before = cut;
    CHECK(!placeSplit(cut, *j, kFiles, track, "Г") && all(cut, true).empty() && !track);
    CHECK(placeSplit(loud, *j, kFiles, track, "Г") && loud.get<Clip>(Aa)->volume == .9 && track);
    // Дорожка целиком: второй голос — на ту же
    Project two = with<Clip>(p, Aa, [](Clip &) {});
    { Clip c = *two.get<Clip>(Aa); c.id = {3, 9}; c.link = {}; c.start = sec(20); two.put(c); }
    Id common;
    CHECK(placeSplit(two, *splitJob(two, Aa), kFiles, common, "Г"));
    const Id first = common;
    CHECK(placeSplit(two, *splitJob(two, {3, 9}), kFiles, common, "Г") && common == first && all(two, true).size() == 2);
    CHECK(two.get<Clip>({3, 9})->link && !(two.get<Clip>({3, 9})->link == L));      // свой голос сцеплен со своим фоном
}

static void moved() {
    Project p = done(film(), Aa);
    // Разрез: три половины слева, три справа, и сцеплены каждая со своими
    std::vector<Id> right;
    CHECK(cutPiece(p, Va, sec(8), &right) == Cut::Done);
    const auto voices = all(p, true), backs = all(p, false);
    CHECK(voices.size() == 2 && backs.size() == 2);
    if (voices.size() != 2 || backs.size() != 2) return;
    CHECK(voices[0].link == backs[0].link && voices[1].link == backs[1].link && !(voices[0].link == voices[1].link) && voices[0].edits[0].pair == voices[1].edits[0].pair);
    CHECK(voices[1].start == sec(8) && voices[1].in == sec(34) && backs[1].start == sec(8));
    CHECK((together(p, {voices[1].id}) == Picked{voices[1].id, backs[1].id, right[0]}) || together(p, {voices[1].id}).size() == 3);
    // Повтор на правой половине голоса меняет только её пару
    const SplitFiles fresh{splitFolder() + "ф2.flac", splitFolder() + "г2.flac"};
    const auto j = splitJob(p, voices[1].id);
    CHECK(j && j->was.size() == 2 && j->base.empty() && j->channels == Channels::Left && j->part == Span{24 * kRate, 50 * kRate} && j->pair == voices[1].edits[0].pair);
    const Project q = done(p, voices[1].id, fresh);
    CHECK(q.get<Clip>(voices[1].id)->edits[0].file == fresh.voice && q.get<Clip>(backs[1].id)->edits[0].file == fresh.back && q.get<Clip>(voices[0].id)->edits[0].file == kFiles.voice && q.get<Clip>(backs[0].id)->edits[0].file == kFiles.back);
    CHECK(q.get<Clip>(voices[1].id)->edits[0].from == 24 * kRate && all(q, true).size() == 2);
    // Фон без голоса — голос новый; голос без фона — меняется один
    Project lone = q;
    lone.erase<Clip>(voices[1].id);
    CHECK(splitJob(lone, backs[1].id)->was.size() == 1);
    lone = done(lone, backs[1].id);
    CHECK(all(lone, true).size() == 2 && all(lone, true)[1].start == sec(8) && all(lone, true)[1].in == sec(34));
    lone = q;
    lone.erase<Clip>(backs[1].id);
    lone = done(lone, voices[1].id);
    CHECK(all(lone, false).size() == 1 && all(lone, true).size() == 2 && lone.get<Clip>(voices[1].id)->edits[0].file == kFiles.voice);
    // Эффект после разделения при повторе остаётся
    EditStep loud = newEdit(*p.get<Clip>(backs[0].id), SoundEdit::Amplify);
    loud.v[0] = 3;
    Project after = p;
    after.put(*withEdit(*p.get<Clip>(backs[0].id), *p.get<Clip>(backs[0].id), loud));
    CHECK(!coveredBySplit(*after.get<Clip>(backs[0].id), 100 * kRate));
    after = done(after, backs[0].id, fresh);
    CHECK(after.get<Clip>(backs[0].id)->edits.size() == 2 && after.get<Clip>(backs[0].id)->edits[0].file == fresh.back && after.get<Clip>(backs[0].id)->edits[1] == loud);
    // Заперта дорожка пары
    CHECK(canSplit(with<Track>(p, A, [](Track &t) { t.locked = true; }), voices[0].id) == SplitCan::Locked);
    // Вставленные вместе — свой общий номер, а готовый звук после эффектов — тот же
    const Pasted twin = duplicate(p, {Va});
    std::string pair, link;
    int n = 0;
    for (const Id &id : twin.pieces) if (const auto c = twin.project.get<Clip>(id); splitOf(c->edits)) { CHECK((pair.empty() || pair == c->edits[0].pair) && c->edits[0].pair != voices[0].edits[0].pair); pair = c->edits[0].pair; ++n; CHECK(editsKey(*p.get<Media>(F), c->edits) == editsKey(*p.get<Media>(F), (c->edits[0].voice ? voices : backs)[0].edits)); }
    CHECK(n == 2);
    // «Разъединить» пометку не снимает
    Project un = p;
    ungroup(un, {voices[0].id});
    CHECK(!un.get<Clip>(voices[0].id)->link && splitJob(un, voices[0].id)->was.size() == 2);
    // Вытянули край дальше разделённого
    Project wide = with<Clip>(done(film(), Aa), Aa, [](Clip &c) { c.in = sec(5); });
    CHECK(!coveredBySplit(*wide.get<Clip>(Aa), 100 * kRate));
    // До самого начала файла разделено — края у файла нет
    Clip edge = *p.get<Clip>(backs[0].id);
    edge.in = 0; edge.length = sec(5); edge.edits[0].from = 0;
    CHECK(coveredBySplit(edge, 100 * kRate));
    // Заменили файл: голос уходит, у фона снова обычный звук
    Project other = done(film(), Aa);
    NewFile f;
    f.media.type = int(MediaType::Video); f.media.path = "b.mp4"; f.media.print = "bb"; f.media.duration = sec(100); f.sound = true;
    std::map<Id, Edits> redo;
    CHECK(replaceFile(other, Va, f, &redo) && all(other, true).empty() && other.get<Clip>(Aa)->edits.empty() && other.get<Clip>(Aa)->channels == Channels::Left && redo.empty());
}

static void heard() {
    const Project p = done(film(), Aa);
    const ToHear h = toHear(p);
    CHECK(h.clips.size() == 1);                    // голос вместо фона, а не вместе с ним
    if (h.clips.size() != 1) return;
    const HeardClip &c = h.clips[0];
    CHECK(c.media.path == kFiles.voice && c.media.print != "aa" && c.from == sec(4) && c.to == sec(14) && c.inFile(sec(4)) == sec(10) && c.outside(sec(12)) == sec(6) && c.clip.stream == 0);
    CHECK(unchanged(p, c));
    CHECK(!unchanged(with<Clip>(p, Aa, [](Clip &x) { x.start += sec(1); }), c));
    // Фон вытянули: на вытянутом слушается сам ролик
    const Project wide = with<Clip>(p, Aa, [](Clip &x) { x.start = 0; x.in = sec(26); x.length = sec(14); });
    const ToHear w = toHear(wide);
    CHECK(w.clips.size() == 2 && w.clips[0].media.path == "a.mp4" && w.clips[0].from == 0 && w.clips[0].to == sec(4) && w.clips[1].media.path == kFiles.voice && w.clips[1].from == sec(4));
    for (const HeardClip &x : w.clips) CHECK(unchanged(wide, x));
    // Голос без фона — сам по себе; голос сдвинули от фона — у фона слышен сам ролик
    Project lone = p;
    lone.erase<Clip>(Aa);
    CHECK(toHear(lone).clips.size() == 1 && toHear(lone).clips[0].media.path == kFiles.voice);
    const Id voice = all(p, true)[0].id;
    const ToHear apart_ = toHear(with<Clip>(p, voice, [](Clip &x) { x.start = sec(40); }));
    CHECK(apart_.clips.size() == 2 && apart_.clips[0].media.path == "a.mp4" && apart_.clips[1].media.path == kFiles.voice);
    // Внутри составного
    const Compounded in = compound(p, {Va}, "Составной");
    const ToHear deep = toHear(in.project);
    CHECK(deep.clips.size() == 1 && deep.clips[0].media.path == kFiles.voice && deep.clips[0].way.size() == 2 && unchanged(in.project, deep.clips[0]));
    CHECK(canSplit(in.project, in.clip) == SplitCan::Nothing || canSplit(in.project, in.clip) == SplitCan::Compound);
}

static void swept() {
    const fs::path data = fs::temp_directory_path() / fromUtf8("lassubbik-разделение-" + Id::make().text()), folder = data / "audio" / "separated";
    fs::create_directories(folder);
    setDataFolder(data);
    for (const char *n : {"ф.flac", "г.flac", "старый.flac", "свежий.part"}) std::ofstream(folder / fromUtf8(n)) << "x";
    Document doc;
    State first;
    first.project = film();
    doc.reset(first);
    doc.commit(done(film(), Aa), "Отделить голос от музыки", 1);
    CHECK((splitsIn(doc.state()) == std::set<std::string>{kFiles.back, kFiles.voice}));
    doc.undo();
    CHECK(splitsIn(doc.state()).size() == 2);      // отменённое ещё можно вернуть
    sweepSplits(data, splitsIn(doc.state()), nowMs() - 60000);
    CHECK(fs::exists(folder / fromUtf8("старый.flac")));                         // появился после снимка
    sweepSplits(data, splitsIn(doc.state()), nowMs() + 1000);
    CHECK(fs::exists(folder / fromUtf8("ф.flac")) && fs::exists(folder / fromUtf8("г.flac")) && !fs::exists(folder / fromUtf8("старый.flac")) && fs::exists(folder / fromUtf8("свежий.part")));
    std::error_code ec;
    fs::remove_all(data, ec);
}

int main() {
#ifdef _WIN32
    std::system("chcp 65001 >nul");
#endif
    placed();
    moved();
    heard();
    swept();
    std::printf("Отделить голос, правила: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
