#include "workspace.h"
#include "splitting.h"
#include "filetools.h"
#include "fitmark.h"
#include "identity.h"
#include "log.h"
#include "options.h"
#include "recordplace.h"
#include <QElapsedTimer>
#include <QApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QJsonArray>
#include <QStandardPaths>

using core::Error;

namespace {
QString qs(const std::string &s) { return QString::fromStdString(s); }
QString qs(const core::fs::path &p) { return QDir::fromNativeSeparators(QString::fromStdWString(p.wstring())); }
core::fs::path fp(const QString &s) { return core::fs::path(QDir::toNativeSeparators(s).toStdWString()); }
QString app() { return QStringLiteral(LAS_VERSION); }
QString timeText(std::int64_t ms) { return workTime(QDateTime::fromMSecsSinceEpoch(ms), QDateTime::currentDateTime()); }
}  // namespace

QString reasonText(Error e, const QString &path) {
    switch (e) {
    case Error::NoSpace: return tx("why.space").arg(QDir::toNativeSeparators(path.left(2)));
    case Error::Busy: return tx("why.busy");
    case Error::ReadOnly: return tx("why.readonly");
    case Error::NotFound: return tx("why.gone");
    default: return tx("why.io");
    }
}

QString Workspace::defaultData() {
    return QDir::fromNativeSeparators(QString::fromStdWString(programHome().data.wstring()));
}

Workspace::Workspace(QWidget *window, Settings &settings, Messages &messages, const QString &data)
    : QObject(window), m_window(window), m_settings(settings), m_messages(messages), m_data(fp(data)) {
    QObject *here = this;
    m_session = std::make_unique<core::Session>(m_data, app().toStdString(), undoLimit(),
                                                [here](std::function<void()> f) { QMetaObject::invokeMethod(here, std::move(f), Qt::QueuedConnection); });
    m_session->onTrouble = [this](Error e) { trouble(e); };
    m_auto.setSingleShot(true);
    connect(&m_auto, &QTimer::timeout, this, &Workspace::autosave);
    connect(this, &Workspace::changed, this, &Workspace::planAutosave);
    pickOpen = [this] {
        return QFileDialog::getOpenFileName(m_window, tx("open.title"), m_settings.value(QStringLiteral("projectFolder")).toString(), tx("file.filter.open"));
    };
    pickSave = [this](const QString &s) { return QFileDialog::getSaveFileName(m_window, tx("save.title"), s, tx("file.filter")); };
    for (const QJsonValue &v : m_settings.value(QStringLiteral("recent")).toArray())
        if (m_recent.size() < kRecent && !v[QStringLiteral("path")].toString().isEmpty())
            m_recent << RecentProject{v[QStringLiteral("path")].toString(), QDateTime::fromMSecsSinceEpoch(qint64(v[QStringLiteral("time")].toDouble())), false};
}

int Workspace::undoLimit() const { return qBound(10, option(m_settings, "undoSteps").toInt(), 100000); }
void Workspace::undoLimitChanged() { if (undoLimit() > m_session->doc.limit()) m_session->doc.setLimit(undoLimit()); }

Workspace::~Workspace() {
    for (std::thread &t : m_threads) t.join();
}

QString Workspace::name() const { return m_session->file().empty() ? tx("project.new") : qs(m_session->name()); }

QList<PendingWork> Workspace::work() const {
    QList<PendingWork> r;
    for (const core::Pending &p : m_pending)
        r << PendingWork{p.name.empty() ? tx("project.new") : qs(p.name), QDateTime::fromMSecsSinceEpoch(p.time), p.otherVersion ? qs(p.app) : QString()};
    return r;
}

bool Workspace::firstTime() const { return m_settings.value(QStringLiteral("recent")).isUndefined(); }

void Workspace::background(std::function<void()> work, std::function<void()> done) {
    m_threads.emplace_back([this, work = std::move(work), done = std::move(done)] {
        work();
        const auto me = std::this_thread::get_id();
        QMetaObject::invokeMethod(this, [this, me, done] {
            m_threads.remove_if([me](std::thread &t) { if (t.get_id() != me) return false; t.join(); return true; });
            done();
        }, Qt::QueuedConnection);
    });
}

