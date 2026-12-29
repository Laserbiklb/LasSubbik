// «Стереть» в окне: чем дорисовывать, когда предложить скачать нейросеть и что сказать, если не вышло
#include "compound.h"
#include "computer.h"
#include "eraser.h"
#include "fills.h"
#include "log.h"
#include "mainwindow.h"
#include "painter.h"
#include "refiner.h"
#include "voiceover.h"
#include <chrono>

// Сколько секунд уходит на один квадрат: из потоков счёта — в прикидку рендера
struct MainWindow::EraseSpeed { std::atomic<double> tile{0}, sheet{0}, best{0}; };      // sheet — кадр «Хорошо» самого большого участка

void MainWindow::makeErase() {
    m_eraseSpeed = std::make_shared<EraseSpeed>();
    m_fills = std::make_shared<player::Fills>();
    const auto here = [this](auto f) { QMetaObject::invokeMethod(this, std::move(f), Qt::QueuedConnection); };
    m_fills->onBusy = [this, here](bool on) { here([this, on] { m_erasing = on; showHint(); }); };
    m_fills->onTrouble = [this, here](const std::string &why) { here([this, why] {
        core::warn("erase.failed");
        m_messages->show(core::MessageKind::Error, tx("erase.failed"), tx("erase.failed.text"));
    }); };
    m_fills->onAsked = [this, here] { if (!m_eraseAsked.exchange(true)) here([this] { offerEraser(); }); };
    m_player->stage().indexes().fills = m_fills;
    connect(m_library, &Library::changed, this, [this] { lookEraser(); lookPainter(); });
    lookEraser();
    makePainter();
}

// Модель появилась или её удалили
void MainWindow::lookEraser() {
    const int i = m_library->find("lama");
    const bool can = fillNet || (i >= 0 && m_library->item(i).state == Library::State::Ready);
    if (can == m_fills->able()) return;
    if (!can) return m_fills->setNet({});
    if (fillNet) return m_fills->setNet(fillNet());
    // Свой помощник: просмотр не ждёт, пока другая нейросеть распознаёт или переводит
    if (!m_eraseBench) m_eraseBench = std::make_shared<neuro::Bench>();
    m_fills->setNet([bench = m_eraseBench, speed = m_eraseSpeed, file = m_library->file(i, "lama_fp32.onnx")](const std::vector<core::FillSheet> &in, std::stop_token stop) {
        const bool warm = bench->loaded();
        const auto from = std::chrono::steady_clock::now();
        auto r = neuro::erased(*bench, file, in, stop);
        const double one = std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count() / double(std::max<std::size_t>(1, in.size()));
        if (warm) { const double was = speed->tile; speed->tile = was > 0 ? was * .8 + one * .2 : one; }       // первый раз — вместе с загрузкой
        return r;
    });
}

// ---------------------------------------------------------------- «Хорошо»

namespace { constexpr const char *kNoCard = "no card"; constexpr double kSheet = core::kPaintDots; }
static void learn(std::atomic<double> &speed, double one) { const double was = speed; speed = was > 0 ? was * .7 + one * .3 : one; }

void MainWindow::makePainter() {
    m_paints = std::make_shared<player::Paints>(m_player->stage().indexes());
    const auto here = [this](auto f) { QMetaObject::invokeMethod(this, std::move(f), Qt::QueuedConnection); };
    // Нет видеокарты, не хватило памяти, модель не загрузилась: до конца сеанса — «Быстро», плашка одна
    m_paints->onBroken = [this, here](const std::string &why) { here([this, none = why == kNoCard] {
        m_messages->show(core::MessageKind::Info, tx(none ? "paint.nocard" : "paint.broken"), tx("paint.broken.text"));
        if (m_paintBench) m_paintBench->release();
        showClean();
    }); };
    m_paints->onBestBroken = [this, here](const std::string &) { here([this] {
        m_messages->show(core::MessageKind::Info, tx("paint.best.broken"), tx("paint.broken.text"));
        if (m_paintBench) m_paintBench->release();
        showClean();
    }); };
    m_paints->onAsked = [this, here](bool best) { if (!(best ? m_bestAsked : m_paintAsked).exchange(true)) here([this] { offerEraser(); }); };
    m_paints->onChanged = [this, here] { if (!m_paintNews.exchange(true)) here([this] { m_paintNews = false; showPaint(); }); };
    m_paints->onFree = [this] { if (m_paintBench) m_paintBench->release(); };
    m_player->stage().indexes().paints = m_paints;
    connect(m_player, &Player::moved, this, [this] { m_paints->setCursor(m_workspace->at(), m_player->place()); });
    connect(m_player, &Player::stateChanged, this, [this] { m_paints->setPlaying(m_player->playing()); });
    connect(m_tasks, &Tasks::changed, this, [this] { holdPaint(); });
    connect(m_voice, &VoiceOver::changed, this, [this] { holdPaint(); });
    lookPainter();
    placePaints();
}

