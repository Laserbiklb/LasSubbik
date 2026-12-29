#include "reel.h"
#include "stage.h"
#include <algorithm>

namespace player {

Reel::Reel(Indexes &indexes, std::optional<LUID> card, core::Project p) : m_project(std::move(p)) {
    if (!card || !quietDevice(*card, m_device, m_context)) return;
    if (core::ProjectSettings x = *m_project.settings(); !x.mark.isNull()) { x.mark = {}; m_project.put(std::move(x)); }      // вшитое ищется в самом видео
    const auto s = m_project.settings();
    m_stage = std::make_unique<Stage>(indexes);
    m_stage->setFilm({{s->width, s->height, 0, 0, s->width, s->height}, core::Grid(m_project), false}, false, false);
    m_stage->setHooks([this] { { std::lock_guard g(m_lock); m_ready = true; } m_wake.notify_all(); }, {});
    m_stage->setProject(m_project);
}
Reel::~Reel() { if (m_stage) m_stage->setHooks({}, {}); }

std::shared_ptr<const core::Dots> Reel::frame(std::int64_t n, std::stop_token stop) {
    constexpr std::size_t kKeep = 24;
    if (const auto i = std::find_if(m_kept.begin(), m_kept.end(), [&](const auto &x) { return x.first == n; }); i != m_kept.end()) { m_kept.splice(m_kept.begin(), m_kept, i); return i->second; }
    if (!m_stage) return {};
    engine::Composer::Image image;
    for (const double end = engine::nowMs() + 30000;;) {
        { std::lock_guard g(m_lock); m_ready = false; }
        if (m_stage->film(m_device.Get(), m_context.Get(), n, image)) break;
        if (stop.stop_requested() || m_device->GetDeviceRemovedReason() != S_OK || engine::nowMs() > end) return {};
        m_context->Flush();
        std::unique_lock g(m_lock);
        m_wake.wait_for(g, stop, std::chrono::milliseconds(20), [&] { return m_ready; });
    }
    const auto s = m_project.settings();
    const std::vector<float> dots = m_stage->composer()->read(image);
    const std::size_t all = std::size_t(s->width) * std::size_t(s->height);
    if (dots.size() != all * 4) return {};
    auto r = std::make_shared<core::Dots>();
    r->w = s->width;
    r->h = s->height;
    r->rgb.resize(all * 3);
    for (std::size_t i = 0; i < all; ++i) for (std::size_t c = 0; c < 3; ++c) r->rgb[i * 3 + c] = std::uint8_t(std::clamp(dots[i * 4 + c], 0.f, 1.f) * 255.f + .5f);
    m_kept.push_front({n, r});
    if (m_kept.size() > kKeep) m_kept.pop_back();
    return r;
}

}  // namespace player
