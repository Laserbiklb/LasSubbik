// Персонажи: имена и цвета, назначение, объединение, удаление, таймлайн, буфер, составные клипы, файл прежней версии.
#include "compound.h"
#include "cueplace.h"
#include "lsub.h"
#include "montage.h"
#include "person.h"
#include "tracks.h"
#include <cstdio>
#include <cstdlib>
#include <sqlite3.h>

using namespace core;

static int total = 0, failed = 0;
#define CHECK(x) do { ++total; if (!(x)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)
static std::int64_t sec(double s) { return std::int64_t(s * double(kFlicks)); }

// Реплика на общем виде: добавленная рукой получает свой, а здесь проверяется общий
static Id plainCue(Project &p, std::int64_t at, const std::string &text) { const Id id = addCue(p, at, text); Cue c = *p.get<Cue>(id); c.style = {}; p.put(c); return id; }
static void lock(Project &p, const Id &cue, bool on) { Track t = *p.get<Track>(p.get<Cue>(cue)->track); t.locked = on; p.put(t); }

static void naming() {
    Project p;
    const Id a = newPerson(p), b = newPerson(p), c = newPerson(p);
    const auto get = [&](const Id &id) { return *p.get<Person>(id); };
    CHECK(get(a).name == "Персонаж 1" && get(b).name == "Персонаж 2" && get(a).color == 0xC2410C && get(b).color == 0x0F766E && get(c).color == 0xBE185D);
    p.erase<Person>(a);
    const Id d = newPerson(p);
    CHECK(get(d).name == "Персонаж 1" && get(d).color == 0xC2410C);        // наименьший свободный
    for (int i = 0; i < 5; ++i) newPerson(p);
    CHECK(get(newPerson(p)).color == 0xC2410C);                            // все заняты — по кругу
    CHECK(!rename(p, b, "  ") && !rename(p, b, "Персонаж 2") && rename(p, b, "  Анна ") && get(b).name == "Анна" && rename(p, c, "Анна"));
    std::string big;
    for (int i = 0; i < 60; ++i) big += "ы";
    CHECK(rename(p, b, big) && get(b).name.size() == 80);
    CHECK(personFill(0xC2410C) == 0x662C14 && personEdge(0xC2410C) == 0xD47A55);
}

static void assigning() {
    Project p;
    const Id x = plainCue(p, sec(1), "а"), y = plainCue(p, sec(1), "б"), z = plainCue(p, sec(5), "в");
    const Id ivan = newPerson(p), anna = newPerson(p);
    const auto who = [&](const Id &c) { return p.get<Cue>(c)->speaker; };
    const Project was = p;
    const Rows before = rowsOf(p);
    lock(p, y, true);
    CHECK(setSpeaker(p, {x, y, z}, ivan) && who(x) == ivan && !who(y) && who(z) == ivan && p.get<Cue>(x)->byHand);
    { Project q = p; setSpeaker(q, {z}, anna); auto n = cueCounts(q); CHECK(n[ivan] == cuesOf(q, ivan) && n[anna] == cuesOf(q, anna) && n.size() == 2); }
    CHECK(!setSpeaker(p, {x, y}, ivan) && setSpeaker(p, {z}, anna) && cuesOf(p, ivan) == 1 && cuesOf(p, anna) == 1);
    // Порядок — по первому появлению; цвет на таймлайне и после частичного обновления
    CHECK(setSpeaker(p, {x}, anna) && setSpeaker(p, {z}, ivan) && persons(p)[0]->id == anna && persons(p)[1]->id == ivan);
    const auto tint = [&](const Rows &r, const Id &c) { for (const auto &row : r.rows) for (const Bar &b : row->bars) if (b.id == c) return b.tint; return -2; };
    Rows r = rowsOf(p, was, before);
    CHECK(tint(r, x) == 0x0F766E && tint(r, z) == 0xC2410C && tint(r, y) == -1);
    const Project old = p;
    Person n = *p.get<Person>(anna);
    n.color = 0x123456;
    p.put(n);
    r = rowsOf(p, old, r);
    CHECK(tint(r, x) == 0x123456);
    CHECK(setSpeaker(p, {x}, {}) && !who(x) && !p.get<Cue>(x)->byHand && !setSpeaker(p, {x}, {}));
}

