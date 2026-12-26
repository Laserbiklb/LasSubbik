#include "fills.h"
#include "baker.h"
#include "files.h"
#include "frames.h"
#include "stage.h"
#include <algorithm>
#include <cstring>

namespace player {

void Fills::setNet(Net n) {
    { std::lock_guard g(m_lock); if (!n && !m_net) return; m_net = std::move(n); }
    came();
}
core::PixelsPtr Fills::take(const std::string &code) const {
    { std::lock_guard g(m_lock); for (const auto &x : m_fresh) if (x.first == code) return x.second; }
    return m_bank.take(code);
}
bool Fills::has(const std::string &code) const {
    { std::lock_guard g(m_lock); for (const auto &x : m_fresh) if (x.first == code) return true; }
    return m_bank.has(code);
}
std::string Fills::stamp(const std::string &path) {
    const double now = engine::nowMs();
    std::lock_guard g(m_lock);
    auto &x = m_stamps[path];
    if (x.second > 0 && now - x.second < 2000) return x.first;
    const auto there = core::stampOf(core::realPath(path));
    x = {there ? there->text() : std::string(), now};
    return x.first;
}
void Fills::came() { std::lock_guard g(m_seatLock); for (const auto &x : m_seats) x.first->m_ready(); }
void Fills::keep(const std::string &code, core::PixelsPtr p) {
    {
        std::lock_guard g(m_lock);
        m_fresh.emplace_front(code, p);
        if (m_fresh.size() > 48) m_fresh.pop_back();
    }
    std::lock_guard g(m_putLock);
    m_bank.put(code, p->w, p->h, p->data.data(), std::size_t(p->w) * 4);       // записать некуда — не беда, кусок в памяти
}

Fills::Seat::Seat(std::shared_ptr<Fills> all, Indexes &indexes, std::function<void()> ready, bool film)
    : m_all(std::move(all)), m_indexes(indexes), m_ready(std::move(ready)), m_film(film) {
    std::lock_guard g(m_all->m_seatLock);
    m_all->m_seats[this];
}
Fills::Seat::~Seat() {
    { std::lock_guard g(m_all->m_seatLock); m_all->m_seats.erase(this); }
    { std::lock_guard g(m_lock); m_job.request_stop(); }
    m_thread.request_stop();
    m_wake.notify_all();
    if (m_thread.joinable()) m_thread.join();
}

void Fills::Seat::want(std::vector<std::string> codes) {
    std::vector<std::string> all;
    {
        std::lock_guard g(m_all->m_seatLock);
        auto &mine = m_all->m_seats[this];
        if (mine == codes) return;
        mine = std::move(codes);
        for (const auto &x : m_all->m_seats) all.insert(all.end(), x.second.begin(), x.second.end());
    }
    m_all->m_bank.want(std::move(all));
}

void Fills::Seat::order(std::vector<Order> list, ID3D11Device *shown) {
    {
        std::lock_guard g(m_lock);
        if (list.empty() && m_list.empty() && m_doing.empty()) return;
        const auto codes = [](const std::vector<Order> &l) { std::vector<std::string> r; for (const Order &o : l) for (const auto &x : o.need) r.push_back(x.second); return r; };
        const std::vector<std::string> next = codes(list);
        if (next == codes(m_list)) return;                 // тот же кадр — ждём дальше
        m_since = engine::nowMs();
        m_list = std::move(list);
        // Считается уже ненужное — прервать
        if (!m_doing.empty() && std::none_of(next.begin(), next.end(), [&](const std::string &c) { return m_doing.contains(c); })) m_job.request_stop();
        Microsoft::WRL::ComPtr<IDXGIDevice> dxgi;
        Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
        DXGI_ADAPTER_DESC d{};
        if (shown && SUCCEEDED(shown->QueryInterface(IID_PPV_ARGS(&dxgi))) && SUCCEEDED(dxgi->GetAdapter(&adapter)) && SUCCEEDED(adapter->GetDesc(&d))) m_card = d.AdapterLuid;
        if (!m_thread.joinable() && !m_list.empty()) m_thread = std::jthread([this](std::stop_token s) { run(s); });
    }
    m_wake.notify_all();
}

// Кадр видео под маской — той же сборкой, что и ролик, но без надписей и масок
bool Fills::Seat::shoot(const Order &o, core::Pixels &out, std::stop_token stop) {
    LUID card;
    { std::lock_guard g(m_lock); card = m_card; }
    if (m_device && m_device->GetDeviceRemovedReason() != S_OK) { m_stage.reset(); m_context.Reset(); m_device.Reset(); }
    if (!m_device && !quietDevice(card, m_device, m_context)) return false;
    if (m_stage && (m_w != o.w || m_h != o.h)) m_stage.reset();
    const bool fresh = !m_stage;
    if (fresh) {
        m_stage = std::make_unique<Stage>(m_indexes);
        m_stage->setFilm({{o.w, o.h, 0, 0, o.w, o.h}, o.grid, false}, false);
        m_stage->setHooks([this] { { std::lock_guard g(m_lock); m_came = true; } m_wake.notify_all(); }, {});
        m_w = o.w;
        m_h = o.h;
    }
    if (fresh || m_version != o.version || m_under != o.under) {
        m_stage->setProject(core::videoUnder(o.project, o.under));
        m_version = o.version;
        m_under = o.under;
    }
    engine::Composer::Image image;
    for (const double end = engine::nowMs() + 30000;;) {
        m_came = false;
        if (m_stage->film(m_device.Get(), m_context.Get(), o.frame, image)) break;
        if (stop.stop_requested() || m_device->GetDeviceRemovedReason() != S_OK || engine::nowMs() > end) return false;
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
    }) && out.w == o.w && out.h == o.h;
}

