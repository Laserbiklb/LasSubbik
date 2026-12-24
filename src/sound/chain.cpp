#include "chain.h"
#include <algorithm>
#include <cstring>

namespace sound {
namespace {
constexpr int kPart = 480;
constexpr std::int64_t kRunUp = 9600, kMemory = 48000;         // разгон; сколько помнить
}  // namespace

int Chain::delay(const core::SoundChain &fx) {
    int d = 0;
    for (const core::SoundEffect &e : fx) d += e.type == core::SoundFx::Denoise ? kFrame : e.type == core::SoundFx::Limiter ? 240 : 0;
    return d;
}
std::vector<Chain::Slot> Chain::copy(const std::vector<Slot> &s) { std::vector<Slot> r; for (const Slot &x : s) r.push_back(x.copy()); return r; }

void Chain::pull(const core::SoundChain &fx, const Read &read, std::int64_t at, float *out, int count, std::int64_t begin, bool remember) {
    const auto fresh = [&] {
        m_slots.clear();
        m_delay = 0;
        for (const core::SoundEffect &e : fx) {
            Slot s{e.id, e.type, makeUnit(e.type), {}, true};
            s.dry.resize(std::size_t(s.unit->delay()) * 2);
            m_delay += s.unit->delay();
            m_slots.push_back(std::move(s));
        }
    };
    // Добавили, убрали или переставили — цепочка собирается заново
    if (m_slots.size() != fx.size() || !std::equal(fx.begin(), fx.end(), m_slots.begin(), [](const core::SoundEffect &e, const Slot &s) { return e.id == s.id && e.type == s.type; })) {
        m_ready = false;
        m_shots.clear();
        fresh();
    }
    if (m_ready && m_next != at) {
        const bool ahead = at > m_next && at - m_next <= kMemory;
        if (!ahead) {
            while (!m_shots.empty() && m_shots.back().next > at) m_shots.pop_back();
            m_ready = !m_shots.empty() && at - m_shots.back().next <= kMemory;
            if (m_ready) { m_slots = copy(m_shots.back().units); m_next = m_shots.back().next; }
            else m_shots.clear();
        }
    }
    if (!m_ready) {
        fresh();
        // Шумодав делит звук на куски: начало — по сетке, чтобы просмотр и готовое видео делили одинаково
        const std::int64_t from = std::max(at - kRunUp, begin);
        m_next = (from >= 0 ? from / kHop : -((-from + kHop - 1) / kHop)) * kHop - m_delay;
        m_ready = true;
    }
    for (std::size_t i = 0; i < fx.size(); ++i) {
        m_slots[i].unit->set(fx[i]);
        m_slots[i].on = fx[i].on && (fx[i].type != core::SoundFx::Denoise || fx[i].noise);
    }
    while (m_next < at) {
        const int n = int(std::min<std::int64_t>(kPart, at - m_next));
        m_spare.resize(std::size_t(n) * 2);
        feed(read, m_spare.data(), n);
    }
    for (int done = 0; done < count;) {
        const int n = std::min(kPart, count - done);
        feed(read, out + done * 2, n);
        done += n;
    }
    if (!remember) return;
    while (!m_shots.empty() && (m_shots.back().next >= m_next)) m_shots.pop_back();
    m_shots.push_back({m_next, copy(m_slots)});
    while (m_shots.front().next < m_next - kMemory) m_shots.pop_front();
}

void Chain::feed(const Read &read, float *out, int count) {
    read(m_next + m_delay, out, count);
    const std::size_t size = std::size_t(count) * 2;
    for (Slot &s : m_slots) {
        // Выключенный считается тоже: включили — он уже разогрет
        s.dry.insert(s.dry.end(), out, out + size);
        if (s.on) s.unit->process(out, count);
        else {
            m_wet.assign(out, out + size);
            s.unit->process(m_wet.data(), count);
            std::memcpy(out, s.dry.data(), size * sizeof(float));
        }
        s.dry.erase(s.dry.begin(), s.dry.begin() + std::ptrdiff_t(size));
    }
    m_next += count;
}

}  // namespace sound
