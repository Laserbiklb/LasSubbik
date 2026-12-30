#include "lsub.h"
#include "sequence.h"
#include "sqlite3.h"
#include <algorithm>
#include <set>

namespace core {
namespace {
constexpr int kAppId = 0x4C535542;  // «LSUB»

Error mapError(int rc) {
    switch (rc & 0xFF) {
    case SQLITE_OK: case SQLITE_ROW: case SQLITE_DONE: return Error::None;
    case SQLITE_FULL: return Error::NoSpace;
    case SQLITE_READONLY: case SQLITE_PERM: case SQLITE_AUTH: return Error::ReadOnly;
    case SQLITE_BUSY: case SQLITE_LOCKED: return Error::Busy;
    case SQLITE_NOTADB: return Error::NotProject;
    case SQLITE_CORRUPT: return Error::Broken;
    case SQLITE_CANTOPEN: return Error::ReadOnly;
    default: return Error::Io;
    }
}

class Db {
public:
    ~Db() { sqlite3_close_v2(m_db); }
    Error open(const fs::path &p, int flags) {
        // Папку уже проверили: SQLite просит путь в UTF-8
        const int rc = sqlite3_open_v2(toUtf8(p).c_str(), &m_db, flags | SQLITE_OPEN_NOMUTEX | SQLITE_OPEN_EXRESCODE, nullptr);
        if (rc == SQLITE_OK) sqlite3_busy_timeout(m_db, 3000);
        return mapError(rc);
    }
    int exec(const std::string &sql) { return sqlite3_exec(m_db, sql.c_str(), nullptr, nullptr, nullptr); }
    int number(const char *sql) {
        sqlite3_stmt *s = nullptr;
        int v = -1;
        m_rc = sqlite3_prepare_v2(m_db, sql, -1, &s, nullptr);
        if (m_rc == SQLITE_OK && (m_rc = sqlite3_step(s)) == SQLITE_ROW) { v = sqlite3_column_int(s, 0); m_rc = SQLITE_OK; }
        sqlite3_finalize(s);
        return v;
    }
    int rc() const { return m_rc; }
    sqlite3 *get() const { return m_db; }

private:
    sqlite3 *m_db = nullptr;
    int m_rc = 0;
};

class Statement {
public:
    Statement(Db &db, const std::string &sql) { m_rc = sqlite3_prepare_v2(db.get(), sql.c_str(), -1, &m_s, nullptr); }
    ~Statement() { sqlite3_finalize(m_s); }
    Statement(const Statement &) = delete;
    Statement &operator=(const Statement &) = delete;
    Statement &bind(int i, const std::string &v) { keep(sqlite3_bind_text64(m_s, i, v.data(), v.size(), SQLITE_TRANSIENT, SQLITE_UTF8)); return *this; }
    Statement &bind(int i, std::int64_t v) { keep(sqlite3_bind_int64(m_s, i, v)); return *this; }
    int run() { if (m_rc == SQLITE_OK) { const int r = sqlite3_step(m_s); sqlite3_reset(m_s); if (r != SQLITE_DONE && r != SQLITE_ROW) return r; } return m_rc; }
    bool row() { if (m_rc != SQLITE_OK) return false; const int r = sqlite3_step(m_s); if (r != SQLITE_ROW && r != SQLITE_DONE) m_rc = r; return r == SQLITE_ROW; }
    std::string text(int i) const { const auto *t = sqlite3_column_text(m_s, i); return t ? std::string(reinterpret_cast<const char *>(t), std::size_t(sqlite3_column_bytes(m_s, i))) : std::string(); }
    std::int64_t integer(int i) const { return sqlite3_column_int64(m_s, i); }
    int rc() const { return m_rc; }

private:
    void keep(int r) { if (m_rc == SQLITE_OK) m_rc = r; }
    sqlite3_stmt *m_s = nullptr;
    int m_rc;
};

// Файл прежней версии: таблицы нового вида в нём ещё нет
bool hasTable(Db &db, Kind k) { return db.number((std::string("SELECT count(*) FROM sqlite_master WHERE type='table' AND name='") + kindName(k) + "'").c_str()) > 0; }
std::string tableOf(Kind k) { return std::string("CREATE TABLE IF NOT EXISTS ") + kindName(k) + "(id TEXT PRIMARY KEY, data TEXT) WITHOUT ROWID;"; }

std::string schema() {
    std::string s = "CREATE TABLE meta(key TEXT PRIMARY KEY, value TEXT) WITHOUT ROWID;"
                    "CREATE TABLE history(serial INTEGER PRIMARY KEY, title TEXT, time INTEGER, changes TEXT);";
    for (int i = 0; i < kKinds; ++i) s += tableOf(Kind(i));
    return s + "PRAGMA application_id=" + std::to_string(kAppId) + ";PRAGMA user_version=" + std::to_string(kFormat) + ";";
}

int writeMeta(Db &db, const State &s, const Meta &m) {
    Statement q(db, "INSERT OR REPLACE INTO meta VALUES(?,?)");
    const std::pair<const char *, std::string> rows[] = {
        {"project", m.project.text()}, {"mark", m.mark.text()}, {"path", m.path}, {"app", m.app},
        {"position", std::to_string(s.pos)}, {"base", std::to_string(s.base)}, {"next", std::to_string(s.next)}};
    for (const auto &[k, v] : rows) if (const int rc = q.bind(1, k).bind(2, v).run()) return rc;
    return SQLITE_OK;
}

int writeDiff(Db &db, const State &from, const State &to) {
    for (int i = 0; i < kKinds; ++i) {
        const std::string name = kindName(Kind(i));
        Statement put(db, "INSERT OR REPLACE INTO " + name + " VALUES(?,?)"), del(db, "DELETE FROM " + name + " WHERE id=?");
        int rc = put.rc() ? put.rc() : del.rc();
        Table::diff(from.project.table(Kind(i)), to.project.table(Kind(i)), [&](const ObjectPtr &a, const ObjectPtr &b) {
            if (rc) return;
            rc = b ? put.bind(1, b->id.text()).bind(2, b->json().dump()).run() : del.bind(1, a->id.text()).run();
        });
        if (rc) return rc;
    }
    Statement put(db, "INSERT OR REPLACE INTO history VALUES(?,?,?,?)"), del(db, "DELETE FROM history WHERE serial=?");
    if (put.rc() || del.rc()) return put.rc() ? put.rc() : del.rc();
    // Номера шагов растут, поэтому оба списка идут по порядку
    std::size_t x = 0, y = 0;
    while (x < from.steps.size() || y < to.steps.size()) {
        int rc = 0;
        if (y == to.steps.size() || (x < from.steps.size() && from.steps[x]->serial < to.steps[y]->serial)) rc = del.bind(1, from.steps[x++]->serial).run();
        else if (x < from.steps.size() && from.steps[x]->serial == to.steps[y]->serial) { ++x; ++y; }
        else { const Step &s = *to.steps[y++]; rc = put.bind(1, s.serial).bind(2, s.title).bind(3, s.time).bind(4, s.raw()).run(); }
        if (rc) return rc;
    }
    return SQLITE_OK;
}

// Обычный журнал, не WAL: рядом с проектом не остаётся лишних файлов
constexpr char kPragmas[] = "PRAGMA journal_mode=DELETE;PRAGMA synchronous=EXTRA;PRAGMA temp_store=MEMORY;";

Error check(Db &db) {
    const int app = db.number("PRAGMA application_id");
    if (db.rc()) return mapError(db.rc());
    if (app != kAppId) return Error::NotProject;
    const int v = db.number("PRAGMA user_version");
    if (v > kFormat) return Error::Newer;
    return v < 1 ? Error::Broken : Error::None;
}

Error folderError(const fs::path &file) {
    std::error_code ec;
    if (!fs::is_directory(file.has_parent_path() ? file.parent_path() : fs::path("."), ec)) return Error::NotFound;
    return Error::None;
}

Error readMeta(Db &db, Meta &m, State *s) {
    Statement q(db, "SELECT key,value FROM meta");
    while (q.row()) {
        const std::string k = q.text(0), v = q.text(1);
        if (k == "project") m.project = Id::parse(v);
        else if (k == "mark") m.mark = Id::parse(v);
        else if (k == "path") m.path = v;
        else if (k == "app") m.app = v;
        else if (!s) continue;
        else if (k == "position") s->pos = std::size_t(std::max(0ll, std::strtoll(v.c_str(), nullptr, 10)));
        else if (k == "base") s->base = std::strtoll(v.c_str(), nullptr, 10);
        else if (k == "next") s->next = std::strtoll(v.c_str(), nullptr, 10);
    }
    if (q.rc()) return mapError(q.rc());
    return m.project ? Error::None : Error::Broken;
}
}  // namespace

// Кусок записан не там, где его дорожка (одно в составном, другое снаружи): встаёт туда же, где она
static void mendInside(Project &all) {
    const auto mend = [&](auto of) {
        using T = decltype(of);
        std::vector<T> wrong;
        all.each<T>([&](const T &x) { if (const auto t = all.get<Track>(x.track); t && !(t->inside == x.inside)) { wrong.push_back(x); wrong.back().inside = t->inside; } });
        for (T &x : wrong) all.put(std::move(x));
    };
    mend(Clip()); mend(Cue()); mend(Mask()); mend(Drawing());
}

// До 2.0.4 у водяного знака не было дорожки, и он лежал поверх всего: там и остаётся
static void mendMark(Project &all) {
    const Json &mark = all.settings()->mark;
    if (!mark.isObject() || !mark["on"].toBool() || all.get<Track>(kMarkTrack)) return;
    Track t;
    t.id = kMarkTrack;
    t.type = int(TrackType::Mark);
    t.name = "Вотермарка";
    t.height = kMarkHeight;
    all.each<Track>([&](const Track &x) { t.order = std::min(t.order, x.order - 1); });
    all.put(std::move(t));
}

// Баланс дорожек из 2.0.3 стал эффектом кусков — и в шагах отмены тоже: иначе отмена вернула бы куски без него
static void mendBalance(State &s) {
    std::map<Id, int> lanes;
    s.project.each<Track>([&](const Track &t) { if (t.balance) lanes[t.id] = std::clamp(t.balance, -100, 100); });
    balanceToClips(s.project);
    for (StepPtr &step : s.steps) {
        if (lanes.empty() && step->stored().find("\"balance\"") == std::string::npos) continue;
        if (step->broken()) continue;
        std::vector<Change> all = step->changes();
        bool changed = false;
        for (Change &c : all) for (ObjectPtr *o : {&c.before, &c.after}) {
            if (!*o) continue;
            if (c.kind == Kind::Track) {
                Track t = static_cast<const Track &>(**o);
                if (!t.balance) continue;
                t.balance = 0;
                *o = std::make_shared<const Track>(std::move(t));
                changed = true;
            } else if (c.kind == Kind::Clip) {
                Clip k = static_cast<const Clip &>(**o);
                const auto lane = lanes.find(k.track);
                if (lane == lanes.end() || std::any_of(k.sounds.begin(), k.sounds.end(), [](const SoundEffect &e) { return e.type == SoundFx::Balance; })) continue;
                const int id = addSound(k.sounds, SoundFx::Balance);
                soundOf(k.sounds, id)->v[0] = lane->second;
                *o = std::make_shared<const Clip>(std::move(k));
                changed = true;
            }
        }
        if (changed) step = std::make_shared<const Step>(step->serial, step->title, step->time, std::move(all));
    }
}

void mendOld(State &s) {
    mendMark(s.project);
    mendBalance(s);
    mendInside(s.project);                                 // 2.0.3 теряла вставленное в другой составной
}

Loaded loadProject(const fs::path &file, bool mend) {
    Loaded r;
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) { r.error = Error::NotFound; return r; }
    Db db;
    // Незаконченная запись после сбоя откатывается сама — для этого нужно право записи
    if ((r.error = db.open(file, SQLITE_OPEN_READWRITE)) != Error::None && r.error != Error::ReadOnly) return r;
    if ((r.error = check(db)) != Error::None) return r;
    if ((r.error = readMeta(db, r.meta, &r.state)) != Error::None) return r;
    if (const int rc = db.exec("BEGIN")) { r.error = mapError(rc); return r; }
    for (int i = 0; i < kKinds; ++i) {
        if (!hasTable(db, Kind(i))) { if (db.rc()) { r.error = mapError(db.rc()); return r; } if (Kind(i) >= Kind::Person) continue; r.error = Error::Broken; return r; }
        Statement q(db, std::string("SELECT data FROM ") + kindName(Kind(i)));
        while (q.row()) {
            Json j;
            ObjectPtr o;
            if (Json::parse(q.text(0), j)) o = readObject(Kind(i), j);
            if (!o) { r.error = Error::Broken; return r; }
            r.state.project.putObject(std::move(o));
        }
        if (q.rc()) { r.error = mapError(q.rc()); return r; }
    }
    Statement q(db, "SELECT serial,title,time,changes FROM history ORDER BY serial");
    while (q.row()) r.state.steps.push_back(std::make_shared<const Step>(q.integer(0), q.text(1), q.integer(2), q.text(3)));
    if (q.rc()) { r.error = mapError(q.rc()); return r; }
    if (r.state.pos > r.state.steps.size()) { r.error = Error::Broken; return r; }
    if (mend) mendOld(r.state);
    if (!r.state.steps.empty()) r.state.next = std::max(r.state.next, r.state.steps.back()->serial + 1);
    return r;
}

