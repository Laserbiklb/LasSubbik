// Слежение за маской всеми тремя способами и новая маска «По объекту» в окне. Правила — в core/follow и core/surface, нейросети — в neuro/follower и neuro/holder. Листы TabCleanTrack, StTrackGo.
#include "compound.h"
#include "follow.h"
#include "formline.h"
#include "library.h"
#include "log.h"
#include "mainwindow.h"
#include "reel.h"
#include "surface.h"
#include "timecode.h"
#include "voiceover.h"
#include <cmath>
#include <QApplication>
#include <QLineEdit>

namespace {
constexpr int kTrace = 300;                                    // контур «прорисовывается», мс
QString mark(std::int64_t t) { return QString::fromStdString(core::formatMark(double(t) / double(core::kFlicks), 3)); }
bool sameMask(const core::Mask &a, const core::Mask &b) { return a.start == b.start && a.end == b.end && a.track == b.track && a.shape.dump() == b.shape.dump() && a.fill.dump() == b.fill.dump() && a.bind.dump() == b.bind.dump() && a.keys == b.keys; }
}  // namespace

struct MainWindow::Follow {
    core::Id project, at, mask;                    // mask пуст — новая маска щелчком
    core::Project was;
    std::string code;
    double order = 0;
    enum { Way, Test, Object } what = Way;
    CleanTab::Track how = CleanTab::Track::Form;
    bool back = false;
    core::FollowStart start;
    core::FollowWay way;                           // у «Проверить на кадре» и «По объекту» — один кадр
    std::vector<core::Spot> line;                  // их ответ
    std::vector<core::FormAt> forms;               // найденное «По форме»
    std::vector<core::PathAt> path;                // и остальными способами
    std::size_t found = 0;
    int missed = 0, looked = 0;
    std::int64_t lost = -1;
    bool halted = false;
    bool gpu = false, broken = false;
    std::int64_t ms = 0;
    int task = 0;
    std::mutex lock;                               // над keys
    std::vector<std::int64_t> keys;                // готовые, от начала маски
};

void MainWindow::makeFollow() {
    connect(m_tasks, &Tasks::ticked, this, [this] { followTick(); });
    connect(m_tasks, &Tasks::changed, this, [this] { followTick(); });
    connect(&m_traceTimer, &QTimer::timeout, this, [this] { if (!m_trace || core::nowMs() - m_trace->since > kTrace) { m_trace.reset(); m_traceTimer.stop(); } showGrips(m_workspace->project()); });
    // Занятая слежением маска не меняется ничем; отмена может всё
    m_workspace->allow = [this](const core::Project &p) {
        if (!m_follow || !(m_workspace->at() == m_follow->at)) return true;
        const auto a = m_workspace->project().get<core::Mask>(m_follow->mask), b = p.get<core::Mask>(m_follow->mask);
        // И не запирается: на запертую найденное не вставить
        const auto lane = a ? m_workspace->project().get<core::Track>(a->track) : nullptr, then = a ? p.get<core::Track>(a->track) : nullptr;
        if (lane && then && !lane->locked && then->locked) { m_messages->show(core::MessageKind::Info, tx("track.busy")); return false; }
        if (!a || a == b || (b && sameMask(*a, *b))) return true;
        m_messages->show(core::MessageKind::Info, tx("track.busy"));
        return false;
    };
}

bool MainWindow::followed(const core::Id &mask) const { return m_follow && m_follow->mask == mask; }

void MainWindow::followTick() {
    if (!m_clean) return;
    if (!m_follow || !m_follow->task || m_follow->what != Follow::Way) {
        if (std::exchange(m_followShown, false)) { m_clean->setFollowing({}); m_timeline->setLive({}, {}); showGrips(m_workspace->project()); showHint(); }
        return;
    }
    std::vector<std::int64_t> keys;
    { std::lock_guard g(m_follow->lock); keys = m_follow->keys; }
    std::sort(keys.begin(), keys.end());
    m_clean->setFollowing(CleanTab::Following{m_follow->mask, std::max(0., m_tasks->part(m_follow->task)), m_tasks->leftText(m_follow->task), m_tasks->waiting(m_follow->task)});
    m_timeline->setLive(m_follow->mask, std::move(keys));
    if (!std::exchange(m_followShown, true)) { showGrips(m_workspace->project()); showHint(); }         // занятая маска — рамка без кружков
}

