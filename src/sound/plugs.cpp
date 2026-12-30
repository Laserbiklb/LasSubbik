#include "plugs.h"
#include "cross.h"
#include "files.h"
#include <algorithm>
#include <set>
#include <thread>
#include <windows.h>

namespace sound {
namespace {
std::mutex g_finderLock;
std::function<std::string(const std::string &)> g_finder;
std::string placeOf(const core::PluginUse &u) {
    std::error_code ec;
    if (!u.path.empty() && std::filesystem::exists(core::fromUtf8(u.path), ec)) return u.path;
    std::function<std::string(const std::string &)> f;
    { std::lock_guard g(g_finderLock); f = g_finder; }
    return f ? f(u.cid) : std::string();
}
}  // namespace

void Plugs::setFinder(std::function<std::string(const std::string &)> f) { std::lock_guard g(g_finderLock); g_finder = std::move(f); }

Plugs::Plugs(bool offline) : m_offline(offline) {
    m_patience.cancel = std::shared_ptr<void>(CreateEventW(nullptr, TRUE, FALSE, nullptr), [](void *h) { if (h) CloseHandle(h); });
}
Plugs::~Plugs() { std::lock_guard g(m_lock); m_all.clear(); }

void Plugs::start(const Key &k, Entry &e) {
    // Событие могут прислать уже после нас: копия функции живёт сама
    const auto tell = onEvent;
    const auto state = std::make_shared<std::weak_ptr<Plug>>();
    e.plug = std::make_shared<Plug>(e.use, placeOf(*e.use), m_offline, [tell, k, state](const Plug::Event &w) {
        if (!tell) return;
        PlugEvent x{k.first, k.second, w, PlugState::Loading, {}};
        if (const auto p = state->lock()) { x.state = p->state(); x.why = p->why(); }
        tell(x);
    });
    *state = e.plug;
    e.plug->setPatience(&m_patience);
}

void Plugs::want(const core::Project &p, std::int64_t place, std::int64_t to) {
    to = std::max(to, place);
    struct Need { Key key; const core::SoundEffect *e; std::int64_t away; };
    std::vector<Need> need;
    const auto take = [&](const core::Id &owner, const core::SoundChain &c, std::int64_t away) { for (const core::SoundEffect &e : c) if (e.type == core::SoundFx::Plugin && e.plugin) need.push_back({{owner, e.id}, &e, away}); };
    const auto s = p.settings();
    take(s->id, s->sounds, -1);
    p.each<core::Track>([&](const core::Track &t) { take(t.id, t.sounds, -1); });
    const auto wider = core::heardWider(p);                // в перекрёстном затухании кусок звучит и за своим краем
    p.each<core::Clip>([&](const core::Clip &whole) {
        if (whole.sounds.empty()) return;
        const auto tail = wider.find(whole.id);
        const core::Clip &c = tail == wider.end() ? whole : *tail->second;
        const std::int64_t end = c.start + c.length, away = to < c.start ? c.start - to : place >= end ? place - end + 1 : 0;
        // Готовому видео нужны только те, что сейчас зазвучат
        if (!m_offline || (place < end && away <= 10 * core::kFlicks && !c.off)) take(c.id, c.sounds, away);
    });
    std::stable_sort(need.begin(), need.end(), [](const Need &a, const Need &b) { return a.away < b.away; });
    if (!m_offline) {
        std::size_t keep = 0;
        for (int n = 0; keep < need.size(); ++keep) if (need[keep].away >= 0 && ++n > kMost) break;
        need.resize(keep);
    }
    std::vector<std::shared_ptr<Plug>> gone;           // закрываются не под замком
    std::lock_guard g(m_lock);
    std::set<Key> keys;
    for (const Need &n : need) keys.insert(n.key);
    for (auto i = m_all.begin(); i != m_all.end();) if (keys.count(i->first)) ++i; else { gone.push_back(std::move(i->second.plug)); i = m_all.erase(i); }
    for (const Need &n : need) {
        Entry &e = m_all[n.key];
        e.on = n.e->on;
        if (e.plug && e.use->cid == n.e->plugin->cid) { e.use = n.e->plugin; e.plug->give(e.use); continue; }
        e.use = n.e->plugin;
        start(n.key, e);
    }
}

bool Plugs::wait(const std::stop_token &stop, const std::function<void()> &slow) {
    for (bool first = true;; first = false) {
        {
            std::lock_guard g(m_lock);
            if (std::none_of(m_all.begin(), m_all.end(), [](const auto &x) { return x.second.on && x.second.plug->state() == PlugState::Loading; })) return true;
        }
        if (first && slow) slow();
        if (stop.stop_requested() || WaitForSingleObject(m_patience.cancel.get(), 5) == WAIT_OBJECT_0) return false;
    }
}
std::vector<std::string> Plugs::missing() const {
    std::vector<std::string> r;
    std::lock_guard g(m_lock);
    for (const auto &[k, e] : m_all) if (const PlugState s = e.plug->state(); e.on && (s == PlugState::Missing || s == PlugState::Failed) && std::find(r.begin(), r.end(), e.use->name) == r.end()) r.push_back(e.use->name);
    return r;
}
std::optional<PlugFailure> Plugs::failure() const {
    if (!m_offline) return {};
    std::lock_guard g(m_lock);
    for (const auto &[k, e] : m_all) if (const PlugState s = e.plug->state(); e.on && (s == PlugState::Crashed || s == PlugState::Hung)) return PlugFailure{k.first, k.second, e.use->name, m_at, s == PlugState::Hung};
    return {};
}

std::optional<PlugInfo> Plugs::info(const core::Id &owner, int id) const {
    std::lock_guard g(m_lock);
    const auto i = m_all.find({owner, id});
    if (i == m_all.end()) return {};
    const Plug &p = *i->second.plug;
    return PlugInfo{p.state(), p.why(), p.delay(), p.hasWindow()};
}
void Plugs::retry(const core::Id &owner, int id) {
    std::shared_ptr<Plug> old;
    {
        std::lock_guard g(m_lock);
        const auto i = m_all.find({owner, id});
        if (i == m_all.end()) return;
        if (const PlugState s = i->second.plug->state(); s == PlugState::Ready || s == PlugState::Loading) return;
        old = i->second.plug;
        start(i->first, i->second);
    }
}
void Plugs::retryLost() {
    std::vector<Key> lost;
    { std::lock_guard g(m_lock); for (const auto &[k, e] : m_all) if (const PlugState s = e.plug->state(); s == PlugState::Missing || s == PlugState::Failed) lost.push_back(k); }
    for (const Key &k : lost) retry(k.first, k.second);
}
void Plugs::show(const core::Id &owner, int id, const std::string &title, const core::Json &place) { std::lock_guard g(m_lock); if (const auto i = m_all.find({owner, id}); i != m_all.end()) i->second.plug->show(title, place); }
void Plugs::hide(const core::Id &owner, int id) { std::lock_guard g(m_lock); if (const auto i = m_all.find({owner, id}); i != m_all.end()) i->second.plug->hide(); }
unsigned long Plugs::process(const core::Id &owner, int id) const { std::lock_guard g(m_lock); const auto i = m_all.find({owner, id}); return i == m_all.end() ? 0 : i->second.plug->process(); }

void Plugs::settle() {
    std::lock_guard g(m_lock);
    for (auto &[k, e] : m_all) {
        if (e.plug->state() != PlugState::Ready) { e.seat = {}; continue; }
        for (;;) { const int epoch = e.plug->epoch(), delay = e.plug->delay(); if (epoch == e.plug->epoch()) { e.seat = {e.plug, delay, epoch}; break; } }
    }
}
PlugSeat Plugs::seat(const core::Id &owner, int id) const { std::lock_guard g(m_lock); const auto i = m_all.find({owner, id}); return i == m_all.end() ? PlugSeat() : i->second.seat; }
void Plugs::setPatience(double ms, bool strict) { m_patience.until = nowClock() + ms; m_patience.strict = strict; }
void Plugs::forget() { std::lock_guard g(m_lock); for (auto &x : m_all) x.second.plug->forget(); }
void Plugs::cancel() { SetEvent(m_patience.cancel.get()); }

}  // namespace sound
