// Окно программы и «Улучшить голос»: послушать записи, примерить, почистить нейросетью и поставить.
#include "better.h"
#include "betterwindow.h"
#include "cleaner.h"
#include "compound.h"
#include "log.h"
#include "mainwindow.h"
#include "scenefind.h"
#include "separate.h"
#include <QFileInfo>
#include <QDir>
#include <QTemporaryDir>
#include <mutex>

namespace {
// Столько чистится для прослушивания, отсчёты. «Сильная» — одно своё окно: каждое считается долго
constexpr std::int64_t tryOf(core::Cleaner c) { return 48000 * (c == core::Cleaner::Strong ? 8 : 12); }
constexpr std::int64_t kSpareSound = 48000 * 10;               // запас с каждой стороны: край можно немного вытянуть
struct Net { const char *id, *file; };
constexpr Net kNets[] = {{"dpdfnet", "dpdfnet8_48khz_hr.onnx"}, {"mossformer2", "moss.onnx"}, {"voice-isolator", "isolator-2.onnx"}};
constexpr quint64 kCudaRoom = 2900ull << 20;                   // «Сильной» хватает видеокарты на 3 ГБ
const Net &netOf(core::Cleaner c) { return kNets[std::size_t(c)]; }
// Самый разговорчивый кусок записи с её правками: на нём подбирается громкость
std::vector<float> sampleOf(const core::Media &m, const core::Clip &c, core::Span at, std::stop_token stop) {
    const sound::EditRead read = sound::readEdits(m, c.edits, c.channels, c.stream, stop);
    if (!read) return {};
    sound::VoiceCheck check(at.from);
    std::vector<float> s(48000 * 2);
    for (std::int64_t p = at.from; p < at.to && !stop.stop_requested();) {
        const int n = int(std::min<std::int64_t>(48000, at.to - p));
        if (!read(p, s.data(), n)) return {};
        check.add(s.data(), n);
        p += n;
    }
    return check.sample();
}
bool wantsClean(const core::BetterUse &u) { return u.fix.noise || (u.fix.echo && u.cleaner == core::Cleaner::Light); }
std::int64_t fileLength(const core::Media &m) { return m.duration > 0 ? core::scaled(m.duration, 1, sound::kSample) : INT64_MAX / 4; }
bool sameClip(const core::Clip &a, const core::Clip &b) { return a.media == b.media && a.edits == b.edits && a.in == b.in && core::pieceEnd(a) == core::pieceEnd(b) && a.reversed == b.reversed && a.channels == b.channels && a.stream == b.stream && a.better == b.better; }
core::SplitJob cleanJob(const core::Clip &c, const core::Media &m, core::Span part) {
    core::SplitJob j;
    j.media = m;
    j.base = c.edits;
    j.channels = c.channels;
    j.stream = c.stream;
    const std::int64_t length = fileLength(m);
    j.part = {std::clamp<std::int64_t>(part.from, 0, length), std::clamp<std::int64_t>(part.to, 0, length)};
    return j;
}
}  // namespace

struct MainWindow::Bettering {
    core::SoundPick pick;
    struct One {
        core::Id id;
        core::Clip was, bare;                                  // каким был клип; он же без улучшения
        core::Media media;
        std::vector<float> sample;                             // самый разговорчивый кусок: на нём подбирается громкость
        struct Piece { core::Span at; std::string file; };
        std::vector<Piece> pieces;                             // уже почищено для прослушивания; соседние заходят друг на друга
        // Докуда подряд почищено, если идти от here
        std::int64_t cover(std::int64_t here, bool back) const {
            for (bool on = true; on;) {
                on = false;
                for (const Piece &p : pieces) if (p.at.from <= here && here <= p.at.to && (back ? p.at.from < here : p.at.to > here)) { here = back ? p.at.from : p.at.to; on = true; }
            }
            return here;
        }
        double more = 0;                                       // на столько больше поднять голос после чистки, дБ
        int amount = 80;                                       // при этой «Чистке»
        core::Cleaner net = core::Cleaner::Light;              // и чем
        bool failed = false;
        bool clean(const core::BetterUse &u) const { return !pieces.empty() && net == u.cleaner; }
    };
    std::vector<One> all;
    std::stop_source stop;
    std::vector<core::BetterUse> ready;                        // с подобранной громкостью
    int turn = 0;                                              // растёт с каждой правкой: прежний ответ не нужен
    bool live = false, closed = false, trying = false, wanted = false;     // wanted — нажали слушать, а громкость ещё подбирается
    std::int64_t end = -1;                                     // где остановиться: дальше не почищено
    std::unique_ptr<QTemporaryDir> temp;
};