// ---------------------------------------------------------------- точки

void MainWindow::setDots(bool on) {
    if (on == m_dotting) return;
    if (on) {
        if (m_voice->refuse()) return;
        const auto m = m_workspace->project().get<core::Mask>(m_clean->main());
        if (!m || followed(m->id)) return;
        if (m_player->place() < m->start || m_player->place() >= m->end) return void(m_messages->show(core::MessageKind::Info, tx("track.dots.cursor")));
        if (m_player->playing()) m_player->pause();
        setPencil(false);
        setMaskDraw({});
        setMaskPen(CleanTab::Pen::None);
        setMaskPull(CleanTab::Pull::None);
        if (m_take) stopTake();
        m_modeMask = m->id;
        m_preview->setFocus();
    }
    m_dotting = on;
    m_clean->setDots(on);
    if (on) m_hint->unflash(); else m_preview->unsetCursor();
    showGrips(m_workspace->project());
    showHint();
}

// Щелчок при включённых «Точках»; мимо кадра — готово
void MainWindow::pressDot(const QPointF &px, Qt::KeyboardModifiers k) {
    const auto s = m_workspace->project().settings();
    const core::Spot q = spotAt(px);
    if (q.x < 0 || q.y < 0 || q.x > s->width || q.y > s->height) return setDots(false);
    const auto m = m_workspace->project().get<core::Mask>(m_modeMask);
    if (!m || m_player->place() < m->start || m_player->place() >= m->end) return void(m_messages->show(core::MessageKind::Info, tx("track.dots.cursor")));
    editMask("step.track.dots", [&](core::Project &p) { core::putHint(p, m_modeMask, m_player->place(), q.x / s->width, q.y / s->height, !(k & Qt::ControlModifier)); });
    showGrips(m_workspace->project());
}

// ---------------------------------------------------------------- запуск

std::shared_ptr<const core::Clip> MainWindow::followUnder(const core::Project &p, std::int64_t time, double order, const core::Spot &a, const core::Spot &b) {
    const auto s = p.settings();
    const auto c = core::clipUnder(p, time, order, a, b, [&](const core::Id &media) { const double k = shapeOf(media); return k > 0 ? k : double(s->width) / s->height; });
    return c && !m_player->missing().contains(c->media) ? c : nullptr;
}

void MainWindow::startFollow(bool back, bool test) {
    if (!m_editing || m_voice->refuse()) return;
    if (m_follow) return void(m_messages->show(core::MessageKind::Info, tx("track.already")));
    if (m_player->playing()) m_player->pause();
    setDots(false);
    setMaskPen(CleanTab::Pen::None);
    setMaskPull(CleanTab::Pull::None);
    const core::Project &p = m_workspace->project();
    const auto m = p.get<core::Mask>(m_clean->main());
    if (!m) return;
    const std::int64_t time = core::Grid(p).snap(m_player->place());
    const core::MaskLook look = core::lookOf(*m);
    const bool here = look.hints && core::hintsHere(p, *m, *look.hints, time);
    if (test && !here) return void(m_messages->show(core::MessageKind::Info, tx(look.hints ? "track.try.away" : "track.try.none")));
    const auto start = core::followStart(p, m->id, time);
    const double order = p.get<core::Track>(m->track)->order;
    const auto under = start ? followUnder(p, time, order, start->from, start->to) : nullptr;
    if (!under) return void(m_messages->show(core::MessageKind::Info, tx("track.no.video")));
    auto l = std::make_shared<Follow>();
    l->mask = m->id;
    l->order = order;
    l->what = test ? Follow::Test : Follow::Way;
    l->how = test ? CleanTab::Track::Form : m_clean->trackWay();
    l->back = back;
    l->start = *start;
    l->way = test ? core::FollowWay{core::Grid(p).frame(time), core::Grid(p).frame(time)} : core::followWay(p, *m, *under, time, back);
    if (!test && l->way.from == l->way.to) return;
    if (!test && l->how == CleanTab::Track::Form && look.hints && !here) m_messages->show(core::MessageKind::Info, tx("track.dots.away").arg(mark(m->start + look.hints->at)));
    needFollow(l, tx(test ? "track.try" : "track.run"));
}