void Fills::Seat::run(std::stop_token stop) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    core::Fill fill;
    std::int64_t last = -2;
    bool told = false;                                     // строка «Дорисовываю кадр» на экране
    const auto tell = [&](bool on) { m_working = on; if (m_film || on == told) return; told = on; if (m_all->onBusy) m_all->onBusy(on); };
    while (!stop.stop_requested()) {
        std::optional<Order> now;
        Net net;
        std::stop_token job;
        {
            std::unique_lock g(m_lock);
            const auto next = [&] {
                now.reset();
                if (!m_trouble.empty()) return false;
                for (const Order &o : m_list) {
                    Order x = o;
                    std::erase_if(x.need, [&](const auto &n) { return m_failed.contains(n.second) || m_all->has(n.second); });
                    if (!x.need.empty()) { now = std::move(x); return true; }
                }
                return false;
            };
            if (!next()) {
                g.unlock();
                tell(false);
                g.lock();
                // Полминуты не просят — видеопамять отдаём
                if (!next() && !m_wake.wait_for(g, stop, std::chrono::seconds(m_stage ? 30 : 3600), next) && !stop.stop_requested()) {
                    g.unlock();
                    m_stage.reset(); m_context.Reset(); m_device.Reset();
                    continue;
                }
                if (stop.stop_requested()) break;
            }
            // Кадр ещё едет — подождать; список сменится — начать отсчёт заново
            if (const double rest = m_since + kStill - engine::nowMs(); !m_film && rest > 0) {
                const double since = m_since;
                m_wake.wait_for(g, stop, std::chrono::milliseconds(int(rest) + 1), [&] { return m_since != since; });
                continue;
            }
            m_doing.clear();
            for (const auto &n : now->need) m_doing.insert(n.second);
            m_job = {};
            job = m_job.get_token();
        }
        { std::lock_guard g(m_all->m_lock); net = m_all->m_net; }
        std::string why;
        bool done = false, over = false;
        if (net) {
            tell(true);
            core::Pixels shot;
            try {
                if (shoot(*now, shot, job)) {
                    if (now->frame != last + 1 && now->frame != last) fill.forget();
                    last = now->frame;
                    for (const auto &[which, code] : now->need) {
                        auto p = std::make_shared<core::Pixels>(fill.patch(shot, now->all, which, [&](const std::vector<core::FillSheet> &in) { return net(in, job); }, m_film));
                        m_all->keep(code, p);       // и взятый у прошлого кадра: просмотр после рендера показывает то же, что в ролике
                    }
                    done = true;
                } else if (!job.stop_requested() && !(m_device && m_device->GetDeviceRemovedReason() != S_OK)) {      // видеодрайвер перезапустился — ещё раз
                    if (m_film) why = "кадр не собрался"; else over = true;
                }
            } catch (const std::exception &e) { if (!job.stop_requested()) why = e.what(); }
            catch (...) {}                                 // остановили
        } else over = true;
        {
            std::lock_guard g(m_lock);
            if (over || !why.empty()) for (const auto &n : now->need) m_failed.insert(n.second);
            if (!why.empty()) m_trouble = why;
            m_doing.clear();
        }
        if (!why.empty() && !m_film && m_all->onTrouble) m_all->onTrouble(why);
        if (done || !why.empty()) m_ready();
    }
    tell(false);
    if (m_stage) m_stage->setHooks({}, {});
    m_stage.reset();
}

}  // namespace player