void MainWindow::makeBetter() {
    m_betterBench = std::make_shared<neuro::Bench>();
    cleaner = [this](core::Cleaner net) -> VoiceTool {
        const Net &n = netOf(net);
        return [bench = m_betterBench, net, model = m_library->file(m_library->find(n.id), n.file)](std::int64_t length, const sound::SplitRead &read, const sound::SplitWrite &write, const std::function<void(double)> &progress, std::stop_token stop, VoiceMade &made) {
            hear::CleanIo io;
            io.read = read;
            io.write = write;
            io.progress = progress;
            if (net == core::Cleaner::Light) { made.cpu = true; return neuro::cleanLight(*bench, model, length, std::move(io), stop); }
            const auto done = neuro::cleanWhole(*bench, model, net == core::Cleaner::Gentle ? hear::kGentle : hear::kStrong, length, std::move(io), stop);
            (done.how.gpu ? made.gpu : made.cpu) = true;
            return !done.stopped;
        };
    };
    m_sound->onBetter = [this](const core::SoundPick &pick) { betterVoice(pick); };
    connect(m_player, &Player::stateChanged, this, [this] {
        if (!m_betterWindow || !m_bettering) return;
        m_betterWindow->setPlaying(m_player->playing());
        if (!m_player->playing() && std::exchange(m_bettering->live, false)) m_player->showLive(m_workspace->project(), m_player->cursor());
    });
}

// «Сильная» запускается впервые, а видеокарта NVIDIA и без дополнения: спросить один раз. Истина — спросили, продолжит then
bool MainWindow::offerCuda(std::function<void()> then) {
    const int i = m_library->find("cuda");
    if (i < 0 || m_library->nvidia < kCudaRoom || m_library->item(i).state != Library::State::Absent || m_settings.value(QStringLiteral("cudaAsked")).toBool()) return false;
    m_settings.set(QStringLiteral("cudaAsked"), true);
    const auto again = [b = std::weak_ptr(m_bettering), this, then = std::move(then)] { if (const auto x = b.lock(); x && x == m_bettering && !x->closed) then(); };
    m_library->need(tx("cuda.offer"), tx("cuda.offer.note"), {i}, {tx("sound.better"), again, again, tx("cuda.without"), tx("cuda.brief")});
    return true;
}

bool MainWindow::hasCuda() const { const int i = m_library->find("cuda"); return i >= 0 && m_library->nvidia && m_library->item(i).state == Library::State::Ready; }
bool MainWindow::hasCleaner(core::Cleaner c) const { return m_library->item(m_library->find(netOf(c).id)).state == Library::State::Ready; }