// «По объекту»: рамкой — маска уже есть, ищется её форма; щелчком — маска появится, когда форма найдётся
void MainWindow::findObject(const core::Id &mask, const core::Spot &from, const core::Spot &to) {
    const core::Project &p = m_workspace->project();
    const std::int64_t time = core::Grid(p).snap(m_player->place());
    const auto m = p.get<core::Mask>(mask);
    const double order = m ? p.get<core::Track>(m->track)->order : -1e300;
    if (!followUnder(p, time, order, from, to)) return void(m_messages->show(core::MessageKind::Info, tx(mask ? "object.no.video.box" : "object.no.video")));
    auto l = std::make_shared<Follow>();
    l->mask = mask;
    l->order = order;
    l->what = Follow::Object;
    if (mask) {
        const auto side = [](double v) { return std::clamp(v, 0., 1.); };
        l->start.from = {side(std::min(from.x, to.x)), side(std::min(from.y, to.y))};
        l->start.to = {side(std::max(from.x, to.x)), side(std::max(from.y, to.y))};
    } else l->start.dots = {{from.x, from.y, true}};
    l->way.from = l->way.to = core::Grid(p).frame(time);
    needFollow(l, tx("object.run"));
}

void MainWindow::stopObject() { if (const auto l = m_object) { m_object.reset(); m_tasks->stop(l->task); showHint(); } }

void MainWindow::stopFollow() { if (m_follow) m_tasks->stop(m_follow->task); }
void MainWindow::checkObject() { if (m_object && m_object->mask && !m_workspace->project().get<core::Mask>(m_object->mask)) stopObject(); }

void MainWindow::needFollow(std::shared_ptr<Follow> l, const QString &button) {
    l->was = m_workspace->project();
    l->project = m_workspace->session().opened();
    l->at = m_workspace->at();
    l->code = l->mask ? core::followCode(l->was, l->mask) : std::string("new");
    const bool form = l->how == CleanTab::Track::Form;
    if (form ? bool(formNet) : bool(dotNet)) return runFollow(l);
    Library::Wanted w{button, [this, l] {
        // Пока нейросеть скачивалась, всё могло измениться
        if (!m_editing || !(m_workspace->session().opened() == l->project) || !(m_workspace->at() == l->at) || (l->mask && core::followCode(m_workspace->project(), l->mask) != l->code) || (l->what != Follow::Object && m_follow)) return;
        runFollow(l);
    }};
    if (l->what == Follow::Object && l->mask) w.refused = [this] { m_messages->show(core::MessageKind::Info, tx("object.no.net")); };
    m_library->need(tx("track.need"), tx(form ? "track.need.note" : "track.need.dots"), {m_library->find(form ? "edgetam" : "tapnext")}, w);
}

neuro::FormLook MainWindow::formLook(std::shared_ptr<std::atomic<int>> seen) {
    if (formNet) return neuro::lookWith(formNet);
    neuro::FormLook plain = neuro::lookWith([seen, bench = m_bench, folder = m_library->file(m_library->find("edgetam"), "")]() -> neuro::FormNet {
        return [seen, memory = std::make_shared<neuro::FormMemory>(bench, folder)](const std::vector<float> &x, const std::vector<neuro::FormPoint> &q, std::stop_token stop) {
            auto y = memory->step(x, q, stop);
            if (seen) *seen = memory->how().gpu;
            return y;
        };
    });
    const int best = m_library->find("sam3");
    if (m_library->item(best).state != Library::State::Ready) { m_eye.reset(); return plain; }
    if (!m_eye) m_eye = std::make_shared<neuro::SharpEye>(m_bench, m_library->file(best, ""));
    return neuro::sharpLook(m_eye, std::move(plain));
}

