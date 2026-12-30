// «Найти вшитые субтитры»: место поиска на видео, задача и вставка найденного. Правила — в core/burned, поиск — в neuro/burnedfind
#include "burnedfind.h"
#include "burnwindow.h"
#include "library.h"
#include "log.h"
#include "mainwindow.h"
#include "reel.h"
#include "voiceover.h"
#include <cmath>

namespace {
constexpr double kReach = 10;
double wideOf(const core::Part &p) { return p.x1 - p.x0; }
double highOf(const core::Part &p) { return p.y1 - p.y0; }
}  // namespace

struct MainWindow::Burning {
    core::Id project, at;
    core::Project was;                             // каким был проект, где искали
    core::BurnedLook look;
    bool ranged = false, broken = false, gpu = false;
    std::unique_ptr<neuro::BurnedFinder> find;
    std::int64_t began = 0;
};

void MainWindow::makeBurned() {
    if (auto *b = m_left->page(Tab::Clean)->findChild<QAbstractButton *>(QStringLiteral("burned"))) connect(b, &QAbstractButton::clicked, this, [this] { findBurned(); });
}

// Проект без клипов, чьих файлов нет на месте
core::Project MainWindow::burnedView(bool &lost) const {
    core::Project p = m_workspace->project();
    const std::set<core::Id> missing = m_player->missing();
    std::vector<core::Id> gone;
    p.each<core::Clip>([&](const core::Clip &c) { if (missing.contains(c.media)) gone.push_back(c.id); });
    for (const core::Id &id : gone) p.erase<core::Clip>(id);
    lost = !gone.empty();
    return p;
}

bool MainWindow::refuseBurned() {
    const auto say = [this](const char *text) { m_messages->show(core::MessageKind::Info, tx(text)); return true; };
    if (!m_editing || m_voice->refuse()) return true;
    if (m_burning.lock()) return say("burn.busy");
    bool lost = false;
    if (!core::burnedWhere(burnedView(lost)).empty()) return false;
    return say(lost ? "burn.lost" : core::rangeOf(m_workspace->project()) && !m_player->empty() ? "burn.none.range" : "burn.none");
}

void MainWindow::findBurned() {
    if (m_burn) { m_burn->raise(); m_burn->activateWindow(); return; }
    if (refuseBurned()) return;
    setPencil(false);
    finishText(true);
    setForming({}, Forming::None);
    if (m_take) stopTake();
    setMaskDraw({});
    setMaskPen(CleanTab::Pen::None);
    setMaskPull(CleanTab::Pull::None);
    stopFrameBox();
    if (!m_burnSetup) m_burnSetup = std::make_unique<BurnSetup>();
    m_burnSetup->look.cues = !core::hasCues(m_workspace->project());       // уже есть — вторая пачка не нужна
    m_burnBox.reset();
    m_burnPull.reset();
    m_burnOf = {m_workspace->session().opened(), m_workspace->at()};
    auto *w = new BurnWindow(this, m_settings, *m_burnSetup);
    w->setAttribute(Qt::WA_DeleteOnClose);
    w->onWhere = [this] { *m_burnSetup = m_burn->setup(); if (m_burnSetup->where == BurnSetup::Box) { if (m_player->playing()) m_player->pause(); m_burn->move(mapToGlobal(QPoint(width() - m_burn->width() - 8, 48))); }        // не заслоняет то, что обводят
        showGrips(m_workspace->project()); showHint(); };
    w->onEscape = [this] { return dropBurnBox(); };
    w->onRun = [this] {
        *m_burnSetup = m_burn->setup();
        const auto s = *m_burnSetup;
        const core::Part region = s.where == BurnSetup::Half ? core::Part{0, .5, 1, 1} : s.where == BurnSetup::Whole ? core::Part{0, 0, 1, 1} : m_burnBox.value_or(core::Part{0, 0, 1, 1});
        if (s.where == BurnSetup::Box && !videoUnder(region)) return void(m_messages->show(core::MessageKind::Info, tx("read.nothing.under")));
        m_burn->close();
        startBurned(region, s.look);
    };
    connect(w, &Dialog::closed, this, [this, w] {
        *m_burnSetup = w->setup();
        m_burn = nullptr;
        m_burnBox.reset();
        m_burnPull.reset();
        m_preview->unsetCursor();
        showGrips(m_workspace->project());
        showHint();
    });
    m_burn = w;
    if (m_burnSetup->where == BurnSetup::Box && m_player->playing()) m_player->pause();
    showGrips(m_workspace->project());
    showHint();
    w->open();
}

