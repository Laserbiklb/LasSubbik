// «Автосубтитры»: проверки, скачивание моделей, ход, вставка готового. Правила — в core/autosubs, счёт — в neuro/dictation.
#include "dictation.h"
#include "files.h"
#include "lsub.h"
#include "mainwindow.h"
#include "voiceover.h"

namespace {
QString ending(int n, const char *one, const char *few, const char *many) { const int a = n % 10, b = n % 100; return tx(a == 1 && b != 11 ? one : a >= 2 && a <= 4 && (b < 12 || b > 14) ? few : many).arg(n); }
QString clock(std::int64_t t) { const auto s = (t + core::kFlicks / 2) / core::kFlicks; return QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0')); }
// Папка данных во время работы может переехать: проект сохранили
struct Folder { std::mutex lock; core::fs::path path; bool saved = false; core::Id id; };
}  // namespace

struct MainWindow::Listening {
    core::Id project, at;                          // какой проект и что было открыто на таймлайне
    std::vector<core::HeardClip> clips;
    bool ranged = false;
    neuro::Heard got;
    Folder folder;
    std::shared_ptr<void> hold;                    // пока идёт, прежняя папка данных не стирается
    qint64 began = 0;
};

void MainWindow::makeAutosubs() {
    m_bench = std::make_shared<neuro::Bench>();
    ears = [this] { return neuro::realEars(m_library->file(m_library->find("qwen3-asr"), ""), m_library->file(m_library->find("aligner-ultra"), "")); };
    if (auto *b = m_left->page(Tab::Subs)->findChild<QAbstractButton *>(QStringLiteral("auto"))) {
        b->setToolTip(tx("subs.auto.tip"));
        connect(b, &QAbstractButton::clicked, this, [this] { autosubs(); });
    }
    connect(m_workspace, &Workspace::saved, this, [this] {
        const auto l = m_listening.lock();
        if (!l || !(l->project == m_workspace->session().id())) return;
        std::lock_guard g(l->folder.lock);
        l->folder.path = m_workspace->session().dataFolder();
        l->folder.saved = !m_workspace->session().file().empty();
    });
}

void MainWindow::autosubs() {
    if (!m_editing || m_voice->refuse()) return;
    if (m_listening.lock()) return void(m_messages->show(core::MessageKind::Info, tx("subs.auto.busy")));
    const core::Project &p = m_workspace->project();
    const auto range = core::rangeOf(p);
    const core::ToHear heard = core::toHear(p, range);
    if (heard.clips.empty()) return void(m_messages->show(core::MessageKind::Info, tx(heard.backwards ? "subs.auto.backwards" : range ? "subs.auto.none.range" : "subs.auto.none")));
    m_player->pause();
    // Диск может отвечать долго: есть ли файлы, узнаётся в стороне
    auto any = std::make_shared<bool>(false);
    report::background(this, [any, clips = heard.clips] {
        std::error_code ec;
        std::set<std::string> seen;
        for (const core::HeardClip &c : clips) if (seen.insert(c.media.path).second && core::fs::exists(core::realPath(c.media.path), ec)) { *any = true; return; }
    }, [this, any, id = m_workspace->session().id()] {
        if (!(m_workspace->session().id() == id)) return;
        if (!*any) return void(m_messages->show(core::MessageKind::Error, tx("subs.auto.lost")));
        m_library->need(tx("subs.need"), tx("subs.need.note"), {m_library->find("qwen3-asr"), m_library->find("aligner-ultra")}, {tx("subs.auto.run"), [this] { listen(); }});
    });
}

// Модели на месте. Пока они скачивались, проект мог измениться: что распознавать, смотрится заново
void MainWindow::listen() {
    if (!m_editing || m_listening.lock()) return;
    core::Session &s = m_workspace->session();
    if (s.saving()) { m_workspace->whenIdle([this, id = s.id()] { if (m_workspace->session().id() == id) listen(); }); return; }      // папка данных как раз может переезжать
    auto l = std::make_shared<Listening>();
    const auto range = core::rangeOf(m_workspace->project());
    l->clips = core::toHear(m_workspace->project(), range).clips;
    if (l->clips.empty()) return void(m_messages->show(core::MessageKind::Info, tx(range ? "subs.auto.none.range" : "subs.auto.none")));
    m_player->pause();
    l->project = l->folder.id = s.id();
    l->at = m_workspace->at();
    l->ranged = range.has_value();
    l->folder.path = s.readOnly() ? core::fs::path() : s.dataFolder();
    l->folder.saved = !s.file().empty();
    l->hold = s.holdData();
    m_listening = l;
    TaskSpec t;
    t.lane = core::TaskLane::Gpu;
    t.kind = "speech";
    t.text = {tx("subs.task"), tx("subs.task.note"), tx("subs.task.stop"), tx("subs.task.stop.text"), tx("subs.task.busy"), tx("subs.task.busy.text"), tx("subs.auto")};
    t.work = [l, bench = m_bench, hear = ears()](TaskControl &c) {
        l->began = core::nowMs();
        neuro::Keep keep;
        keep.folder = [l] { std::lock_guard g(l->folder.lock); return l->folder.path; };
        keep.ready = [l] {
            std::lock_guard g(l->folder.lock);
            std::error_code ec;
            if (core::fs::is_directory(l->folder.path, ec)) return;
            core::fs::create_directories(l->folder.path, ec);
            if (l->folder.saved) core::markDataFolder(l->folder.path, l->folder.id);
        };
        l->got = neuro::dictate(*bench, hear, l->clips, keep, c.stop(), [&](const neuro::Hearing &h) {
            using D = neuro::Hearing;
            c.part(h.part);
            c.doing(h.doing == D::Reading ? tx("subs.do.read") : h.doing == D::LoadText ? tx("subs.do.load") : h.doing == D::LoadTimes ? tx("subs.do.load.times") : tx(h.doing == D::Text ? "subs.do.text" : "subs.do.times").arg(h.now).arg(h.of));
        });
        l->began = core::nowMs() - l->began;       // дальше — сколько заняло
    };
    t.done = [this, l](bool stopped) {
        l->hold.reset();
        m_listening.reset();
        if (!(m_workspace->session().id() == l->project)) return;
        m_voice->later([this, l, stopped] { if (m_workspace->session().id() == l->project) heard(*l, stopped); });
    };
    m_tasks->start(std::move(t));
}

void MainWindow::heard(const Listening &l, bool stopped) {
    using K = core::MessageKind;
    const neuro::Heard &h = l.got;
    if (!h.trouble.empty()) core::warn("speech.failed");
    if (h.fellBack) core::warn("speech.card");
    // Вставляется туда, где распознавали, даже если сейчас открыт другой составной клип
    const bool here = m_workspace->at() == l.at, gone = l.at && !m_workspace->whole().get<core::Media>(l.at);
    const core::Project now = here ? m_workspace->project() : gone ? core::Project() : core::viewOf(m_workspace->whole(), l.at);
    std::vector<core::HeardCue> cues;
    int moved = 0;
    for (std::size_t i = 0; i < l.clips.size(); ++i) {
        const core::HeardClip &c = l.clips[i];
        if (h.words[i].empty()) continue;
        if (gone || !core::unchanged(now, c)) { ++moved; continue; }
        for (core::HeardCue &x : core::cuesFrom(h.words[i], c.from, c.to)) cues.push_back(std::move(x));
    }
    core::PlacedCues placed = core::placeHeard(now, core::joined(std::move(cues)), tx("subs.auto").toStdString());
    const int n = placed.cues;
    if (n) {
        const QString title = tx("step.autosubs").arg(ending(n, "cue.one", "cue.few", "cue.many"));
        const bool done = here ? m_workspace->edit(std::move(placed.project), title) : m_workspace->editWhole(core::wholeOf(placed.project), title);
        if (!done) return;
    }
    const QString part = tx("subs.auto.part").arg(clock(h.done), clock(h.all)).arg(n);
    const MessageAction again{tx("subs.auto.again"), [this] { autosubs(); }, [this, id = l.project] { return m_editing && m_workspace->session().id() == id && !m_listening.lock(); }};
    if (!h.trouble.empty()) {
        const bool lost = h.kind == neuro::Trouble::NoHelper, memory = h.kind == neuro::Trouble::Memory;
        tell(K::Error, tx(lost ? "subs.fail.helper" : memory ? "subs.fail.memory" : "subs.fail"), h.done > 0 ? part : QString(), {again}, false, false, l.began);
    } else if (stopped) {
        tell(K::Info, tx("subs.auto.stopped"), part, {}, false, false, l.began);
    } else if (!h.speech || (!n && !moved)) {
        tell(K::Info, tx(l.ranged ? "subs.auto.silent.range" : "subs.auto.silent"), {}, {}, false, false, l.began);
    } else if (n) {
        const char *where = h.gpu && h.cpu ? "subs.done.both" : h.gpu ? "subs.done.gpu" : h.cpu ? "subs.done.cpu" : "subs.done.ready";
        const QString took = l.began < 60000 ? QString::number(qMax(1, qRound(double(l.began) / 1000))) + QStringLiteral(" ") + tx("unit.s") : clock(l.began * (core::kFlicks / 1000));
        tell(K::Done, tx("subs.auto.done").arg(ending(n, "cue.one", "cue.few", "cue.many")), h.gpu || h.cpu ? tx(where).arg(took) : tx(where), {}, false, false, l.began);
    }
    if (h.fellBack && !stopped) m_messages->show(K::Info, tx("subs.card.failed"));
    if (moved) m_messages->show(K::Info, tx(n ? "subs.auto.moved" : "subs.auto.moved.all"), {}, {again});
}
