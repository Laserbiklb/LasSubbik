// «Отделить голос от музыки» в окне: кнопка на вкладке «Звук», меню видео, ход, вставка готового. Правила — core/splitting, файлы — sound/separate.
#include "dialog.h"
#include "files.h"
#include "log.h"
#include "mainwindow.h"
#include "splitter.h"
#include <QDir>
#include <QStandardPaths>

namespace {
QString took(qint64 ms) {
    const qint64 s = qMax<qint64>(1, qRound64(double(ms) / 1000));
    return s < 60 ? tx("render.took.s").arg(s) : s < 3600 ? tx("render.took.m").arg(s / 60).arg(s % 60) : tx("render.took.h").arg(s / 3600).arg(s / 60 % 60);
}
bool there(const std::string &path) { std::error_code ec; return core::fs::exists(core::realPath(path), ec); }
}  // namespace

struct MainWindow::Splitting {
    core::Id project, at;
    std::vector<core::SplitJob> jobs;
    std::vector<sound::Separated> got;
    VoiceMade made;
    bool track = false;                            // вся дорожка: итог со счётом
    int skipped = 0;
    core::fs::path data;                           // папка данных, когда начали: проект могли сохранить в другое место
    QString trouble;
    neuro::Trouble::Kind kind = neuro::Trouble::Failed;
    std::shared_ptr<void> hold;
    qint64 began = 0;
};

void MainWindow::makeSplit() {
    m_splitBench = std::make_shared<neuro::Bench>();
    splitter = [this]() -> VoiceTool {
        return [bench = m_splitBench, model = m_library->file(m_library->find("bandit-v2"), "bandit_v2_speech.onnx")](std::int64_t length, const sound::SplitRead &read, const sound::SplitWrite &write, const std::function<void(double)> &progress, std::stop_token stop, VoiceMade &made) {
            hear::SplitIo io;
            io.read = read;
            io.write = write;
            io.progress = progress;
            const neuro::SplitDone r = neuro::splitVoice(*bench, model, length, std::move(io), stop, made.fellBack);
            made.gpu = made.gpu || r.how.gpu;
            made.fellBack = made.fellBack || r.how.fellBack;
            made.cpu = made.cpu || !r.how.gpu;
            return !r.stopped;
        };
    };
    m_sound->onSplit = [this](const std::vector<core::Id> &clips, bool track) { splitSounds(clips, track); };
    m_timeline->onSplit = [this](const core::Id &clip) { splitSounds({clip}, false); };
}

void MainWindow::splitSounds(const std::vector<core::Id> &clips, bool track) {
    if (!m_editing || m_voice->refuse()) return;
    if (m_splitting.lock()) return void(m_messages->show(core::MessageKind::Info, tx("split.busy")));
    const core::Project &p = m_workspace->project();
    const bool many = track || clips.size() > 1;
    if (!many) {
        const auto c = clips.empty() ? nullptr : p.get<core::Clip>(clips[0]);
        const auto m = c ? p.get<core::Media>(c->media) : nullptr;
        if (!m || core::canSplit(p, c->id) != core::SplitCan::Yes) return;
        if (!there(m->path)) return void(m_messages->show(core::MessageKind::Error, tx("split.gone")));
        if (!core::splitOf(c->edits) && m_player->edits()->state(*c, *m) == sound::EditStore::State::Working) return void(m_messages->show(core::MessageKind::Info, tx("split.wait")));
    } else if (std::none_of(clips.begin(), clips.end(), [&](const core::Id &id) { const auto c = p.get<core::Clip>(id); return c && core::canSplit(p, id) == core::SplitCan::Yes && !core::splitOf(c->edits); }))
        return void(m_messages->show(core::MessageKind::Info, tx("split.nothing")));
    m_player->pause();
    m_library->need(tx("split.need"), tx("split.need.note"), {m_library->find("bandit-v2")}, {tx("sound.split"), [this, clips, many, id = m_workspace->session().opened()] { if (m_workspace->session().opened() == id) startSplit(clips, many); }});
}

