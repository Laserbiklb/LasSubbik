// Окно программы и «Подогнать под сцену»: послушать кусок видео, отделить голос от музыки, измерить и примерить на озвучку.
#include "fit.h"
#include "log.h"
#include "mainwindow.h"
#include "scene.h"
#include "scenefind.h"
#include "scenewindow.h"
#include "splitter.h"
#include <QFileInfo>

struct MainWindow::Fitting {
    core::SoundPick pick;
    std::vector<core::Id> own;                     // чью громкость и комнату меряем: клипы, а у дорожки — первый, где есть речь
    core::SceneSource source;
    std::stop_source stop;
    bool busy = false, again = false, fresh = true, closed = false;        // fresh — другой кусок видео: слушать заново
    bool model = false, live = false, apply = false;               // apply — «Применить» нажали, пока отрезок ещё меряется
    std::shared_ptr<std::atomic<double>> part = std::make_shared<std::atomic<double>>(-1);
    // Дальше — для работы в стороне, одна за раз
    std::vector<float> all, voice;                 // что видно в окне: весь звук и только голос
    bool split = false;                            // голос отделён
    std::vector<std::shared_ptr<const sound::SceneEar>> ears;
    std::vector<sound::SceneMatch> next;
    double over = 99;                              // голос громче остального, дБ
    bool lost = false;                             // звук видео не прочитался
    // Намеренное; меняет только окно
    std::vector<sound::SceneMatch> got;
};

namespace {
std::vector<float> soundOf(const core::Project &p, std::int64_t from, std::int64_t to, const std::shared_ptr<const sound::EditStore> &edits, std::stop_token stop) {
    std::vector<float> s;
    sound::mixdown(p, from / sound::kSample, to / sound::kSample, [&](const float *x, int n) { s.insert(s.end(), x, x + n * 2); }, stop, {}, {edits, nullptr});
    return s;
}
// Место в озвучке, где говорят: первые 12 секунд с речью
std::vector<float> ownVoice(const core::Project &p, const core::Id &id, const std::shared_ptr<const sound::EditStore> &edits, std::stop_token stop) {
    const auto c = p.get<core::Clip>(id);
    if (!c) return {};
    const core::Project one = core::hearOwn(p, id);
    std::vector<float> s;
    for (std::int64_t at = c->start; at < c->start + std::min(c->length, 120 * core::kFlicks) && !stop.stop_requested(); at += 12 * core::kFlicks) {
        s = soundOf(one, at, std::min(c->start + c->length, at + 12 * core::kFlicks), edits, stop);
        if (sound::hearVoice(s).speech) break;
    }
    return s;
}
QString roomText(core::RoomWord w) {
    static const char *const all[] = {"scene.room.none", "scene.room.small", "scene.room.room", "scene.room.hall", "scene.room.large", "scene.room.vast"};
    return tx(all[int(w)]);
}
}  // namespace

void MainWindow::makeScene() {
    m_sound->onScene = [this](const core::SoundPick &pick) { fitScene(pick); };
    connect(m_player, &Player::stateChanged, this, [this] {
        if (!m_sceneWindow || !m_fitting) return;
        m_sceneWindow->setPlaying(m_player->playing());
        if (!m_player->playing() && std::exchange(m_fitting->live, false)) m_player->showLive(m_workspace->project(), m_player->cursor());
    });
    connect(m_player, &Player::moved, this, [this] {
        if (!m_sceneWindow || !m_fitting || !m_fitting->live || !m_player->playing() || m_fitting->pick.what == core::SoundPick::Track) return;
        std::int64_t last = 0;                                 // озвучка кончилась — слушать больше нечего
        for (const core::Id &id : m_fitting->own) if (const auto c = m_workspace->project().get<core::Clip>(id)) last = std::max(last, c->start + c->length);
        if (last && m_player->place() >= last) QTimer::singleShot(0, this, [this] { if (m_player->playing()) m_player->pause(); });
    });
}