void MainWindow::lookPainter() {
    // «Максимум»
    const int b = m_library->find("diffueraser");
    if (const bool can = bestNet || (canRefine() && m_library->item(b).state == Library::State::Ready); can != m_paints->best() && !m_paints->bestBroken()) {
        if (!can) m_paints->setBest({});
        else if (bestNet) m_paints->setBest(bestNet());
        else {
            if (!m_paintBench) m_paintBench = std::make_shared<neuro::Bench>();
            m_paints->setBest([bench = m_paintBench, speed = m_eraseSpeed, dots = neuro::refineDots(videoMemory(true)), folder = m_library->file(b, "unet.onnx").parent_path()](const std::vector<core::Pixels> &in, const std::vector<core::Hole> &holes, const std::vector<core::Pixels> &prior, std::stop_token stop) {
                const auto from = std::chrono::steady_clock::now();
                auto r = neuro::refined(*bench, folder, in, holes, prior, stop, {}, dots);
                learn(speed->best, std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count() / double(in.size()) / std::min(1., double(in[0].w) * in[0].h / dots));
                return r;
            });
        }
    }
    // Нужны обе: что ни в одном кадре не открылось, дорисовывает «Быстро». Без неё готовые куски остались бы с пятном
    const int i = m_library->find("propainter"), l = m_library->find("lama");
    const bool can = paintNet || (i >= 0 && l >= 0 && !m_library->models()[std::size_t(i)].files.empty() && m_library->item(i).state == Library::State::Ready && m_library->item(l).state == Library::State::Ready);
    if (can != m_paints->missing()) return;                // уже так
    if (!can) return m_paints->setNet({});
    if (paintNet) return m_paints->setNet(paintNet());
    if (!m_paintBench) m_paintBench = std::make_shared<neuro::Bench>();       // свой: «Быстро» на паузе не ждёт куска
    if (!m_eraseBench) m_eraseBench = std::make_shared<neuro::Bench>();
    m_paints->setNet([bench = m_paintBench, quick = m_eraseBench, lama = m_library->file(l, "lama_fp32.onnx"), speed = m_eraseSpeed, folder = m_library->file(i, "raft_look.onnx").parent_path()](const std::vector<core::Pixels> &in, const std::vector<core::Hole> &holes, std::stop_token stop) {
        const bool warm = bench->loaded();                 // первый кусок ждёт загрузки: скорость по нему не узнать
        if (!warm && bench->cards(stop).empty()) throw neuro::NoCard(kNoCard);
        const auto from = std::chrono::steady_clock::now();
        auto r = neuro::painted(*bench, folder, in, holes, stop, {}, false, nullptr, [&](const std::vector<core::FillSheet> &x) { return neuro::erased(*quick, lama, x, stop); });
        const double one = std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count() / double(in.size()) / (double(in[0].w) * in[0].h / kSheet);
        if (warm) learn(speed->sheet, one);
        return r;
    });
}

bool MainWindow::canPaint() const {
    if (paintNet) return m_paints->able();
    const int i = m_library->find("propainter");
    return i >= 0 && !m_library->models()[std::size_t(i)].files.empty() && (m_paints->able() || m_paints->missing());
}
bool MainWindow::canRefine() const {
    if (!canPaint() || m_paints->bestBroken()) return false;
    if (bestNet) return true;
    const int i = m_library->find("diffueraser");
    return i >= 0 && !m_library->models()[std::size_t(i)].files.empty() && videoMemory(true) >> 20 >= 11500;       // у карт «12 ГБ» своей памяти чуть меньше
}
bool MainWindow::goodByDefault() const { return canPaint() && videoMemory() >> 20 >= 3600; }

// Куски едут вместе с проектом. Открыт только для чтения — новые в кэше, готовые берутся и оттуда, и оттуда
void MainWindow::placePaints() {
    if (!m_paints) return;
    core::Session &s = m_workspace->session();
    if (!m_workspace->hasProject()) return m_paints->shelf().setFolders({});
    const core::fs::path own = s.dataFolder() / "clean";
    if (!s.readOnly()) return m_paints->shelf().setFolders({own}, [data = s.dataFolder(), id = s.id(), saved = !s.file().empty()] { std::error_code ec; core::fs::create_directories(data, ec); if (saved) core::markDataFolder(data, id); });
    const core::fs::path service = m_library->serviceFolder();
    m_paints->shelf().setFolders({service.empty() ? service : service / s.id().text() / "clean", own}, [cache = core::Cache(service), id = s.id().text(), name = s.name()] { cache.project(id, name, core::nowMs()); });
}

// Проект записан: кусков, которые ему не нужны и в этот раз не понадобились, больше нет
void MainWindow::sweepPaints() {
    if (const auto need = m_paints->needed(); need && !m_workspace->session().readOnly()) report::background(this, [paints = m_paints, need = *need] { paints->shelf().sweep(need); }, [] {});
}