void MainWindow::betterVoice(const core::SoundPick &pick) {
    const core::Project &p = m_workspace->project();
    std::vector<core::Id> ids = pick.what == core::SoundPick::Track ? core::soundsOn(p, pick.track) : pick.clips;
    std::erase_if(ids, [&](const core::Id &id) { const auto c = p.get<core::Clip>(id); const auto m = c ? p.get<core::Media>(c->media) : nullptr; return !m || core::isCompound(*m); });
    // У дорожки часть кусков уже улучшена — открываются только остальные
    if (pick.what == core::SoundPick::Track) {
        const auto rest = [&] { std::vector<core::Id> r; for (const core::Id &id : ids) if (!p.get<core::Clip>(id)->better) r.push_back(id); return r; }();
        if (!rest.empty()) ids = rest;
    }
    if (ids.empty() || m_voice->refuse()) return;
    if (m_betterTask.lock()) return void(m_messages->show(core::MessageKind::Info, tx("better.busy")));
    if (m_betterWindow) {
        const bool same = m_bettering && m_bettering->pick.what == pick.what && m_bettering->pick.track == pick.track && m_bettering->pick.clips == pick.clips;
        m_betterWindow->close();
        if (same) return;                                      // второй щелчок по той же кнопке закрывает
    }
    auto b = std::make_shared<Bettering>();
    b->pick = pick;
    std::vector<BetterWindow::Voice> rows;
    bool film = false, linked = true, had = false;
    std::set<core::Id> tracks;
    p.each<core::Clip>([&](const core::Clip &c) { const auto t = p.get<core::Track>(c.track); film = film || (t && t->type == int(core::TrackType::Video)); });
    std::map<QString, int> names;
    for (const core::Id &id : ids) {
        const core::Clip c = *p.get<core::Clip>(id);
        Bettering::One o{id, c, core::withoutBetter(c), *p.get<core::Media>(c.media), {}, {}, {}};
        QString name = QFileInfo(QString::fromStdString(o.media.path)).completeBaseName();
        if (const int n = ++names[name]; n > 1) name += QStringLiteral(" (%1)").arg(n);
        BetterWindow::Voice v{id, name, double(c.length) / double(core::kFlicks)};
        if (c.better) { v.use = *c.better; had = true; }
        linked = linked && c.link;
        tracks.insert(c.track);
        rows.push_back(v);
        b->all.push_back(std::move(o));
    }
    // Совет: звук видео — «Чистый голос», голоса поверх видео на нескольких дорожках — «Дубляж», остальное — «Диктор»
    const core::Style advice = linked ? core::Style::Clean : film && tracks.size() + rows.size() > 2 ? core::Style::Dub : core::Style::Announcer;
    core::BetterUse all;
    all.style = advice;
    if (had) for (const auto &v : rows) if (p.get<core::Clip>(v.clip)->better) { all = v.use; all.found = {}; all.fix = {}; break; }
    for (auto &v : rows) if (p.get<core::Clip>(v.clip)->better) {
        v.touched = 0x1ff;                                     // выбранное прежде остаётся
        v.own = rows.size() > 1 && !(v.use.style == all.style && v.use.own == all.own && v.use.strength == all.strength);
    }
    const QString what = rows.size() > 1 ? tx("voice.at.clips").arg(rows.size()) : rows.front().name;
    m_bettering = b;
    m_betterWindow = new BetterWindow(this, m_settings, std::move(rows), all, what);
    BetterWindow &w = *m_betterWindow;
    w.setAdvice(advice);
    w.setExisting(had);
    if (!m_library->counted()) m_library->refresh();           // ещё не посчитано, что скачано: окно узнает и обновится
    const auto model = [this] {
        BetterWindow::Sizes missing;
        for (std::size_t k = 0; k < missing.size(); ++k) if (const auto s = m_library->item(m_library->find(kNets[k].id)).state; s != Library::State::Ready && s != Library::State::Unknown) missing[k] = sizeText(m_library->models()[std::size_t(m_library->find(kNets[k].id))].size());
        m_betterWindow->setModels(missing);
        m_betterWindow->setFast(hasCuda());
    };
    model();
    connect(m_library, &Library::changed, &w, [this, model] { if (m_betterWindow) { model(); settleBetter(); } });
    w.say = [this](const QString &title, const QString &text) { m_messages->show(core::MessageKind::Info, title, text); };
    w.onCommand = [this](const char *c) { m_commands.trigger(QString::fromLatin1(c)); };
    w.onModel = [this] { const core::Cleaner c = m_betterWindow->cleaner(); m_library->need(tx(c == core::Cleaner::Light ? "better.need" : "better.need.noise"), tx(c == core::Cleaner::Strong ? "better.need.slow" : "better.need.note"), {m_library->find(netOf(c).id)}, {tx("sound.better"), [this] { settleBetter(); }}); };
    // Ползунок тянут — громкость подбирается не на каждый шаг
    auto *soon = new QTimer(&w);
    soon->setSingleShot(true);
    soon->setInterval(120);
    connect(soon, &QTimer::timeout, &w, [this] { settleBetter(); });
    w.onChange = [soon] { soon->start(); };
    w.onHow = [this] { showHint(); if (m_bettering && m_bettering->live) hearBetter(); };
    w.onPlay = [this] { playBetter(); };
    w.onApply = [this] { applyBetter(); };
    w.onSplit = [this, ids] { m_betterWindow->close(); splitSounds(ids, false); };
    w.onDrop = [this] {
        core::Project q = m_workspace->project();
        for (const auto &o : m_bettering->all) if (const auto c = q.get<core::Clip>(o.id)) { core::Clip k = *c; core::dropBetter(k); q.put(k); }
        m_betterWindow->close();
        m_workspace->edit(std::move(q), tx("better.drop"));
    };
    w.onClosed = [this, b] {
        b->closed = true;
        b->stop.request_stop();
        if (m_bettering == b) m_bettering.reset();
        m_sound->setBetterOpen(false);
        QTimer::singleShot(0, this, [this] { showHint(); });
        if (std::exchange(b->live, false)) { if (m_player->playing()) m_player->pause(); m_player->showLive(m_workspace->project(), m_player->cursor()); }
    };
    // Дальше почищенного прослушивание не идёт: там звучало бы иначе
    auto *tick = new QTimer(&w);
    connect(tick, &QTimer::timeout, &w, [this, b] { if (!b->live || !m_player->playing()) return;
        if (b->end >= 0 && m_player->place() >= b->end) return m_player->pause();          // дальше ещё не готово
        // Голос кончился — слушать больше нечего, и с роликом тоже
        std::int64_t last = 0;
        const int now = m_betterWindow ? m_betterWindow->current() : -1;
        for (std::size_t i = 0; i < b->all.size(); ++i) if (now < 0 || std::size_t(now) == i) if (const auto c = m_workspace->project().get<core::Clip>(b->all[i].id)) last = std::max(last, c->start + c->length);
        if (last && m_player->place() >= last) return m_player->pause();
        tryClean();
    });
    tick->start(40);
    w.open(m_right->mapTo(this, QPoint(0, 6)));
    m_sound->setBetterOpen(true);
    showHint();
    listenBetter();
}

