// «Прочитать текст в рамке…»: обвести место на видео — нейросеть прочитает его и создаст реплику. Правила — в core/frametext
#include "eyes.h"
#include "frametext.h"
#include "library.h"
#include "log.h"
#include "burnwindow.h"
#include "mainwindow.h"
#include "voiceover.h"
#include <QApplication>
#include <QClipboard>
#include <future>

struct MainWindow::ReadingFrame {
    core::Id project, at;
    std::int64_t time = 0;
    double scale = 1;                              // во сколько раз кадр крупнее проекта
    core::Part box;                                // что обвели; потом — где нашёлся текст
    player::Still::Shot shot;
    std::shared_ptr<player::Still> still;
    std::string text;
    enum { Fine, NoVideo, NoShot, NoNet } why = Fine;
};

// Кадр под курсором; в самом конце ролика виден последний
std::int64_t MainWindow::frameSeen() const {
    const core::Project &p = m_workspace->project();
    const core::Grid g(p);
    return g.time(g.frame(std::clamp<std::int64_t>(m_player->place(), 0, std::max<std::int64_t>(0, core::projectEnd(p) - 1))));
}

void MainWindow::readFrame() {
    if (!m_editing || m_voice->refuse()) return;
    if (m_burn) m_burn->close();
    if (m_readingFrame.lock()) return void(m_messages->show(core::MessageKind::Info, tx("read.busy")));
    if (m_player->empty() || !core::clipOnTop(m_workspace->project(), frameSeen())) return void(m_messages->show(core::MessageKind::Info, tx("read.no.video"), tx("read.no.video.text")));
    aimBox({});
}

void MainWindow::aimBox(const core::Id &cut) {
    if (m_player->playing()) m_player->pause();
    setPencil(false);
    finishText(true);
    setForming({}, Forming::None);
    if (m_take) stopTake();
    setMaskDraw({});
    setMaskPen(CleanTab::Pen::None);
    setMaskPull(CleanTab::Pull::None);
    m_frameBox.emplace(FrameBox{{}, {}, cut});
    m_preview->setFocus();
    showGrips(m_workspace->project());
    showHint();
}

bool MainWindow::stopFrameBox() {
    if (!m_frameBox) return false;
    m_frameBox.reset();
    m_preview->unsetCursor();
    showGrips(m_workspace->project());
    showHint();
    return true;
}

void MainWindow::frameBoxPull(const QPointF &px, bool begin) {
    const auto s = m_workspace->project().settings();
    core::Spot q = spotAt(px);
    q = {std::clamp(q.x, 0., double(s->width)), std::clamp(q.y, 0., double(s->height))};
    if (begin) m_frameBox->from = q;
    if (!m_frameBox->from) return;
    m_frameBox->to = q;
    showGrips(m_workspace->project());
}

void MainWindow::frameBoxDrop(const QPointF &px) {
    if (!m_frameBox->from) return;
    frameBoxPull(px, false);
    const core::Spot a = *m_frameBox->from, b = *m_frameBox->to;
    const auto s = m_workspace->project().settings();
    const double k = double(m_player->frameRect().w) / s->width / m_preview->devicePixelRatioF();
    if (const core::Id cut = m_frameBox->cut) {
        const bool click = std::max(std::abs(a.x - b.x), std::abs(a.y - b.y)) * k < 4;
        return cutAround(cut, a, b, click);
    }
    if (std::max(std::abs(a.x - b.x), std::abs(a.y - b.y)) * k < 4) { m_frameBox.emplace(); return showGrips(m_workspace->project()); }       // просто щелчок — ждём рамку
    stopFrameBox();
    readBox({std::min(a.x, b.x) / s->width, std::min(a.y, b.y) / s->height, std::max(a.x, b.x) / s->width, std::max(a.y, b.y) / s->height});
}

void MainWindow::readBox(const core::Part &box) {
    if (m_voice->refuse()) return;
    const core::Project &p = m_workspace->project();
    const std::int64_t at = frameSeen();
    const auto clip = core::clipOnTop(p, at);
    if (!clip || m_player->missing().contains(clip->media)) return void(m_messages->show(core::MessageKind::Info, tx("read.nothing.under")));
    auto l = std::make_shared<ReadingFrame>();
    l->project = m_workspace->session().id();
    l->at = m_workspace->at();
    l->time = at;
    l->box = box;
    l->scale = core::shotScale(p, box);
    l->shot.project = core::clipAlone(p, clip->id, l->scale);
    l->shot.time = at;
    l->shot.film = l->shot.clear = true;           // где видео нет, кадр прозрачный
    const int model = m_library->find("pp-ocrv6");
    if (model < 0) return;
    m_library->need(tx("read.need"), tx("read.need.note"), {model}, {tx("read.again"), [this, l, model] {
        if (!m_editing || !(m_workspace->session().id() == l->project) || m_readingFrame.lock()) return;
        l->still = std::make_shared<player::Still>(m_player->stage().indexes(), [card = m_player->stage().baker() ? m_player->stage().baker()->card() : std::nullopt] { return card; });
        m_readingFrame = l;
        const neuro::Sight see = sight ? sight() : neuro::realSight(m_library->file(model, ""));
        TaskSpec t;
        t.lane = core::TaskLane::Free;             // секунда работы: очереди за видеокартой не ждёт
        t.kind = "read";
        t.window = false;
        t.ask = false;
        t.text = {tx("read.task"), {}, tx("read.stop"), tx("read.stop.text"), tx("read.running"), tx("read.running.text")};
        t.work = [l, see, bench = m_bench](TaskControl &c) { read(*l, see, *bench, c); };
        t.done = [this, l](bool stopped) {
            m_readingFrame.reset();
            l->still.reset();                      // видеопамять — тем, кто работает
            if (stopped || !(m_workspace->session().id() == l->project)) return;
            m_voice->later([this, l] { if (m_workspace->session().id() == l->project) frameRead(*l); });
        };
        m_tasks->start(std::move(t));
    }});
}