// Проект закрыли, открыли другой или зашли в составной клип — окно закрывается
void MainWindow::checkBurned() {
    if (m_burn && (!m_workspace->hasProject() || !(m_workspace->session().opened() == m_burnOf.first) || !(m_workspace->at() == m_burnOf.second) || m_player->empty() || m_player->recording())) m_burn->close();
}

bool MainWindow::videoUnder(const core::Part &box) {
    const core::Project &p = m_workspace->project();
    const auto s = p.settings();
    bool any = false;
    p.each<core::Clip>([&](const core::Clip &c) {
        const auto t = p.get<core::Track>(c.track);
        if (any || !t || t->type != int(core::TrackType::Video) || !t->visible) return;
        const double shape = shapeOf(c.media);
        if (shape <= 0) { any = true; return; }
        for (int i = 0; i <= 8 && !any; ++i) {
            const std::int64_t at = c.start + (c.length - 1) * i / 8;
            const core::FrameBox b = core::carried(core::frameBox(*s, core::placementAt(c, at), shape), core::rideNow(p, c.bind, at));
            const auto [x0, x1] = std::minmax({b.x[0], b.x[1], b.x[2], b.x[3]});
            const auto [y0, y1] = std::minmax({b.y[0], b.y[1], b.y[2], b.y[3]});
            any = x1 > box.x0 * s->width && x0 < box.x1 * s->width && y1 > box.y0 * s->height && y0 < box.y1 * s->height;
        }
    });
    return any;
}

// ---------------------------------------------------------------- рамка на видео

std::optional<core::Part> MainWindow::burnField() const {
    if (!m_burn) return {};
    const auto w = m_burn->setup().where;
    return w == BurnSetup::Half ? core::Part{0, .5, 1, 1} : w == BurnSetup::Whole ? core::Part{0, 0, 1, 1} : m_burnBox;
}

bool MainWindow::dropBurnBox() {
    if (!m_burn || !m_burnBox || m_burn->setup().where != BurnSetup::Box) return false;
    m_burnBox.reset();
    m_burnPull.reset();
    m_burn->setBoxed(false);
    showGrips(m_workspace->project());
    showHint();
    return true;
}

// 0…3 — углы, 4 — сама рамка, −1 — мимо
int MainWindow::burnHit(const QPointF &px) const {
    if (!m_burnBox) return -1;
    const core::Rect f = m_player->frameRect();
    const double k = m_preview->devicePixelRatioF() * kReach;
    const double x[] = {f.x + m_burnBox->x0 * f.w, f.x + m_burnBox->x1 * f.w}, y[] = {f.y + m_burnBox->y0 * f.h, f.y + m_burnBox->y1 * f.h};
    int best = -1;
    double far_ = k;
    for (int i = 0; i < 4; ++i) if (const double d = std::hypot(px.x() - x[i == 1 || i == 2], px.y() - y[i >= 2]); d <= far_) { far_ = d; best = i; }
    return best >= 0 ? best : px.x() > x[0] && px.x() < x[1] && px.y() > y[0] && px.y() < y[1] ? 4 : -1;
}

core::Spot MainWindow::burnSpot(const QPointF &px) const {
    const core::Rect f = m_player->frameRect();
    return {std::clamp((px.x() - f.x) / std::max(1, f.w), 0., 1.), std::clamp((px.y() - f.y) / std::max(1, f.h), 0., 1.)};
}

