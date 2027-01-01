#include <cstdio>
#include <string>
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

void Still::rest() {
    { std::lock_guard g(m_lock); m_next.reset(); m_rest = true; }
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
            if (!m_wake.wait_for(g, stop, std::chrono::seconds(30), [&] { return m_next.has_value() || m_rest; }) || std::exchange(m_rest, false)) {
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
        const double t0 = engine::nowMs(); std::printf("  [снимок] начал\n");
        const auto fail = [&] { now.second(0, 0, {}); };
        if (device && device->GetDeviceRemovedReason() != S_OK) { stage.reset(); captions.reset(); context.Reset(); device.Reset(); }
        if (!device) {
            const auto card = m_card();
            if (!card || !quietDevice(*card, device, context)) { fail(); continue; }
            std::printf("  [снимок] устройство %.0f\n", engine::nowMs() - t0);
            captions = std::make_unique<engine::Captions>(device.Get(), context.Get(), letters::systemFonts());
            stage = std::make_unique<Stage>(m_indexes);
            stage->setHooks([this] { { std::lock_guard g(m_lock); m_ready = true; } m_wake.notify_all(); }, {});
            version.reset();
        }
        if (s.film) { film(s, now.second, device.Get(), context.Get(), stop); continue; }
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
            stage->setOver({s.captions, s.mark, s.captions, true, s.mark});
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

// Тот же путь, что у рендера: кадр ждёт свои файлы и надписи, черновым не бывает
void Still::film(const Shot &s, const Done &done, ID3D11Device *device, ID3D11DeviceContext *context, const std::stop_token &stop) {
    const auto set = s.project.settings();
    const int w = set->width, h = set->height;
    const core::Grid grid(s.project);
    Stage stage(m_indexes);
    stage.setFilm({{w, h, 0, 0, w, h}, grid, s.clear}, s.captions, s.captions);
    stage.setHooks([this] { { std::lock_guard g(m_lock); m_ready = true; } m_wake.notify_all(); }, {});
    stage.setProject(s.project);
    // В самом конце виден последний кадр, как в просмотре
    const std::int64_t last = std::max<std::int64_t>(0, grid.frame(std::max<std::int64_t>(1, core::projectEnd(s.project)) - 1));
    const std::int64_t frame = std::clamp<std::int64_t>(grid.frame(s.time), 0, last);
    engine::Composer::Image image; int turns = 0; const double b0 = engine::nowMs();
    for (double end = engine::nowMs() + 30000;;) {
        { std::lock_guard g(m_lock); m_ready = false; }
        const double f0 = engine::nowMs(); const bool got = stage.film(device, context, frame, image); ++turns; if (engine::nowMs() - f0 > 500 || got || turns % 100 == 0) std::printf("  [снимок] круг %d: %d за %.0f, всего %.0f, ждёт заливку %d, беда «%s»\n", turns, int(got), engine::nowMs() - f0, engine::nowMs() - b0, int(stage.filling()), std::string(stage.trouble()).c_str());
        if (got) break;
        if (stop.stop_requested()) return stage.setHooks({}, {});
        const bool lost = device->GetDeviceRemovedReason() != S_OK;
        if (!lost && !stage.trouble().empty()) { stage.setHooks({}, {}); return done(0, 2, {}); }
        if (stage.filling()) end = engine::nowMs() + 30000;        // нейросеть на процессоре считает кадр и полминуты
        if (lost || engine::nowMs() > end) { stage.setHooks({}, {}); return done(0, lost ? 0 : 1, {}); }
        context->Flush();
        std::unique_lock g(m_lock);
        m_wake.wait_for(g, stop, std::chrono::milliseconds(20), [&] { return m_ready; });
    }
    stage.setHooks({}, {});
    const std::vector<float> dots = stage.composer()->read(image);
    if (dots.size() != std::size_t(w) * std::size_t(h) * 4) return done(0, 0, {});
    std::vector<std::uint32_t> out(std::size_t(w) * std::size_t(h));
    for (std::size_t i = 0; i < out.size(); ++i) {
        const float *c = &dots[i * 4];
        const float a = s.clear ? std::clamp(c[3], 0.f, 1.f) : 1;
        const std::uint32_t top = std::uint32_t(std::lround(a * 255));
        const auto one = [&](int n) { return top ? std::uint32_t(std::lround(std::clamp(c[n] / a, 0.f, 1.f) * 255)) : 0u; };     // в файле цвет не умножен на прозрачность
        out[i] = top << 24 | one(0) << 16 | one(1) << 8 | one(2);
    }
    done(w, h, std::move(out));
}

}  // namespace player
