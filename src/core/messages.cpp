#include "messages.h"
#include <algorithm>

namespace core {

int toastDurationMs(const Message &m) {
    const int letters = int(m.title.size() + m.text.size());
    const int ms = std::clamp(3000 + letters / 15 * 1000, 4000, 10000);
    return m.actions.empty() ? ms : std::max(ms, 8000);
}

int MessageCenter::add(Message m, std::int64_t now) {
    // Одинаковая подряд не повторяется, а получает «×2»
    if (!m_history.empty() && m_history.front().title == m.title && m_history.front().text == m.text &&
        m_history.front().kind == m.kind) {
        Message &h = m_history.front();
        for (Shown &s : m_shown)
            if (s.m.id == h.id) {
                ++h.count;
                h.when = m.when;
                h.read = false;
                s.m.count = h.count;
                s.left = toastDurationMs(s.m);
                s.since = now;
                return h.id;
            }
    }
    m.id = m_next++;
    m.count = 1;
    m.read = false;
    m_history.push_front(m);
    if (m_history.size() > kHistory) m_history.pop_back();
    m_wait.push_back(m);
    fill(now);
    return m.id;
}

void MessageCenter::fill(std::int64_t now) {
    while (!m_wait.empty()) {
        if (int(m_shown.size()) >= kVisible) {
            // Новая вытесняет самую старую, но не ту, что «пока не закроют»
            auto old = std::find_if(m_shown.begin(), m_shown.end(), [](const Shown &s) { return !s.m.sticky; });
            if (old == m_shown.end()) return;  // все три такие — новая ждёт
            m_shown.erase(old);
        }
        Shown s;
        s.m = std::move(m_wait.front());
        m_wait.pop_front();
        s.left = toastDurationMs(s.m);
        s.since = now;
        m_shown.push_back(std::move(s));
    }
}

void MessageCenter::close(int id) {
    std::erase_if(m_shown, [&](const Shown &s) { return s.m.id == id; });
    std::erase_if(m_wait, [&](const Message &m) { return m.id == id; });
}

void MessageCenter::retext(int id, const std::u32string &text) {
    for (Shown &s : m_shown) if (s.m.id == id) s.m.text = text;
    for (Message &m : m_wait) if (m.id == id) m.text = text;
    for (Message &m : m_history) if (m.id == id) m.text = text;
}

void MessageCenter::hover(int id, bool on, std::int64_t now) {
    for (Shown &s : m_shown) {
        if (s.m.id != id || s.paused == on) continue;
        if (on) s.left -= now - s.since;
        s.since = now;
        s.paused = on;
    }
}

bool MessageCenter::tick(std::int64_t now) {
    const size_t before = m_shown.size() + m_wait.size() * 1000;
    std::erase_if(m_shown, [&](const Shown &s) { return !s.m.sticky && !s.paused && now - s.since >= s.left; });
    fill(now);
    return before != m_shown.size() + m_wait.size() * 1000;
}

std::int64_t MessageCenter::nextEvent() const {
    std::int64_t t = m_wait.empty() || int(m_shown.size()) >= kVisible ? -1 : 0;
    for (const Shown &s : m_shown)
        if (!s.m.sticky && !s.paused && (t < 0 || s.since + s.left < t)) t = s.since + s.left;
    return t;
}

bool MessageCenter::open(int id) const {
    return std::any_of(m_shown.begin(), m_shown.end(), [&](const Shown &s) { return s.m.id == id; }) ||
           std::any_of(m_wait.begin(), m_wait.end(), [&](const Message &m) { return m.id == id; });
}

bool MessageCenter::unreadErrors() const {
    return std::any_of(m_history.begin(), m_history.end(),
                       [](const Message &m) { return m.kind == MessageKind::Error && !m.read; });
}

void MessageCenter::markRead() { for (Message &m : m_history) m.read = true; }

}  // namespace core
