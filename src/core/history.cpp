#include "history.h"
#include <algorithm>

namespace core {

Step::Step(std::int64_t s, std::string t, std::int64_t tm, std::vector<Change> c)
    : serial(s), title(std::move(t)), time(tm), m_changes(std::move(c)) { std::call_once(m_once, [] {}); }
Step::Step(std::int64_t s, std::string t, std::int64_t tm, std::string raw)
    : serial(s), title(std::move(t)), time(tm), m_raw(std::move(raw)) {}

const std::vector<Change> &Step::changes() const {
    std::call_once(m_once, [this] {
        Json j;
        m_broken = !Json::parse(m_raw, j) || !j.isArray();
        for (const Json &c : j.array()) {
            Change x{};
            if (!kindFromName(c["k"].toString(), x.kind)) { m_broken = true; break; }
            if (!c["b"].isNull()) x.before = readObject(x.kind, c["b"]);
            if (!c["a"].isNull()) x.after = readObject(x.kind, c["a"]);
            if (!x.before && !x.after) { m_broken = true; break; }
            m_changes.push_back(std::move(x));
        }
        if (m_broken) m_changes.clear();
    });
    return m_changes;
}

std::string Step::raw() const {
    if (!m_raw.empty()) return m_raw;
    std::string s = "[";
    for (const Change &c : m_changes) {
        if (s.size() > 1) s += ',';
        s += "{\"k\":\"";
        s += kindName(c.kind);
        s += "\",\"b\":";
        if (c.before) c.before->json().dump(s); else s += "null";
        s += ",\"a\":";
        if (c.after) c.after->json().dump(s); else s += "null";
        s += '}';
    }
    return s += ']';
}

void addStep(State &s, StepPtr step, bool amended, int limit) {
    if (amended && s.pos) goTo(s, s.pos - 1);
    s.steps.resize(s.pos);  // новое действие стирает отменённые шаги
    apply(s.project, step->changes(), false);
    s.next = std::max(s.next, step->serial + 1);
    s.steps.push_back(std::move(step));
    s.pos = s.steps.size();
    if (const std::size_t max = std::size_t(std::max(1, limit)); s.steps.size() > max) {
        const std::size_t cut = s.steps.size() - max;
        s.base = s.steps[cut - 1]->serial;
        s.steps.erase(s.steps.begin(), s.steps.begin() + std::ptrdiff_t(cut));
        s.pos -= cut;
    }
}

bool goTo(State &s, std::size_t pos) {
    if (pos > s.steps.size()) return false;
    for (std::size_t i = std::min(pos, s.pos); i < std::max(pos, s.pos); ++i) if (s.steps[i]->broken()) return false;
    while (s.pos > pos) apply(s.project, s.steps[--s.pos]->changes(), true);
    while (s.pos < pos) apply(s.project, s.steps[s.pos++]->changes(), false);
    return true;
}

bool goToId(State &s, std::int64_t id) {
    if (id == s.base) return goTo(s, 0);
    for (std::size_t i = 0; i < s.steps.size(); ++i) if (s.steps[i]->serial == id) return goTo(s, i + 1);
    return false;
}

void Document::reset(State s) { m_state = std::move(s); m_live.reset(); m_mergeKey.clear(); trim(); }
void Document::setLimit(int n) { m_limit = std::max(1, n); trim(); }

void Document::trim() {
    // Сначала уходят самые старые сделанные шаги; отменённые не трогаем
    State &s = m_state;
    if (s.steps.size() <= std::size_t(m_limit)) return;
    const std::size_t cut = std::min(s.steps.size() - std::size_t(m_limit), s.pos);
    if (!cut) return;
    s.base = s.steps[cut - 1]->serial;
    s.steps.erase(s.steps.begin(), s.steps.begin() + std::ptrdiff_t(cut));
    s.pos -= cut;
}

bool Document::commit(Project p, std::string title, std::int64_t time, const std::string &key, const Project *back) {
    m_live.reset();
    const bool amend = !key.empty() && key == m_mergeKey && m_state.pos && m_state.pos == m_state.steps.size();
    Project from = m_state.project;
    if (amend) apply(from, m_state.steps.back()->changes(), true);
    if (amend && same(m_state.project, p)) return false;
    std::vector<Change> changes = diff(from, p);
    if (!amend && changes.empty()) return false;
    if (back) for (Change &c : changes) if (c.before) if (auto o = back->table(c.kind).find(c.before->id)) c.before = std::move(o);
    auto step = std::make_shared<const Step>(m_state.next, std::move(title), time, std::move(changes));
    addStep(m_state, step, amend, m_limit);
    m_mergeKey = key;
    if (onStep) onStep(step, amend);
    return true;
}

bool Document::goTo(std::size_t pos) {
    m_live.reset();
    m_mergeKey.clear();
    if (pos == m_state.pos || !core::goTo(m_state, pos)) return false;
    if (onGo) onGo();
    return true;
}

}  // namespace core
