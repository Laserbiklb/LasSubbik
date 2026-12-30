// Окно программы и окна звуковых эффектов.
#include "fit.h"
#include "mainwindow.h"
#include <QFileInfo>
#include <QJsonArray>

// Замок дорожки закрывает и эффекты её клипов; свои эффекты у дорожки остаются
bool MainWindow::fxShut(const core::Id &owner) const {
    const core::Project &p = m_workspace->project();
    const auto c = p.get<core::Clip>(owner);
    const auto t = c ? p.get<core::Track>(c->track) : nullptr;
    return t && t->locked;
}

void MainWindow::openFx(const core::Id &owner, int id) {
    if (fxShut(owner)) return void(m_messages->show(core::MessageKind::Info, tx("sound.locked.title"), tx("sound.locked")));
    if (FxWindow *w = fxWindow(owner, id)) { w->raise(); w->activateWindow(); return; }
    const core::Project &p = m_workspace->project();
    core::SoundChain chain = core::chainOf(p, owner);
    const core::SoundEffect *e = core::soundOf(chain, id);
    if (!e) return;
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
    connect(w, &Dialog::closed, this, [this] { m_player->showLive(m_workspace->project()); });       // закрыли, не отпустив ползунок
    w->open();
    if (e->type != core::SoundFx::Plugin) return;
    w->onMoved = [this, owner, id] { placePlug(owner, id, true); };
    w->onClosed = [this, owner, id] { m_player->transport().mixer().plugs().hide(owner, id); };
    placePlug(owner, id, false);
}

void MainWindow::placePlug(const core::Id &owner, int id, bool move) {
    FxWindow *w = fxWindow(owner, id);
    sound::Plugs &plugs = m_player->transport().mixer().plugs();
    const auto info = plugs.info(owner, id);
    if (!w || !info || info->state != sound::PlugState::Ready) return;         // загрузится — придёт plugState
    w->setDelay(info->delay / 48.);
    const QPoint at = w->under();
    core::Json place{core::Json::Object()};
    place.set("x", at.x());
    place.set("y", at.y());
    if (move) place.set("move", true);
    plugs.show(owner, id, w->effect().plugin->name, place);
}

void MainWindow::makePlugs() {
    using P = sound::PlugState;
    sound::Plugs &plugs = m_player->transport().mixer().plugs();
    const auto words = [](P s) { return s == P::Missing ? tx("plug.missing") : s == P::Failed ? tx("plug.failed") : s == P::Crashed ? tx("plug.crashed") : s == P::Slow ? tx("plug.slow") : s == P::Hung ? tx("plug.hung") : QString(); };
    m_sound->plugTrouble = [&plugs, words](const core::Id &owner, int id) { const auto i = plugs.info(owner, id); return i ? words(i->state) : QString(); };
    m_sound->onRetry = [&plugs](const core::Id &owner, int id) { plugs.retry(owner, id); };
    m_sound->pluginMenu = [this](const std::function<void(const core::PluginUse &)> &add) { return pluginMenu(add); };
    m_sound->onSearchPlugins = [this] { m_plugins->search(); };
    const auto nameOf = [this](const core::Id &owner, int id) {
        core::SoundChain c = core::chainOf(m_workspace->project(), owner);
        const core::SoundEffect *e = core::soundOf(c, id);
        return e && e->plugin ? QString::fromStdString(e->plugin->name) : QString();
    };
    connect(m_player, &Player::plugState, this, [this, nameOf](const core::Id &owner, int id, P s, const QString &) {
        if (s == P::Ready) placePlug(owner, id, false);
        else if (FxWindow *w = fxWindow(owner, id)) w->setDelay(-1);
        if (const QString name = nameOf(owner, id); !name.isEmpty()) {
            if (s == P::Crashed || s == P::Hung) m_messages->show(core::MessageKind::Error, tx("plug.crashed.title").arg(name), tx("plug.crashed.text"));
            else if (s == P::Slow) m_messages->show(core::MessageKind::Info, tx("plug.slow.title").arg(name), tx("plug.slow.text"));
        }
        m_sound->plugsChanged();
    });
    connect(m_player, &Player::plugLate, this, [this, nameOf](const core::Id &owner, int id) {
        const double now = engine::nowMs();
        if (now - m_lateSaid < 10000) return;
        m_lateSaid = now;
        m_messages->show(core::MessageKind::Info, tx("plug.late").arg(nameOf(owner, id)), tx("plug.late.text"));
    });
    connect(m_player, &Player::plugClosed, this, [this](const core::Id &owner, int id, bool byHand) { if (FxWindow *w = fxWindow(owner, id); w && byHand) w->close(); });
    connect(m_plugins, &PluginCatalog::finished, this, [this] { m_hint->flash(tx("plug.found").arg(m_plugins->list().effects().size())); });
}

