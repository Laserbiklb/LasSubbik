// Окно программы: «Где звучит», «Чей голос», «Высота голоса» и стык мест.
#include "mainwindow.h"
#include "mixer.h"
#include "options.h"
#include "soundplace.h"
#include "voicewindow.h"
#include <QFileInfo>

namespace {
// Только эти клипы, остальное молчит: музыка мешала бы сравнивать голос
core::Project only(const core::Project &p, const std::vector<core::Id> &clips) {
    core::Project r = p;
    p.each<core::Clip>([&](const core::Clip &c) { if (std::find(clips.begin(), clips.end(), c.id) == clips.end()) r.erase<core::Clip>(c.id); });
    for (const core::Id &id : clips) if (const auto c = r.get<core::Clip>(id)) if (const auto t = r.get<core::Track>(c->track)) { core::Track n = *t; n.muted = false; n.solo = true; r.put(n); }
    return r;
}
}  // namespace

void MainWindow::makePlaces() {
    m_sound->onTry = [this](const core::Project &p, const core::SoundPick &pick) { tryPlace(p, pick); };
    m_sound->onTryEnd = [this] { tryEnd(); };
    m_sound->onHint = [this] { showHint(); };
    makeScene();
    connect(m_player, &Player::stateChanged, this, [this] { if (m_player->playing() && m_listen && m_listen->playing()) m_listen->stop(); });       // двух звуков разом не бывает
    m_sound->onTune = [this](const core::SoundPick &pick) { tuneVoice(pick); };
    m_sound->onHearJoint = [this](const core::Id &left) {
        const core::Project &p = m_workspace->project();
        const auto j = core::jointAt(p, left);
        if (!j) return;
        if (m_listen && m_listen->playing()) return m_listen->stop();      // второй щелчок останавливает
        if (m_player->playing()) m_player->pause();
        if (!m_listen) m_listen = new OneListen(this);
        m_listen->onEnd = {};
        const auto a = p.get<core::Clip>(j->left), b = p.get<core::Clip>(j->right);
        const std::int64_t half = j->length / 2 + core::kFlicks;       // и по секунде вокруг, иначе перемены не понять
        m_listen->play(only(p, {j->left, j->right}), m_player->edits(), std::max(a->start, j->at - half), std::min(b->start + b->length, j->at + half), std::pow(option(m_settings, "volume").toInt() / 100., 2));
    };
    m_timeline->onJoint = [this](const core::Id &left) {
        if (left) m_pick = {core::SoundPick::Joint, {}, left};
        else if (m_pick.what == core::SoundPick::Joint) m_pick = {core::SoundPick::Track, {}, m_soundTrack};
        else return;
        showSound();
    };
}

// Играет — слышно сразу в ролике; стоит — звучит фраза у курсора, до 3 секунд
void MainWindow::tryPlace(const core::Project &p, const core::SoundPick &pick) {
    m_trying = true;
    if (m_player->playing()) return m_player->showLive(p);
    std::vector<core::Id> clips = pick.what == core::SoundPick::Track ? core::soundsOn(p, pick.track) : pick.clips;
    const std::int64_t here = m_player->cursor();
    std::shared_ptr<const core::Clip> best;
    const auto away = [&](const core::Clip &c) { return here < c.start ? c.start - here : here >= c.start + c.length ? here - c.start - c.length + 1 : 0; };
    for (const core::Id &id : clips) if (const auto c = p.get<core::Clip>(id); c && (!best || away(*c) < away(*best))) best = c;
    if (!best) return;
    // Фраза, что под курсором или ближайшая после него; речи не нашли — просто с этого места
    std::int64_t from = away(*best) ? best->start : here;
    const std::int64_t end = best->start + best->length;
    const auto store = m_player->speech();
    for (const core::Span &s : core::spokenOn(p, best->track, 50, 400, [&](const core::Media &m, const core::Clip &c) { return store->find(m, c); })) {
        const std::int64_t a = s.from * sound::kSample, b = s.to * sound::kSample;
        if (b <= from || a >= end) continue;
        from = std::max(a, best->start);
        break;
    }
    from = std::max(best->start, std::min(from, end - core::kFlicks));
    if (!m_listen) m_listen = new OneListen(this);
    m_listen->onEnd = {};
    m_listen->play(core::alone(p, *best), m_player->edits(), from, std::min(end + core::kFlicks, from + 3 * core::kFlicks), std::pow(option(m_settings, "volume").toInt() / 100., 2));
}

void MainWindow::tryEnd() {
    if (!std::exchange(m_trying, false)) return;
    if (m_listen) m_listen->stop();
    if (m_player->playing()) m_player->showLive(m_workspace->project());
}

void MainWindow::tuneVoice(const core::SoundPick &pick) {
    const core::Project &p = m_workspace->project();
    core::VoiceUse now;
    QString place;
    if (pick.what == core::SoundPick::Clips) {
        const auto c = pick.clips.empty() ? nullptr : p.get<core::Clip>(pick.clips.front());
        const auto t = c ? p.get<core::Track>(c->track) : nullptr;
        if (!t) return;
        now = c->voice.kind == core::Whose::Auto ? core::voiceOf(*c, *t) : c->voice;
        const auto m = p.get<core::Media>(c->media);
        place = pick.clips.size() > 1 ? tx("voice.at.clips").arg(pick.clips.size()) : m ? tx("voice.at.clip").arg(QFileInfo(QString::fromStdString(m->path)).fileName()) : QString();
    } else if (const auto t = p.get<core::Track>(pick.track)) { now = t->voice; place = tx("fx.at.track").arg(QString::fromStdString(t->name)); }
    else return;
    if (now.kind == core::Whose::Auto) now.kind = core::Whose::Own;
    if (m_voiceWindow) m_voiceWindow->close();
    m_voicePick = pick;
    VoiceWindow::Links l{m_settings,
        [this](const core::VoiceUse &v) { core::Project q = m_workspace->project(); setVoice(q, m_voicePick, v); m_player->showLive(q); },
        [this](const core::VoiceUse &v) {
            core::Project q = m_workspace->project();
            setVoice(q, m_voicePick, v);
            if (m_voice->refuse() || !m_workspace->edit(std::move(q), tx("step.voice"))) showTune();
        },
        [this](const char *c) { m_commands.trigger(QString::fromLatin1(c)); },
        [this](const QString &title, const QString &text) { m_messages->show(core::MessageKind::Info, title, text); }};
    m_voiceWindow = new VoiceWindow(this, now, place, std::move(l));
    connect(m_voiceWindow, &Dialog::closed, this, [this] { m_player->showLive(m_workspace->project()); });
    m_voiceWindow->open();
}

void MainWindow::showTune() {
    if (!m_voiceWindow) return;
    const core::Project &p = m_workspace->project();
    const auto c = m_voicePick.what == core::SoundPick::Clips && !m_voicePick.clips.empty() ? p.get<core::Clip>(m_voicePick.clips.front()) : nullptr;
    const auto t = p.get<core::Track>(c ? c->track : m_voicePick.track);
    if (!t || t->locked) return void(m_voiceWindow->close());      // клип удалили или дорожку заперли
    core::VoiceUse v = c ? core::voiceOf(*c, *t) : t->voice;
    if (v.kind == core::Whose::Auto) v.kind = core::Whose::Own;
    m_voiceWindow->update(v);
}
