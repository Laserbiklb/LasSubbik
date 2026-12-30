// Окно программы: настройки куска или дорожки скопировать и вставить другим. Глава «Решения для 2.0.4».
#include "presets.h"
#include "captiondrag.h"
#include "mainwindow.h"

void MainWindow::putPreset(const std::vector<core::Id> &to, core::PresetKind kind, const core::Json &set) {
    if (m_voice->refuse()) return;
    core::Project p = m_workspace->project();
    if (kind == core::PresetKind::Text && core::styleFrom(set["style"]).bend) letters::dropMesh(p, core::Level::Cue, {to.begin(), to.end()});      // изгиб и сетка вместе не бывают
    if (core::usePreset(p, to, kind, set)) m_workspace->edit(std::move(p), tx("preset.paste")); else m_hint->flash(tx("preset.same"));
}

// from — чьи настройки брать (пусто — неоткуда: это вся дорожка), to — кому ставить
QList<MenuItem> MainWindow::presetItems(core::PresetKind kind, const core::Id &from, const std::vector<core::Id> &to) {
    MenuItem copy, paste;
    copy.text = tx("preset.copy");
    copy.run = [this, kind, from] { m_lookCopied.reset(); if (kind == core::PresetKind::Text || kind == core::PresetKind::Picture) copyLook(from); m_presetCopied = std::pair(kind, core::presetOf(m_workspace->project(), from)); m_hint->flash(tx("preset.copied")); };
    const bool here = m_presetCopied && m_presetCopied->first == kind;
    paste.text = tx(from ? "preset.paste" : "preset.lane");
    // Надпись и картинка: общее у них — обводки, тень, фон и эффекты, оно и переходит
    const auto dressy = [](core::PresetKind k) { return k == core::PresetKind::Text || k == core::PresetKind::Picture; };
    const bool look = !here && m_presetCopied && m_lookCopied && dressy(kind) && dressy(m_presetCopied->first);
    paste.enabled = (here || look) && !to.empty();
    if (!here && !look) paste.hint = tx(m_presetCopied ? "preset.paste.other" : "preset.paste.empty");
    if (look) paste.run = [this, to] { pasteLook({to.begin(), to.end()}); };
    else paste.run = [this, kind, to] { if (m_presetCopied) putPreset(to, kind, m_presetCopied->second); };
    return from ? QList<MenuItem>{copy, paste} : QList<MenuItem>{paste};
}

// У маски: форма остаётся своя или берётся вместе с настройками — спрашивает
void MainWindow::pasteMask(const std::vector<core::Id> &to) {
    if (!m_maskCopied || m_voice->refuse()) return;
    const auto put = [this, to, from = *m_maskCopied](bool shape) {
        core::Project p = m_workspace->project();
        bool any = false;
        for (const core::Id &id : to) any = core::dressMask(p, id, from, shape) || any;
        if (any) m_workspace->edit(std::move(p), tx("preset.paste")); else m_hint->flash(tx("preset.same"));
    };
    bool same = true;
    for (const core::Id &id : to) if (const auto m = m_workspace->project().get<core::Mask>(id)) same = same && core::sameShape(core::lookAt(*m, m_player->place()), *m_maskCopied);
    if (same) return put(false);
    auto *q = new Question(this, tx("mask.paste.ask"), tx("mask.paste.text"), {{tx("cancel"), {}}, {tx("mask.paste.shape"), [put](bool) { put(true); }}, {tx("mask.paste.only"), [put](bool) { put(false); }}});
    q->setAttribute(Qt::WA_DeleteOnClose);
    q->ask();
}
QList<MenuItem> MainWindow::maskPresets(const core::Id &from, const std::vector<core::Id> &to) {
    MenuItem copy, paste;
    copy.text = tx("preset.copy");
    copy.run = [this, from] { if (const auto m = m_workspace->project().get<core::Mask>(from)) { m_maskCopied = core::lookAt(*m, m_player->place()); m_hint->flash(tx("preset.copied")); } };
    paste.text = tx(from ? "preset.paste" : "preset.lane");
    paste.enabled = m_maskCopied && !to.empty();
    if (!m_maskCopied) paste.hint = tx("preset.paste.empty");
    paste.run = [this, to] { pasteMask(to); };
    return from ? QList<MenuItem>{copy, paste} : QList<MenuItem>{paste};
}

// Куску — и всем выделенным того же вида; дорожке звука — её настройки, остальным дорожкам — всё, что на них лежит
void MainWindow::linkPresets() {
    m_timeline->presets = [this](const core::Id &id) -> QList<MenuItem> {
        const core::Project &p = m_workspace->project();
        if (const auto t = p.get<core::Track>(id); t && t->type != int(core::TrackType::Audio)) {
            std::vector<core::Id> all;
            const auto take = [&](const auto &c) { if (c.track == id) all.push_back(c.id); };
            p.each<core::Cue>(take);
            p.each<core::Clip>(take);
            if (t->type == int(core::TrackType::Mask)) { p.each<core::Mask>(take); return all.empty() || t->locked ? QList<MenuItem>() : maskPresets({}, all); }
            const auto kind = all.empty() || t->locked ? std::nullopt : core::presetKind(p, all.front());
            return kind ? presetItems(*kind, {}, all) : QList<MenuItem>();
        }
        if (p.get<core::Mask>(id)) {
            std::vector<core::Id> to{id};
            if (m_timeline->picked().contains(id)) for (const core::Id &x : m_timeline->picked()) if (!(x == id) && p.get<core::Mask>(x)) to.push_back(x);
            return maskPresets(id, to);
        }
        const auto kind = core::presetKind(p, id);
        if (!kind) return {};
        std::vector<core::Id> to{id};
        if (m_timeline->picked().contains(id)) for (const core::Id &x : m_timeline->picked()) if (!(x == id) && core::presetKind(p, x) == kind) to.push_back(x);
        return presetItems(*kind, id, to);
    };
}
