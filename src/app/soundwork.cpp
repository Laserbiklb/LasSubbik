// Окно программы и вкладка «Звук»: что выбрано, измерения, дорожки внутри файла.
#include "fit.h"
#include "mainwindow.h"
#include "reader.h"
#include <QDir>
#include <QFileDialog>
#include <QStandardPaths>

namespace {
QString language(const std::string &code) {
    static const std::map<std::string, const char *> all{{"rus", "lang.ru"}, {"eng", "lang.en"}, {"ukr", "lang.uk"}, {"deu", "lang.de"}, {"ger", "lang.de"}, {"fra", "lang.fr"}, {"fre", "lang.fr"}, {"spa", "lang.es"}, {"ita", "lang.it"},
        {"jpn", "lang.ja"}, {"kor", "lang.ko"}, {"zho", "lang.zh"}, {"chi", "lang.zh"}, {"por", "lang.pt"}, {"pol", "lang.pl"}, {"tur", "lang.tr"}};
    if (const auto i = all.find(code); i != all.end()) return tx(i->second);
    return code == "und" ? QString() : QString::fromStdString(code);
}
}  // namespace

void MainWindow::makeSound() {
    m_sound = new SoundTab(*m_left, *m_right, m_settings, this);
    m_sound->refuse = [this] { return m_voice->refuse(); };
    m_sound->onEdit = [this](core::Project p, const QString &title, const QString &merge) { if (!m_workspace->edit(std::move(p), title, merge)) showSound(); };
    m_sound->onLive = [this](const core::Project &p) { m_player->showLive(p); };
    m_sound->say = [this](const QString &title, const QString &text) { m_messages->show(core::MessageKind::Info, title, text); };
    m_sound->onPick = [this](const core::SoundPick &p) {
        m_pick = p;
        if (p.what == core::SoundPick::Track) m_soundTrack = p.track;
        showSound();
    };
    m_sound->speechIn = [this](const core::Media &m, int stream) { return m_player->speech()->share(m, stream); };
    connect(m_player, &Player::speechFound, m_sound, [this] { m_sound->refresh(); showHint(); });
    makePlaces();
    m_sound->onFit = [this](const std::vector<core::Id> &c) { fitClips(c); };
    m_sound->onMeasure = [this] { measureFilm(); };
    m_sound->onOpenFx = [this](const core::Id &owner, int id) { openFx(owner, id); };
    pickMusic = [this] {
        QString folder = m_settings.value(QStringLiteral("musicFolder")).toString();
        if (folder.isEmpty() || !QDir(folder).exists()) folder = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
        const QStringList f = QFileDialog::getOpenFileNames(this, tx("sound.pick"), folder, fileimport::soundFilter());
        if (!f.isEmpty()) m_settings.set(QStringLiteral("musicFolder"), QFileInfo(f[0]).path());
        return f;
    };
    makePlugs();
    m_sound->onMusic = [this] { if (const QStringList f = pickMusic(); !f.isEmpty()) importFiles(f); };
    m_sound->onStreams = [this](const core::Media &m) {
        struct Got { QStringList names; int channels = 0; };
        auto got = std::make_shared<Got>();
        report::background(this, [got, m] {
            media::Reader r;
            r.open(core::realPath(m.path));                    // у звука картинки нет, но дорожки уже известны
            for (const media::AudioTrack &a : r.info().audio) {
                const QString lang = language(a.language), title = QString::fromStdString(a.title), what = !lang.isEmpty() ? lang : title;
                got->names << QString::number(got->names.size() + 1) + (what.isEmpty() ? QString() : QStringLiteral(", ") + what);
                got->channels = std::max(got->channels, a.channels);
            }
        }, [this, got, path = m.path] { m_sound->setStreams(path, got->names, got->channels); });
    };
    m_timeline->onPicked = [this] {
        const auto clips = core::soundsOf(m_workspace->project(), m_timeline->picked(), m_timeline->taken());
        if (!clips.empty()) {
            m_pick = {core::SoundPick::Clips, clips, {}};
            if (const auto c = m_workspace->project().get<core::Clip>(clips.front())) m_soundTrack = c->track;
        } else if (m_pick.what == core::SoundPick::Clips) m_pick = {core::SoundPick::Track, {}, m_soundTrack};
        showSound();
        showSubs();
        showDecor();
        showClean();
        showPro();
    };
    m_timeline->onOne = [this](const core::Id &clip, core::SoundEdit type, bool part) { openOne(clip, type, part); };
    m_timeline->heads()->onTouch = [this](const core::Id &id) {
        const auto t = m_workspace->project().get<core::Track>(id);
        if (!t || t->type != int(core::TrackType::Audio)) return;
        m_soundTrack = id;
        m_pick = {core::SoundPick::Track, {}, id};
        showSound();
    };
    // Остановили — это то же, что второе нажатие «Запомнить шум»
    connect(m_player, &Player::stateChanged, this, [this] {
        if (m_player->playing()) return;
        for (const auto &[key, w] : std::map(m_fx)) if (w && w->learning()) learnNoise(key.first, key.second, false);
    });
    m_timeline->onHeard = [this](const sound::Heard &h, double seconds, bool playing) {
        m_sound->heard(h, seconds, playing);
        for (const sound::Squeeze &z : h.squeezes) if (FxWindow *w = fxWindow(z.owner, z.id)) w->squeeze(z.db);
    };
    showSound();
}

