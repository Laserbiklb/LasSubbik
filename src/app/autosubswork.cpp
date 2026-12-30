// «Автосубтитры»: проверки, скачивание моделей, ход, вставка готового. Правила — в core/autosubs, счёт — в neuro/dictation, сервисы в интернете — в neuro/online.
#include "files.h"
#include "keywindow.h"
#include "lsub.h"
#include "mainwindow.h"
#include "online.h"
#include "options.h"
#include "servicewire.h"
#include "voiceover.h"
#include "voices.h"
#include <QApplication>
#include <QTimer>

namespace {
QString ending(int n, const char *one, const char *few, const char *many) { const int a = n % 10, b = n % 100; return tx(a == 1 && b != 11 ? one : a >= 2 && a <= 4 && (b < 12 || b > 14) ? few : many).arg(n); }
QString clock(std::int64_t t) { const auto s = (t + core::kFlicks / 2) / core::kFlicks; return QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0')); }
const QString kGroq = QStringLiteral("groq"), kAssembly = QStringLiteral("assemblyai");
QString called(const QString &where) { return tx(where == kGroq ? "subs.groq" : "subs.assembly"); }
bool online(const QString &where) { return where == kGroq || where == kAssembly; }
QString madeOn(bool gpu, bool cpu) { return tx(gpu && cpu ? "subs.on.both" : gpu ? "subs.on.gpu" : "subs.on.cpu"); }
}  // namespace

// Папка данных во время работы может переехать: проект сохранили
struct MainWindow::Folder { std::mutex lock; core::fs::path path; bool saved = false; core::Id id, project; };       // id — открытый документ, project — номер в файле

std::shared_ptr<MainWindow::Folder> MainWindow::dataPlace() {
    const core::Session &s = m_workspace->session();
    auto f = m_folder.lock();                      // распознавание и «Кто говорит» могут идти сразу
    if (f && f->id == s.opened()) return f;
    f = std::make_shared<Folder>();
    f->id = s.opened();
    f->project = s.id();
    f->path = s.readOnly() ? core::fs::path() : s.dataFolder();
    f->saved = !s.file().empty();
    m_folder = f;
    return f;
}
neuro::Keep MainWindow::keepOf(const std::shared_ptr<Folder> &f) {
    return {[f] { std::lock_guard g(f->lock); return f->path; }, [f] {
        std::lock_guard g(f->lock);
        std::error_code ec;
        if (core::fs::is_directory(f->path, ec)) return;
        core::fs::create_directories(f->path, ec);
        if (f->saved) core::markDataFolder(f->path, f->project);
    }};
}

struct MainWindow::Listening {
    core::Id project, at;                          // какой проект и что было открыто на таймлайне
    std::vector<core::HeardClip> clips;
    bool ranged = false, who = false;              // who — отметить, кто говорит
    QString where;                                 // «here», «groq», «assemblyai»
    core::Id into;                                 // продолжение: дорожка, куда легло начало
    neuro::OnlineHeard got;                        // на этом компьютере заполнена только общая часть
    neuro::VoiceNet net;                           // говорящих определяет компьютер, если сервис их не отметил
    neuro::VoiceAsk ask;
    neuro::WhoHeard voices;
    std::shared_ptr<void> hold;                    // пока идёт, прежняя папка данных не стирается
    qint64 began = 0;
};

void MainWindow::makeAutosubs() {
    m_bench = std::make_shared<neuro::Bench>();
    ears = [this] { return neuro::realEars(m_library->file(m_library->find("qwen3-asr"), ""), m_library->file(m_library->find("aligner-ultra"), "")); };
    voices = [this] { return neuro::realVoices(m_bench, m_library->file(m_library->find("community-1"), "")); };
    wire = serviceWire();
    if (auto *b = m_left->page(Tab::Subs)->findChild<QAbstractButton *>(QStringLiteral("auto"))) {
        const auto tip = [this, b] { const QString w = asrWhere(); b->setToolTip(tx(w == kGroq ? "subs.auto.tip.groq" : w == kAssembly ? "subs.auto.tip.assembly" : "subs.auto.tip")); };
        tip();
        connect(&m_settings, &Settings::changed, b, [tip](const QString &key) { if (key.isEmpty() || key == QLatin1String("asrWhere")) tip(); });
        connect(b, &QAbstractButton::clicked, this, [this] { autosubs(); });
    }
    if (auto *b = m_left->page(Tab::Subs)->findChild<QAbstractButton *>(QStringLiteral("translate"))) connect(b, &QAbstractButton::clicked, this, [this] { translate(); });
    connect(m_workspace, &Workspace::saved, this, [this] {
        const auto f = m_folder.lock();
        if (!f || !(f->id == m_workspace->session().opened())) return;
        std::lock_guard g(f->lock);
        f->path = m_workspace->session().dataFolder();
        f->project = m_workspace->session().id();
        f->saved = !m_workspace->session().file().empty();
    });
}

QString MainWindow::asrWhere() const { const QString w = option(m_settings, "asrWhere").toString(); return online(w) ? w : QStringLiteral("here"); }

void MainWindow::askKey(const QString &service, std::function<void()> then) {
    auto *w = new KeyWindow(this, service, m_settings.secret(service));
    w->setAttribute(Qt::WA_DeleteOnClose);
    w->openUrl = [this](const QString &u) { if (openUrl) openUrl(u); };
    w->onKey = [this, w, service, then = std::move(then)](const QString &key) {
        if (key.isEmpty()) return false;
        if (!m_settings.setSecret(service, key)) { w->fail(tx("set.key.failed")); return false; }
        m_settings.set(QStringLiteral("asrWhere"), service);
        m_settings.saveSoon();
        if (then) QTimer::singleShot(0, this, then);
        return true;
    };
    m_keyWindow = w;
    w->ask();
}

void MainWindow::chooseAsr(const QString &where) {
    const auto said = [this, where] { m_messages->show(core::MessageKind::Info, tx(where == kGroq ? "subs.groq.set" : where == kAssembly ? "subs.assembly.set" : "subs.here.set")); };
    if (online(where) && m_settings.secret(where).isEmpty()) return askKey(where, said);
    m_settings.set(QStringLiteral("asrWhere"), where);
    said();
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
    auto any = std::make_shared<bool>(false), local = std::make_shared<bool>(optionOn(m_settings, "asrWho"));
    report::background(this, [any, local, service = asrWhere() == kAssembly, keep = keepOf(dataPlace()), clips = heard.clips] {
        if (*local && service) *local = neuro::needVoices(clips, keep);        // остальное сервис отметит сам
        std::error_code ec;
        std::set<std::string> seen;
        for (const core::HeardClip &c : clips) if (seen.insert(c.media.path).second && core::fs::exists(core::realPath(c.media.path), ec)) { *any = true; return; }
    }, [this, any, local, id = m_workspace->session().opened()] {
        if (!(m_workspace->session().opened() == id)) return;
        if (!*any) return void(m_messages->show(core::MessageKind::Error, tx("subs.auto.lost")));
        const QString where = asrWhere();
        if (online(where) && m_settings.secret(where).isEmpty()) return askKey(where, [this, where, local] { needModels(where, *local, [this, where] { listen(where); }); });
        needModels(where, *local, [this, where] { listen(where); });
    });
}

// Сервису модели не нужны, а чтобы уточнить время слов — только одна
void MainWindow::needModels(const QString &where, bool who, std::function<void()> run) {
    const bool words = !online(where) || optionOn(m_settings, "asrWords");
    m_skipWords = m_skipWho = false;
    if (!words && !who) return run();
    // Выбран сервис — ничего скачивать не просим: чего нет, без того и обойдёмся, а сказать скажем
    if (online(where)) return m_library->whenKnown([this, where, who, words, run = std::move(run)] {
        const auto lacks = [this](const char *id) { return m_library->item(m_library->find(id)).state != Library::State::Ready; };
        m_skipWords = words && lacks("aligner-ultra");
        m_skipWho = who && lacks("community-1");
        run();
        if (m_skipWho) m_messages->show(core::MessageKind::Info, tx("who.skipped"), tx("who.skipped.text").arg(called(where)), {{tx("who.skipped.get"), [this] { m_library->need(tx("who.need"), QString(), {m_library->find("community-1")}, {}); }, {}}});
        else if (m_skipWords) m_messages->show(core::MessageKind::Info, tx("words.skipped"), tx("words.skipped.text").arg(called(where)));
    });
    QList<int> which;
    if (!online(where)) which << m_library->find("qwen3-asr");
    if (words) which << m_library->find("aligner-ultra");
    if (who) which << m_library->find("community-1");
    m_library->need(tx(!online(where) || (words && who) ? "subs.need" : who ? "who.need" : "subs.need.words"), tx("subs.need.note"), which, {tx("subs.auto.run"), std::move(run)});
}

// Модели на месте. Пока они скачивались, проект мог измениться: что распознавать, смотрится заново.
// only — остаток после обрыва связи, into — куда легло начало
void MainWindow::listen(const QString &where, std::vector<core::HeardClip> only, const core::Id &into) {
    if (!m_editing || m_listening.lock()) return;
    core::Session &s = m_workspace->session();
    if (s.saving()) { m_workspace->whenIdle([this, id = s.opened(), where, only = std::move(only), into] { if (m_workspace->session().opened() == id) listen(where, only, into); }); return; }      // папка данных как раз может переезжать
    auto l = std::make_shared<Listening>();
    const auto range = core::rangeOf(m_workspace->project());
    l->clips = only.empty() ? core::toHear(m_workspace->project(), range).clips : std::move(only);
    if (l->clips.empty()) return void(m_messages->show(core::MessageKind::Info, tx(range ? "subs.auto.none.range" : "subs.auto.none")));
    m_player->pause();
    l->where = where;
    l->into = into;
    l->project = s.opened();
    l->at = m_workspace->at();
    l->ranged = range.has_value();
    l->who = optionOn(m_settings, "asrWho") && !(online(where) && m_skipWho);
    if (l->who) { l->net = voices(); l->ask = neuro::voicesToKnow(m_workspace->project()); }
    l->hold = s.holdData();
    m_listening = l;
    TaskSpec t;
    t.lane = online(where) ? core::TaskLane::Free : core::TaskLane::Gpu;       // сервис видеокарту не занимает
    t.kind = "speech";
    t.text = {tx("subs.task"), tx("subs.task.note"), tx("subs.task.stop"), tx("subs.task.stop.text"), tx("subs.task.busy"), tx("subs.task.busy.text"), tx("subs.auto")};
    neuro::Online way;
    way.service = where == kGroq ? hear::Service::Groq : hear::Service::Assembly;
    if (online(where)) way.key = m_settings.secret(where).toStdString();
    way.wire = wire;
    way.secondMs = serviceSecond;
    way.speakers = l->who;
    t.work = [l, way, keep = keepOf(dataPlace()), bench = m_bench, hear = ears(), exact = optionOn(m_settings, "asrWords") && !(online(where) && m_skipWords)](TaskControl &c) mutable {
        l->began = core::nowMs();
        const double most = l->who ? .85 : 1;      // дальше — кто говорит
        if (online(l->where)) {
            if (exact) { way.bench = bench.get(); way.ears = &hear; }
            const QString name = called(l->where);
            const bool pieces = l->where == kGroq;
            l->got = neuro::dictateOnline(way, l->clips, keep, c.stop(), [&](const neuro::OnlineHearing &h) {
                using D = neuro::OnlineHearing;
                c.part(h.part * most);
                QString s;
                switch (h.doing) {
                case D::Reading: s = tx("subs.do.read"); break;
                case D::Packing: s = tx("subs.do.pack"); break;
                case D::Sending: s = tx("subs.do.send").arg(name); break;
                case D::Limit: s = tx("subs.do.limit").arg(h.seconds); break;
                case D::Queued: s = tx("subs.do.queue").arg(name).arg(h.seconds); break;
                case D::Working: s = tx("subs.do.work").arg(name).arg(h.seconds); break;
                case D::LoadTimes: s = tx("subs.do.load.times"); break;
                case D::Refining: s = tx("subs.do.refine").arg(h.now).arg(h.of); break;
                }
                if (h.doing != D::Limit && h.doing != D::LoadTimes && h.doing != D::Refining && h.of > 1) s += tx(pieces ? "subs.do.piece" : "subs.do.clip").arg(h.now).arg(h.of);
                if (h.doing == D::Sending && h.bytes) s += tx("subs.do.size").arg(QLocale(QLocale::Russian).toString(double(h.bytes) / 1e6, 'f', 1));
                c.doing(s);
            });
        } else {
            static_cast<neuro::Heard &>(l->got) = neuro::dictate(*bench, hear, l->clips, keep, c.stop(), [&](const neuro::Hearing &h) {
                using D = neuro::Hearing;
                c.part(h.part * most);
                c.doing(h.doing == D::Reading ? tx("subs.do.read") : h.doing == D::LoadText ? tx("subs.do.load") : h.doing == D::LoadTimes ? tx("subs.do.load.times") : tx(h.doing == D::Text ? "subs.do.text" : "subs.do.times").arg(h.now).arg(h.of));
            });
        }
        const auto each = [&](const auto &f) { for (std::size_t i = 0; i < l->got.words.size(); ++i) f(l->got.words[i], i); };
        bool any = false, marked = false;
        each([&](const std::vector<core::HeardWord> &w, std::size_t) { for (const core::HeardWord &x : w) { any = true; marked = marked || x.who >= 0; } });
        // Метки сервиса годятся, только когда клип один: между клипами они не связаны
        if (l->who && any && !(marked && l->clips.size() == 1) && l->got.trouble.empty() && !c.stopped()) {
            c.doing(tx("who.task"));
            c.part(most);
            l->voices = neuro::hearVoices(l->net, l->clips, l->ask, keep, c.stop(), [&](double v) { c.part(most + (1 - most) * v); });
            each([&](std::vector<core::HeardWord> &w, std::size_t i) { core::giveTurns(w, l->voices.turns[i]); });
        }
        l->began = core::nowMs() - l->began;       // дальше — сколько заняло
    };
    // Остановить могут, пока задача ждёт видеокарту: тогда итог — пустой, но на все клипы
    l->got.words.resize(l->clips.size());
    for (const core::HeardClip &c : l->clips) l->got.all += c.to - c.from;
    t.done = [this, l](bool stopped) {
        l->hold.reset();
        m_listening.reset();
        if (!(m_workspace->session().opened() == l->project)) return;
        m_voice->later([this, l, stopped] { if (m_workspace->session().opened() == l->project) heard(*l, stopped); });
    };
    m_tasks->start(std::move(t));
}

void MainWindow::heard(const Listening &l, bool stopped) {
    using K = core::MessageKind;
    const neuro::OnlineHeard &h = l.got;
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
    cues = core::joined(std::move(cues));
    // Персонажи: кого узнали по прежним репликам — тот же, остальные — новые
    core::Project cast = now;
    std::map<int, core::Id> people;
    if (l.who) {
        std::vector<int> order;
        for (const core::HeardCue &x : cues) order.push_back(x.who);
        const neuro::WhoHeard &v = l.voices;
        if (!v.trouble.empty()) core::warn("who.failed");
        core::learnVoices(cast, v.known);
        people = core::castFor(cast, order, v.prints.empty() ? core::sameTimes(now, cues) : core::sameVoices(cast, v.prints), v.prints);
    }
    core::PlacedCues placed = core::placeHeard(cast, cues, tx("subs.auto").toStdString(), {}, l.into, people);
    const core::Id track = placed.track;
    const int n = placed.cues;
    if (n) {
        const QString title = tx("step.autosubs").arg(ending(n, "cue.one", "cue.few", "cue.many"));
        const bool done = here ? m_workspace->edit(std::move(placed.project), title) : m_workspace->editWhole(core::wholeOf(placed.project), title);
        if (!done) return;
    }
    const QString part = tx("subs.auto.part").arg(clock(h.done), clock(h.all)).arg(n);
    const MessageAction again{tx("subs.auto.again"), [this] { autosubs(); }, [this, id = l.project] { return m_editing && m_workspace->session().opened() == id && !m_listening.lock(); }};
    if (h.service) {
        failedOnline(l, n ? track : core::Id(), h.done > 0 ? part : QString());
    } else if (!h.trouble.empty()) {
        const bool lost = h.kind == neuro::Trouble::NoHelper, memory = h.kind == neuro::Trouble::Memory;
        tell(K::Error, h.kind == neuro::Trouble::Lost ? tx("subs.auto.lost") : tx(lost ? "subs.fail.helper" : memory ? "subs.fail.memory" : "subs.fail"), h.done > 0 ? part : QString(), {again}, false, false, l.began);
    } else if (stopped) {
        tell(K::Info, tx("subs.auto.stopped"), part, {}, false, false, l.began);
    } else if (!h.speech || (!n && !moved)) {
        tell(K::Info, tx(l.ranged ? "subs.auto.silent.range" : "subs.auto.silent"), {}, {}, false, false, l.began);
    } else if (n) {
        const QString took = l.began < 60000 ? QString::number(qMax(1, qRound(double(l.began) / 1000))) + QStringLiteral(" ") + tx("unit.s") : clock(l.began * (core::kFlicks / 1000));
        QString how = tx("subs.done.ready");
        if (online(l.where) && h.refined) how = h.asked ? tx("subs.done.exact").arg(called(l.where), madeOn(h.gpu, h.cpu), took) : tx("subs.done.times").arg(madeOn(h.gpu, h.cpu), took);
        else if (online(l.where) && h.asked) how = tx("subs.done.online").arg(called(l.where), took);
        else if (!online(l.where) && (h.gpu || h.cpu)) how = tx("subs.done").arg(madeOn(h.gpu, h.cpu), took);
        tell(K::Done, tx("subs.auto.done").arg(ending(n, "cue.one", "cue.few", "cue.many")), how, {}, false, false, l.began);
    }
    if (l.who && n && people.empty() && !stopped && h.trouble.empty()) m_messages->show(K::Info, tx("subs.who.failed"));
    if (h.fellBack && !stopped) m_messages->show(K::Info, tx("subs.card.failed"));
    if (moved) m_messages->show(K::Info, tx(n ? "subs.auto.moved" : "subs.auto.moved.all"), {}, {again});
}

// Сервис не справился. Готовое уже на таймлайне
void MainWindow::failedOnline(const Listening &l, const core::Id &track, const QString &part) {
    using T = hear::ServiceTrouble;
    const T &t = *l.got.service;
    const QString name = called(l.where), why = QString::fromUtf8(t.what()).simplified();
    core::warn("speech.online");
    if (t.kind == T::NoLink) {
        if (!part.isEmpty()) m_messages->show(core::MessageKind::Info, part);
        if (l.got.left.empty() || QApplication::activeModalWidget()) return void(tell(core::MessageKind::Error, tx("subs.lost.title").arg(name), {}, {}, false, false, l.began));
        auto go = [this, left = l.got.left, track, id = l.project, at = l.at](bool) {
            if (!(m_workspace->session().opened() == id) || !(m_workspace->at() == at)) return;
            needModels(QStringLiteral("here"), optionOn(m_settings, "asrWho"), [this, left, track, id, at] { if (m_workspace->session().opened() == id && m_workspace->at() == at) listen(QStringLiteral("here"), left, track); });
        };
        m_subsQuestion = new Question(this, tx("subs.lost.title").arg(name), tx(l.got.done > 0 ? "subs.lost.rest" : "subs.lost.all"), {{tx("cancel"), {}}, {tx("subs.lost.here"), std::move(go)}});
        m_subsQuestion->setAttribute(Qt::WA_DeleteOnClose);
        m_subsQuestion->ask();
        return;
    }
    QString title;
    QList<MessageAction> actions;
    switch (t.kind) {
    case T::Key: title = tx("subs.bad.key").arg(name); actions << MessageAction{tx(l.where == kGroq ? "set.key.groq" : "set.key.assembly"), [this, w = l.where] { askKey(w, {}); }, {}}; break;
    case T::Money: title = tx("subs.bad.money"); break;
    case T::Limit: title = tx("subs.bad.limit").arg(t.minutes); break;
    case T::Refused: title = t.code ? tx("subs.bad.code").arg(name).arg(t.code) + (why.isEmpty() ? QString() : QStringLiteral(": ") + why) : tx("subs.bad.tls").arg(name, why); break;
    case T::BadSound: title = tx("subs.bad.sound").arg(name); break;
    case T::NoJob: title = tx("subs.bad.job").arg(name, why); break;
    case T::BadJob: title = tx("subs.bad.speech").arg(name, why); break;
    default: title = tx("subs.bad.silent").arg(name); break;
    }
    tell(core::MessageKind::Error, title, part, actions, false, false, l.began);
}