void MainWindow::holdPaint() {
    bool busy = m_voice->active() || m_cutting;
    for (const core::Task *t : m_tasks->list().ordered()) busy = busy || t->group == core::TaskGroup::Render || (t->group == core::TaskGroup::Hand && (t->lane == core::TaskLane::Gpu || t->kind == "follow" || t->kind == "read" || t->kind == "better"));
    m_paints->setHold(busy);
}

// Полоски на масках и строка внизу
void MainWindow::showPaint() {
    auto all = std::make_shared<engine::TimelineScene::Paints>();
    if (m_paints->able() || !m_paints->missing()) for (const auto &[id, list] : *m_paints->spans())
        for (const auto &x : list) (*all)[id].push_back({double(x.from) / double(core::kFlicks), double(x.to) / double(core::kFlicks), x.ready});
    m_timeline->setPaints(std::move(all));
    if (m_paintTask || !m_paints->state().left) return;
    TaskSpec t;
    t.group = core::TaskGroup::Background;
    t.kind = "paint";
    t.window = false;
    t.project = false;
    t.ask = false;
    t.askAfter = INT_MAX;                                  // останавливается без вопроса: готовое остаётся
    t.text.name = tx("mask.erase");
    t.text.note = tx("paint.note");
    t.work = [paints = m_paints, text = tx("paint.left")](TaskControl &c) {
        for (int empty = 0; !c.stopped() && empty < 5; std::this_thread::sleep_for(std::chrono::milliseconds(100))) {
            const int left = paints->state().left;
            empty = left ? 0 : empty + 1;
            if (left) c.doing(text.arg(left));
        }
    };
    t.done = [this](bool stopped) {
        m_paintTask = 0;
        if (stopped) m_paints->refuse();
        showPaint();
    };
    m_paintTask = m_tasks->start(std::move(t));
}

// ---------------------------------------------------------------- скачивание

// Просмотру понадобилась нейросеть, а её нет: предлагается один раз за сеанс
void MainWindow::offerEraser() {
    if (!m_editing || m_player->playing() || m_voice->active()) { m_eraseAsked = m_paintAsked = m_bestAsked = false; return; }
    lookEraser();
    lookPainter();
    whenFree([this] {
        QList<int> which;
        if (!m_fills->able()) which << m_library->find("lama");
        if (m_paintAsked && m_paints->missing() && canPaint()) which << m_library->find("propainter");
        if (m_bestAsked && !m_paints->best() && canRefine()) which << m_library->find("diffueraser");
        if (m_editing && !which.isEmpty()) { m_eraseAsked = true; m_library->need(tx("erase.need"), tx("erase.need.note"), which, {}); }
    });
}

// Ролику, кадру и обложке без нейросети нельзя: в файл ушло бы размытие. Правда — сначала вопрос и скачивание
bool MainWindow::needEraser(const core::Project &p, std::int64_t from, std::int64_t to, const Library::Wanted &w) {
    if (core::eraseWork(p, from, to) <= 0) return false;
    lookEraser();
    lookPainter();
    QList<int> which;
    const bool good = core::eraseWork(p, from, to, core::EraseWay::Good) > 0, painter = m_paints->able() || (m_paints->missing() && canPaint());      // истина — «Хорошо» и посчитается как «Хорошо»
    if (!m_fills->able() && ((good && !m_paints->able()) || core::eraseWork(p, from, to, core::EraseWay::Fast) > 0)) which << m_library->find("lama");
    if (good && painter && !m_paints->able()) which << m_library->find("propainter");
    if (canRefine() && !m_paints->best() && core::eraseWork(p, from, to, core::EraseWay::Best) > 0) which << m_library->find("diffueraser");
    if (which.isEmpty()) return false;
    m_eraseAsked = m_paintAsked = m_bestAsked = true;
    m_library->need(tx("erase.need"), tx("erase.need.note"), which, w);
    return true;
}

double MainWindow::eraseSeconds(const core::Project &p, const core::RenderSpan &s) {
    if (const double now = m_eraseSpeed->tile; now > 0) m_settings.set(QStringLiteral("eraseTile"), now);
    if (const double now = m_eraseSpeed->sheet; now > 0) m_settings.set(QStringLiteral("eraseSheet"), now);
    if (const double now = m_eraseSpeed->best; now > 0) m_settings.set(QStringLiteral("eraseBest"), now);
    const bool able = m_paints->able();
    double good = able ? m_paints->work(s.from, s.to) / kSheet * std::clamp(m_settings.value(QStringLiteral("eraseSheet")).toDouble(2.5), .02, 600.) : 0;
    if (m_paints->best()) good += std::min(m_paints->work(s.from, s.to, true) / double(neuro::kRefineDots), double(core::Grid(p).frame(s.to) - core::Grid(p).frame(s.from))) * std::clamp(m_settings.value(QStringLiteral("eraseBest")).toDouble(1.5), .02, 600.);
    return good + core::eraseWork(p, s.from, s.to, able ? core::EraseWay::Fast : core::EraseWay::Any) * std::clamp(m_settings.value(QStringLiteral("eraseTile")).toDouble(.25), .01, 60.);
}
