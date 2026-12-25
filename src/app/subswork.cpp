// Окно программы и файлы субтитров: загрузить, вместе с видео и без, сохранить. Меню «Автосубтитры ▾».
#include "cueplace.h"
#include "dialog.h"
#include "mainwindow.h"
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QStandardPaths>

namespace {
struct Read_ { QString path; core::CueFile file; bool lost = false; };       // lost — не открылся
using Reads = std::vector<Read_>;
QString nameOf(const QString &path) { return QFileInfo(path).fileName(); }
}  // namespace

QString MainWindow::subsFolder() const {
    if (const QString f = m_settings.value(QStringLiteral("subsFolder")).toString(); !f.isEmpty() && QDir(f).exists()) return f;
    if (const auto &f = m_workspace->session().file(); !f.empty()) return QFileInfo(QString::fromStdWString(f.wstring())).path();
    if (const QString v = firstVideo(); !v.isEmpty() && QDir(QFileInfo(v).path()).exists()) return QFileInfo(v).path();
    return QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
}

QString MainWindow::firstVideo() const {
    std::int64_t best = INT64_MAX;
    QString r;
    const core::Project &p = m_workspace->project();
    p.each<core::Clip>([&](const core::Clip &c) { if (const auto m = p.get<core::Media>(c.media); m && m->type == int(core::MediaType::Video) && c.start < best) { best = c.start; r = QString::fromStdString(m->path); } });
    return r;
}

void MainWindow::makeSubs() {
    pickSubs = [this] {
        const QStringList f = QFileDialog::getOpenFileNames(this, tx("subs.pick"), subsFolder(), tx("subs.filter"));
        return f;
    };
    pickSubsSave = [this](const QString &name) {
        QString kind;
        const QString f = QFileDialog::getSaveFileName(this, tx("subs.save.title"), name, tx("subs.save.srt") + QStringLiteral(";;") + tx("subs.save.vtt"), &kind);
        return std::pair{f, kind == tx("subs.save.vtt")};
    };
    if (auto *b = m_left->page(Tab::Subs)->findChild<QAbstractButton *>(QStringLiteral("load"))) connect(b, &QAbstractButton::clicked, this, [this] { m_commands.trigger(QStringLiteral("subs.load")); });
    if (auto *b = m_left->page(Tab::Subs)->findChild<QAbstractButton *>(QStringLiteral("source"))) connect(b, &QAbstractButton::pressed, this, [this, b] {
        auto *m = new Menu(b);
        m->setAttribute(Qt::WA_DeleteOnClose);
        m->set(subsMenu());
        m->setChecks(true);
        m->setMinWidth(318);
        connect(m, &Menu::closed, b, [b] { b->setDown(false); });
        QWidget *first = b->parentWidget()->findChild<QWidget *>(QStringLiteral("auto"));
        const QPoint at = (first ? first : b)->mapToGlobal(QPoint(0, 0));
        m->popupAt(at + QPoint(0, b->height() + 4), at.y() - 4);
    });
}

QList<MenuItem> MainWindow::subsMenu() {
    QList<MenuItem> l;
    const auto head = [&](const char *text) { if (!l.isEmpty()) l << MenuItem::separator(); MenuItem m; m.text = tx(text); m.enabled = false; l << m; };
    const auto item = [&](const char *text, const char *right = nullptr, std::function<void()> run = {}) { MenuItem m; m.text = tx(text); if (right) m.right = tx(right); m.enabled = bool(run); if (!run) m.hint = tx("not.ready"); m.run = std::move(run); l << m; };
    head("subs.from.speech");
    item("subs.here");
    item("subs.groq", "subs.groq.how");
    item("subs.assembly", "subs.assembly.how");
    item("subs.keys", nullptr, [this] { openSettings(SettingsWindow::Translate); });
    head("subs.from.picture");
    item("subs.burned", "subs.burned.how");
    item("subs.frame", "subs.frame.how");
    head("subs.who");
    item("subs.who.now");
    item("subs.who.later");
    head("subs.file");
    item("subs.file.load", nullptr, [this] { m_commands.trigger(QStringLiteral("subs.load")); });
    item("subs.file.save", nullptr, [this] { m_commands.trigger(QStringLiteral("subs.save")); });
    return l;
}