Error readMeta(const fs::path &file, Meta &m) {
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) return Error::NotFound;
    Db db;
    // С правом записи: программу могли убить посреди сохранения, и незаконченное надо откатить
    if (const Error e = db.open(file, SQLITE_OPEN_READWRITE); e != Error::None && e != Error::ReadOnly) return e;
    if (const Error e = check(db); e != Error::None) return e;
    return readMeta(db, m, nullptr);
}

Error writeProject(const fs::path &file, const State &s, const Meta &m) {
    if (const Error e = folderError(file); e != Error::None) return e;
    fs::path t = file;
    t += "." + Id::make().text().substr(0, 8) + ".tmp";
    int rc;
    Error e;
    {
        Db db;
        e = db.open(t, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE);
        if (e == Error::None) {
            rc = db.exec(kPragmas);
            if (!rc && test::maxPages) rc = db.exec("PRAGMA max_page_count=" + std::to_string(test::maxPages));
            if (!rc) rc = db.exec("BEGIN IMMEDIATE");
            if (!rc) rc = db.exec(schema());
            State none;
            none.project.erase<ProjectSettings>(ProjectSettings::kId);
            if (!rc) rc = writeDiff(db, none, s);
            if (!rc) rc = writeMeta(db, s, m);
            if (!rc) rc = db.exec("COMMIT");
            e = mapError(rc);
        }
    }
    if (e == Error::None) e = replaceFile(t, file);
    std::error_code ec;
    if (e != Error::None) { fs::remove(t, ec); t += "-journal"; fs::remove(t, ec); }
    return e;
}