core::Project MainWindow::withScene(core::Project p, const Fitting &f) const {
    const auto use = [&](std::size_t i) {
        core::SceneSound s = f.got[std::min(i, f.got.size() - 1)].sound;
        s.name = f.source.name;
        s.from = m_sceneWindow ? m_sceneWindow->from() : 0;
        s.to = m_sceneWindow ? m_sceneWindow->to() : 0;
        return core::PlaceUse{core::Place::Scene, 100, 15, 30, std::make_shared<const core::SceneSound>(std::move(s))};
    };
    if (f.got.empty()) return p;
    if (f.pick.what == core::SoundPick::Track) { if (const auto t = p.get<core::Track>(f.pick.track)) { core::Track n = *t; n.place = use(0); p.put(n); } }
    else for (std::size_t i = 0; i < f.own.size(); ++i) core::changeClips(p, {f.own[i]}, [&](core::Clip &c) { c.place = use(i); });
    return p;
}

void MainWindow::fitScene(const core::SoundPick &pick) {
    const core::Project &p = m_workspace->project();
    auto f = std::make_shared<Fitting>();
    f->pick = pick;
    f->own = pick.what == core::SoundPick::Track ? core::soundsOn(p, pick.track) : pick.clips;
    if (f->own.empty() || m_voice->refuse()) return;
    // Уже подгоняли — тот же кусок видео
    const auto c = p.get<core::Clip>(f->own.front());
    const auto t = p.get<core::Track>(c->track);
    const auto was = pick.what == core::SoundPick::Track ? t->place.scene : c->place.scene;
    auto source = was ? core::sceneOf(p, *was) : std::nullopt;
    const bool same = source.has_value();
    if (!source) source = core::sceneAt(p, f->own, m_player->cursor());
    if (!source) return void(m_messages->show(core::MessageKind::Info, tx("scene.none"), tx("scene.none.text")));
    f->source = *source;
    if (pick.what == core::SoundPick::Track) f->own.resize(1);
    if (m_sceneWindow) m_sceneWindow->close();
    m_fitting = f;
    QString what = QString::fromStdString(t->name);
    if (pick.what == core::SoundPick::Clips) { if (const auto m = p.get<core::Media>(c->media)) what = pick.clips.size() > 1 ? tx("voice.at.clips").arg(pick.clips.size()) : QFileInfo(QString::fromStdString(m->path)).fileName(); }
    m_sceneWindow = new SceneWindow(this, what);
    SceneWindow &w = *m_sceneWindow;
    w.setSource(QString::fromStdString(f->source.name), f->source.from, f->source.to);
    if (same) w.setSpan(was->from, was->to); else takeScene();
    w.onSpan = [this] { stepScene(); };
    w.onHere = [this] {
        const auto s = m_fitting ? core::sceneAt(m_workspace->project(), m_fitting->own, m_player->place()) : std::nullopt;
        if (!s) return;
        m_fitting->source = *s;
        m_fitting->fresh = true;
        m_sceneWindow->setSource(QString::fromStdString(s->name), s->from, s->to);
        takeScene();
        stepScene();
    };
    w.onNeed = [this] {
        m_library->need(tx("split.need"), tx("scene.need"), {m_library->find("bandit-v2")}, {tx("scene.title"), [this] { if (m_fitting) { m_fitting->fresh = true; stepScene(); } }});
    };
    w.onPlay = [this] {
        if (!m_fitting) return;
        if (m_player->playing()) return m_player->pause();
        // Курсор не на озвучке — с её начала
        const core::Project &q = m_workspace->project();
        const std::int64_t at = m_player->cursor();
        bool on = false;
        for (const core::Id &id : m_fitting->own) if (const auto k = q.get<core::Clip>(id)) on = on || (at >= k->start && at < k->start + k->length);
        if (const auto k = q.get<core::Clip>(m_fitting->own.front()); !on && k) m_player->go(k->start, false);
        m_fitting->live = true;
        hearFitting();
        m_player->toggle(false);
    };
    w.onHow = [this] { if (m_fitting && m_fitting->live) hearFitting(); };
    w.onCommand = [this](const char *k) { m_commands.trigger(QString::fromLatin1(k)); };
    w.onApply = [this] {
        const auto now = m_fitting;
        if (now && now->busy) { now->apply = true; return; }
        if (!now || now->got.empty() || m_voice->refuse()) return;
        core::Project q = withScene(m_workspace->project(), *now);
        m_sceneWindow->close();
        m_workspace->edit(std::move(q), tx("step.place"));
    };
    w.onClosed = [this, f] {
        f->closed = true;
        f->stop.request_stop();
        if (m_fitting == f) m_fitting.reset();
        if (std::exchange(f->live, false)) { if (m_player->playing()) m_player->pause(); m_player->showLive(m_workspace->project(), m_player->cursor()); }
    };
    // Ход отделения голоса: оно бывает дольше всего остального
    auto *tick = new QTimer(&w);
    connect(tick, &QTimer::timeout, &w, [this, f] { if (const double v = *f->part; f->busy && v >= 0 && m_sceneWindow) m_sceneWindow->setResult(SceneWindow::Say::Working, tx("scene.splitting").arg(qRound(v * 100))); });
    tick->start(200);
    // Модель докачалась — отделяем голос и меряем заново
    connect(m_library, &Library::changed, &w, [this] {
        if (m_sceneWindow && m_fitting && !m_fitting->model && m_library->item(m_library->find("bandit-v2")).state == Library::State::Ready) { m_fitting->fresh = true; stepScene(); }
    });
    w.openAt_(m_right->mapTo(this, QPoint(0, 6)));
    stepScene();
}