void Workspace::ask(const QString &title, const QString &text, const QList<Question::Answer> &a, const QString &check, std::function<void()> cancel, const Question::Extra &extra) {
    if (m_question) m_question->close();
    m_question = new Question(m_window, title, text, a, check, extra);
    // Окошко удаляется чуть позже, чем закрылось, а ответ может сразу задать следующий вопрос
    connect(m_question, &Dialog::closed, this, [this, q = m_question.data()] { if (m_question == q) m_question = nullptr; });
    m_question->onCancel = std::move(cancel);
    m_question->ask();
}

// ---------------------------------------------------------------- правки

bool Workspace::edit(core::Project p, const QString &title, const QString &key) {
    if (refuse && refuse()) return false;
    if (allow && !allow(p)) { emit changed(); return false; }      // всё, что уже показано по-новому, встаёт обратно
    return editWhole(core::wholeOf(core::withoutTouched(project(), std::move(p))), title, key);      // сам изменил громкость — к −14 уже не приводим
}
// Отменили сворачивание — открыт весь ролик, и повтор обратно внутрь не возвращает
core::Id Workspace::at() const { if (m_at && !whole().get<core::Media>(m_at)) m_at = {}; return m_at; }
const core::Project &Workspace::project() const { return m_viewer.look(whole(), at()); }
void Workspace::openAt(const core::Id &media) { if (media == at()) return; m_at = media; emit changed(); }
bool Workspace::editWhole(core::Project p, const QString &title, const QString &key, const core::Project *back) {
    if (refuse && refuse()) return false;
    const bool r = m_session->doc.commit(std::move(p), title.toStdString(), core::nowMs(), key.toStdString(), back);
    emit changed();
    return r;
}
void Workspace::undo() { if (refuse && refuse()) return; if (onUndo) onUndo(); if (m_session->doc.undo()) emit changed(); }
void Workspace::redo() { if (refuse && refuse()) return; if (onUndo) onUndo(); if (m_session->doc.redo()) emit changed(); }
void Workspace::goTo(int n) { if (refuse && refuse()) return; if (onUndo) onUndo(); if (n >= 0 && m_session->doc.goTo(std::size_t(n))) emit changed(); }

void Workspace::trouble(Error e) {
    if (m_trouble) m_messages.close(m_trouble);
    m_trouble = 0;
    if (e == Error::None) return;
    const auto &f = m_session->file();
    m_trouble = m_messages.show(core::MessageKind::Error, tx("journal.trouble"), reasonText(e, qs(f.empty() ? m_data : f)) + QStringLiteral(" ") + tx("journal.save"),
                                {{tx("menu.save"), [this] { save(); }, {}}}, true);
}

// ---------------------------------------------------------------- сохраняется сам

namespace {
bool g_autosave = false;
constexpr int kPause = 4000, kLongest = 30000, kAgain = 60000, kTell = 300000;      // тишина после правки; дольше не ждём; после неудачи; как часто прибираться
}  // namespace
void Workspace::allowAutosave(bool on) { g_autosave = on; }
bool Workspace::savesItself() const { return g_autosave && option(m_settings, "autosave").toString() != QStringLiteral("off") && hasProject() && !m_session->file().empty() && !m_session->readOnly(); }
void Workspace::autosaveChanged() { m_auto.stop(); planAutosave(); }

// Правка ждёт короткой тишины, чтобы не писать файл на каждое движение; «раз в минуту» — от первой несохранённой
void Workspace::planAutosave() {
    if (!savesItself() || !m_session->dirty()) { m_auto.stop(); m_dirtyFor.invalidate(); return; }
    const std::int64_t edit = m_session->lastEdit();
    const bool fresh = edit != m_editSeen || !m_dirtyFor.isValid();
    m_editSeen = edit;
    if (!m_dirtyFor.isValid()) m_dirtyFor.start();
    if (m_stuck && m_auto.isActive()) return;                  // не вышло: повторим в свой срок
    const QString how = option(m_settings, "autosave").toString();
    const int minutes = how == QStringLiteral("5") ? 5 : how == QStringLiteral("1") ? 1 : 0;
    if (minutes) { if (!m_auto.isActive()) m_auto.start(int(std::max<qint64>(0, minutes * 60000 - m_dirtyFor.elapsed()))); }
    else if (fresh || !m_auto.isActive()) m_auto.start(int(std::clamp<qint64>(kLongest - m_dirtyFor.elapsed(), 0, kPause)));
}
void Workspace::autosave() {
    if (!savesItself() || !m_session->dirty()) return;
    if (m_session->saving() || m_busy || m_question || (later && later())) return m_auto.start(1000);
    m_dirtyFor.invalidate();
    write({}, {}, true);
}