// Модель на месте. Пока она скачивалась, проект мог измениться: смотрится заново
void MainWindow::startSplit(const std::vector<core::Id> &clips, bool many) {
    if (!m_editing || m_splitting.lock()) return;
    core::Session &s = m_workspace->session();
    if (s.saving()) { m_workspace->whenIdle([this, clips, many, id = s.opened()] { if (m_workspace->session().opened() == id) startSplit(clips, many); }); return; }
    auto l = std::make_shared<Splitting>();
    const core::Project &p = m_workspace->project();
    l->project = s.opened();
    l->at = m_workspace->at();
    l->track = many;
    for (const core::Id &id : clips) {
        const auto c = p.get<core::Clip>(id);
        const auto m = c ? p.get<core::Media>(c->media) : nullptr;
        // Несколько сразу: составные, пропавшие и уже разделённые пропускаются
        auto job = m && there(m->path) && !(many && core::splitOf(c->edits)) ? core::splitJob(p, id) : std::nullopt;
        if (job) l->jobs.push_back(std::move(*job)); else ++l->skipped;
    }
    if (l->jobs.empty()) return void(m_messages->show(core::MessageKind::Info, tx("split.nothing")));
    l->data = s.dataFolder();
    l->hold = s.holdData();
    m_splitting = l;
    m_player->pause();
    TaskSpec t;
    t.lane = core::TaskLane::Gpu;
    t.kind = "split";
    t.text = {tx("split.task"), tx("split.task.note"), tx("split.task.stop"), tx("split.task.stop.text"), tx("split.task.busy"), tx("split.task.busy.text"), tx("sound.split")};
    const auto part_ = std::make_shared<std::atomic<double>>(0);
    auto *tick = new QTimer(this);
    connect(tick, &QTimer::timeout, this, [this, tick, part_, w = std::weak_ptr<Splitting>(l)] { if (w.expired() || !m_splitting.lock()) { m_sound->setSplitting(-1); return tick->deleteLater(); } m_sound->setSplitting(*part_); });
    tick->start(200);
    t.work = [l, part_, tool = splitter(), saved = !s.file().empty()](TaskControl &c) {
        l->began = core::nowMs();
        double all = 0, done = 0;
        for (const core::SplitJob &j : l->jobs) all += double(j.part.to - j.part.from);
        try {
            for (const core::SplitJob &j : l->jobs) {
                const double part = double(j.part.to - j.part.from);
                l->got.push_back(sound::separate(j, l->data / "audio" / "separated", [&](std::int64_t length, const sound::SplitRead &read, const sound::SplitWrite &write, const std::function<void(double)> &say) { return tool(length, read, write, say, c.stop(), l->made); },
                                                 c.stop(), [&](double v) { *part_ = (done + v * part) / all; c.part(*part_); }, [&] { if (saved) core::markDataFolder(l->data, l->project); }));
                done += part;
                if (l->got.back().result != sound::Baked::Done) break;
            }
        } catch (const neuro::Trouble &e) { l->trouble = QString::fromUtf8(e.what()); l->kind = e.kind; }
        catch (const std::exception &e) { l->trouble = QString::fromUtf8(e.what()); }
        l->began = core::nowMs() - l->began;
    };
    t.done = [this, l](bool stopped) {
        l->hold.reset();
        m_splitting.reset();
        m_sound->setSplitting(-1);
        if (stopped || !(m_workspace->session().opened() == l->project)) return;
        m_voice->later([this, l] { if (m_workspace->session().opened() == l->project) splitDone(*l); });
    };
    m_tasks->start(std::move(t));
}