static void joining() {
    Project p;
    const Id x = plainCue(p, sec(1), "а"), y = plainCue(p, sec(1), "б");
    const Id ivan = newPerson(p), anna = newPerson(p);
    setSpeaker(p, {x, y}, ivan);
    Person n = *p.get<Person>(ivan);
    Json::Object style;
    style.push_back({"size", Json(70)});
    n.style = style;
    n.voice = Json::Array{Json(1)};
    p.put(n);
    lock(p, y, true);
    Project q = p;
    mergePersons(q, ivan, anna);
    CHECK(!q.get<Person>(ivan) && q.get<Cue>(x)->speaker == anna && q.get<Cue>(x)->style.isNull());
    CHECK(q.get<Cue>(y)->speaker == anna && q.get<Cue>(y)->style["size"].toInt() == 70);        // запертая выглядит как раньше
    CHECK(q.get<Person>(anna)->voice.array().size() == 1);
    mergePersons(q, anna, anna);
    CHECK(q.get<Person>(anna));
    q = p;
    erasePerson(q, ivan);
    CHECK(!q.get<Person>(ivan) && !q.get<Cue>(x)->speaker && q.get<Cue>(x)->style["size"].toInt() == 70 && q.table(Kind::Cue).size() == 2);
}

static void carrying() {
    // Копия, «Дублировать» и вставка в другой проект: тот же персонаж узнаётся по номеру
    Project p;
    const Id x = plainCue(p, sec(1), "а"), ivan = newPerson(p);
    setSpeaker(p, {x}, ivan);
    const Pasted twice = duplicate(p, {x});
    CHECK(twice.pieces.size() == 1 && twice.project.get<Cue>(*twice.pieces.begin())->speaker == ivan && twice.project.table(Kind::Person).size() == 1);
    const Clipboard c = copyOut(p, {x});
    Project other;
    const Pasted there = pasteIn(other, c, 0);
    CHECK(there.project.get<Person>(ivan) && there.project.get<Person>(ivan)->name == "Персонаж 1" && there.project.get<Cue>(*there.pieces.begin())->speaker == ivan);
    // Внутри составного персонажи те же, и правка их оттуда видна снаружи
    Media m;
    m.id = Id::make();
    m.type = int(MediaType::Compound);
    p.put(m);
    Project in = viewOf(p, m.id);
    CHECK(in.get<Person>(ivan));
    rename(in, ivan, "Иван");
    const Id inner = addCue(in, 0, "внутри");
    setSpeaker(in, {inner}, ivan);
    const Project all = wholeOf(in);
    CHECK(all.get<Person>(ivan)->name == "Иван" && all.get<Cue>(inner)->speaker == ivan && cuesOf(viewOf(all, {}), ivan) == 2 && cuesOf(in, ivan) == 1);
    Viewer v;
    v.look(all, {});
    Project next = all;
    rename(next, ivan, "Пётр");
    CHECK(v.look(next, {}).get<Person>(ivan)->name == "Пётр");
}

static void storing() {
    const fs::path f = fs::temp_directory_path() / ("las_person_" + Id::make().text().substr(0, 8) + ".lsub");
    State s;
    const Id x = addCue(s.project, 0, "а"), ivan = newPerson(s.project);
    setSpeaker(s.project, {x}, ivan);
    Meta m;
    m.project = Id::make(); m.mark = Id::make();
    CHECK(writeProject(f, s, m) == Error::None);
    Loaded l = loadProject(f);
    CHECK(l.error == Error::None && same(l.state.project, s.project) && l.state.project.get<Cue>(x)->byHand);
    // Файл прежней версии: таблицы персонажей нет — открывается и дописывается
    State plain;
    addCue(plain.project, 0, "а");
    CHECK(writeProject(f, plain, m) == Error::None);
    sqlite3 *db = nullptr;
    CHECK(sqlite3_open(toUtf8(f).c_str(), &db) == SQLITE_OK && sqlite3_exec(db, "DROP TABLE person", nullptr, nullptr, nullptr) == SQLITE_OK);
    sqlite3_close(db);
    l = loadProject(f);
    CHECK(l.error == Error::None && same(l.state.project, plain.project));
    Meta n = m;
    n.mark = Id::make();
    State more = plain;
    newPerson(more.project);
    CHECK(updateProject(f, plain, m.mark, more, n) == Error::None && same(loadProject(f).state.project, more.project));
    std::error_code ec;
    fs::remove(f, ec);
}

int main() {
#ifdef _WIN32
    std::system("chcp 65001 >nul");
#endif
    naming(); assigning(); joining(); carrying(); storing();
    std::printf("Персонажи: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
