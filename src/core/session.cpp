#include "session.h"
#include "filetools.h"

namespace core {
namespace {
constexpr char kJournalName[] = "project.lsub-recovery";
bool isJournal(const fs::path &p) { return toUtf8(p.filename()).starts_with(kJournalName); }
}  // namespace

Session::Session(fs::path data, std::string app, int limit, Post post)
    : doc(limit), m_data(data), m_app(std::move(app)), m_post(std::move(post)), m_journal(std::move(data)) {
    doc.onStep = [this](const StepPtr &s, bool amended) { m_lastEdit = s->time; m_journal.step(doc.state(), s, amended); };
    doc.onGo = [this] { m_lastEdit = nowMs(); m_journal.go(doc.state()); };
    m_journal.onTrouble = [this, alive = std::weak_ptr(m_alive)](Error e) {
        m_post([this, alive, e] { if (alive.lock() && onTrouble) onTrouble(e); });
    };
    create();
}

Session::~Session() {
    m_alive.reset();
    m_leaving = true;
    if (m_thread.joinable()) m_thread.join();
    if (m_sweeper.joinable()) m_sweeper.join();
}

fs::path Session::dataFolder() const {
    if (m_file.empty()) return m_data / m_meta.project.text();
    const fs::path d = findDataFolder(m_file, m_meta.project);
    return d.empty() ? dataFolderFor(m_file) : d;
}

void Session::create() {
    m_file.clear();
    m_lock.reset();
    m_meta = {};
    m_opened = Id::make();
    m_meta.project = Id::make();
    m_meta.app = m_app;
    m_saved = State();
    m_savedId = 0;
    m_lastEdit = 0;
    m_readOnly = false;
    State fresh;
    if (!subs.isNull()) { ProjectSettings s = *fresh.project.settings(); s.subs = subs; fresh.project.put(std::move(s)); }
    m_saved = fresh;
    doc.reset(std::move(fresh));
    m_journal.start({}, m_meta, doc.state(), 0, false);
}

Error Session::lock(const fs::path &file, std::string &owner) {
    auto l = std::make_unique<LockFile>();
    fs::path p = file;
    p += "-lock";
    const Error e = l->acquire(p, owner);
    if (e == Error::None) m_lock = std::move(l);
    return e;
}

Error Session::open(const fs::path &file, Loaded l, bool force, std::string &owner) {
    if (l.error != Error::None) return l.error;
    const Error e = lock(file, owner);
    if (e == Error::Busy && !force) return e;
    if (e != Error::None) m_lock.reset();
    m_readOnly = e != Error::None;            // чужой замок или папка только для чтения
    m_file = file;
    m_opened = Id::make();
    m_meta = l.meta;
    m_meta.app = m_app;
    m_saved = l.state;
    m_savedId = l.state.id();
    m_lastEdit = l.state.pos ? l.state.steps[l.state.pos - 1]->time : 0;
    doc.reset(std::move(l.state));
    m_journal.start(m_file, m_meta, doc.state(), m_savedId, false, !m_readOnly);      // чужой журнал рядом с проектом не трогаем
    return Error::None;
}

Error Session::openRecovered(const Pending &p, Recovered r, std::string &owner) {
    if (r.error != Error::None) return r.error;
    std::error_code ec;
    const bool there = !p.project.empty() && fs::exists(p.project, ec);
    if (there) {
        const Error e = lock(p.project, owner);
        if (e == Error::Busy) return e;
        m_readOnly = e != Error::None;
    } else {
        m_lock.reset();
        m_readOnly = false;
    }
    m_file = there ? p.project : fs::path();  // файла больше нет — сохранение спросит место
    m_opened = Id::make();
    m_meta = r.meta;
    m_meta.app = m_app;
    m_saved = State();
    if (there) if (Loaded l = loadProject(p.project); l.error == Error::None) m_saved = std::move(l.state);
    m_savedId = there ? r.savedId : -1;
    m_lastEdit = p.time;
    doc.reset(std::move(r.state));
    m_journal.start(m_file, m_meta, doc.state(), m_savedId, true, !m_readOnly);
    m_journal.drain(3000);
    // Журнал теперь один; прежний в другом месте больше не нужен
    const fs::path now = m_file.empty() || m_readOnly ? Journal::dataPath(m_data, m_meta.project) : Journal::nearPath(m_file);
    if (p.journal != now && fs::exists(now, ec)) fs::remove(p.journal, ec);
    return Error::None;
}

Error Session::moveData(const fs::path &from, const fs::path &to, const Id &project) {
    std::error_code ec;
    if (from.empty() || !fs::is_directory(from, ec)) return Error::None;
    fs::path t = to;
    for (int n = 2; fs::exists(t, ec) && !fs::is_empty(t, ec); ++n) t = to.parent_path() / fromUtf8(toUtf8(to.filename()) + " (" + std::to_string(n) + ")");
    if (const Error e = copyTree(from, t); e != Error::None) return e;
    fs::remove(t / kJournalName, ec);
    return markDataFolder(t, project);
}

// Просмотр ещё держит прежние файлы открытыми и отпустит их, когда узнает о новой папке
void Session::dropOld(const fs::path &folder, bool whole) {
    if (m_sweeper.joinable()) m_sweeper.join();
    m_sweeper = std::thread([this, folder, whole] {
        while (dataHeld()) { if (m_leaving) return; std::this_thread::sleep_for(std::chrono::milliseconds(50)); }
        for (int i = 0; i < 100; ++i) {
            std::error_code ec;
            // Журнал уберёт он сам; проект закрыт (whole) — убирать больше некому
            std::vector<fs::path> old;
            for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) if (whole || !isJournal(it->path())) old.push_back(it->path());
            bool all = true;
            for (const fs::path &p : old) { fs::remove_all(p, ec); all = all && !ec; }
            if (all) { fs::remove(folder, ec); return; }
            if (m_leaving && (!whole || i > 5)) return;
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    });
}

void Session::save(const fs::path &file, std::function<void(Error)> done) {
    // Предыдущая запись ещё идёт — эта начнётся сразу после неё, с самым свежим проектом
    if (m_saving) { m_queue.emplace_back(file, std::move(done)); return; }
    const fs::path target = file.empty() ? m_file : file;
    std::error_code ec;
    const bool same = !m_file.empty() && (target == m_file || fs::equivalent(target, m_file, ec)) && !m_readOnly;
    auto fail = [&](Error e) { m_post([done, e] { if (done) done(e); }); };
    if (target.empty()) return fail(Error::NotFound);

    std::shared_ptr<LockFile> lock;
    if (!same) {
        lock = std::make_shared<LockFile>();
        fs::path p = target;
        p += "-lock";
        std::string owner;
        const Error e = lock->acquire(p, owner);
        if (e != Error::None) return fail(e);
    }
    Meta m = m_meta;
    m.mark = Id::make();
    m.path = toUtf8(target);
    // У копии из «Сохранить как» — свой номер; первый раз номер остаётся
    if (!same && !m_file.empty()) m.project = Id::make();
    const State now = doc.state();
    const std::uint64_t ticket = m_journal.mark(m.mark);
    m_saving = true;
    m_thread = std::thread([this, alive = std::weak_ptr(m_alive), turn = m_turn, now, m, target, same, lock, ticket, done, before = m_saved, markBefore = m_meta.mark, from = m_file, oldId = m_meta.project] {
        m_journal.wait(ticket);
        fs::path left;                             // откуда переехали
        // В файл ложится и путь от папки проекта: перенесли её целиком — ролики найдутся
        State put = now;
        put.project = withRelative(now.project, target.parent_path());
        Error e = same ? updateProject(target, before, markBefore, put, m) : writeProject(target, put, m);
        if (e == Error::None && !same) {
            // Тяжёлое едет следом: у нового проекта переезжает, у «Сохранить как» копируется
            const fs::path old = from.empty() ? m_data / oldId.text() : findDataFolder(from, oldId);
            std::error_code ec;
            bool any = false;
            if (!old.empty()) for (fs::directory_iterator it(old, ec), end; !ec && it != end; it.increment(ec)) any |= !isJournal(it->path());
            if (any) e = moveData(old, dataFolderFor(target), m.project);
            if (any && e == Error::None && from.empty()) left = old;
        }
        m_post([this, alive, turn, e, left, now, put, m, target, lock, same, done] {
            if (!alive.lock()) return;
            if (turn != m_turn) { if (done) done(e); if (!left.empty()) dropOld(left); return; }  // проект уже закрыт
            if (m_thread.joinable()) m_thread.join();
            m_saving = false;
            if (e == Error::None) {
                if (!same) {
                    m_lock.reset();
                    // Замок уже наш: просто забираем
                    m_lock = std::make_unique<LockFile>();
                    m_lock->swap(*lock);
                    m_readOnly = false;
                }
                m_file = target;
                m_meta = m;
                m_saved = put;
                m_savedId = now.id();
                m_journal.saved(m_file, m_meta, now);
            } else
                m_journal.notSaved();
            if (done) done(e);
            if (!left.empty()) dropOld(left);
            if (!m_saving && !m_queue.empty()) {
                auto next = std::move(m_queue.front());
                m_queue.erase(m_queue.begin());
                save(next.first, std::move(next.second));
            }
        });
    });
}

void Session::waitSave() { if (m_thread.joinable()) m_thread.join(); }

void Session::close() {
    waitSave();
    ++m_turn;
    m_saving = false;
    m_queue.clear();
    const fs::path own = m_file.empty() ? m_data / m_meta.project.text() : fs::path();
    m_journal.finish();
    std::error_code ec;
    if (!own.empty()) { fs::remove_all(own, ec); if (ec) dropOld(own, true); }    // просмотр ещё держит запись — уберём чуть позже
    create();
}

}  // namespace core