// Прослушать записи по одной, в стороне: исходный звук, без «Чей голос» и «Где звучит»
void MainWindow::listenBetter() {
    const auto b = m_bettering;
    struct Heard { core::BetterFound found; std::vector<float> sample; bool lost = false; };
    auto part = std::make_shared<std::atomic<double>>(0);
    auto at = std::make_shared<std::atomic<int>>(0);
    auto got = std::make_shared<std::vector<Heard>>(b->all.size());
    struct Early { std::mutex lock; std::optional<core::BetterFound> found; };
    auto early = std::make_shared<Early>();                    // уже нашлось у того, кого слушает сейчас
    std::vector<std::int64_t> near_;                           // с какого места: у курсора, если он на клипе
    for (const auto &o : b->all) { const std::int64_t c = m_player->cursor(); near_.push_back(c > o.was.start && c < o.was.start + o.was.length ? core::sampleOfTime(o.bare, c) : -1); }
    auto told = std::make_shared<int>(0);
    auto *timer = new QTimer(m_betterWindow);
    const auto tell = [this, b, got, at, part, told, early] {
        if (b->closed || !m_betterWindow) return;
        for (; *told < *at; ++*told) {
            const auto i = std::size_t(*told);
            Heard &h = (*got)[i];
            b->all[i].sample = std::move(h.sample);
            using V = BetterWindow::Voice;
            m_betterWindow->found(b->all[i].id, h.lost ? V::Lost : h.found.speech ? V::Ready : V::Silent, h.found);
        }
        if (*told < int(b->all.size())) {
            std::optional<core::BetterFound> f;
            { const std::lock_guard hold(early->lock); f = std::exchange(early->found, std::nullopt); }
            if (f && f->speech) m_betterWindow->found(b->all[std::size_t(*told)].id, BetterWindow::Voice::Listening, *f);
        }
        if (*told < int(b->all.size())) m_betterWindow->listened(b->all[std::size_t(*told)].id, *part);
    };
    connect(timer, &QTimer::timeout, m_betterWindow, tell);
    timer->start(100);
    report::background(this, [b, got, at, part, early, near_, token = b->stop.get_token()] {
        for (std::size_t i = 0; i < b->all.size() && !token.stop_requested(); ++i) {
            const Bettering::One &o = b->all[i];
            Heard &h = (*got)[i];
            *part = 0;
            const core::Span seen = core::heardOf(o.bare);
            if (const sound::EditRead read = sound::readEdits(o.media, o.bare.edits, o.bare.channels, o.bare.stream, token)) {
                sound::VoiceCheck check(seen.from);
                std::vector<float> s(48000 * 2);
                // Длинная запись: сначала 10 с у курсора — первое найденное видно сразу
                if (seen.to - seen.from > 48000 * 60) {
                    const std::int64_t from = near_[i] < 0 ? seen.from : std::clamp(near_[i], seen.from, seen.to - 48000 * 12);
                    sound::VoiceCheck first(from);
                    std::int64_t p = from;
                    for (; p < from + 48000 * 10 && !token.stop_requested() && read(p, s.data(), 48000); p += 48000) first.add(s.data(), 48000);
                    const std::lock_guard hold(early->lock);
                    early->found = first.result();
                }
                for (std::int64_t p = seen.from; p < seen.to && !token.stop_requested();) {
                    const int n = int(std::min<std::int64_t>(48000, seen.to - p));
                    if (!read(p, s.data(), n)) break;
                    check.add(s.data(), n);
                    p += n;
                    *part = double(p - seen.from) / double(seen.to - seen.from);
                }
                h.found = check.result();
                h.sample = check.sample();
            } else h.lost = true;
            { const std::lock_guard hold(early->lock); early->found.reset(); }
            if (!token.stop_requested()) ++*at;
        }
    }, [this, b, got, tell, timer = QPointer<QTimer>(timer)] {
        if (timer) timer->deleteLater();
        tell();
        if (b->closed || m_bettering != b) return;
        // Кричат или нет — видно только рядом с остальными голосами дорожки
        std::map<core::Id, std::vector<core::BetterFound *>> tracks;
        for (std::size_t i = 0; i < got->size(); ++i) tracks[b->all[i].was.track].push_back(&(*got)[i].found);
        for (auto &[track, all] : tracks) core::markShouts(all);
        for (std::size_t i = 0; i < got->size(); ++i) if ((*got)[i].found.manner == core::Manner::Shout) m_betterWindow->found(b->all[i].id, BetterWindow::Voice::Ready, (*got)[i].found);
        settleBetter();
    });
}

