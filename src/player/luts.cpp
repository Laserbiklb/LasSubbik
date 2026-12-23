#include "luts.h"
#include "effect.h"
#include "files.h"

namespace player {

Luts::Luts(ID3D11Device *device, std::function<void()> ready) : m_device(device), m_ready(std::move(ready)), m_thread([this](std::stop_token s) { run(s); }) {}
Luts::~Luts() { m_thread.request_stop(); m_wake.notify_all(); }

Luts::State Luts::get(const std::string &path, std::shared_ptr<const engine::Lut> &out) {
    {
        std::lock_guard g(m_lock);
        const auto [i, fresh] = m_slots.try_emplace(path);
        if (!fresh) { out = i->second.lut; return i->second.state; }
        m_todo.push_back(path);
    }
    m_wake.notify_all();
    return State::Reading;
}

void Luts::forget() { std::lock_guard g(m_lock); m_slots.clear(); m_todo.clear(); ++m_age; }

void Luts::run(std::stop_token stop) {
    for (;;) {
        std::string path;
        int age;
        {
            std::unique_lock g(m_lock);
            if (!m_wake.wait(g, stop, [&] { return !m_todo.empty(); })) return;
            path = std::move(m_todo.back());
            m_todo.pop_back();
            age = m_age;
        }
        Slot s;
        const auto file = core::fromUtf8(path);
        std::error_code ec;
        const auto size = std::filesystem::file_size(file, ec);
        std::string text;
        core::Cube c;
        if (ec) s.state = State::Missing;
        else if (size > (std::uintmax_t(64) << 20) || core::readFile(file, text) != core::Error::None || !core::parseCube(text, c)) s.state = State::Broken;
        else { s.lut = engine::makeLut(m_device.Get(), c.points, c.line, c.side, c.min, c.max); s.state = s.lut ? State::Works : State::Broken; }
        { std::lock_guard g(m_lock); if (age == m_age) m_slots[path] = std::move(s); }
        m_ready();
    }
}

}  // namespace player