void MainWindow::showSound() {
    if (!m_sound) return;
    const core::Project &p = m_workspace->project();
    // Дорожку убрали — текущей становится основная; клипы удалили — видна их дорожка
    if (!p.get<core::Track>(m_soundTrack)) { const auto t = core::mainSound(p); m_soundTrack = t ? t->id : core::Id{}; }
    std::erase_if(m_pick.clips, [&](const core::Id &id) { return !p.get<core::Clip>(id); });
    using P = core::SoundPick;
    if ((m_pick.what == P::Clips && m_pick.clips.empty()) || (m_pick.what == P::Track && !p.get<core::Track>(m_pick.track)) || (m_pick.what == P::None && core::hasSounds(p))) m_pick = {P::Track, {}, m_soundTrack};
    if (m_pick.what == P::Joint && !core::jointAt(p, m_pick.track)) m_pick = {P::Track, {}, m_soundTrack};
    if (!core::hasSounds(p)) m_pick = {};
    if (m_measuredAt >= 0 && m_measuredAt != m_workspace->session().doc.state().id()) { m_measuredAt = -1; m_sound->setMeasured({}, -1, false); }    // звук мог измениться
    m_sound->show(p, m_pick);
    showHint();
    showFx();
    showTune();
    showScene();
}

// «Громкость −14»: видимая часть каждого клипа, с его каналами, скоростью и эффектами
void MainWindow::fitClips(const std::vector<core::Id> &clips) {
    struct Out { std::vector<std::pair<core::Clip, sound::Fitted>> all; };
    auto out = std::make_shared<Out>();
    TaskSpec s;
    s.kind = "fit";
    s.text = {tx("fit.task"), tx("fit.note"), tx("fit.stop"), tx("fit.stop.text"), tx("fit.busy"), tx("fit.busy.text"), {}};
    s.work = [out, clips, p = m_workspace->project(), edits = m_player->edits(), speech = m_player->speech()](TaskControl &c) {
        for (std::size_t i = 0; i < clips.size() && !c.stopped(); ++i) {
            const auto was = p.get<core::Clip>(clips[i]);
            const auto t = was ? p.get<core::Track>(was->track) : nullptr;
            if (!t || t->locked) continue;
            out->all.push_back({*was, sound::fitClip(p, clips[i], c.stop(), [&](double v) { c.part((double(i) + v) / double(clips.size())); }, {edits, speech})});
        }
    };
    s.done = [this, out, id = m_workspace->session().id()](bool stopped) {
        if (stopped || !(m_workspace->session().id() == id)) return;
        m_voice->later([this, out] {
            using R = sound::Fitted::Result;
            core::Project p = m_workspace->project();
            int changed = 0, silent = 0, broken = 0;
            QStringList quiet;
            for (const auto &[was, f] : out->all) {
                silent += f.result == R::Silent;
                broken += f.result == R::Broken;
                const auto now = p.get<core::Clip>(was.id);
                // Пока мерили, клип могли изменить: громкость ставится только тому же звуку
                if (f.result != R::Done || !now || now->media != was.media || now->in != was.in || now->length != was.length || !(now->sounds == was.sounds) || now->volume != was.volume) continue;
                core::Clip c = *now;
                c.volume = f.clip.volume;
                c.sounds = f.clip.sounds;
                p.put(c);
                ++changed;
                if (f.lufs <= sound::kGoal - 1) quiet << QString::number(qRound(f.lufs)).replace(u'-', u'−');
            }
            if (changed) m_workspace->edit(std::move(p), tx("step.loud"));
            if (broken) m_messages->show(core::MessageKind::Error, tx("measure.failed"));
            else if (!changed && silent) m_messages->show(core::MessageKind::Info, tx("fit.silent"), tx("fit.silent.text"));
            else if (!quiet.isEmpty()) m_messages->show(core::MessageKind::Info, tx("loud.quiet"), tx("fit.reached").arg(quiet.join(QStringLiteral(", "))));
            else if (changed) m_hint->flash(tx("loud.done"));
        });
    };
    m_tasks->start(std::move(s));
}

void MainWindow::measureFilm() {
    auto out = std::make_shared<sound::Measured>();
    const core::Project p = m_workspace->project();
    const auto range = core::rangeOf(p);
    const bool part = core::hasRange(p) && range;
    const std::int64_t from = part ? range->from : 0, to = part ? range->to : core::projectEnd(p), state = m_workspace->session().doc.state().id();
    TaskSpec s;
    s.kind = "measure";
    s.text = {tx("measure.task"), tx("measure.note"), tx("fit.stop"), tx("measure.stop.text"), tx("fit.busy"), tx("fit.busy.text"), {}};
    s.work = [out, p, from, to, edits = m_player->edits(), speech = m_player->speech()](TaskControl &c) { *out = sound::measure(p, from, to, c.stop(), [&](double v) { c.part(v); }, {edits, speech}); };
    s.done = [this, out, state, part](bool stopped) {
        if (stopped || out->stopped || m_workspace->session().doc.state().id() != state) return;
        if (out->broken) { m_messages->show(core::MessageKind::Error, tx("measure.failed")); return; }
        m_measuredAt = state;
        m_sound->setMeasured(out->lufs, out->truePeak, part);
        if (!out->without.empty()) { QStringList names; for (const auto &n : out->without) names << QString::fromStdString(n); m_messages->show(core::MessageKind::Info, tx("measure.without"), names.join(QStringLiteral(", "))); }
    };
    m_tasks->start(std::move(s));
}