// Читает в стороне. after — что сделать с прочитанным: добавить видео тем же шагом
void MainWindow::loadSubs(const QStringList &files, std::function<core::Added()> with) {
    if (files.isEmpty() || m_voice->refuse()) return;
    m_player->pause();
    m_settings.set(QStringLiteral("subsFolder"), QFileInfo(files[0]).path());
    auto got = std::make_shared<Reads>();
    ++m_importing;
    report::background(this, [got, files] {
        for (const QString &f : files) {
            Read_ r{f, {}, false};
            std::string bytes;
            r.lost = core::readFile(f.toStdWString(), bytes) != core::Error::None;
            if (!r.lost) r.file = core::readCues(bytes);
            got->push_back(std::move(r));
        }
        std::stable_sort(got->begin(), got->end(), [](const Read_ &a, const Read_ &b) { return core::nameBefore(nameOf(a.path).toStdString(), nameOf(b.path).toStdString()); });
    }, [this, got, with, id = m_workspace->session().id()] {
        --m_importing;
        if (m_workspace->session().id() != id) return;
        // Не загрузились: один файл — словами о нём, несколько — одной плашкой
        QStringList bad;
        std::vector<std::pair<QString, std::vector<core::FileCue>>> good;
        int count = 0;
        for (Read_ &r : *got) {
            using S = core::CueFile;
            if (!r.lost && r.file.state == S::Good) { count += int(r.file.cues.size()); good.push_back({r.path, std::move(r.file.cues)}); continue; }
            const bool empty = !r.lost && r.file.state == S::Empty;
            if (got->size() == 1) m_messages->show(empty ? core::MessageKind::Info : core::MessageKind::Error, tx(empty ? "subs.no.cues" : "subs.unread"), nameOf(r.path));
            else bad << tx(empty ? "subs.bad.empty" : "subs.bad.unread").arg(nameOf(r.path));
        }
        if (!bad.isEmpty()) m_messages->show(core::MessageKind::Error, tx("subs.bad"), bad.join(QStringLiteral("; ")));
        if (good.empty()) { if (with) m_voice->later([this, with] { m_workspace->edit(with().project, tx("step.add")); }); return; }
        const auto put = [this, good, with, files = int(good.size())](bool replace, bool load) {
            m_voice->later([this, good, with, replace, load, files] {
                const bool first = m_player->empty() && !core::hasCues(m_workspace->project());
                core::Added a;
                if (with) a = with(); else a.project = m_workspace->project();
                if (!load) { m_workspace->edit(a.project, tx("step.add")); return; }
                // Рядом с видео: у кого имя то же — от его начала, остальные — от начала первого
                std::vector<core::CueSource> sources;
                for (const auto &[path, cues] : good) {
                    std::int64_t at = with && !a.clips.empty() ? a.start : 0;
                    for (const core::Id &c : a.clips) {
                        const auto clip = a.project.get<core::Clip>(c);
                        const auto m = clip ? a.project.get<core::Media>(clip->media) : nullptr;
                        if (m && m->type == int(core::MediaType::Video) && nameOf(path).startsWith(QFileInfo(QString::fromStdString(m->path)).completeBaseName() + QLatin1Char('.'), Qt::CaseInsensitive)) { at = clip->start; break; }
                    }
                    sources.push_back({cues, at});
                }
                const core::LaidCues r = core::loadCues(a.project, sources, replace);
                m_workspace->edit(r.project, tx(with ? "step.add" : "step.subs.load"));
                if (first) setTab(Tab::Subs);
                m_timeline->fitAll();
                m_hint->flash(files > 1 ? tx("subs.loaded.files").arg(r.cues).arg(files) : r.tracks > 1 ? tx("subs.loaded.tracks").arg(r.cues).arg(r.tracks) : tx("subs.loaded").arg(r.cues), 5000);
            });
        };
        if (!core::hasCues(m_workspace->project())) return put(false, true);
        m_subsQuestion = new Question(this, tx(good.size() > 1 ? "subs.ask.many" : "subs.ask").arg(count), tx("subs.ask.text"),
                                      {{tx("cancel"), {}}, {tx("subs.ask.over"), [put](bool) { put(false, true); }}, {tx("subs.ask.replace"), [put](bool) { put(true, true); }}});
        if (with) m_subsQuestion->onCancel = [put] { put(false, false); };        // видео добавляется и без субтитров
        m_subsQuestion->ask();
    });
}

void MainWindow::saveSubs() {
    const auto cues = core::cuesToSave(m_workspace->project());
    const core::Grid grid(m_workspace->project());
    if (core::writeCues(cues, core::CueFormat::Srt, grid).empty()) { m_messages->show(core::MessageKind::Info, tx("subs.nothing")); return; }
    const QString video = firstVideo(), name = video.isEmpty() ? tx("subs.name") : QFileInfo(video).completeBaseName();
    auto [file, vtt] = pickSubsSave(subsFolder() + QLatin1Char('/') + name + QStringLiteral(".srt"));
    if (file.isEmpty()) return;
    // Вид — как выбрали в списке; другое расширение заменяется
    const QString ext = vtt ? QStringLiteral(".vtt") : QStringLiteral(".srt");
    for (const char *x : {".srt", ".vtt", ".ass", ".ssa", ".txt"}) if (file.endsWith(QLatin1String(x), Qt::CaseInsensitive)) { file.chop(4); break; }
    file += ext;
    m_settings.set(QStringLiteral("subsFolder"), QFileInfo(file).path());
    auto failed = std::make_shared<core::Error>(core::Error::None);
    report::background(this, [failed, cues, grid, vtt, to = file.toStdWString()] { *failed = core::writeFile(to, core::writeCues(cues, vtt ? core::CueFormat::Vtt : core::CueFormat::Srt, grid)); },
                       [this, failed, file] { if (*failed == core::Error::None) m_hint->flash(tx("subs.saved"), 3000); else m_messages->show(core::MessageKind::Error, tx("subs.save.failed"), reasonText(*failed, file)); });
}