// Громкость под нынешний выбор: считается на куске записи
void MainWindow::settleBetter() {
    const auto b = m_bettering;
    if (!b || !m_betterWindow) return;
    std::vector<core::BetterUse> want;
    for (std::size_t i = 0; i < b->all.size(); ++i) want.push_back(m_betterWindow->useOf(i));
    const int turn = ++b->turn;
    auto done = std::make_shared<std::vector<core::BetterUse>>(std::move(want));
    std::vector<std::vector<float>> samples;
    for (const auto &o : b->all) samples.push_back(o.sample);
    report::background(this, [done, samples = std::move(samples)] { for (std::size_t i = 0; i < done->size(); ++i) if ((*done)[i].found.speech) sound::settleGain((*done)[i], samples[i]); }, [this, b, turn, done] {
        if (b->closed || b->turn != turn) return;
        b->ready = std::move(*done);
        if (std::exchange(b->wanted, false)) return playBetter();
        tryClean();                                            // заранее: нажмут «слушать» — чистое уже готово
        if (b->live) hearBetter();
    });
}

// Проект, каким он прозвучит. «Было» — та же запись, но такой же громкости: иначе громкое всегда кажется лучше
core::Project MainWindow::withBetter(core::Project p, bool after) const {
    const auto &b = *m_bettering;
    for (std::size_t i = 0; i < b.all.size() && i < b.ready.size(); ++i) {
        const auto c = p.get<core::Clip>(b.all[i].id);
        if (!c || !b.ready[i].found.speech) continue;
        core::Clip k = core::withoutBetter(*c);
        core::BetterUse u = b.ready[i];
        if (after) {
            if (wantsClean(u) && b.all[i].clean(u)) {
                // Прежний кусок ложится поверх следующего: начало каждого — нейросеть ещё разгоняется — не звучит
                const auto &pieces = b.all[i].pieces;
                for (auto piece = pieces.rbegin(); piece != pieces.rend(); ++piece) if (auto x = core::withEdit(k, k, core::cleanStep(k, piece->file, piece->at, u.clean))) k = std::move(*x);
                u.cleaned = true;
                u.gain += b.all[i].more * std::min(1.5, u.clean / std::max(1., double(b.all[i].amount)));
            }
        } else {
            const double own = u.found.lufs, goal = u.fix.loud ? own + (core::loudGoal(u.style, u.manner) - own) * u.loudness / 100. : own;
            core::BetterUse plain;
            plain.found = u.found;
            plain.gain = goal - own;
            plain.fix.loud = u.fix.loud;                       // иначе громкость, поставленная программой, прибавилась бы сверху
            u = plain;
        }
        core::putBetter(k, std::move(u));
        p.put(std::move(k));
    }
    return p;
}

bool MainWindow::betterLive() const { return m_bettering && m_betterWindow && m_bettering->live && !m_bettering->ready.empty(); }

void MainWindow::hearBetter() {
    if (!m_bettering || !m_betterWindow || m_bettering->ready.empty()) return;
    core::Project p = withBetter(m_workspace->project(), m_betterWindow->after());
    std::vector<core::Id> only;
    const int now = m_betterWindow->current();
    for (std::size_t i = 0; i < m_bettering->all.size(); ++i) if (now < 0 || std::size_t(now) == i) only.push_back(m_bettering->all[i].id);
    if (!m_betterWindow->withFilm()) p = core::hearOnly(p, only);
    m_player->showLive(p);
}

void MainWindow::playBetter() {
    const auto b = m_bettering;
    if (!b) return;
    if (m_player->playing()) return m_player->pause();
    if (b->ready.empty()) { b->wanted = true; return; }        // ещё считает громкость: начнёт сама
    if (const std::int64_t at = betterPlace(); at != m_player->cursor()) m_player->go(at, false);
    b->live = true;
    tryClean();
    hearBetter();
    m_player->toggle(false);
}

// Где идёт или начнётся прослушивание: у курсора, а не на этом голосе — с начала голоса
std::int64_t MainWindow::betterPlace() const {
    const auto &b = *m_bettering;
    if (m_player->playing()) return m_player->place();
    const int now = m_betterWindow->current();
    const core::Project &p = m_workspace->project();
    const std::int64_t at = m_player->cursor();
    for (std::size_t i = 0; i < b.all.size(); ++i) if (now < 0 || int(i) == now) if (const auto c = p.get<core::Clip>(b.all[i].id); c && at >= c->start && at < c->start + c->length) return at;
    const auto c = p.get<core::Clip>(b.all[std::size_t(std::max(0, now))].id);
    return c ? c->start : at;
}