void MainWindow::runFollow(std::shared_ptr<Follow> l) {
    const bool way = l->what == Follow::Way, form = l->how == CleanTab::Track::Form;
    if (l->what == Follow::Object) stopObject();
    TaskSpec t;
    t.lane = way ? core::TaskLane::Gpu : core::TaskLane::Free;          // один кадр очереди за видеокартой не ждёт
    t.kind = "follow";
    t.window = false;                              // ход виден в разделе «Слежение» и в полоске
    t.ask = way;
    t.text = {tx(way ? "track.task" : "object.task"), {}, tx("track.task.stop"), tx("track.task.stop.text"), tx("track.task.busy"), tx("track.task.busy.text")};
    const std::function<neuro::FormNet()> make = formNet;
    const auto seen = std::make_shared<std::atomic<int>>(-1);
    t.work = [l, make, seen, look = form && !way ? formLook(seen) : neuro::FormLook{}, eye = m_eye, points = dotNet, way, form, bench = m_bench, folder = m_library->file(m_library->find(form ? "edgetam" : "tapnext"), ""), indexes = &m_player->stage().indexes(), card = m_player->stage().baker() ? m_player->stage().baker()->card() : std::nullopt](TaskControl &c) {
        const std::int64_t began = core::nowMs();
        try {
            // Точкам нужна вся чёткость, но больше 1920 она уже ничего не даёт
            const auto whole = l->was.settings();
            const core::Project stage = form ? core::followStage(l->was, l->order) : core::followStage(l->was, l->order, std::min(1920, std::max(whole->width, whole->height)));
            const auto s = stage.settings();
            player::Reel reel(*indexes, card, stage);
            const core::Grid g(l->was);
            const auto ready = [&](std::int64_t frame) { std::lock_guard k(l->lock); l->keys.push_back(g.time(frame) - l->was.get<core::Mask>(l->mask)->start); };
            if (!form) {
                const auto m = l->was.get<core::Mask>(l->mask);
                const std::int64_t time = g.time(l->way.from);
                neuro::HoldJob job;
                job.look = core::lookAt(*m, time);
                job.box = core::trackBox(l->was, *m, time);
                job.from = l->way.from;
                job.to = l->way.to;
                job.w = whole->width;
                job.h = whole->height;
                job.fps = double(whole->fpsNum) / whole->fpsDen;
                job.surface = l->how == CleanTab::Track::Plane;
                job.picture = [&reel, stop = c.stop()](std::int64_t n) { return reel.frame(n, stop); };
                auto dots = std::make_shared<neuro::DotMemory>(bench, folder);
                const neuro::DotNet net = points ? points() : [dots](const std::vector<float> &x, const std::vector<core::Spot> &p, std::stop_token stop) { return dots->step(x, p, stop); };
                neuro::HoldEnd e = neuro::holdOn(job, net, c.stop(), [&](int done, int of, bool good) {
                    c.part(double(done) / of);
                    if (good) ready(l->way.from + (l->way.to < l->way.from ? 1 - done : done - 1));
                });
                l->path = std::move(e.found);
                l->found = e.blank ? 0 : l->path.size();
                l->missed = e.missed;
                l->lost = e.lost;
                l->halted = e.stopped;
                l->broken = e.broken;
                l->looked = int(l->found) + e.missed;
                l->gpu = dots->how().gpu;
                l->ms = core::nowMs() - began;
                return;
            }
            auto memory = std::make_shared<neuro::FormMemory>(bench, folder);
            const neuro::FormNet net = make ? make() : [memory](const std::vector<float> &x, const std::vector<neuro::FormPoint> &p, std::stop_token stop) { return memory->step(x, p, stop); };
            if (way) {
                neuro::FollowJob job{l->start, l->way.from, l->way.to, double(s->width) / s->height, [&reel, stop = c.stop()](std::int64_t n) { return reel.frame(n, stop); }};
                neuro::FollowEnd e = neuro::followForm(job, net, c.stop(), [&](int done, int of, const core::FormAt *f) {
                    c.part(double(done) / of);
                    if (f) ready(f->frame);
                });
                l->forms = std::move(e.found);
                l->found = l->forms.size();
                l->missed = e.missed;
                l->lost = e.lost;
                l->looked = e.looked;
                l->halted = e.stopped;
                l->broken = e.broken;
            } else if (const auto picture = reel.frame(l->way.from, c.stop())) l->line = neuro::findForm(*picture, neuro::formPoints(l->start, !l->mask), look, c.stop());
            else if (!c.stopped()) throw std::runtime_error("no frame");
            l->gpu = memory->how().gpu || (look && (*seen >= 0 ? *seen > 0 : eye && eye->looked()));
        } catch (const neuro::Stopped &) {
        } catch (const std::exception &) { if (!c.stopped()) { l->broken = true; core::warn("follow.failed"); } }
        l->ms = core::nowMs() - began;
    };
    t.done = [this, l](bool stopped) {
        if (m_follow == l) m_follow.reset();
        const bool wanted = l->what != Follow::Object || m_object == l;
        if (m_object == l) m_object.reset();
        followTick();
        showHint();
        if (m_preview) m_preview->unsetCursor();
        if (!wanted || !m_workspace->hasProject() || !(m_workspace->session().opened() == l->project)) return;
        m_voice->later([this, l, stopped] {
            if (!m_workspace->hasProject() || !(m_workspace->session().opened() == l->project)) return;
            if (l->what == Follow::Way) followEnded(*l, stopped); else if (!stopped) formFound(*l);
        });
    };
    if (l->what == Follow::Object) m_object = l; else m_follow = l;
    l->task = m_tasks->start(std::move(t));
    followTick();
    m_hint->unflash();
    showHint();
}

