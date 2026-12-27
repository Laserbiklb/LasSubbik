#include "shooter.h"
#include "baker.h"
#include "erasing.h"
#include "stage.h"
#include <cstring>

namespace player {

LUID cardOf(ID3D11Device *device) {
    Microsoft::WRL::ComPtr<IDXGIDevice> dxgi;
    Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC d{};
    if (device && SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dxgi))) && SUCCEEDED(dxgi->GetAdapter(&adapter)) && SUCCEEDED(adapter->GetDesc(&d))) return d.AdapterLuid;
    return {};
}

Shooter::Shooter(Indexes &indexes) : m_indexes(indexes) {}
Shooter::~Shooter() { close(); }
void Shooter::close() {
    if (m_stage) m_stage->setHooks({}, {});
    m_stage.reset();
    m_context.Reset();
    m_device.Reset();
}
bool Shooter::lost() const { return m_device && m_device->GetDeviceRemovedReason() != S_OK; }

bool Shooter::shoot(const LUID &card, const Shot &s, core::Pixels &out, std::stop_token stop, const std::function<bool()> &aside) {
    if (lost()) close();
    if (!m_device && !quietDevice(card, m_device, m_context)) return false;
    if (m_stage && (m_w != s.w || m_h != s.h || m_grid.num != s.grid.num || m_grid.den != s.grid.den || m_grid.shift != s.grid.shift)) { m_stage->setHooks({}, {}); m_stage.reset(); }
    const bool fresh = !m_stage;
    if (fresh) {
        m_stage = std::make_unique<Stage>(m_indexes);
        m_stage->setFilm({{s.w, s.h, 0, 0, s.w, s.h}, s.grid, false}, false);
        m_stage->setHooks([this] { { std::lock_guard g(m_lock); m_came = true; } m_wake.notify_all(); }, {});
        m_w = s.w;
        m_h = s.h;
        m_grid = s.grid;
    }
    if (fresh || m_version != s.version || m_under != s.under) {
        m_stage->setProject(core::videoUnder(*s.project, s.under));
        m_version = s.version;
        m_under = s.under;
    }
    engine::Composer::Image image;
    for (double end = engine::nowMs() + 30000;;) {
        m_came = false;
        if (m_stage->film(m_device.Get(), m_context.Get(), s.frame, image)) break;
        if (stop.stop_requested() || lost()) return false;
        // Внутри составного клипа — своё «Стереть»: пока считается, ждём
        if ((aside && aside()) || m_stage->filling()) end = engine::nowMs() + 30000;
        if (engine::nowMs() > end) return false;
        m_context->Flush();
        std::unique_lock g(m_lock);
        m_wake.wait_for(g, stop, std::chrono::milliseconds(20), [&] { return bool(m_came); });
    }
    out.w = image.width;
    out.h = image.height;
    out.data.resize(std::size_t(out.w) * std::size_t(out.h));
    return m_stage->composer()->save(image, [&](const void *data, std::size_t pitch) {
        for (int y = 0; y < out.h; ++y) std::memcpy(&out.data[std::size_t(y) * std::size_t(out.w)], static_cast<const char *>(data) + std::size_t(y) * pitch, std::size_t(out.w) * 4);
        return true;
    }) && out.w == s.w && out.h == s.h;
}

}  // namespace player