// Почистить кусок от места прослушивания, а пока оно идёт — и следующий. Не готово — шум убирается простым способом
void MainWindow::tryClean() {
    const auto b = m_bettering;
    b->end = -1;
    bool bare = false;                                         // сейчас слышно без чистки
    if (m_betterWindow->after()) {
        const std::int64_t at = betterPlace();
        const core::Project &p = m_workspace->project();
        for (std::size_t i = 0; i < b->all.size() && i < b->ready.size(); ++i) {
            Bettering::One &o = b->all[i];
            const auto c = p.get<core::Clip>(o.id);
            if (!c || !wantsClean(b->ready[i]) || !hasCleaner(b->ready[i].cleaner) || at < c->start || at >= c->start + c->length) continue;
            if (o.failed) break;                               // не вышло один раз — не повторять по кругу
            const core::Cleaner net = b->ready[i].cleaner;
            if (o.net != net) { o.pieces.clear(); o.net = net; }
            const bool back = c->reversed;
            const core::Span seen = core::heardOf(o.bare);
            const std::int64_t here = std::clamp(core::sampleOfTime(*c, at), seen.from, seen.to), edge = o.cover(here, back), ahead = std::abs(edge - here);
            if (back ? edge <= seen.from : edge >= seen.to) break;                   // до конца голоса всё готово
            bare = !ahead;
            if (ahead) b->end = std::min(core::timeOfSample(*c, edge), c->start + c->length);
            // Чистка быстрее воспроизведения — следующий кусок готовится на ходу. «Сильная» без CUDA не успевает: только первый
            const bool slow = net == core::Cleaner::Strong && !hasCuda();
            if (b->trying || (ahead && (!b->live || slow || ahead > 48000 * 9))) break;
            if (net == core::Cleaner::Strong && offerCuda([this] { tryClean(); })) break;
            // Кусок вместе с заходом на прежний — одно окно «Сильной»
            const std::int64_t more = tryOf(net) - (ahead && net == core::Cleaner::Strong ? 96000 : 0);
            cleanPiece(i, back ? core::Span{std::max(seen.from, edge - more), std::min(seen.to, edge + (ahead ? 96000 : 1))} : core::Span{std::max(seen.from, edge - (ahead ? 96000 : 0)), std::min(seen.to, edge + more)});
            break;
        }
    }
    m_betterWindow->setPreparing(bare && b->live);
}

void MainWindow::cleanPiece(std::size_t i, core::Span at) {
    const auto b = m_bettering;
    const Bettering::One &o = b->all[i];
    if (!b->temp) {
        const QString in = QString::fromStdWString(m_library->tempFolder().wstring());
        QDir().mkpath(in);
        b->temp = std::make_unique<QTemporaryDir>(in + QStringLiteral("/XXXXXX"));
    }
    const core::fs::path folder(b->temp->path().toStdWString());
    b->trying = true;
    const core::SplitJob job = cleanJob(o.bare, o.media, at);
    const bool first = o.pieces.empty();
    auto made = std::make_shared<sound::Separated>();
    auto more = std::make_shared<double>(0);
    const auto place = [folder](const sound::Separated &m) { return core::toUtf8(folder / core::fromUtf8(m.files.voice.substr(core::splitFolder().size()))); };
    report::background(this, [made, more, first, job, folder, place, bare = o.bare, media = o.media, use = b->ready[i], tool = cleaner(b->ready[i].cleaner), token = b->stop.get_token()] {
        VoiceMade how;
        try {
            *made = sound::separate(job, folder, [&](std::int64_t n, const sound::SplitRead &r, const sound::SplitWrite &w, const std::function<void(double)> &say) { return tool(n, r, w, say, token, how); }, token);
            if (made->result != sound::Baked::Done || !first) return;
            // Почищенный голос звучит чуть тише или громче прежнего: сравнить на этом же куске. Следующим — та же поправка, иначе громкость прыгала бы
            const auto x = core::withEdit(bare, bare, core::cleanStep(bare, place(*made), job.part, use.clean));
            if (!x) return;
            core::BetterUse was = use, now = use;
            now.cleaned = true;
            sound::settleGain(was, sampleOf(media, bare, job.part, token));
            sound::settleGain(now, sampleOf(media, *x, job.part, token));
            *more = std::clamp(now.gain - was.gain, -12., 12.);
        } catch (const std::exception &) { core::warn("better.try"); }
    }, [this, b, made, more, first, place, amount = b->ready[i].clean, net = b->ready[i].cleaner, i, job] {
        b->trying = false;
        if (b->closed || !m_betterWindow) return;
        Bettering::One &one = b->all[i];
        if (made->result != sound::Baked::Done) { if (made->result != sound::Baked::Stopped) one.failed = true; m_betterWindow->setPreparing(false); return; }
        if (one.net == net) {
            one.pieces.push_back({job.part, place(*made)});
            if (first) { one.more = *more; one.amount = amount; }
        }
        tryClean();
        if (b->live) hearBetter();
    });
}