// Дорожки в файле ещё старые: баланс не у кусков или нет дорожки вотермарки. При открытии это поправлено, и одной разницы мало
static bool oldLanes(const fs::path &file, const State &s) {
    Db db;
    if (db.open(file, SQLITE_OPEN_READWRITE) != Error::None || !hasTable(db, Kind::Track)) return false;
    Statement q(db, std::string("SELECT data FROM ") + kindName(Kind::Track));
    bool mark = false;
    for (Json j; q.row();) if (Json::parse(q.text(0), j)) {
        if (j["balance"].toDouble() != 0) return true;
        mark = mark || Id::parse(j["id"].toString()) == kMarkTrack;
    }
    return !mark && s.project.get<Track>(kMarkTrack);
}

Error updateProject(const fs::path &file, const State &before, const Id &markBefore, const State &s, const Meta &m) {
    Meta old;
    const Error seen = readMeta(file, old);
    if (seen == Error::Busy) return seen;
    if (seen != Error::None || old.mark != markBefore || old.project != m.project) return writeProject(file, s, m);
    if (oldLanes(file, s)) return writeProject(file, s, m);
    Db db;
    if (const Error e = db.open(file, SQLITE_OPEN_READWRITE); e != Error::None) return e;
    int rc = db.exec(kPragmas);
    if (!rc && test::maxPages) rc = db.exec("PRAGMA max_page_count=" + std::to_string(test::maxPages));
    if (!rc) rc = db.exec("BEGIN IMMEDIATE");
    if (rc) return mapError(rc);
    for (int i = 0; !rc && i < kKinds; ++i) rc = db.exec(tableOf(Kind(i)));       // проект из прежней версии: новых видов в нём ещё нет
    if (!rc) rc = writeDiff(db, before, s);
    if (!rc) rc = writeMeta(db, s, m);
    if (!rc) rc = db.exec("COMMIT");
    if (rc) db.exec("ROLLBACK");
    return mapError(rc);
}