// Отрезок — фраза у курсора, а речи там ещё не искали — 3 секунды вокруг него
void MainWindow::takeScene() {
    const Fitting &f = *m_fitting;
    const core::Project &p = m_workspace->project();
    const std::int64_t here = std::clamp(m_player->place(), f.source.from, f.source.to);
    std::int64_t a = here - core::kSceneUsual / 2, b = here + core::kSceneUsual / 2;
    if (const auto c = p.get<core::Clip>(f.source.clip)) {
        const auto store = m_player->speech();
        for (const core::Span &s : core::spokenOn(p, c->track, 50, 400, [&](const core::Media &m, const core::Clip &k) { return store->find(m, k); })) {
            const std::int64_t from = std::max(s.from * sound::kSample, f.source.from), to = std::min(s.to * sound::kSample, f.source.to);
            if (to <= here || to - from < core::kFlicks) continue;
            a = from;
            b = std::min(to, from + 6 * core::kFlicks);
            break;
        }
    }
    const std::int64_t wide = std::min(b - a, f.source.to - f.source.from);
    a = std::clamp(a, f.source.from, f.source.to - wide);
    m_sceneWindow->setSpan(a, a + wide);
}

void MainWindow::stepScene() {
    const auto f = m_fitting;
    if (!f || !m_sceneWindow) return;
    if (f->busy) { f->again = true; if (f->fresh) f->stop.request_stop(); return; }
    f->busy = true;
    f->again = false;
    f->stop = {};
    *f->part = -1;
    const bool fresh = std::exchange(f->fresh, false);
    f->model = m_library->item(m_library->find("bandit-v2")).state == Library::State::Ready;
    if (fresh) m_sceneWindow->setResult(SceneWindow::Say::Working, tx("scene.listening"));
    const std::int64_t from = m_sceneWindow->from() - f->source.from, to = m_sceneWindow->to() - f->source.from;
    report::background(this, [f, fresh, from, to, p = m_workspace->project(), edits = m_player->edits(), tool = f->model ? splitter() : VoiceTool(), token = f->stop.get_token()] {
        try {
            if (fresh) {
                f->split = false;
                f->voice.clear();
                f->all = soundOf(core::hearScene(p, f->source.clip), f->source.from, f->source.to, edits, token);
                f->lost = f->all.empty() || std::all_of(f->all.begin(), f->all.end(), [](float v) { return v == 0; });
                if (tool && !f->lost && !token.stop_requested()) {
                    *f->part = 0;
                    const std::int64_t n = std::int64_t(f->all.size() / 2);
                    VoiceMade made;
                    const bool done = tool(n, [&](std::int64_t at, float *out, int count) { std::copy_n(f->all.data() + at * 2, std::size_t(count) * 2, out); return !token.stop_requested(); },
                                           [&](const float *v, int count) { f->voice.insert(f->voice.end(), v, v + count * 2); return !token.stop_requested(); }, [&](double v) { *f->part = v; }, token, made);
                    f->split = done && f->voice.size() == f->all.size();
                }
            }
        } catch (const std::exception &e) { core::warn("scene.split", {{"network", dynamic_cast<const neuro::Trouble *>(&e) != nullptr}}); f->split = false; }        // не вышло отделить — меряем как есть
        *f->part = -1;
        if (f->ears.empty() && !token.stop_requested()) {
            std::vector<std::shared_ptr<const sound::SceneEar>> all;
            for (const core::Id &id : f->own) all.push_back(std::make_shared<const sound::SceneEar>(ownVoice(p, id, edits, token), token));
            if (!token.stop_requested()) f->ears = std::move(all);
        }
        f->next.clear();
        if (token.stop_requested() || f->lost) return;
        const auto cut = [&](const std::vector<float> &s) {
            const auto a = std::size_t(std::clamp<std::int64_t>(from / sound::kSample, 0, std::int64_t(s.size() / 2))) * 2, b = std::size_t(std::clamp<std::int64_t>(to / sound::kSample, 0, std::int64_t(s.size() / 2))) * 2;
            return std::vector<float>(s.begin() + std::ptrdiff_t(a), s.begin() + std::ptrdiff_t(std::max(a, b)));
        };
        const std::vector<float> all = cut(f->all), voice = f->split ? cut(f->voice) : all;
        for (const auto &e : f->ears) f->next.push_back(e->match(voice, token));
        f->over = f->split ? sound::voiceOver(voice, all) : 99;
    }, [this, f, fresh] {
        f->busy = false;
        if (f->closed || m_fitting != f || !m_sceneWindow) return;
        if (fresh) {
            std::vector<float> peaks(320);
            const std::size_t n = f->all.size() / 2;
            float top = .05f;
            for (std::size_t i = 0; i < peaks.size(); ++i) for (std::size_t k = i * n / peaks.size(); k < (i + 1) * n / peaks.size(); ++k) { peaks[i] = std::max(peaks[i], std::abs(f->all[k * 2])); top = std::max(top, peaks[i]); }
            for (float &v : peaks) v /= top;
            m_sceneWindow->strip()->setPeaks(std::move(peaks));
        }
        if (f->again) return stepScene();
        f->got = std::move(f->next);
        const bool apply = std::exchange(f->apply, false);
        using W = SceneWindow::Say;
        const int model = m_library->find("bandit-v2");
        m_sceneWindow->setNeed(!f->split && m_library->item(model).state != Library::State::Ready, sizeText(m_library->models()[std::size_t(model)].size()));
        if (f->lost) return m_sceneWindow->setResult(W::Trouble, tx("scene.gone"));
        if (f->got.empty()) return;
        if (!f->got.front().scene) return m_sceneWindow->setResult(W::Trouble, tx("scene.quiet"));
        if (!f->got.front().own) return m_sceneWindow->setResult(W::Trouble, tx("scene.own"));
        // Кусков несколько и какой-то без речи — ему числа первого
        for (sound::SceneMatch &m : f->got) if (!m.own) m.sound = f->got.front().sound;
        const sound::SceneMatch &m = f->got.front();
        const int db = qRound(m.louder);
        const QString loud = std::abs(db) < 2 ? tx("scene.level.same") : tx(db < 0 ? "scene.level.lower" : "scene.level.higher").arg(std::abs(db));
        m_sceneWindow->setResult(W::Done, roomText(core::roomWord(m.sound)) + QStringLiteral(", ") + loud, f->over < 0);
        if (f->live && m_player->playing()) hearFitting();
        if (apply) m_sceneWindow->onApply();
    });
}

// Как прозвучит: «Было» или «Стало», с роликом или одна озвучка
void MainWindow::hearFitting() {
    if (!m_fitting || !m_sceneWindow) return;
    core::Project p = m_workspace->project();
    if (m_sceneWindow->after()) p = withScene(std::move(p), *m_fitting);
    if (!m_sceneWindow->withFilm()) p = core::hearOnly(p, m_fitting->pick.what == core::SoundPick::Track ? core::soundsOn(p, m_fitting->pick.track) : m_fitting->own);
    m_player->showLive(p);
}

// Проект изменился: клип озвучки или видео могли удалить, дорожку — запереть
void MainWindow::showScene() {
    if (!m_fitting || !m_sceneWindow) return;
    const core::Project &p = m_workspace->project();
    const auto alive = [&](const core::Id &id) { return bool(p.get<core::Clip>(id)); };
    const auto c = p.get<core::Clip>(m_fitting->own.front());
    const auto t = c ? p.get<core::Track>(c->track) : nullptr;
    if (!t || t->locked || !alive(m_fitting->source.clip) || !std::all_of(m_fitting->own.begin(), m_fitting->own.end(), alive)) m_sceneWindow->close();
}