// ---------------------------------------------------------------- сохранение

void Workspace::whenIdle(std::function<void()> f) {
    if (m_session->saving()) m_idle.push_back(std::move(f));
    else f();
}

void Workspace::save(std::function<void()> then) {
    if (m_session->file().empty() || m_session->readOnly()) return saveAs(std::move(then));
    write({}, std::move(then));
}

void Workspace::saveAs(std::function<void()> then) {
    QString dir = m_settings.value(QStringLiteral("projectFolder")).toString();
    if (!m_session->file().empty()) dir = qs(m_session->file().parent_path());
    if (dir.isEmpty() || !QDir(dir).exists()) dir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    QString to = pickSave(dir + QStringLiteral("/") + name() + QStringLiteral(".lsub"));
    if (to.isEmpty()) return;
    if (!to.endsWith(QStringLiteral(".lsub"), Qt::CaseInsensitive)) to += QStringLiteral(".lsub");
    write(QDir::fromNativeSeparators(to), std::move(then));
}

void Workspace::write(const QString &path, std::function<void()> then, bool quiet) {
    if (!quiet) {
        remember();
        m_session->doc.setLimit(undoLimit()); // стало меньше — лишние шаги уходят сейчас, при сохранении
    }
    core::clearSystemError();
    QElapsedTimer t;
    t.start();
    m_session->save(path.isEmpty() ? core::fs::path() : fp(path), [this, path, t, quiet, then = std::move(then)](Error e) {
        if (e == Error::None) core::note("project.save", {{"ms", t.elapsed()}});
        QTimer::singleShot(0, this, [this] {
            if (m_session->saving()) return;
            for (auto &f : std::exchange(m_idle, {})) f();
        });
        if (e == Error::None && m_stuck) m_messages.close(std::exchange(m_stuck, 0));
        if (quiet && e == Error::None) {
            m_quiet = true;
            if (m_restored) m_messages.close(std::exchange(m_restored, 0));
            emit changed();
            if (!m_told.isValid() || m_told.elapsed() > kTell) { m_told.start(); m_quiet = false; emit saved(); }      // уборка и кадр для карточки — не каждый раз
            return;
        }
        if (quiet) {                                           // окно не перебивает работу; правки и так в журнале
            if (!m_stuck) m_stuck = m_messages.show(core::MessageKind::Error, tx("autosave.failed"), reasonText(e, qs(m_session->file())) + QStringLiteral(" ") + tx("autosave.failed.text"), {{tx("menu.save.as"), [this] { saveAs(); }, {}}}, true);
            emit changed();
            return m_auto.start(kAgain);
        }
        if (e == Error::None) {
            m_quiet = false;
            m_told.start();
            const QString now = qs(m_session->file());
            m_settings.set(QStringLiteral("projectFolder"), QFileInfo(now).path());
            addRecent(now);
            remember();
            if (m_restored) m_messages.close(std::exchange(m_restored, 0));  // «Сохраните его» — уже сохранён
            emit changed();
            emit saved();
            if (!path.isEmpty()) cloudWarning();
            if (then) then();
            return;
        }
        emit changed();
        const QString where = path.isEmpty() ? qs(m_session->file()) : path;
        ask(tx("save.failed"), reasonText(e, where) + QStringLiteral(" ") + tx("save.failed.text"),
            {{tx("window.close"), {}}, {tx("menu.save.as"), [this, then](bool) { saveAs(then); }}, {tx("retry"), [this, path, then](bool) { write(path, then); }}}, {}, {}, failure(e));
    });
}