void MainWindow::pressBurn(const QPointF &px) {
    if (m_burn->setup().where != BurnSetup::Box) return;
    if (m_player->playing()) m_player->pause();
    const core::Spot q = burnSpot(px);
    const int hit = burnHit(px);
    m_burnPull.emplace();
    m_burnPull->was = m_burnBox;
    m_burnPull->from = q;
    m_burnPull->whole = hit == 4;
    // Угол тянется от противоположного; мимо рамки — новая
    if (hit >= 0 && hit < 4) m_burnPull->from = {hit == 1 || hit == 2 ? m_burnBox->x0 : m_burnBox->x1, hit >= 2 ? m_burnBox->y0 : m_burnBox->y1};
}

void MainWindow::pullBurn(const QPointF &px) {
    if (!m_burnPull) return;
    const core::Spot q = burnSpot(px), &a = m_burnPull->from;
    if (m_burnPull->whole) {
        core::Part b = *m_burnPull->was;
        const double x = std::clamp(q.x - a.x, -b.x0, 1 - b.x1), y = std::clamp(q.y - a.y, -b.y0, 1 - b.y1);
        m_burnBox = core::Part{b.x0 + x, b.y0 + y, b.x1 + x, b.y1 + y};
    } else m_burnBox = core::Part{std::min(a.x, q.x), std::min(a.y, q.y), std::max(a.x, q.x), std::max(a.y, q.y)};
    showGrips(m_workspace->project());
}

void MainWindow::dropBurn(const QPointF &px) {
    if (!m_burnPull) return;
    pullBurn(px);
    // Просто щелчок или рамка в полоску — остаётся прежняя
    const core::Rect f = m_player->frameRect();
    const double k = m_preview->devicePixelRatioF();
    if (m_burnBox && (wideOf(*m_burnBox) * f.w < 8 * k || highOf(*m_burnBox) * f.h < 8 * k)) m_burnBox = m_burnPull->was;
    m_burnPull.reset();
    m_burn->setBoxed(m_burnBox.has_value());
    showGrips(m_workspace->project());
    showHint();
}

QCursor MainWindow::overBurn(const QPointF &px) const {
    if (m_burn->setup().where != BurnSetup::Box) return QCursor(Qt::ArrowCursor);
    const int hit = burnHit(px);
    return QCursor(hit < 0 ? Qt::CrossCursor : hit == 4 ? Qt::SizeAllCursor : hit % 2 ? Qt::SizeBDiagCursor : Qt::SizeFDiagCursor);
}

// ---------------------------------------------------------------- поиск

