// «Кто говорит» в окне: нужна ли модель и пункт «Определить в готовых субтитрах». При распознавании — в autosubswork.
#include "compound.h"
#include "log.h"
#include "mainwindow.h"
#include "voiceover.h"
#include "whospeaks.h"

struct MainWindow::Naming {
    core::Id project, at;
    std::vector<core::HeardClip> clips;
    std::vector<core::ReadyCue> cues;
    neuro::VoiceAsk ask;
    neuro::WhoHeard got;
    std::shared_ptr<void> hold;                    // пока идёт, папка данных не стирается
    qint64 began = 0;
};

bool MainWindow::canName() const {
    if (!m_editing) return false;
    const core::Project &p = m_workspace->project();
    return !core::readyCues(p).empty() && !core::toHear(p, core::rangeOf(p)).clips.empty();
}

void MainWindow::nameVoices() {
    if (!m_editing || m_voice->refuse()) return;
    if (m_naming.lock()) return void(m_messages->show(core::MessageKind::Info, tx("who.busy")));
    if (!canName()) return;
    m_library->need(tx("who.need"), tx("who.need.note"), {m_library->find("community-1")}, {tx("who.run"), [this] { startNaming(); }});
}

// Модель на месте. Пока она скачивалась, проект мог измениться: смотрится заново
void MainWindow::startNaming() {
    if (!m_editing || m_naming.lock() || !canName()) return;
    core::Session &s = m_workspace->session();
    if (s.saving()) { m_workspace->whenIdle([this, id = s.opened()] { if (m_workspace->session().opened() == id) startNaming(); }); return; }
    auto l = std::make_shared<Naming>();
    const core::Project &p = m_workspace->project();
    l->project = s.opened();
    l->at = m_workspace->at();
    l->clips = core::toHear(p, core::rangeOf(p)).clips;
    l->cues = core::readyCues(p);
    l->ask = neuro::voicesToKnow(p);
    l->hold = s.holdData();
    m_naming = l;
    m_player->pause();
    TaskSpec t;
    t.lane = core::TaskLane::Gpu;
    t.kind = "voices";
    t.text = {tx("who.task"), tx("who.task.note"), tx("who.task.stop"), tx("who.task.stop.text"), tx("who.task.busy"), tx("who.task.busy.text"), tx("who.step")};
    t.work = [l, net = voices(), keep = keepOf(dataPlace())](TaskControl &c) {
        l->began = core::nowMs();
        l->got = neuro::hearVoices(net, l->clips, l->ask, keep, c.stop(), [&](double v) { c.part(v); });
        l->began = core::nowMs() - l->began;
    };
    t.done = [this, l](bool stopped) {
        l->hold.reset();
        m_naming.reset();
        if (stopped || l->got.stopped || !(m_workspace->session().opened() == l->project)) return;
        m_voice->later([this, l] { if (m_workspace->session().opened() == l->project) voicesNamed(*l); });
    };
    m_tasks->start(std::move(t));
}

void MainWindow::voicesNamed(const Naming &l) {
    using K = core::MessageKind;
    const neuro::WhoHeard &h = l.got;
    const MessageAction again{tx("who.again"), [this] { nameVoices(); }, [this, id = l.project] { return m_editing && m_workspace->session().opened() == id && !m_naming.lock() && canName(); }};
    if (!h.trouble.empty()) {
        core::warn("who.failed");
        const bool lost = h.kind == neuro::Trouble::NoHelper, memory = h.kind == neuro::Trouble::Memory;
        return tell(K::Error, tx(h.kind == neuro::Trouble::Lost ? "subs.auto.lost" : lost ? "subs.fail.helper" : memory ? "subs.fail.memory" : "who.failed"), {}, {again}, false, false, l.began);
    }
    if (h.fellBack) core::warn("who.card");
    core::Project p = viewAt(l.at);
    std::vector<core::Turn> turns;
    bool moved = false, any = false;
    for (std::size_t i = 0; i < l.clips.size(); ++i) {
        any = any || !h.turns[i].empty();
        if (core::unchanged(p, l.clips[i])) turns.insert(turns.end(), h.turns[i].begin(), h.turns[i].end());
        else moved = moved || !h.turns[i].empty();
    }
    if (!any) return tell(K::Info, tx(core::rangeOf(p) ? "subs.auto.silent.range" : "subs.auto.silent"), {}, {}, false, false, l.began);
    core::learnVoices(p, h.known);
    const core::GivenVoices n = core::giveVoices(p, l.cues, turns, h.prints);
    if (n.cues) {
        if (!editAt(l.at, std::move(p), tx("who.step")) && n.changed) return;       // всё уже стояло так же — шага нет, а итог сказать надо
        tell(K::Done, tx("who.done").arg(n.people).arg(n.cues), {}, {}, false, false, l.began);
    } else if (!moved) tell(K::Info, tx("who.none"), {}, {}, false, false, l.began);
    if (h.fellBack) m_messages->show(K::Info, tx("subs.card.failed"));
    if (moved) m_messages->show(K::Info, tx("who.moved"), {}, {again});
}
