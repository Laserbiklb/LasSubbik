// Окно программы и разовые эффекты: открыть, послушать, применить.
#include "levelgrip.h"
#include "mainwindow.h"
#include "options.h"
// Обе главы об одном и том же имени файла: правила — core, готовый звук — sound
#include "mixer.h"

void MainWindow::openOne(const core::Id &clip, core::SoundEdit type, bool part) {
    const core::Project &p = m_workspace->project();
    const auto c = p.get<core::Clip>(clip);
    const auto m = c ? p.get<core::Media>(c->media) : nullptr;
    if (!m || m_one || m_voice->refuse()) return;
    std::optional<core::Span> span;
    if (const auto &z = m_timeline->segment(); part && z.clip == clip) {
        const std::int64_t a = core::sampleOfTime(*c, z.from), b = core::sampleOfTime(*c, z.to);
        span = core::Span{std::min(a, b), std::max(a, b)};
    }
    const core::EditStep step = core::newEdit(*c, type, span);
    if (type == core::SoundEdit::FadeIn || type == core::SoundEdit::FadeOut) return applyOne(*c, *m, step);
    if (m_player->playing()) m_player->pause();
    m_one = new OneWindow(this, step, span.has_value());
    if (!m_listen) m_listen = new OneListen(this);
    m_listen->onEnd = [this] { if (m_one) m_one->setPlaying(false); };
    auto turn = std::make_shared<int>(0);          // чего ждём: прежний ответ уже не нужен
    auto stop = std::make_shared<std::stop_source>();
    m_one->onStop = [this, turn, stop] { ++*turn; stop->request_stop(); *stop = {}; m_listen->stop(); if (m_one) m_one->setBusy(-1); };
    m_one->onListen = [this, turn, stop, was = *c, media = *m](const core::EditStep &e) {
        const int now = ++*turn;
        auto made = std::make_shared<sound::EditMade>();
        auto ready = std::make_shared<std::atomic<double>>(0);
        // Полоска — только если готовится дольше 0,3 с
        auto *bar = new QTimer(m_one);
        bar->setInterval(300);
        connect(bar, &QTimer::timeout, m_one, [this, bar, ready, turn, now] { if (*turn != now) return bar->deleteLater(); bar->setInterval(60); if (m_one) m_one->setBusy(*ready); });
        bar->start();
        report::background(this, [made, ready, was, media, e, store = m_player->edits(), token = stop->get_token()] { *made = sound::makeEdit(media, was, e, *store, token, [ready](double v) { *ready = v; }); }, [this, made, was, media, turn, now, bar = QPointer<QTimer>(bar)] {
            if (bar) bar->deleteLater();
            if (*turn != now || !m_one) return;
            m_one->setBusy(-1);
            using R = sound::EditMade::Result;
            core::Clip k = was;
            if (made->result == R::Done) { if (const auto n = core::withEdit(was, was, made->step)) k = *n; }
            else if (made->result != R::Nothing && made->result != R::Silent) return sayOne(made->result, made->step.type);
            // Отрезок и по секунде вокруг, но не дальше самого клипа
            std::int64_t from = was.start, to = was.start + was.length;
            if (!made->step.whole) {
                const std::int64_t a = core::timeOfSample(was, made->step.from), b = core::timeOfSample(was, made->step.to);
                from = std::max(from, std::min(a, b) - core::kFlicks);
                to = std::min(to, std::max(a, b) + core::kFlicks);
            }
            m_listen->play(core::alone(m_workspace->project(), k), m_player->edits(), from, to, std::pow(option(m_settings, "volume").toInt() / 100., 2));
            m_one->setPlaying(true);
        });
    };
    m_one->onApply = [this, was = *c, media = *m](const core::EditStep &e) { applyOne(was, media, e); };
    // Самое громкое место нужно «Усилить» и «Нормализовать»
    if (type == core::SoundEdit::Amplify || type == core::SoundEdit::Normalize) {
        auto levels = std::make_shared<std::optional<core::EditLevels>>();
        report::background(this, [levels, was = *c, media = *m, step] { core::EditLevels l; if (sound::editLevels(media, was, step, l)) *levels = l; }, [levels, w = m_one] { if (w && *levels) w->setLevels(**levels); });
    }
    m_one->open();
}

void MainWindow::applyOne(const core::Clip &was, const core::Media &media, const core::EditStep &step) {
    auto made = std::make_shared<sound::EditMade>();
    TaskSpec s;
    s.kind = "one";
    const QString name = tx("step.one").arg(oneName(step.type));
    s.text = {name, tx("one.note"), tx("one.stop.ask"), tx("one.stop.text"), tx("one.busy"), tx("fit.busy.text"), {}};
    s.work = [made, was, media, step, store = m_player->edits()](TaskControl &c) { *made = sound::makeEdit(media, was, step, *store, c.stop(), [&c](double v) { c.part(v); }); };
    s.done = [this, made, was, name, at = m_workspace->at(), id = m_workspace->session().opened()](bool stopped) {
        if (stopped || !(m_workspace->session().opened() == id)) return;
        if (made->result != sound::EditMade::Result::Done) return sayOne(made->result, made->step.type);
        m_voice->later([this, made, was, name, at] {
            core::Project p = viewAt(at);
            const auto now = p.get<core::Clip>(was.id);
            const auto t = now ? p.get<core::Track>(now->track) : nullptr;
            const auto n = t && !t->locked ? core::withEdit(*now, was, made->step) : std::nullopt;
            if (!n) { m_messages->show(core::MessageKind::Info, tx("one.changed"), tx("one.changed.text")); return; }
            m_timeline->clearSegment();
            p.put(*n);
            editAt(at, std::move(p), name);
        });
    };
    m_tasks->start(std::move(s));
}

void MainWindow::sayOne(sound::EditMade::Result r, core::SoundEdit type) {
    using R = sound::EditMade::Result;
    const bool clicks = type == core::SoundEdit::Clicks;
    switch (r) {
    case R::Nothing: m_messages->show(core::MessageKind::Info, tx(clicks ? "one.noclicks" : "one.noclipping"), tx(clicks ? "one.noclicks.text" : "one.noclipping.text")); break;
    case R::Silent: m_messages->show(core::MessageKind::Info, tx("fit.silent"), tx("fit.silent.text")); break;
    case R::NoSource: m_messages->show(core::MessageKind::Error, tx("one.failed"), tx("import.gone")); break;
    case R::NoSpace: m_messages->show(core::MessageKind::Error, tx("one.failed"), tx("one.nospace")); break;
    case R::Failed: m_messages->show(core::MessageKind::Error, tx("one.failed")); break;
    default: break;
    }
}