void MainWindow::read(ReadingFrame &l, const neuro::Sight &see, neuro::Bench &bench, TaskControl &c) {
    c.doing(tx("read.do.frame"));
    struct Got { int w = 0, h = 0; std::vector<std::uint32_t> dots; };
    const auto promise = std::make_shared<std::promise<Got>>();
    auto shot = promise->get_future();
    l.still->ask(l.shot, [promise](int w, int h, std::vector<std::uint32_t> dots) { promise->set_value({w, h, std::move(dots)}); });
    while (shot.wait_for(std::chrono::milliseconds(20)) != std::future_status::ready) if (c.stopped()) return;
    const Got got = shot.get();
    l.shot = {};
    if (got.w <= 0) { l.why = ReadingFrame::NoShot; return; }
    const core::Cell cell{int(std::floor(l.box.x0 * got.w)), int(std::floor(l.box.y0 * got.h)), std::min(got.w, int(std::ceil(l.box.x1 * got.w))), std::min(got.h, int(std::ceil(l.box.y1 * got.h)))};
    if (cell.w() < 4 || cell.h() < 4) return;
    core::Dots d{cell.w(), cell.h(), {}};
    d.rgb.reserve(std::size_t(d.w) * std::size_t(d.h) * 3);
    bool any = false;
    for (int y = cell.y0; y < cell.y1; ++y) for (int x = cell.x0; x < cell.x1; ++x) {
        const std::uint32_t v = got.dots[std::size_t(y) * std::size_t(got.w) + std::size_t(x)];
        any = any || v >> 24;
        for (const int by : {16, 8, 0}) d.rgb.push_back(std::uint8_t(v >> by));
    }
    if (!any) { l.why = ReadingFrame::NoVideo; return; }
    const double k = core::readingScale(std::max(1, int(d.w / l.scale)), std::max(1, int(d.h / l.scale))) / l.scale;
    d = core::resized(d, std::max(8, int(std::lround(d.w * k))), std::max(8, int(std::lround(d.h * k))));
    try {
        const std::int64_t began = core::nowMs();
        std::vector<core::ReadLine> lines;
        const auto done = bench.work(c.stop(), [&](neuro::Room &r) {
            c.doing(tx("read.do.load"));
            see.load(r);
            c.doing(tx("read.do.text"));
            lines = see.read(r, d, .35);
            core::dropSpecks(lines);
        });
        const auto blocks = core::blocksOf(std::move(lines), d.h);
        core::note("read.frame", {{"ms", core::nowMs() - began}, {"gpu", done.gpu}, {"blocks", std::int64_t(blocks.size())}});
        if (blocks.empty()) return;
        core::Cell all = blocks[0].at;
        for (const core::ReadBlock &b : blocks) {
            all = {std::min(all.x0, b.at.x0), std::min(all.y0, b.at.y0), std::max(all.x1, b.at.x1), std::max(all.y1, b.at.y1)};
            l.text += (l.text.empty() ? "" : "\n") + b.text;
        }
        const auto x = [&](int v) { return (cell.x0 + double(v) * cell.w() / d.w) / got.w; };
        const auto y = [&](int v) { return (cell.y0 + double(v) * cell.h() / d.h) / got.h; };
        l.box = {x(all.x0), y(all.y0), x(all.x1), y(all.y1)};
    } catch (const neuro::Stopped &) {
    } catch (const std::exception &) {
        l.why = ReadingFrame::NoNet;
        core::warn("read.failed");
    }
}

void MainWindow::frameRead(ReadingFrame &l) {
    using R = ReadingFrame;
    if (l.why == R::NoVideo) return void(m_messages->show(core::MessageKind::Info, tx("read.nothing.under")));
    if (l.why != R::Fine) return void(m_messages->show(core::MessageKind::Error, tx(l.why == R::NoShot ? "read.no.shot" : "read.no.net"), l.why == R::NoNet ? tx("read.no.net.text") : QString()));
    if (l.text.empty()) return void(m_messages->show(core::MessageKind::Info, tx("read.empty"), tx("read.empty.text")));
    if (m_cues) { m_cues->finish(true); finishText(true); }
    core::Project p = viewAt(l.at);
    if (!p.settings()) return;                     // составной клип удалили
    const core::Id id = core::addRead(p, l.time, l.text, l.box);
    if (!editAt(l.at, std::move(p), tx("step.read"))) return;
    QApplication::clipboard()->setText(QString::fromStdString(l.text));
    if (m_workspace->at() == l.at) { setTab(Tab::Subs); m_timeline->setPicked(m_timeline->unit(id)); }
    m_messages->show(core::MessageKind::Done, tx("read.done"), tx("read.done.text"));
}

MenuItem MainWindow::readItem() {
    MenuItem i;
    i.text = tx("mask.read");
    i.run = [this] { readFrame(); };
    return i;
}
