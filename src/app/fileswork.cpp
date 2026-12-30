// Окно программы: «Собрать проект», открытие архива, пропавшие файлы.
#include "beforerender.h"
#include "collect.h"
#include "face.h"
#include "fontshop.h"
#include "download.h"
#include "frames.h"
#include "log.h"
#include "mainwindow.h"
#include "unzip.h"
#include <QApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QStandardPaths>
#include <set>

namespace {
core::fs::path fp(const QString &s) { return core::fs::path(QDir::toNativeSeparators(s).toStdWString()); }
QString qs(const core::fs::path &p) { return QDir::fromNativeSeparators(QString::fromStdWString(p.wstring())); }
QString plural(int n, const char *one, const char *few, const char *many) {
    const int a = n % 10, b = n % 100;
    return tx(a == 1 && b != 11 ? one : a >= 2 && a <= 4 && (b < 12 || b > 14) ? few : many).arg(n);
}
}  // namespace

// ---------------------------------------------------------------- «Собрать проект»

void MainWindow::collect() {
    if (m_collect) return;
    if (m_tasks->doing("collect")) return void(m_messages->show(core::MessageKind::Info, tx("collect.already")));
    // Проект дописывается — его папка данных может переезжать
    if (m_workspace->session().saving()) return m_workspace->whenIdle([this] { collect(); });
    const core::State state = m_workspace->session().doc.state();
    if (core::projectEnd(state.project) <= 0) { m_messages->show(core::MessageKind::Info, tx("collect.empty")); return; }
    const QString name = m_workspace->name();
    QString folder = m_settings.value(QStringLiteral("collectFolder")).toString();
    if (folder.isEmpty() || !QDir(folder).exists()) folder = m_workspace->session().file().empty() ? QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) : qs(m_workspace->session().file().parent_path());
    QString to = folder + u'/' + name + QStringLiteral(".zip");
    for (int i = 2; QFileInfo::exists(to); ++i) to = folder + u'/' + name + QStringLiteral(" (%1).zip").arg(i);
    m_collect = new CollectWindow(this, to);
    auto sure = std::make_shared<QString>();       // про эту замену уже спросил сам Windows
    m_collect->pick = [this, sure](const QString &now) { const QString f = pickCollect(now); *sure = QDir::fromNativeSeparators(f); return f; };
    auto plan = std::make_shared<core::PackPlan>();
    m_collect->onGo = [this, plan, name, sure](QString f) {
        if (!f.endsWith(QStringLiteral(".zip"), Qt::CaseInsensitive)) f += QStringLiteral(".zip");
        if (!QDir::isAbsolutePath(f)) f = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + u'/' + f;
        f = QDir::fromNativeSeparators(f);
        if (f == *sure || !QFileInfo::exists(f)) return pack(plan, name, f);
        // Окно «Собрать» закрывается само, вопрос — после него
        QTimer::singleShot(0, this, [this, plan, name, f] {
            auto *q = new Question(this, tx("render.there").arg(QFileInfo(f).fileName()), tx("render.there.text"), {{tx("cancel"), {}}, {tx("render.replace"), [this, plan, name, f](bool) { pack(plan, name, f); }}});
            q->setAttribute(Qt::WA_DeleteOnClose);
            q->ask();
        });
    };
    report::background(this, [plan, state, name, data = m_workspace->session().dataFolder()] {
        *plan = core::packPlan(state, name.toStdString(), data);
        // Шрифты, которые человек поставил сам: у другого их нет, и надписи вышли бы другими. Шрифты самого Windows есть у всех
        const auto fonts = letters::systemFonts();
        QDir windows(qEnvironmentVariable("WINDIR") + QStringLiteral("/Fonts"));
        std::set<std::string> used;
        for (const std::string &family : core::renderNeeds(state.project, 0, INT64_MAX, true, true).fonts) {
            if (!fonts->known(family)) continue;
            for (int k = 0; k < 4; ++k) if (const auto f = fonts->face({family, bool(k & 1), bool(k & 2)})) {
                const std::string path = f->file().path;
                const QFileInfo i(QString::fromStdString(path));
                if (path.empty() || !i.exists() || i.absoluteDir() == windows || !used.insert(path).second) continue;
                plan->items.push_back({fp(i.absoluteFilePath()), "Шрифты/" + i.fileName().toStdString(), std::uint64_t(i.size())});
                ++plan->fonts.count;
                plan->fonts.size += std::uint64_t(i.size());
                plan->size += std::uint64_t(i.size());
            }
        }
    },
                       [plan, w = QPointer<CollectWindow>(m_collect)] { if (w) w->setPlan(*plan); });
    m_collect->open();
}

