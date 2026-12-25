#include "still.h"
#include "stage.h"

namespace player {
using Microsoft::WRL::ComPtr;

Still::~Still() { m_thread.request_stop(); m_wake.notify_all(); if (m_thread.joinable()) m_thread.join(); }

void Still::ask(Shot s, Done done) {
    {
        std::lock_guard g(m_lock);
        m_next = {std::move(s), std::move(done)};
        if (!m_thread.joinable()) m_thread = std::jthread([this](std::stop_token t) { run(t); });
    }
    m_wake.notify_all();
}

void Still::run(std::stop_token stop) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    std::unique_ptr<Stage> stage;
    std::unique_ptr<engine::Captions> captions;
    std::optional<std::uint64_t> version;
    std::int64_t time = -1;
    std::pair<bool, bool> over;
    while (!stop.stop_requested()) {
        std::pair<Shot, Done> now;
        {
            std::unique_lock g(m_lock);
            // Полминуты ничего не просят — видеопамять отдаём
            if (!m_wake.wait_for(g, stop, std::chrono::seconds(30), [&] { return m_next.has_value(); })) {
                if (stop.stop_requested()) break;
                g.unlock();
                stage.reset(); captions.reset(); context.Reset(); device.Reset(); version.reset();
                g.lock();
                if (!m_wake.wait(g, stop, [&] { return m_next.has_value(); })) break;
            }
            now = std::move(*m_next);
            m_next.reset();
        }
        const Shot &s = now.first;
        const auto fail = [&] { now.second(0, 0, {}); };
        if (device && device->GetDeviceRemovedReason() != S_OK) { stage.reset(); captions.reset(); context.Reset(); device.Reset(); }
        if (!device) {
            const auto card = m_card();
            if (!card || !quietDevice(*card, device, context)) { fail(); continue; }
            captions = std::make_unique<engine::Captions>(device.Get(), context.Get(), letters::systemFonts());
            stage = std::make_unique<Stage>(m_indexes);
            stage->setHooks([this] { { std::lock_guard g(m_lock); m_ready = true; } m_wake.notify_all(); }, {});
            version.reset();
        }
        const auto set = s.project.settings();
        if (!set || set->width <= 0 || set->height <= 0 || s.width <= 0 || s.height <= 0) { fail(); continue; }
        const double k = std::min(double(s.width) / set->width, double(s.height) / set->height);
        const int w = std::max(1, int(std::lround(set->width * k))), h = std::max(1, int(std::lround(set->height * k)));
        const CD3D11_TEXTURE2D_DESC d(DXGI_FORMAT_B8G8R8A8_UNORM, UINT(w), UINT(h), 1, 1, D3D11_BIND_RENDER_TARGET);
        CD3D11_TEXTURE2D_DESC back = d;
        back.BindFlags = 0;
        back.Usage = D3D11_USAGE_STAGING;
        back.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> texture, copy;
        ComPtr<ID3D11RenderTargetView> target;
        if (FAILED(device->CreateTexture2D(&d, nullptr, &texture)) || FAILED(device->CreateRenderTargetView(texture.Get(), nullptr, &target)) || FAILED(device->CreateTexture2D(&back, nullptr, &copy))) { fail(); continue; }
        if (version != s.version || time != s.time || over != std::pair(s.captions, s.mark)) {
            if (version != s.version) stage->setProject(s.project);
            stage->show(s.time);
            stage->setOver({s.captions, s.mark});
            version = s.version;
            time = s.time;
            over = {s.captions, s.mark};
        }
        const float black[4]{0, 0, 0, 1};
        bool newer = false;
        for (const double end = engine::nowMs() + 5000; !newer && !stop.stop_requested();) {
            { std::lock_guard g(m_lock); m_ready = false; }
            context->ClearRenderTargetView(target.Get(), black);
            stage->paint(device.Get(), context.Get(), target.Get(), {0, 0, w, h}, engine::nowMs());
            if (stage->stats().exact || engine::nowMs() > end) break;
            context->Flush();
            std::unique_lock g(m_lock);
            m_wake.wait_for(g, stop, std::chrono::milliseconds(20), [&] { return m_ready || m_next; });
            newer = m_next.has_value();
        }
        if (newer || stop.stop_requested()) continue;      // просят уже другое
        if (s.caption) captions->draw(target.Get(), {0, 0, w, h}, w, h, s.caption->first, s.caption->second, set->width, set->height);
        context->CopyResource(copy.Get(), texture.Get());
        D3D11_MAPPED_SUBRESOURCE m;
        if (FAILED(context->Map(copy.Get(), 0, D3D11_MAP_READ, 0, &m))) { fail(); continue; }
        std::vector<std::uint32_t> out(std::size_t(w) * std::size_t(h));
        for (int y = 0; y < h; ++y) std::memcpy(out.data() + std::size_t(y) * std::size_t(w), static_cast<const char *>(m.pData) + std::size_t(y) * m.RowPitch, std::size_t(w) * 4);
        context->Unmap(copy.Get(), 0);
        now.second(w, h, std::move(out));
    }
}

}  // namespace player