struct MainWindow::BetterTask {
    std::size_t ready = 0;                         // сколько первых клипов уже готово: сбой их не отнимает
    core::Id project, at;
    struct One { core::Clip was, now; core::Media media; core::BetterUse use; bool clean = false; };
    std::vector<One> all;
    core::fs::path data;
    std::shared_ptr<void> hold;
    sound::Baked result = sound::Baked::Done;
    QString trouble;
};

void MainWindow::applyBetter() {
    const auto b = m_bettering;
    if (!b || m_voice->refuse()) return;
    core::Session &s = m_workspace->session();
    if (s.saving()) { m_workspace->whenIdle([this, b] { if (m_bettering == b) applyBetter(); }); return; }
    for (std::size_t i = 0; i < b->all.size(); ++i) if (const auto u = m_betterWindow->useOf(i); u.cleaner == core::Cleaner::Strong && u.found.speech && wantsClean(u) && hasCleaner(u.cleaner) && offerCuda([this] { applyBetter(); })) return;
    auto t = std::make_shared<BetterTask>();
    t->project = s.opened();
    t->at = m_workspace->at();
    bool heavy = false;
    for (std::size_t i = 0; i < b->all.size(); ++i) {
        core::BetterUse u = m_betterWindow->useOf(i);
        if (!u.found.speech) continue;                         // речи нет — этот кусок остаётся как был
        const bool model = hasCleaner(u.cleaner);
        if (!model || u.cleaner != core::Cleaner::Light) u.fix.echo = false;
        // Громкость уже подобрана для этого же выбора — второй раз не считаем
        if (i < b->ready.size()) { core::BetterUse x = b->ready[i], y = u; x.fix.echo = u.fix.echo; y.gain = x.gain; if (x == y) u = y; else sound::settleGain(u, b->all[i].sample); } else sound::settleGain(u, b->all[i].sample);
        const bool clean = model && wantsClean(u);
        heavy = heavy || clean || u.fix.clipped || u.fix.clicks;
        t->all.push_back({b->all[i].was, b->all[i].bare, b->all[i].media, std::move(u), clean});
    }
    if (t->all.empty()) return;
    m_betterWindow->close();
    if (!heavy) return betterDone(*t);
    t->data = s.dataFolder();
    t->hold = s.holdData();
    m_betterTask = t;
    TaskSpec spec;
    spec.kind = "better";
    spec.text = {tx("better.task"), tx("better.task.note"), tx("better.task.stop"), tx("better.task.stop.text"), tx("better.task.busy"), tx("split.task.busy.text"), tx("sound.better")};
    auto part = std::make_shared<std::atomic<double>>(0);
    spec.work = [t, part, tools = std::array{cleaner(core::Cleaner::Light), cleaner(core::Cleaner::Gentle), cleaner(core::Cleaner::Strong)}, store = m_player->edits(), saved = !s.file().empty()](TaskControl &c) {
        double all = 0, done = 0;
        for (const auto &o : t->all) all += double(o.now.length);
        try {
            for (auto &o : t->all) {
                const double mine = double(o.now.length);
                const auto tell = [&](double from, double wide) { return [&, from, wide](double v) { *part = (done + (from + v * wide) * mine) / all; c.part(*part); }; };
                // Перегруз и щелчки — до нейросети: она их размазывает, и починить их после уже нельзя
                for (const auto &[on, type, from] : {std::tuple(o.use.fix.clipped, core::SoundEdit::Clipping, 0.), {o.use.fix.clicks, core::SoundEdit::Clicks, .1}}) {
                    if (!on) continue;
                    sound::EditMade m = sound::makeEdit(o.media, o.now, core::newEdit(o.now, type), *store, c.stop(), tell(from, .1));
                    using R = sound::EditMade::Result;
                    if (m.result == R::Nothing || m.result == R::Silent) continue;
                    if (m.result != R::Done) { t->result = m.result == R::Stopped ? sound::Baked::Stopped : m.result == R::NoSpace ? sound::Baked::NoSpace : m.result == R::NoSource ? sound::Baked::NoSource : sound::Baked::Failed; return; }
                    m.step.better = true;
                    if (auto x = core::withEdit(o.now, o.now, m.step)) o.now = std::move(*x);
                }
                if (o.clean) {
                    const core::Span seen = core::heardOf(o.now);
                    const core::SplitJob job = cleanJob(o.now, o.media, {seen.from - kSpareSound, seen.to + kSpareSound});
                    VoiceMade how;
                    const sound::Separated r = sound::separate(job, t->data / "audio" / "separated", [&](std::int64_t n, const sound::SplitRead &read, const sound::SplitWrite &write, const std::function<void(double)> &say) { return tools[std::size_t(o.use.cleaner)](n, read, write, say, c.stop(), how); }, c.stop(), tell(.2, .8), [&] { if (saved) core::markDataFolder(t->data, t->project); });
                    if (r.result != sound::Baked::Done) { t->result = r.result; return; }
                    std::error_code ec;
                    core::fs::remove(t->data / "audio" / "separated" / core::fromUtf8(r.files.back.substr(core::splitFolder().size())), ec);       // шум отдельно не нужен
                    if (auto x = core::withEdit(o.now, o.now, core::cleanStep(o.now, r.files.voice, job.part, o.use.clean))) o.now = std::move(*x);
                    o.use.cleaned = true;
                }
                // Громкость — по тому звуку, который вышел: без шума, гула и щелчков голос громкий по-другому
                if (o.now.edits != o.was.edits) if (const auto s = sampleOf(o.media, o.now, core::heardOf(o.now), c.stop()); !s.empty()) sound::settleGain(o.use, s);
                done += mine;
                ++t->ready;
            }
        } catch (const std::exception &e) { t->trouble = QString::fromUtf8(e.what()); t->result = sound::Baked::Failed; }
    };
    spec.done = [this, t](bool stopped) {
        t->hold.reset();
        m_betterTask.reset();
        m_sound->setBettering(-1);
        if (stopped || !(m_workspace->session().opened() == t->project)) return;
        m_voice->later([this, t] { if (m_workspace->session().opened() == t->project) betterDone(*t); });
    };
    auto *tick = new QTimer(this);                             // «Чищу голос… 38 %» на самой кнопке
    connect(tick, &QTimer::timeout, this, [this, tick, part, w = std::weak_ptr<BetterTask>(t)] { if (w.expired() || !m_betterTask.lock()) return tick->deleteLater(); m_sound->setBettering(*part); });
    tick->start(200);
    m_tasks->start(std::move(spec));
}