void MainWindow::pack(std::shared_ptr<core::PackPlan> plan, const QString &name, const QString &to) {
    m_settings.set(QStringLiteral("collectFolder"), QFileInfo(to).path());
    struct Out { core::Error error = core::Error::None; };
    auto out = std::make_shared<Out>();
    QElapsedTimer t;
    t.start();
    TaskSpec s;
    s.kind = "collect";
    s.text = {tx("collect.task"), tx("collect.note"), tx("collect.stop"), tx("collect.stop.text"), tx("collect.busy"), tx("collect.busy.text"), tx("collect.title")};
    auto hold = std::make_shared<decltype(m_workspace->session().holdData())>(m_workspace->session().holdData());       // сохранят в другое место — файлы дождутся
    s.work = [plan, name, to, out](TaskControl &c) {
        const core::fs::path file = fp(to);
        if (core::freeSpace(file.parent_path()) < plan->size + 50'000'000) { out->error = core::Error::NoSpace; return; }
        out->error = core::packProject(*plan, name.toStdString(), LAS_VERSION, file, c.stop(), [&c](double p) { c.part(p); });
    };
    s.done = [this, plan, to, out, t, hold](bool stopped) {
        *hold = {};
        if (stopped) return;
        core::note("project.collect", {{"ms", t.elapsed()}, {"error", int(out->error)}});
        if (out->error != core::Error::None) return tell(core::MessageKind::Error, tx("collect.failed"), out->error == core::Error::NoSpace ? tx("collect.space").arg(sizeText(plan->size, 2)) : reasonText(out->error, to), {}, false, false, t.elapsed());
        const int n = plan->video.count + plan->sound.count + plan->picture.count;
        QString text = plural(n, "collect.files.one", "collect.files.few", "collect.files.many");
        if (!plan->missing.empty()) text += QStringLiteral(". ") + tx("collect.without").arg(int(plan->missing.size()));
        tell(core::MessageKind::Done, tx("collect.done"), text, {{tx("collect.show"), [this, to] { if (showFolder) showFolder(QFileInfo(to).path()); }, {}}}, false, false, t.elapsed());
    };
    m_tasks->start(std::move(s));
}

// ---------------------------------------------------------------- архив с проектом

// На экране вопрос или читается другой проект — подождать: иначе распакованное не открылось бы молча
void MainWindow::openCalm(const QString &file) {
    if (!m_workspace->busy() && !m_workspace->question()) return m_workspace->open(file);
    QTimer::singleShot(300, this, [this, file] { openCalm(file); });
}

void MainWindow::openArchive(const QString &zip) {
    if (m_unpacking.contains(zip)) return void(m_messages->show(core::MessageKind::Info, tx("unpack.already")));
    m_unpacking.insert(zip);
    auto out = std::make_shared<Unpacked>();
    QElapsedTimer t;
    t.start();
    TaskSpec s;
    s.kind = "unpack";
    s.project = false;                         // нынешний проект ещё открыт и ни при чём
    s.text = {tx("unpack.task"), tx("unpack.note"), tx("unpack.stop"), tx("unpack.stop.text"), tx("unpack.busy"), tx("unpack.busy.text"), {}};
    s.work = [zip, out](TaskControl &c) { *out = unpackProject(fp(zip), c.stop(), [&c](double p) { c.part(p); }); };
    s.done = [this, zip, out, t](bool stopped) {
        m_unpacking.remove(zip);
        if (stopped) return;
        core::note("project.unpack", {{"ms", t.elapsed()}, {"error", int(out->error)}});
        if (out->error == core::Error::None) {
            QStringList fonts;
            for (const QFileInfo &i : QDir(qs(out->project.parent_path()) + QStringLiteral("/Шрифты")).entryInfoList(QDir::Files)) fonts << i.absoluteFilePath();
            if (fonts.isEmpty() || !m_fonts) return openCalm(qs(out->project));
            // Шрифты из архива — в папку LasSubbik 2, и только потом проект: надписи сразу такие, как были
            return m_fonts->takeQuiet(fonts, [this, project = qs(out->project)](int, const QStringList &) { openCalm(project); });
        }
        const QString why = out->error == core::Error::NotProject ? tx("unpack.none") : out->error == core::Error::NoSpace ? tx("collect.space").arg(sizeText(out->need, 2))
                          : out->error == core::Error::Broken ? tx("unpack.broken") : reasonText(out->error, zip);
        tell(core::MessageKind::Error, tx("open.failed").arg(QFileInfo(zip).completeBaseName()), why, {}, false, false, t.elapsed());
    };
    m_tasks->start(std::move(s));
}