Question::Extra Workspace::failure(Error e) {
    static const char *const names[] = {"None", "NotFound", "Busy", "NoSpace", "ReadOnly", "Broken", "Newer", "NotProject", "Io"};
    const quint32 code = core::lastSystemError();
    core::fail("project.save", {{"error", core::Word::known(names[int(e)])}, {"code", code}});
    QString s = tx("error.kind").arg(QLatin1String(names[int(e)]));
    if (code) s += QStringLiteral(", ") + tx("error.code").arg(code) + QStringLiteral("\n") + qt_error_string(int(code)).trimmed();
    return {s, {tx("report.offer"), [this](bool) { if (onReport) onReport(m_question); }}};
}

void Workspace::cloudWarning() {
    if (!m_session->file().empty() && core::isCloudOrNetwork(m_session->file()))
        m_messages.show(core::MessageKind::Info, tx("cloud.title"), tx("cloud.text"));
}

void Workspace::leave(std::function<void()> then, Leaving how) {
    if (m_question || (onLeave && onLeave(how, [this, then, how] { leave(then, how); }))) return;
    // Сначала дописывается то, что уже пишется
    if (m_session->saving()) return whenIdle([this, then = std::move(then), how] { leave(then, how); });
    const auto done = then;
    auto go = [this, then = std::move(then)] {
        remember();
        // Записи, которых нет в сохранённом проекте, без него не нужны: посчитать их заново нельзя, но и найти уже нечем
        const core::fs::path data = m_session->file().empty() || m_session->readOnly() ? core::fs::path() : m_session->dataFolder();
        auto keep = std::make_shared<core::State>(m_session->saved());
        const auto splits = core::splitsIn(m_session->doc.state()), kept = core::splitsIn(m_session->saved());
        const bool lost = !data.empty() && (unsavedRecordings() > 0 || !std::includes(kept.begin(), kept.end(), splits.begin(), splits.end()));
        m_lastFile = m_session->file();
        if (std::exchange(m_quiet, false)) { addRecent(qs(m_lastFile)); emit saved(); }
        m_auto.stop();
        m_told.invalidate();
        if (m_stuck) m_messages.close(std::exchange(m_stuck, 0));
        m_session->close();
        if (m_trouble) m_messages.close(std::exchange(m_trouble, 0));
        if (m_restored) m_messages.close(std::exchange(m_restored, 0));
        emit changed();
        if (lost) background([data, keep, now = core::nowMs()] {
            const auto need = core::recordingsIn(*keep), parts = core::splitsIn(*keep);
            for (int i = 0; i < 20; ++i) { core::sweepRecordings(data, need, now); core::sweepSplits(data, parts, now); std::this_thread::sleep_for(std::chrono::milliseconds(100)); }   // просмотр отпускает файлы не сразу
        }, [] {});
        then();
    };
    if (!hasProject() || !m_session->dirty()) return go();
    const auto again = [this, done, how] { leave(done, how); };      // пока писалось, могли поправить ещё
    // «Сохранять без вопроса» — только для уже сохранённого проекта
    const bool saved = !m_session->file().empty() && !m_session->readOnly();
    if (saved && (savesItself() || m_settings.value(QStringLiteral("saveSilently")).toBool())) return save(again);
    const std::int64_t last = m_session->lastEdit();
    const int voices = unsavedRecordings();
    ask(tx("ask.save"), tx("ask.save.text").arg(name(), timeText(last ? last : core::nowMs())) + (voices ? QStringLiteral("\n") + tx("ask.save.voices").arg(voices) : QString()),
        {{tx("ask.save.no"), [go](bool) { go(); }}, {tx("cancel"), {}},
         {tx("menu.save"), [this, again](bool always) { if (always) m_settings.set(QStringLiteral("saveSilently"), true); save(again); }}},
        tx("ask.save.always"));
}

int Workspace::unsavedRecordings() const {
    const auto now = core::recordingsIn(m_session->doc.state()), before = core::recordingsIn(m_session->saved());
    return int(std::count_if(now.begin(), now.end(), [&](const std::string &s) { return !before.contains(s); }));
}

// ---------------------------------------------------------------- открытие

struct Workspace::Opening {
    QString path;
    core::fs::path file;
    core::Loaded loaded;
    core::Pending pending;
    core::Recovered recovered;
    bool resume = false, hasWork = false, useWork = false, dropWork = false, copy = false, force = false;
};