// ---------------------------------------------------------------- результат

// Маски нет — молча; изменилось то, от чего зависел ответ, — правда
bool MainWindow::followStale(const Follow &l, core::Project &now, bool &gone) const {
    now = viewAt(l.at);
    gone = !now.settings() || (l.mask && !now.get<core::Mask>(l.mask));
    return !gone && l.mask && core::followCode(now, l.mask) != l.code;
}

// Нашлось ровно то, что уже есть, — шага отмены нет, но ответ сказать надо. Ложь — вставить нельзя или открыт другой составной клип
bool MainWindow::putFollowed(const Follow &l, const core::Id &mask, core::Project p, const QString &title) {
    const core::Project now = viewAt(l.at);
    const auto a = now.get<core::Mask>(mask), b = p.get<core::Mask>(mask);
    if (!(a && b && sameMask(*a, *b)) && !editAt(l.at, std::move(p), title)) return false;
    return m_workspace->at() == l.at;
}

// Открыта «Чистка кадра», и ничего не печатают: можно выделять маску и двигать курсор
bool MainWindow::watchingMasks() const { return m_tab == Tab::Clean && !m_videoText && !(m_cues && m_cues->editor()) && !qobject_cast<QLineEdit *>(QApplication::focusWidget()); }

void MainWindow::followEnded(const Follow &l, bool stopped) {
    using K = core::MessageKind;
    const bool form = l.how == CleanTab::Track::Form;
    core::note("follow", {{"ms", l.ms}, {"gpu", l.gpu}, {"way", int(l.how)}, {"found", std::int64_t(l.found)}, {"looked", l.looked}, {"lost", l.lost >= 0}});
    core::Project p;
    bool gone = false;
    const bool stale = followStale(l, p, gone);
    if (gone) return;
    const core::Id at = l.at, mask = l.mask;
    const auto again = [this, at, mask, back = l.back, id = l.project] {
        return MessageAction{tx("track.again"), [this, mask, back] { setTab(Tab::Clean); m_maskMain = mask; m_timeline->setPicked(m_timeline->unit(mask)); startFollow(back, false); },
                             [this, at, mask, id] { return m_editing && !m_follow && m_workspace->hasProject() && m_workspace->session().opened() == id && m_workspace->at() == at && m_workspace->project().get<core::Mask>(mask); }};
    };
    if (stale) return void(!l.found ? 0 : m_messages->show(K::Info, tx("track.changed"), {}, {again()}));
    if (l.broken && l.found < 2) return void(m_messages->show(K::Error, tx("track.failed"), tx("read.no.net.text"), {again()}));
    const auto nothing = [&] { if (!stopped) m_messages->show(K::Info, tx(form ? "track.empty" : "track.blank"), tx(form ? "track.empty.text" : "track.blank.text")); };
    if (l.found < 2) return nothing();
    const int n = form ? core::putForms(p, mask, l.forms, l.way.from) : core::putPath(p, mask, l.path, l.way.from, l.how == CleanTab::Track::Plane);
    if (n < 1) return void(m_messages->show(K::Info, tx("track.changed"), {}, {again()}));
    if (!putFollowed(l, mask, std::move(p), tx("step.track"))) return;
    m_maskMain = mask;
    const bool here = watchingMasks();
    if (here) m_timeline->setPicked(m_timeline->unit(mask));
    if (stopped || l.halted) return m_hint->flash(tx("track.stopped").arg(n), 6000);
    QString said = tx("track.done").arg(n);
    if (l.missed > 0) said += QStringLiteral(" ") + tx("track.missed").arg(l.missed);
    if (form && !formNet) said += QStringLiteral(" ") + tx(l.gpu ? "track.gpu" : "track.cpu");
    m_hint->flash(said, 6000);
    if (l.broken) m_messages->show(K::Error, tx("track.failed"), tx("read.no.net.text"));
    if (l.lost < 0) return;
    const std::int64_t where = core::Grid(m_workspace->project()).time(l.lost);
    const auto see = [this, where, mask] { setTab(Tab::Clean); m_maskMain = mask; m_timeline->setPicked(m_timeline->unit(mask)); m_player->go(where, false); };
    if (here) m_player->go(where, false);
    QList<MessageAction> show;
    if (!here) show << MessageAction{tx("track.show"), see, [this, at, mask, id = l.project] { return m_editing && m_workspace->hasProject() && m_workspace->session().opened() == id && m_workspace->at() == at && m_workspace->project().get<core::Mask>(mask); }};
    m_messages->show(K::Info, tx("track.lost").arg(mark(where)), tx("track.lost.text"), show);
}

