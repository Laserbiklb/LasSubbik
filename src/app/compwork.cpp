// Окно программы и составные клипы: свернуть, открыть на своей вкладке, распаковать, переименовать.
#include "compound.h"
#include "mainwindow.h"

void MainWindow::makeCompounds() {
    m_timeline->onCompound = [this](TimelinePanel::Comp what, const core::Id &clip) {
        const auto c = m_workspace->project().get<core::Clip>(clip);
        if (!c) return;
        if (what == TimelinePanel::Comp::Open) openCompound(c->media, clip);
        else if (what == TimelinePanel::Comp::Unpack) unpackCompounds({clip});
        else renameCompound(c->media);
    };
    m_timeline->tabs()->onOpen = [this](const core::Id &id) { openCompound(id); };
    m_timeline->tabs()->onClose = [this](const core::Id &id) { closeCompound(id); };
    m_pro->onCompound = [this](const core::Id &clip) { if (const auto c = m_workspace->project().get<core::Clip>(clip)) openCompound(c->media, clip); };
}

void MainWindow::foldPicked() {
    if (m_timeline->picked().empty() || m_voice->refuse()) return;
    core::Compounded r = core::compound(m_workspace->project(), m_timeline->picked(), tx("comp.name").toStdString());
    if (!r.clip) return;
    if (!m_workspace->edit(std::move(r.project), tx("step.comp"))) return;
    m_timeline->setPicked({r.clip});
    if (r.rides) m_messages->show(core::MessageKind::Info, tx("comp.rides"), tx("comp.rides.text"));
    if (!r.parted.empty()) m_messages->show(core::MessageKind::Info, tx("comp.parted").arg(QString::fromStdString(r.parted[0].first), QString::fromStdString(r.parted[0].second)), tx("comp.parted.text"));
}

void MainWindow::unpackCompounds(const std::vector<core::Id> &clips) {
    if (m_voice->refuse()) return;
    core::Project p = m_workspace->project();
    core::Picked pieces;
    bool any = false, lost = false, plain = false;
    for (const core::Id &id : clips) {
        const auto c = p.get<core::Clip>(id);
        if (!c || !core::isCompound(p, *c)) continue;
        core::Unpacked u = core::unpack(p, id);
        using R = core::Unpacked::Result;
        if (u.result == R::Fast || u.result == R::Slow) { m_messages->show(core::MessageKind::Info, tx("comp.stuck"), tx(u.result == R::Fast ? "comp.stuck.fast" : "comp.stuck.slow")); return; }
        if (u.result != R::Done) continue;
        any = true;
        lost = lost || u.lost;
        plain = plain || u.plain;
        pieces.insert(u.pieces.begin(), u.pieces.end());
        p = std::move(u.project);
    }
    if (!any || !m_workspace->edit(std::move(p), tx("step.comp.unpack"))) return;
    m_timeline->setPicked(pieces);
    if (plain) m_messages->show(core::MessageKind::Info, tx("comp.lost.look"), tx("comp.lost.look.text"));
    if (lost) m_messages->show(core::MessageKind::Info, tx("comp.lost"));
}

void MainWindow::renameCompound(const core::Id &media) {
    const auto m = m_workspace->project().get<core::Media>(media);
    if (!m || m_voice->refuse()) return;
    auto *w = new NameDialog(this, tx("comp.rename"), tx("comp.rename.field"));
    w->setAttribute(Qt::WA_DeleteOnClose);
    w->field()->setMaxLength(40);
    w->field()->setText(QString::fromStdString(m->name));
    w->onName = [this, media](const QString &name) { core::Project p = m_workspace->project(); if (core::renameCompound(p, media, name.toStdString())) m_workspace->edit(std::move(p), tx("step.comp.name")); };
    m_nameDialog = w;
    w->ask();
    w->field()->selectAll();
}

// id пусто — весь ролик. from — с какого клипа открывают: курсор встаёт на тот же кадр внутри
void MainWindow::openCompound(const core::Id &id, const core::Id &from) {
    if (m_workspace->at() == id || m_voice->refuse()) return;
    if (id && !m_workspace->whole().get<core::Media>(id)) return;
    if (m_player->playing()) m_player->pause();
    std::int64_t place = -1;
    if (from) {
        const auto c = m_workspace->project().get<core::Clip>(from);
        const std::int64_t t = m_player->cursor();
        if (c && t >= c->start && t < c->start + c->length) place = core::insideFile(*c, t);
    }
    m_compPlaces[m_workspace->at()] = {m_player->cursor(), m_timeline->aim()};
    if (id && std::find(m_compTabs.begin(), m_compTabs.end(), id) == m_compTabs.end()) m_compTabs.push_back(id);
    m_workspace->openAt(id);                                    // вид сменился: таймлайн и просмотр уже показывают его
    if (const auto i = m_compPlaces.find(id); i != m_compPlaces.end()) {
        if (place < 0) place = i->second.first;
        m_timeline->setView(i->second.second);
    }
    m_player->go(std::max<std::int64_t>(0, place), false);
    showCompounds();
}

void MainWindow::closeCompound(const core::Id &id) {
    if (m_workspace->at() == id) {
        openCompound({});
        if (m_workspace->at()) return;                          // идёт запись
    }
    std::erase(m_compTabs, id);
    m_compPlaces.erase(id);
    showCompounds();
}

// Вкладки — по проекту: распаковали, удалили или отменили — её больше нет
void MainWindow::showCompounds() {
    const core::Project &all = m_workspace->whole();
    std::erase_if(m_compTabs, [&](const core::Id &id) { return !all.get<core::Media>(id); });
    std::vector<CompTabs::Tab> tabs;
    if (!m_compTabs.empty()) {
        tabs.push_back({{}, tx("comp.all")});
        for (const core::Id &id : m_compTabs) tabs.push_back({id, QString::fromStdString(all.get<core::Media>(id)->name)});
    } else m_compPlaces.clear();
    m_timeline->setTabs(std::move(tabs), m_workspace->at());
    showHint();
}