void Workspace::open(const QString &asked) {
    if (m_busy || m_question) return;
    const QString path = asked.isEmpty() ? pickOpen() : asked;
    if (path.isEmpty()) return;
    if (onArchive && path.endsWith(QStringLiteral(".zip"), Qt::CaseInsensitive)) return onArchive(path);
    auto o = std::make_shared<Opening>();
    o->path = QDir::fromNativeSeparators(path);
    o->file = fp(path);
    std::error_code ec;
    if (!m_session->file().empty() && core::fs::equivalent(m_session->file(), o->file, ec)) return;  // он и открыт
    openRead(o);
}

void Workspace::openRead(std::shared_ptr<Opening> o) {
    // Другой проект сначала читается, и только потом закрывается текущий
    m_busy = true;
    QElapsedTimer t;
    t.start();
    background([o, data = m_data] {
        o->loaded = core::loadProject(o->file);
        if (o->loaded.error != Error::None) return;
        core::relink(o->loaded.state, o->file.parent_path());      // папку с проектом могли перенести
        const core::fs::path before = core::fromUtf8(o->loaded.meta.path);
        std::error_code ec;
        core::Meta m;
        o->copy = !before.empty() && !core::fs::equivalent(before, o->file, ec) && core::readMeta(before, m) == Error::None && m.project == o->loaded.meta.project;
        o->hasWork = core::findPendingFor(data, o->file, o->pending);
    }, [this, o, t] {
        m_busy = false;
        if (o->loaded.error == Error::None) core::note("project.open", {{"ms", t.elapsed()}});
        else core::warn("project.open", {{"error", int(o->loaded.error)}});
        if (o->loaded.error != Error::None) return openFailed(o->path, o->loaded.error);
        openCopy(o);
    });
}

void Workspace::openFailed(const QString &path, Error e) {
    const QString name = QFileInfo(path).completeBaseName();
    if (e == Error::Newer) return ask(tx("open.newer"), tx("open.newer.text").arg(name), {{tx("ok"), {}}});
    const QString why = e == Error::NotFound ? tx("open.gone") : e == Error::Busy ? tx("why.busy") : e == Error::Broken ? tx("open.broken")
                      : e == Error::NotProject ? tx("open.notproject") : tx("open.io");
    ask(tx("open.failed").arg(name), why, {{tx("ok"), {}}});
}

void Workspace::openCopy(std::shared_ptr<Opening> o) {
    if (!o->copy || o->resume) return openWork(o);
    ask(tx("copy.ask"), tx("copy.text").arg(QFileInfo(qs(core::fromUtf8(o->loaded.meta.path))).dir().dirName()),
        {{tx("cancel"), {}}, {tx("copy.yes"), [this, o](bool) {
            // У копии свой номер и своя папка данных: две копии никогда не делят одно
            const core::Id was = o->loaded.meta.project, now = core::Id::make();
            const core::fs::path data = core::findDataFolder(o->file, was);
            if (const Error e = core::renumberProject(o->file, now); e != Error::None)
                return ask(tx("open.failed").arg(QFileInfo(o->path).completeBaseName()), reasonText(e, o->path), {{tx("ok"), {}}});
            if (!data.empty()) core::markDataFolder(data, now);
            o->loaded.meta.project = now;
            o->hasWork = false;                // несохранённые правки — от первого проекта
            openWork(o);
        }}});
}

void Workspace::openWork(std::shared_ptr<Opening> o) {
    // Проект открыт на другом компьютере: правки рядом с ним — его живая работа, а не остаток сбоя
    if (o->hasWork && o->pending.journal == core::Journal::nearPath(o->file)) {
        core::LockFile probe;
        core::fs::path l = o->file;
        l += "-lock";
        std::string owner;
        if (probe.acquire(l, owner) == Error::Busy) o->hasWork = false;
        probe.release();
    }
    if (!o->hasWork) return openLock(o);
    if (o->resume && !o->pending.otherVersion) return openRestored(o);
    if (o->pending.otherVersion)
        return ask(tx("work.other"), tx("start.work.version").arg(qs(o->pending.app)),
                   {{tx("start.discard"), [this, o](bool) { o->dropWork = true; openLock(o); }}, {tx("cancel"), {}}});
    ask(tx("work.ask").arg(timeText(o->pending.time)), tx("work.text").arg(QFileInfo(o->path).completeBaseName()),
        {{tx("cancel"), {}}, {tx("start.discard"), [this, o](bool) { o->dropWork = true; openLock(o); }},
         {tx("start.restore"), [this, o](bool) { openRestored(o); }}});
}