void MainWindow::splitDone(Splitting &l) {
    using K = core::MessageKind;
    const bool whole = l.trouble.isEmpty() && l.got.size() == l.jobs.size() && l.got.back().result == sound::Baked::Done;
    // Успевшие клипы ставятся, а о сбое — после
    std::size_t ready = 0;
    while (ready < l.got.size() && l.got[ready].result == sound::Baked::Done) ++ready;
    std::function<void()> trouble;
    if (!whole) {
        const sound::Baked why = l.got.empty() || !l.trouble.isEmpty() ? sound::Baked::Failed : l.got.back().result;
        if (why == sound::Baked::Stopped) return;
        core::warn("split.failed", {{"why", int(why)}});
        const bool memory = l.kind == neuro::Trouble::Memory;
        const QString text = why == sound::Baked::NoSource ? tx("split.gone") : why == sound::Baked::NoSpace ? tx("one.nospace") : l.trouble.isEmpty() ? QString() : l.kind == neuro::Trouble::NoHelper ? tx("subs.fail.helper") : memory ? tx("split.memory") : QString();
        trouble = [this, text, ready, all = l.jobs.size(), began = l.began] { tell(K::Error, tx("split.failed"), (ready ? tx("made.some").arg(ready).arg(all) + QStringLiteral(" ") : QString()) + text, {}, false, false, began); };
        if (!ready) return trouble();
    }
    if (l.made.fellBack) core::warn("split.card");
    // Проект сохранили в другое место: готовое — туда же
    if (const core::fs::path now = m_workspace->session().dataFolder(); now != l.data) {
        std::error_code ec;
        core::fs::create_directories(now / "audio" / "separated", ec);
        for (const sound::Separated &x : l.got) if (x.result == sound::Baked::Done) for (const std::string &f : {x.files.voice, x.files.back}) {
            const core::fs::path name = core::fromUtf8(f.substr(core::splitFolder().size())), to = now / "audio" / "separated" / name;
            if (core::fs::exists(to, ec)) continue;
            core::fs::create_hard_link(l.data / "audio" / "separated" / name, to, ec);
            if (ec) core::fs::copy_file(l.data / "audio" / "separated" / name, to, ec);
        }
    }
    core::Project p = viewAt(l.at);
    core::Id track;
    int placed = 0;
    QStringList saved;
    for (std::size_t i = 0; i < ready; ++i) {
        if (core::placeSplit(p, l.jobs[i], l.got[i].files, track, tx("split.track").toStdString())) { ++placed; continue; }
        // Уборка папки данных их стёрла бы: переносим к исходному видео
        const sound::MovedOut out = sound::moveOut(l.got[i].files, core::realPath(l.jobs[i].media.path), core::fs::path(QDir::toNativeSeparators(QStandardPaths::writableLocation(QStandardPaths::MoviesLocation)).toStdWString()), tx("split.name.voice").toStdString(), tx("split.name.back").toStdString());
        for (const core::fs::path &f : {out.voice, out.back}) saved << (f.empty() ? tx("split.lost") : QDir::toNativeSeparators(QString::fromStdWString(f.wstring())));
    }
    if (placed && !editAt(l.at, std::move(p), tx("sound.split"))) return;
    if (trouble) trouble();
    else if (placed) {
        const QString how = tx(l.made.gpu && l.made.cpu ? "split.on.both" : l.made.gpu ? "split.on.gpu" : "split.on.cpu"), time = took(l.began);
        QString text = l.track ? tx("split.done.many").arg(placed) + (l.skipped ? QStringLiteral(" ") + tx("split.done.skipped").arg(l.skipped) : QString()) : tx("split.done.text");
        tell(K::Done, tx("split.done").arg(how, time), text, {}, false, false, l.began);
    }
    if (!saved.isEmpty()) {
        m_splitQuestion = new Question(this, tx("split.changed.title"), tx("split.changed").arg(saved.join(QStringLiteral("\n"))), {{tx("ok"), [](bool) {}}});
        m_splitQuestion->ask();
    }
}