void MainWindow::formFound(const Follow &l) {
    using K = core::MessageKind;
    core::note("follow.form", {{"ms", l.ms}, {"gpu", l.gpu}, {"dots", std::int64_t(l.line.size())}});
    core::Project p;
    bool gone = false;
    const bool stale = followStale(l, p, gone), test = l.what == Follow::Test;
    if (gone) return;
    if (l.broken) return void(m_messages->show(K::Error, tx("track.failed"), tx("read.no.net.text")));
    if (stale) return void(m_messages->show(K::Info, tx("object.changed")));
    if (l.line.empty()) return void(m_messages->show(K::Info, tx(test ? "track.try.empty" : l.mask ? "object.empty.box" : "object.empty")));
    core::Id id = l.mask;
    if (id) { if (!core::putForm(p, id, {l.way.from, l.line})) return; }
    else {
        core::NewMask n;
        n.form = core::MaskForm::Poly;
        n.points = l.line;
        id = core::addMask(p, n, core::Grid(p).time(l.way.from), {.masks = tx("track.masks").toStdString()});
        if (!id) return;
        if (goodByDefault()) core::changeMask(p, id, [](core::MaskLook &k) { k.quality = 1; });
    }
    if (!putFollowed(l, id, std::move(p), tx(test ? "step.track.try" : l.mask ? "step.mask.form" : "step.mask.new"))) return;
    m_maskMain = id;
    if (watchingMasks()) m_timeline->setPicked(m_timeline->unit(id));
    const auto s = m_workspace->project().settings();
    m_trace.emplace();
    for (const core::Spot &q : l.line) m_trace->line.push_back({q.x * s->width, q.y * s->height});
    m_trace->line.push_back(m_trace->line.front());
    m_trace->since = core::nowMs();
    m_traceTimer.start(16);
    if (test) m_messages->show(K::Info, tx("track.try.done"), tx("track.try.done.text"));
    else if (!l.mask) m_hint->flash(tx("mask.made"), 6000);
}

// Точки этого кадра и контур, пока он прорисовывается
bool MainWindow::followGrips(const core::Project &p, engine::PreviewScene::Grips &g) const {
    bool any = false;
    if (const auto m = m_clean->masks().size() == 1 ? p.get<core::Mask>(m_clean->main()) : nullptr) {
        const auto s = p.settings();
        if (const core::MaskLook l = core::lookOf(*m); l.hints && core::hintsHere(p, *m, *l.hints, core::Grid(p).snap(m_player->place())))
            for (const core::HintDot &d : l.hints->dots) { g.hints.push_back({{d.x * s->width, d.y * s->height}, d.yes}); any = true; }
    }
    if (m_trace) {
        const auto &v = m_trace->line;
        const std::size_t n = std::size_t(std::clamp(double(core::nowMs() - m_trace->since) / kTrace, 0., 1.) * double(v.size() - 1)) + 1;
        g.draft.line.assign(v.begin(), v.begin() + std::ptrdiff_t(n));
        any = true;
    }
    return any;
}