void Workspace::openRestored(std::shared_ptr<Opening> o) {
    m_busy = true;
    o->useWork = true;
    background([o, limit = m_session->doc.limit()] { o->recovered = core::recover(o->pending, limit); if (o->recovered.error == Error::None) core::relink(o->recovered.state, o->file.parent_path()); }, [this, o] {
        m_busy = false;
        if (o->recovered.error != Error::None) return openFailed(o->path, o->recovered.error);
        openLock(o);
    });
}

void Workspace::resume(const QString &id, const QString &path) {
    if (!path.isEmpty()) {
        auto o = std::make_shared<Opening>();
        o->path = QDir::fromNativeSeparators(path);
        o->file = fp(path);
        o->resume = true;
        if (onRisk) onRisk();
        return openRead(o);
    }
    // Проект ещё не сохраняли: он только в файле восстановления. Правок не было — остаётся стартовый экран
    auto work = std::make_shared<std::vector<core::Pending>>();
    background([work, data = m_data] { *work = core::findPending(data); }, [this, work, id] {
        if (hasProject() || m_busy) return;
        for (std::size_t i = 0; i < work->size(); ++i) if ((*work)[i].id.text() == id.toStdString()) { m_pending = std::move(*work); return restore(int(i)); }
    });
}

void Workspace::openLock(std::shared_ptr<Opening> o) {
    core::LockFile probe;
    core::fs::path l = o->file;
    l += "-lock";
    std::string owner;
    const bool taken = probe.acquire(l, owner) == Error::Busy;
    probe.release();
    if (!taken) return leave([this, o] { openNow(o); }, Leaving::Other);
    ask(tx("lock.title"), tx("lock.text").arg(owner.empty() ? tx("lock.someone") : qs(owner)),
        {{tx("lock.force"), [this, o](bool) { o->force = true; o->useWork = o->dropWork = false; leave([this, o] { openNow(o); }, Leaving::Other); }}, {tx("cancel"), {}}});
}

void Workspace::openNow(std::shared_ptr<Opening> o) {
    std::string owner;
    if (o->dropWork) { core::discard(m_data, o->pending); if (onDrop) onDrop(core::findDataFolder(o->file, o->pending.id)); }
    const Error e = o->useWork ? m_session->openRecovered(o->pending, std::move(o->recovered), owner)
                               : m_session->open(o->file, std::move(o->loaded), o->force, owner);
    if (e != Error::None) { refreshStart(); return openFailed(o->path, e); }
    opened();
    if (o->useWork) m_restored = m_messages.show(core::MessageKind::Done, tx("restored.title"), tx("restored.text"));
    if (m_session->readOnly()) m_messages.show(core::MessageKind::Info, tx("readonly.title"), tx("readonly.text"));
}

void Workspace::opened() {
    if (!m_session->file().empty()) addRecent(qs(m_session->file()));
    const QString id = qs(m_session->id().text());
    for (const QJsonValue &v : m_settings.value(QStringLiteral("places")).toArray())
        if (v[QStringLiteral("id")].toString() == id && placeBack) placeBack(v.toObject());
    emit changed();
    emit openedProject();
    cloudWarning();
}

// ---------------------------------------------------------------- восстановление и последние проекты