void MainWindow::startBurned(const core::Part &region, const core::BurnedLook &look) {
    const int model = m_library->find("pp-ocrv6");
    if (model < 0) return;
    // Пока нейросеть скачивалась, проект мог измениться: что искать, смотрится заново
    m_library->need(tx("burn.need"), tx("read.need.note"), {model}, {tx("burn.run"), [this, region, look, model, of = std::pair{m_workspace->session().opened(), m_workspace->at()}] {
        if (!m_workspace->hasProject() || !(m_workspace->session().opened() == of.first) || !(m_workspace->at() == of.second) || refuseBurned()) return;
        auto l = std::make_shared<Burning>();
        bool lost = false;
        l->was = burnedView(lost);
        l->project = of.first;
        l->at = of.second;
        l->look = look;
        l->ranged = core::rangeOf(l->was).has_value();
        m_burning = l;
        const core::Grid g(l->was);
        neuro::BurnedJob job;
        job.where = core::burnedWhere(l->was);
        job.fps = double(g.num) / double(g.den);
        job.region = region;
        TaskSpec t;
        t.lane = core::TaskLane::Gpu;
        t.kind = "burned";
        t.text = {tx("burn.task"), tx("burn.task.note"), tx("burn.task.stop"), tx("burn.task.stop.text"), tx("burn.task.busy"), tx("burn.task.busy.text"), tx("burn.task.name")};
        t.work = [l, job, bench = m_bench, see = sight ? sight() : neuro::realSight(m_library->file(model, "")), indexes = &m_player->stage().indexes(), card = m_player->stage().baker() ? m_player->stage().baker()->card() : std::nullopt](TaskControl &c) mutable {
            l->began = core::nowMs();
            try {
                player::Reel reel(*indexes, card, core::burnedStage(l->was, 960));
                job.picture = [&reel, stop = c.stop()](std::int64_t n) { return reel.frame(n, stop); };
                l->find = std::make_unique<neuro::BurnedFinder>(std::move(job), see);
                const auto done = bench->work(c.stop(), [&](neuro::Room &r) {
                    l->find->run(r, [&](const neuro::BurnedDoing &d) {
                        c.part(d.part);
                        c.doing(d.loading ? tx("read.do.load") : d.of ? tx("burn.do.edges").arg(d.now).arg(d.of) : tx("burn.do.find").arg(d.found));
                    });
                });
                l->gpu = done.gpu;
            } catch (const neuro::Stopped &) {
            } catch (const std::exception &) {
                if (!c.stopped()) { l->broken = true; core::warn("burned.failed"); }
            }
            l->began = core::nowMs() - l->began;   // дальше — сколько заняло
        };
        t.done = [this, l](bool stopped) {
            m_burning.reset();
            if (!m_workspace->hasProject() || !(m_workspace->session().opened() == l->project)) return;
            m_voice->later([this, l, stopped] { if (m_workspace->hasProject() && m_workspace->session().opened() == l->project) burnedFound(*l, stopped); });
        };
        m_tasks->start(std::move(t));
    }});
}

void MainWindow::burnedFound(const Burning &l, bool stopped) {
    using K = core::MessageKind;
    const std::vector<core::Burned> none;
    const auto &all = l.find ? l.find->done() : none;
    core::note("burned", {{"ms", l.began}, {"gpu", l.gpu}, {"found", std::int64_t(all.size())}, {"frames", std::int64_t(l.find ? l.find->looked() : 0)}});
    writeOpen();                                   // надписи встают рядом: печатать не мешают
    const core::Project now = viewAt(l.at);
    const core::Grid g(l.was);
    std::vector<core::Burned> keep;
    for (const core::Burned &b : all) if (now.settings() && core::Grid(now).num == g.num && core::Grid(now).den == g.den && core::sameUnder(l.was, now, g.time(b.from)) && core::sameUnder(l.was, now, g.time(std::max(b.from, b.to - 1)))) keep.push_back(b);
    const int n = int(keep.size()), moved = int(all.size()) - n;
    if (n) {
        core::PlacedBurned placed = core::placeBurned(now, keep, l.look, core::Names{.subs = tx("track.subs").toStdString(), .masks = tx("track.masks").toStdString()});
        if (!editAt(l.at, std::move(placed.project), tx("step.burned").arg(n))) return;
    }
    const MessageAction again{tx("burn.again"), [this] { findBurned(); }, [this, id = l.project] { return m_editing && m_workspace->hasProject() && m_workspace->session().opened() == id && !m_burning.lock(); }};
    const QString part = n ? tx("burn.part").arg(n) : QString();
    if (l.broken) tell(K::Error, tx("burn.failed"), n ? part : tx("read.no.net.text"), {again}, false, false, l.began);
    else if (stopped) tell(K::Info, tx("burn.stopped"), part, {}, false, false, l.began);
    else if (n) tell(K::Done, tx("burn.done").arg(n), tx(l.look.cues ? "burn.done.cues" : "burn.done.masks"), {}, false, false, l.began);
    else if (!moved) tell(K::Info, tx(l.ranged ? "burn.empty.range" : "burn.empty"), tx("burn.empty.text"), {}, false, false, l.began);
    if (moved) m_messages->show(K::Info, tx(n ? "burn.moved" : "burn.moved.all"), {}, {again});
}