Error renumberProject(const fs::path &file, const Id &id) {
    Db db;
    if (const Error e = db.open(file, SQLITE_OPEN_READWRITE); e != Error::None) return e;
    Statement q(db, "UPDATE meta SET value=? WHERE key=?");
    int rc = db.exec(std::string(kPragmas) + "BEGIN IMMEDIATE");
    if (!rc) rc = q.bind(1, id.text()).bind(2, std::string("project")).run();
    if (!rc) rc = q.bind(1, toUtf8(file)).bind(2, std::string("path")).run();
    if (!rc) rc = db.exec("COMMIT");
    if (rc) db.exec("ROLLBACK");
    return mapError(rc);
}

namespace { constexpr char kMarkName[] = "lassubbik.id"; }

fs::path dataFolderFor(const fs::path &file) { return file.parent_path() / fromUtf8(toUtf8(file.stem()) + " — данные"); }

fs::path findDataFolder(const fs::path &file, const Id &project) {
    auto ours = [&](const fs::path &d) { std::string s; return readFile(d / kMarkName, s) == Error::None && Id::parse(s) == project; };
    const fs::path usual = dataFolderFor(file);
    if (ours(usual)) return usual;
    std::error_code ec;
    for (fs::directory_iterator it(file.parent_path(), ec), end; !ec && it != end; it.increment(ec))
        if (it->is_directory(ec) && ours(it->path())) return it->path();
    return {};
}

Error markDataFolder(const fs::path &folder, const Id &project) {
    std::error_code ec;
    fs::create_directories(folder, ec);
    return ec ? Error::Io : writeFile(folder / kMarkName, project.text());
}

}  // namespace core