void MainWindow::betterDone(BetterTask &t) {
    using K = core::MessageKind;
    std::function<void()> trouble;
    if (t.result != sound::Baked::Done) {
        if (t.result == sound::Baked::Stopped) return;
        core::warn("better.failed", {{"why", int(t.result)}});
        const QString text = t.result == sound::Baked::NoSource ? tx("split.gone") : t.result == sound::Baked::NoSpace ? tx("one.nospace") : QString();
        trouble = [this, text, ready = t.ready, all = t.all.size()] { m_messages->show(K::Error, tx("better.failed"), (ready ? tx("made.some").arg(ready).arg(all) + QStringLiteral(" ") : QString()) + text); };
        if (!t.ready) return trouble();
        t.all.resize(t.ready);
    }
    // Проект сохранили в другое место: готовое — туда же
    if (const core::fs::path now = m_workspace->session().dataFolder(); !t.data.empty() && now != t.data) {
        std::error_code ec;
        core::fs::create_directories(now / "audio" / "separated", ec);
        for (const auto &o : t.all) for (const core::EditStep &e : o.now.edits) if (e.type == core::SoundEdit::Clean) {
            const core::fs::path name = core::fromUtf8(e.file.substr(core::splitFolder().size())), to = now / "audio" / "separated" / name;
            if (!core::fs::exists(to, ec)) core::fs::copy_file(t.data / "audio" / "separated" / name, to, ec);
        }
    }
    core::Project p = viewAt(t.at);
    int placed = 0;
    for (auto &o : t.all) {
        const auto c = p.get<core::Clip>(o.was.id);
        const auto k = c ? p.get<core::Track>(c->track) : nullptr;
        if (!k || k->locked || !sameClip(*c, o.was)) continue;
        core::Clip n = core::withoutBetter(*c);
        n.edits = o.now.edits;
        n.channels = o.now.channels;
        n.stream = o.now.stream;
        core::putBetter(n, o.use);
        p.put(std::move(n));
        ++placed;
    }
    if (placed && !editAt(t.at, std::move(p), tx("sound.better"))) return;
    if (trouble) return trouble();
    if (placed < int(t.all.size())) m_messages->show(K::Info, tx("better.changed"), tx(placed ? "better.changed.some" : "better.changed.text"));
}

// Проект изменился: клип удалили, поправили или заперли
void MainWindow::showBetter() {
    if (!m_bettering || !m_betterWindow) return;
    const core::Project &p = m_workspace->project();
    for (const auto &o : m_bettering->all) {
        const auto c = p.get<core::Clip>(o.id);
        const auto t = c ? p.get<core::Track>(c->track) : nullptr;
        if (!t || t->locked || !sameClip(*c, o.was)) return void(m_betterWindow->close());
    }
    if (m_bettering->live && m_player->playing()) hearBetter();              // правка со стороны вернула прежний звук
}