void Workspace::refreshStart() {
    struct Found { std::vector<core::Pending> work; QList<bool> missing; QList<QImage> frames; };
    auto f = std::make_shared<Found>();
    QStringList paths, frames;
    for (const RecentProject &r : m_recent) { paths << r.path; frames << frameFile(r.path); }
    // Флешка или сеть могут отвечать долго — спрашиваем не в окне
    background([f, paths, frames, data = m_data] {
        f->work = core::findPending(data);
        for (const QString &p : paths) { std::error_code ec; f->missing << !core::fs::exists(fp(p), ec); }
        for (const QString &p : frames) f->frames << QImage(p);
        // Кадры проектов, которых в списке уже нет
        if (!frames.isEmpty()) for (const QFileInfo &i : QDir(QFileInfo(frames[0]).path()).entryInfoList({QStringLiteral("*.jpg")}, QDir::Files)) if (!frames.contains(i.filePath())) QFile::remove(i.filePath());
    }, [this, f, paths] {
        if (hasProject()) return;
        m_pending = std::move(f->work);
        for (RecentProject &r : m_recent) if (const auto i = paths.indexOf(r.path); i >= 0) { r.missing = f->missing[i]; r.frame = f->frames[i]; }
        emit startChanged();
    });
}

void Workspace::restore(const core::Pending &p) {
    leave([this, p] { m_pending = {p}; restore(0); });
}

void Workspace::restore(int i) {
    if (m_busy || i < 0 || i >= int(m_pending.size())) return;
    if (onRisk) onRisk();
    m_busy = true;
    auto r = std::make_shared<core::Recovered>();
    const core::Pending p = m_pending[std::size_t(i)];
    background([r, p, limit = m_session->doc.limit()] { *r = core::recover(p, limit); }, [this, r, p] {
        m_busy = false;
        std::string owner;
        const Error e = r->error != Error::None ? r->error : m_session->openRecovered(p, std::move(*r), owner);
        if (e != Error::None) return openFailed(p.name.empty() ? tx("project.new") : qs(p.name), e);
        opened();
        m_restored = m_messages.show(core::MessageKind::Done, tx("restored.title"), tx("restored.text"));
    });
}

void Workspace::discard(int i) {
    if (i < 0 || i >= int(m_pending.size())) return;
    const core::Pending &p = m_pending[std::size_t(i)];
    if (!p.project.empty() && onDrop) onDrop(core::findDataFolder(p.project, p.id));
    core::discard(m_data, p);
    m_pending.erase(m_pending.begin() + i);
    emit startChanged();
}

QString Workspace::frameFile(const QString &project) const {
    const QString same = QDir::fromNativeSeparators(project).toLower();
    return QDir::fromNativeSeparators(qs(m_data)) + QStringLiteral("/frames/") + QString::fromStdString(core::quickHash(same.toStdString())) + QStringLiteral(".jpg");
}

void Workspace::addRecent(const QString &path) {
    erase_if(m_recent, [&](const RecentProject &r) { return !r.path.compare(path, Qt::CaseInsensitive); });
    m_recent.prepend({path, QDateTime::currentDateTime(), false});
    while (m_recent.size() > kRecent) m_recent.removeLast();
    storeRecent();
}

void Workspace::storeRecent() {
    QJsonArray a;
    for (const RecentProject &r : m_recent) a << QJsonObject{{QStringLiteral("path"), r.path}, {QStringLiteral("time"), double(r.time.toMSecsSinceEpoch())}};
    m_settings.set(QStringLiteral("recent"), a);
}

void Workspace::removeRecent(int i) {
    if (i < 0 || i >= m_recent.size()) return;
    const RecentProject r = m_recent.takeAt(i);
    storeRecent();
    emit startChanged();
    const auto back = [this, path = r.path] { return std::any_of(m_recent.begin(), m_recent.end(), [&](const RecentProject &x) { return x.path == path; }); };       // уже вернули или открыли сами
    m_messages.show(core::MessageKind::Info, tx("recent.removed").arg(r.name()), {}, {{tx("recent.back"), [this, r, i, back] {
        if (back()) return;
        m_recent.insert(qMin(qsizetype(i), m_recent.size()), r);
        while (m_recent.size() > kRecent) m_recent.removeLast();
        storeRecent();
        emit startChanged();
    }, [back] { return !back(); }}});
}

void Workspace::remember() {
    if (!hasProject() || m_session->file().empty() || !placeNow) return;
    QJsonObject o = placeNow();
    const QString id = qs(m_session->id().text());
    o[QStringLiteral("id")] = id;
    QJsonArray all{o};
    for (const QJsonValue &v : m_settings.value(QStringLiteral("places")).toArray())
        if (v[QStringLiteral("id")].toString() != id && all.size() < kPlaces) all << v;
    m_settings.set(QStringLiteral("places"), all);
}
