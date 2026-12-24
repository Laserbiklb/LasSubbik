// Окно программы и окна звуковых эффектов.
#include "fit.h"
#include "mainwindow.h"
#include <QFileInfo>

void MainWindow::openFx(const core::Id &owner, int id) {
    if (FxWindow *w = fxWindow(owner, id)) { w->raise(); w->activateWindow(); return; }
    const core::Project &p = m_workspace->project();
    core::SoundChain chain = core::chainOf(p, owner);
    const core::SoundEffect *e = core::soundOf(chain, id);
    if (!e || e->type == core::SoundFx::Plugin) return;
    QString place = tx("fx.at.output");
    if (const auto t = p.get<core::Track>(owner)) place = tx("fx.at.track").arg(QString::fromStdString(t->name));
    else if (const auto c = p.get<core::Clip>(owner)) if (const auto m = p.get<core::Media>(c->media)) place = tx("fx.at.clip").arg(QFileInfo(QString::fromStdString(m->path)).fileName());
    const auto with = [this, owner, id](const core::SoundEffect &now) {
        core::Project q = m_workspace->project();
        core::SoundChain x = core::chainOf(q, owner);
        if (core::SoundEffect *s = core::soundOf(x, id)) *s = now;
        return core::withChain(std::move(q), owner, std::move(x));
    };
    FxWindow::Links l{m_settings,
        [this, with](const core::SoundEffect &now) { m_player->showLive(with(now)); },
        [this, with, owner, id](const core::SoundEffect &now, bool toggled) {
            // Правки одного окна с промежутком меньше секунды — один шаг
            const double at = engine::nowMs();
            if (at - std::exchange(m_fxTurned, at) > 1000 || toggled) ++m_fxTurn;
            if (!m_workspace->edit(with(now), tx(toggled ? "step.fx.toggle" : "step.fx.set"), QStringLiteral("fx %1 %2 %3").arg(QString::fromStdString(owner.text())).arg(id).arg(m_fxTurn))) showFx();
        },
        [this](const char *c) { m_commands.trigger(QString::fromLatin1(c)); },
        [this] { return m_player->playing(); },
        [this, owner, id](bool on) { learnNoise(owner, id, on); },
        [this](const QString &title, const QString &text) { m_messages->show(core::MessageKind::Info, title, text); }};
    auto *w = new FxWindow(this, *e, place, std::move(l));
    m_fx[{owner, id}] = w;
    w->open();
}

void MainWindow::showFx() {
    const core::Project &p = m_workspace->project();
    for (auto i = m_fx.begin(); i != m_fx.end();) {
        FxWindow *w = i->second;
        if (!w) { i = m_fx.erase(i); continue; }
        core::SoundChain chain = core::chainOf(p, i->first.first);
        const core::SoundEffect *e = core::soundOf(chain, i->first.second);
        ++i;
        if (e && e->type == w->effect().type) w->update(*e); else w->close();      // эффект удалили или открыли другой проект
    }
}

void MainWindow::learnNoise(const core::Id &owner, int id, bool on) {
    FxWindow *w = fxWindow(owner, id);
    if (!w || on == w->learning()) return;
    if (on) {
        if (!m_player->playing()) { m_messages->show(core::MessageKind::Info, tx("fx.noise.paused")); return; }
        m_noiseFrom = m_player->place();
        w->setLearning(true);
        // Пока запоминается, слышен звук без этого эффекта
        core::Project q = m_workspace->project();
        core::SoundChain x = core::chainOf(q, owner);
        if (core::SoundEffect *s = core::soundOf(x, id)) s->on = false;
        m_player->showLive(core::withChain(std::move(q), owner, std::move(x)));
        return;
    }
    w->setLearning(false);
    m_player->showLive(m_workspace->project());
    const std::int64_t from = std::exchange(m_noiseFrom, -1), to = m_player->playing() ? m_player->place() : m_player->stopped();
    auto got = std::make_shared<std::shared_ptr<const core::NoiseProfile>>();
    report::background(this, [got, p = m_workspace->project(), owner, id, from, to, edits = m_player->edits(), speech = m_player->speech()] { if (from >= 0 && to > from) *got = sound::learnNoise(p, owner, id, from, to, {}, {edits, speech}); },
                       [this, got, owner, id, session = m_workspace->session().id()] {
        if (!(m_workspace->session().id() == session)) return;
        if (!*got) { m_messages->show(core::MessageKind::Info, tx("fx.noise.short"), tx("fx.noise.short.text")); return; }
        m_voice->later([this, got, owner, id] {
            core::Project q = m_workspace->project();
            core::SoundChain x = core::chainOf(q, owner);
            core::SoundEffect *s = core::soundOf(x, id);
            if (!s || s->type != core::SoundFx::Denoise) return;
            s->noise = *got;
            m_workspace->edit(core::withChain(std::move(q), owner, std::move(x)), tx("step.fx.noise"));
        });
    });
}
