// «Стереть» в окне: чем дорисовывать, когда предложить скачать нейросеть и что сказать, если не вышло
#include "compound.h"
#include "eraser.h"
#include "fills.h"
#include "log.h"
#include "mainwindow.h"
#include "voiceover.h"
#include <chrono>

// Сколько секунд уходит на один квадрат: из потоков счёта — в прикидку рендера
struct MainWindow::EraseSpeed { std::atomic<double> tile{0}; };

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
    connect(m_library, &Library::changed, this, [this] { lookEraser(); });
    lookEraser();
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

// Просмотру понадобилась нейросеть, а её нет: предлагается один раз за сеанс
void MainWindow::offerEraser() {
    if (!m_editing || m_player->playing() || m_voice->active()) { m_eraseAsked = false; return; }
    lookEraser();
    whenFree([this] { if (m_editing && !m_fills->able()) m_library->need(tx("erase.need"), tx("erase.need.note"), {m_library->find("lama")}, {}); });
}

// Ролику, кадру и обложке без нейросети нельзя: в файл ушло бы размытие. Правда — сначала вопрос и скачивание
bool MainWindow::needEraser(const core::Project &p, std::int64_t from, std::int64_t to, const Library::Wanted &w) {
    if (core::eraseWork(p, from, to) <= 0) return false;
    lookEraser();
    if (m_fills->able()) return false;
    m_eraseAsked = true;
    m_library->need(tx("erase.need"), tx("erase.need.note"), {m_library->find("lama")}, w);
    return true;
}

double MainWindow::eraseSeconds(const core::Project &p, const core::RenderSpan &s) {
    if (const double now = m_eraseSpeed->tile; now > 0) m_settings.set(QStringLiteral("eraseTile"), now);
    return core::eraseWork(p, s.from, s.to) * std::clamp(m_settings.value(QStringLiteral("eraseTile")).toDouble(.25), .01, 60.);
}