QList<MenuItem> MainWindow::pluginMenu(const std::function<void(const core::PluginUse &)> &add) {
    if (!m_plugins->known() && !m_plugins->searching()) m_plugins->search();       // первый раз — сам
    QList<MenuItem> l;
    const auto gray = [&](const QString &text, const QString &hint = {}) { MenuItem m; m.text = text; m.enabled = false; m.hint = hint; l << m; };
    const auto item = [this, add](const core::PluginFound &f) {
        MenuItem m;
        m.text = QString::fromStdString(f.effect->name);
        m.run = [this, add, use = core::PluginUse{f.effect->cid, f.file->path, f.effect->name, f.effect->vendor, {}, {}}] {
            QJsonArray recent = m_settings.value(QStringLiteral("plugRecent")).toArray();
            const QString cid = QString::fromStdString(use.cid);
            for (qsizetype i = recent.size(); i-- > 0;) if (recent[i].toString() == cid) recent.removeAt(i);
            recent.prepend(cid);
            while (recent.size() > 8) recent.removeLast();
            m_settings.set(QStringLiteral("plugRecent"), recent);
            add(use);
        };
        return m;
    };
    const auto all = m_plugins->list().effects();
    if (m_plugins->searching()) gray(tx("plug.searching").arg(m_plugins->done()).arg(m_plugins->total()));
    else if (all.empty()) gray(tx("plug.none"));
    QList<MenuItem> recent;
    for (const QJsonValue &v : m_settings.value(QStringLiteral("plugRecent")).toArray()) for (const auto &f : all) if (f.effect->cid == v.toString().toStdString()) recent << item(f);
    if (!recent.isEmpty()) { gray(tx("plug.recent")); l << recent << MenuItem::separator(); }
    // Список уже по производителям и именам
    for (std::size_t i = 0; i < all.size();) {
        const std::string vendor = all[i].effect->vendor;
        QList<MenuItem> sub;
        for (; i < all.size() && all[i].effect->vendor == vendor; ++i) sub << item(all[i]);
        MenuItem m;
        m.text = vendor.empty() ? tx("plug.novendor") : QString::fromStdString(vendor);
        m.sub = [sub] { return sub; };
        l << m;
    }
    if (const auto bad = m_plugins->list().failed(); !bad.empty()) {
        QList<MenuItem> sub;
        for (const core::PluginFile *f : bad) {
            MenuItem m;
            m.text = QFileInfo(QString::fromStdString(f->path)).fileName();
            m.right = tx(f->why == "crash" ? "plug.why.crash" : f->why == "time" ? "plug.why.time" : f->why == "bits" ? "plug.why.bits" : "plug.why.module");
            m.enabled = false;
            sub << m;
        }
        MenuItem m;
        m.text = tx("plug.bad");
        m.sub = [sub] { return sub; };
        l << MenuItem::separator() << m;
    }
    return l;
}

void MainWindow::showFx() {
    const core::Project &p = m_workspace->project();
    for (auto i = m_fx.begin(); i != m_fx.end();) {
        FxWindow *w = i->second;
        if (!w) { i = m_fx.erase(i); continue; }
        core::SoundChain chain = core::chainOf(p, i->first.first);
        const core::SoundEffect *e = core::soundOf(chain, i->first.second);
        const core::Id owner = i->first.first;
        ++i;
        if (e && e->type == w->effect().type && !fxShut(owner)) w->update(*e); else w->close();      // эффект удалили или открыли другой проект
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
                       [this, got, owner, id, at = m_workspace->at(), session = m_workspace->session().opened()] {
        if (!(m_workspace->session().opened() == session)) return;
        if (!*got) { m_messages->show(core::MessageKind::Info, tx("fx.noise.short"), tx("fx.noise.short.text")); return; }
        m_voice->later([this, got, owner, id, at] {
            core::Project q = viewAt(at);
            core::SoundChain x = core::chainOf(q, owner);
            core::SoundEffect *s = core::soundOf(x, id);
            if (!s || s->type != core::SoundFx::Denoise) return;
            s->noise = *got;
            editAt(at, core::withChain(std::move(q), owner, std::move(x)), tx("step.fx.noise"));
        });
    });
}