// ---------------------------------------------------------------- пропавшие файлы

void MainWindow::lookForLost(bool opening, std::function<void()> after) {
    if (opening) checkCuts();
    auto lost = std::make_shared<std::vector<core::Media>>();
    report::background(this, [lost, p = m_workspace->whole()] { *lost = core::missingFiles(p); }, [this, lost, opening, after, id = m_workspace->session().opened()] {
        if (m_workspace->session().opened() != id || !m_editing) return;
        std::set<core::Id> ids;
        for (const core::Media &m : *lost) ids.insert(m.id);
        m_timeline->setLost(ids);
        if (lost->empty() && after) return after();
        if (lost->empty() || m_missing || QApplication::activeModalWidget()) return;
        QList<MissingWindow::Row> rows;
        QSet<QString> seen;
        for (const core::Media &m : *lost) {
            const QString path = QString::fromStdString(m.path);
            if (!seen.contains(path)) { seen.insert(path); rows << MissingWindow::Row{path, m.type, {}}; }
        }
        m_missing = new MissingWindow(this, rows, opening);
        if (after) connect(m_missing, &Dialog::closed, this, [this, after] { QTimer::singleShot(0, this, after); });
        const auto still = [this] {
            std::vector<core::Media> r;
            m_workspace->project().each<core::Media>([&](const core::Media &m) { for (const auto &x : m_missing->rows()) if (x.found.isEmpty() && x.path.toStdString() == m.path) { r.push_back(m); break; } });
            return r;
        };
        m_missing->onSearch = [this, still] {
            const QString folder = pickLostFolder();
            if (folder.isEmpty() || !m_missing) return;
            m_missing->setBusy(true);
            auto found = std::make_shared<std::map<std::string, std::string>>();
            auto stop = std::make_shared<std::stop_source>();
            connect(m_missing, &Dialog::closed, this, [stop] { stop->request_stop(); });
            report::background(this, [found, stop, folder, all = still()] { *found = core::findMoved(all, fp(folder), stop->get_token()); }, [this, found, stop] {
                if (!m_missing || stop->stop_requested()) return;
                m_missing->setBusy(false);
                if (found->empty()) m_messages->show(core::MessageKind::Info, tx("missing.none"), tx("missing.none.text"));
                else useFound(*found);
            });
        };
        m_missing->onPoint = [this](int row) {
            const MissingWindow::Row r = m_missing->rows()[row];
            const QString file = pickLost(r.path);
            if (file.isEmpty()) return;
            // Указали сами — берём и другой файл, лишь бы того же вида
            auto got = std::make_shared<fileimport::Probed>();
            report::background(this, [got, file] { *got = fileimport::probe(file); }, [this, got, r, file] {
                const int type = got->layers.empty() ? got->file.media.type : int(core::MediaType::Image);
                if (got->fail != media::Fail::None || type != r.type) { m_messages->show(core::MessageKind::Error, tx("missing.wrong").arg(QFileInfo(file).fileName()), got->fail != media::Fail::None ? fileimport::reason(*got) : tx("missing.wrong.text")); return; }
                useFound({{r.path.toStdString(), got->file.media.path}});
            });
        };
        m_missing->open();
    });
}

void MainWindow::useFound(const std::map<std::string, std::string> &found) {
    core::Project p = m_workspace->project();
    m_workspace->project().each<core::Media>([&](const core::Media &m) {
        const auto i = found.find(m.path);
        if (i == found.end()) return;
        core::Media n = m;
        n.path = i->second;
        const core::fs::path file = core::fromUtf8(n.path);
        if (const auto there = core::stampOf(file)) n.size = std::int64_t(there->size);
        n.print = core::printOf(file);
        p.put(n);
    });
    if (!m_workspace->edit(std::move(p), tx("step.found"), QStringLiteral("found"))) return;
    if (m_missing) for (const auto &[was, now] : found) m_missing->setFound(QString::fromStdString(was), QString::fromStdString(now));
    lookForLost(false);                        // красные пометки — заново; окно уже открыто
}
