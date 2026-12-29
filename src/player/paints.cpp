#include "paints.h"
#include "compound.h"
#include "files.h"
#include "frames.h"
#include "log.h"
#include "engine.h"
#include "stage.h"
#include <algorithm>

namespace player {
using engine::nowMs;

Paints::Paints(Indexes &indexes) : m_indexes(indexes), m_shelf([this] { came(); }) {
    m_planner = std::jthread([this](std::stop_token s) { plan(s); });
    m_worker = std::jthread([this](std::stop_token s) { run(s); });
}
Paints::~Paints() { stop(); }
void Paints::stop() {
    m_planner.request_stop();
    m_worker.request_stop();
    { std::lock_guard g(m_lock); m_job.request_stop(); }
    m_wake.notify_all();
    if (m_planner.joinable()) m_planner.join();
    if (m_worker.joinable()) m_worker.join();
}

void Paints::came() {
    { std::lock_guard g(m_seatLock); for (const auto &x : m_seats) x.second.ready(); }
    { std::lock_guard g(m_lock); }                         // планировщик не проспит
    m_wake.notify_all();
}
void Paints::setNet(Net n) {
    { std::lock_guard g(m_lock); if (!n && !m_net) return; m_net = std::move(n); if (!m_net) m_job.request_stop(); }
    came();
    changed();
}
void Paints::setBest(Best n) {
    { std::lock_guard g(m_lock); if (!n && !m_best) return; m_best = std::move(n); ++m_version; if (!m_best && !m_doing.empty()) m_job.request_stop(); }
    came();
    changed();
}
std::string Paints::stamp(const std::string &path) {
    const double now = nowMs();
    {
        std::lock_guard g(m_lock);
        if (const auto i = m_stamps.find(path); i != m_stamps.end() && now - i->second.second < 2000) return i->second.first;
    }
    const auto there = core::stampOf(core::realPath(path));
    std::string s = there ? there->text() : std::string();
    std::lock_guard g(m_lock);
    m_stamps[path] = {s, now};
    return s;
}

// ---------------------------------------------------------------- места сцен

Paints::Seat::Seat(std::shared_ptr<Paints> all, std::function<void()> ready) : m_all(std::move(all)) { std::lock_guard g(m_all->m_seatLock); m_all->m_seats[this].ready = std::move(ready); }
Paints::Seat::~Seat() {
    want({});
    order({}, nullptr);
    std::lock_guard g(m_all->m_seatLock);
    m_all->m_seats.erase(this);
}
void Paints::Seat::want(std::vector<core::PaintShelf::Key> keys) {
    std::vector<core::PaintShelf::Key> all;
    {
        std::lock_guard g(m_all->m_seatLock);
        Place &mine = m_all->m_seats[this];
        if (mine.want == keys) return;
        mine.want = std::move(keys);
        for (const auto &x : m_all->m_seats) all.insert(all.end(), x.second.want.begin(), x.second.want.end());
    }
    m_all->m_shelf.want(std::move(all));
}
void Paints::Seat::order(std::vector<Order> list, ID3D11Device *shown) {
    {
        std::lock_guard g(m_all->m_lock);
        const auto i = m_all->m_orders.find(this);
        const auto same = [](const std::vector<Order> &a, const std::vector<Order> &b) { return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const Order &x, const Order &y) { return x.code == y.code; }); };
        if (i == m_all->m_orders.end() ? list.empty() : same(i->second, list)) return;
        if (std::this_thread::get_id() == m_all->m_worker.get_id()) m_all->m_own.insert(this);
        if (list.empty()) { m_all->m_orders.erase(i); m_all->m_own.erase(this); } else m_all->m_orders[this] = std::move(list);
        if (shown) { m_all->m_card = cardOf(shown); m_all->m_carded = true; }
        m_all->check();
    }
    m_all->m_wake.notify_all();
}

// ---------------------------------------------------------------- что просит окно

void Paints::setProject(const core::Project &p) {
    {
        std::lock_guard g(m_lock);
        if (!p.table(core::Kind::Mask).size()) { m_refused.clear(); m_failed.clear(); }       // проект закрыли: «Остановить» было про него
        m_project = p;
        ++m_version;
    }
    m_wake.notify_all();
}
void Paints::setCursor(const core::Id &at, std::int64_t time) { std::lock_guard g(m_lock); m_at = at; m_cursor = time; }
void Paints::setPlaying(bool on) { { std::lock_guard g(m_lock); if (m_playing == on) return; m_playing = on; } m_wake.notify_all(); }
void Paints::setHold(bool on) { { std::lock_guard g(m_lock); if (m_hold == on) return; m_hold = on; check(); } m_wake.notify_all(); }
void Paints::setCard(ID3D11Device *shown) {
    { std::lock_guard g(m_lock); if (m_carded || !shown) return; m_card = cardOf(shown); m_carded = true; }
    m_wake.notify_all();
}
void Paints::refuse() {
    { std::lock_guard g(m_lock); m_refused = m_needed; check(); }
    m_wake.notify_all();
    changed();
}
Paints::State Paints::state() const {
    std::lock_guard g(m_lock);
    State s;
    if (!m_net || m_broken) return s;
    s.working = m_working && m_aside;
    for (const Job &j : m_jobs) s.left += !m_refused.contains(j.order.code) && !m_failed.contains(j.order.code) && !m_shelf.has(j.order.code);
    return s;
}
std::optional<std::set<std::string>> Paints::needed() const { std::lock_guard g(m_lock); return m_planned == m_version ? std::optional(m_needed) : std::nullopt; }

double Paints::work(std::int64_t from, std::int64_t to, bool best) const {
    std::lock_guard l(m_lock);
    if (!m_net || m_broken) return 0;
    double r = 0;
    for (const Job &j : m_jobs) {
        const auto meets = [&](std::int64_t a, std::int64_t b) { return a < to && b > from; };
        if (j.seen.empty() ? !meets(j.from, j.to) : std::none_of(j.seen.begin(), j.seen.end(), [&](const auto &x) { return meets(x.first, x.second); })) continue;
        const core::PaintGroup &g = j.order.plan->groups()[std::size_t(j.order.group)];
        if (m_failed.contains(j.order.code) || m_shelf.has(j.order.code) || (best && !j.order.best)) continue;
        if (!best && j.order.best && m_shelf.has(j.order.plan->code(j.order.group, j.order.part)) && m_priorOf == j.order.plan->code(j.order.group, j.order.part)) continue;
        r += double(g.parts[std::size_t(j.order.part)].size()) * g.w * g.h;
    }
    return r;
}

// ---------------------------------------------------------------- план: что нужно всему ролику

void Paints::plan(std::stop_token stop) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    while (!stop.stop_requested()) {
        core::Project p;
        int version;
        bool same, best;
        {
            std::unique_lock g(m_lock);
            if (!m_wake.wait(g, stop, [&] { return m_version != m_planned || m_shelf.age() != m_marked; })) return;
            p = m_project;
            version = m_version;
            same = version == m_planned;
            best = m_best && !m_bestBroken;
        }
        std::vector<Job> jobs;
        if (same) { std::lock_guard g(m_lock); jobs = m_jobs; }
        else {
            const core::Grid grid(p);
            const auto plans = std::make_shared<core::PaintPlans>(grid, [this](const std::string &s) { return stamp(s); });
            // Ролик и содержимое составных: каждое — по разу
            struct Scene { std::shared_ptr<const core::Project> project; std::vector<std::pair<std::int64_t, std::int64_t>> seen; };
            std::map<core::Id, Scene> scenes;
            const std::function<void(const core::Project &, const std::pair<std::int64_t, std::int64_t> *, int)> look = [&](const core::Project &x, const std::pair<std::int64_t, std::int64_t> *root, int depth) {
                if (depth > 16) return;
                x.each<core::Clip>([&](const core::Clip &c) {
                    const auto t = x.get<core::Track>(c.track);
                    if (!t || !t->visible || !core::isCompound(x, c)) return;
                    const std::pair<std::int64_t, std::int64_t> when = root ? *root : std::pair(c.start, c.start + c.length);
                    Scene &s = scenes[c.media];
                    const bool fresh = !s.project;
                    if (fresh) s.project = core::contentOf(x, c.media);
                    s.seen.push_back(when);
                    if (fresh && s.project) { const auto in = s.project; look(*in, &when, depth + 1); }
                });
            };
            look(p, nullptr, 0);
            bool late = false;
            const auto add = [&](const core::Project &x, const Scene *scene) {
                const auto plan = plans->of(x);
                for (std::size_t g = 0; g < plan->groups().size() && !late; ++g) for (std::size_t k = 0; k < plan->groups()[g].parts.size() && !late; ++k) {
                    const core::PaintGroup &group = plan->groups()[g];
                    std::string code = plan->code(int(g), int(k));
                    if (group.best && best) code = core::PaintPlan::bestCode(code);
                    if (!code.empty()) jobs.push_back({{plans, plan, int(g), int(k), std::move(code), group.best && best}, x.at, grid.time(group.start(k)), grid.time(group.end(k)), scene ? scene->seen : decltype(scene->seen){}});
                    std::lock_guard l(m_lock);
                    late = m_version != version || stop.stop_requested();          // уже поправили — заново
                }
            };
            add(p, nullptr);
            for (const auto &[id, s] : scenes) if (s.project && !late) add(*s.project, &s);
            if (late) continue;
        }
        const int age = m_shelf.age();
        auto spans = std::make_shared<Spans>();
        std::set<std::string> needed;
        for (const Job &j : jobs) {
            needed.insert(j.order.code);
            const core::PaintGroup &g = j.order.plan->groups()[std::size_t(j.order.group)];
            if (g.best) {                                  // и основа, и доработанное: второе могли посчитать на другом компьютере
                const std::string code = j.order.plan->code(j.order.group, j.order.part);
                needed.insert(code);
                needed.insert(core::PaintPlan::bestCode(code));
            }
            const std::size_t k = std::size_t(j.order.part);
            const std::int64_t from = g.start(k), to = k + 1 < g.parts.size() ? g.start(k + 1) : g.end(k);     // перекрытие — по одному разу
            const core::Grid &grid = j.order.plan->grid();
            const bool ready = m_shelf.has(j.order.code) || (g.best && !j.order.best && m_shelf.has(core::PaintPlan::bestCode(j.order.code)));
            for (const auto &m : g.masks) {
                const std::int64_t a = std::max(from, m.from), b = std::min(to, m.to);
                if (a >= b) continue;
                auto &list = (*spans)[m.mask->id];
                const Span s{grid.time(a), grid.time(b), ready};
                if (!list.empty() && list.back().to == s.from && list.back().ready == ready) list.back().to = s.to; else list.push_back(s);
            }
        }
        {
            std::lock_guard g(m_lock);
            if (m_version != version) continue;
            if (needed != m_needed) {
                m_needed = std::move(needed);
                m_since = nowMs();
            }
            m_jobs = std::move(jobs);
            m_spans = std::move(spans);
            m_planned = version;
            m_marked = age;
            check();
        }
        m_wake.notify_all();
        changed();
    }
}

// ---------------------------------------------------------------- счёт

std::optional<Paints::Order> Paints::urgent(Whose w) const {
    if (!m_net || m_broken || !m_carded) return {};
    for (const auto &[who, list] : m_orders) if (w == Whose::All || (w == Whose::Own) == m_own.contains(who)) for (const Order &o : list)
        if (!m_failed.contains(o.code) && !m_shelf.has(o.code) && std::find(m_doing.begin(), m_doing.end(), o.code) == m_doing.end()) return o;
    return {};
}
std::optional<Paints::Order> Paints::next() {
    m_aside = false;
    if (auto o = urgent()) return o;
    m_aside = true;
    if (!m_net || m_broken || !m_carded || m_hold || m_playing || m_shelf.loading() || m_planned != m_version || nowMs() < m_since + calm) return {};
    const Job *best = nullptr;
    std::int64_t least = 0;
    const auto away = [](std::int64_t at, std::int64_t a, std::int64_t b) { return at < a ? a - at : at >= b ? at - b + 1 : 0; };
    for (const Job &j : m_jobs) {
        if (m_refused.contains(j.order.code) || m_failed.contains(j.order.code) || m_shelf.has(j.order.code)) continue;
        std::int64_t far_ = std::int64_t(1) << 60;
        if (j.at == m_at) far_ = away(m_cursor, j.from, j.to);
        else for (const auto &s : j.seen) far_ = std::min(far_, away(m_cursor, s.first, s.second));
        if (!best || far_ < least) { best = &j; least = far_; }
    }
    return best ? std::optional(best->order) : std::nullopt;
}
void Paints::check() {
    if (m_doing.empty()) return;
    const auto ordered = [&](const std::string &c) { return std::any_of(m_orders.begin(), m_orders.end(), [&](const auto &x) { return std::any_of(x.second.begin(), x.second.end(), [&](const Order &o) { return o.code == c; }); }); };
    const std::string &c = m_doing.front();
    if (ordered(c)) return;
    if (!m_aside || m_hold || urgent(Whose::Others) || (m_planned == m_version && !m_needed.contains(c)) || m_refused.contains(c)) m_job.request_stop();
}

std::vector<core::Pixels> Paints::ask(const std::vector<core::Pixels> &frames, const std::vector<core::Hole> &holes, std::stop_token stop) {
    Net net;
    { std::lock_guard g(m_lock); net = m_net; }
    if (!net) throw std::runtime_error("нейросети нет");
    const int n = int(frames.size());
    for (;;) {
        const auto parts = core::paintPieces(n, m_size);
        std::vector<core::Pixels> all(frames.size());
        try {
            for (std::size_t k = 0; k < parts.size(); ++k) {
                const auto a = parts[k].from, b = parts[k].to;
                const auto got = net({frames.begin() + a, frames.begin() + b}, {holes.begin() + a, holes.begin() + b}, stop);
                if (got.size() != std::size_t(b - a)) throw std::runtime_error("ответила не тем числом кадров");
                for (int f = a; f < b; ++f) {
                    const core::Pixels &x = got[std::size_t(f - a)];
                    if (x.w != frames[0].w || x.h != frames[0].h || x.data.size() != frames[0].data.size()) throw std::runtime_error("ответила не тем кадром");
                    core::Pixels &to = all[std::size_t(f)];
                    to = to.data.empty() ? x : core::mixed(to, x, core::paintShare(parts, k, f));
                }
            }
            return all;
        } catch (...) {
            if (stop.stop_requested()) throw;
            // Не хватило памяти — тот же кусок частями поменьше; что помогло, помнится до конца сеанса
            int less = m_size;
            while (less > 20 && (less == m_size || less >= n)) less /= 2;
            if (less == m_size || less >= n) throw;
            core::note("paint.less", {{"size", less}});
            m_size = less;
        }
    }
}

Paints::Did Paints::count(const Order &o, Shooter &shooter, std::stop_token stop, int depth) {
    { std::lock_guard g(m_lock); m_doing.push_back(o.code); }
    struct Pop { Paints &p; ~Pop() { std::lock_guard g(p.m_lock); p.m_doing.pop_back(); } } pop{*this};
    LUID card;
    { std::lock_guard g(m_lock); card = m_card; }
    const core::PaintPlan &plan = *o.plan;
    const core::PaintGroup &g = plan.groups()[std::size_t(o.group)];
    if (m_shotOf != o.plan) { m_shotOf = o.plan; ++m_shots; }
    const std::uint64_t version = m_shots;
    std::vector<core::Pixels> frames;
    std::vector<core::Hole> holes;
    std::unique_ptr<Shooter> inner;
    const auto aside = [&] {                               // внутри составного — своя маска «Хорошо»: сначала она
        std::optional<Order> x;
        { std::lock_guard l(m_lock); x = urgent(Whose::Own); }
        if (!x || depth >= 16) return false;
        if (!inner) inner = std::make_unique<Shooter>(m_indexes);
        const Did d = count(*x, *inner, stop, depth + 1);
        if (d == Did::Failed) { std::lock_guard l(m_lock); m_failed.insert(x->code); }
        return true;
    };
    core::Pixels shot;
    const std::int64_t from = g.start(std::size_t(o.part)), to = g.end(std::size_t(o.part));
    for (int again = 0; std::int64_t(frames.size()) < to - from;) {
        if (stop.stop_requested()) return Did::Left;
        const std::int64_t f = from + std::int64_t(frames.size());
        if (!shooter.shoot(card, {&plan.project(), version, g.under, plan.grid(), f, plan.width(), plan.height()}, shot, stop, aside)) {
            if (stop.stop_requested()) return Did::Left;
            if (shooter.lost() && again++ < 3) continue;   // видеодрайвер перезапустился — ещё раз
            return Did::Failed;
        }
        frames.push_back(plan.sheet(o.group, shot));
        holes.push_back(plan.hole(o.group, f));
    }
    inner.reset();
    const double t = nowMs();
    const std::string base = o.best ? plan.code(o.group, o.part) : o.code;
    const auto put = [&](const std::string &code, std::vector<core::Pixels> all) {
        for (std::size_t i = 0; i < all.size(); ++i) all[i] = plan.back(o.group, from + std::int64_t(i), all[i]);
        m_shelf.put(code, all);
    };
    std::vector<core::Pixels> done;
    try { if (o.best && m_priorOf == base && m_prior.size() == frames.size()) done = m_prior; else done = ask(frames, holes, stop); }
    catch (const std::exception &e) {
        if (stop.stop_requested()) return Did::Left;
        { std::lock_guard l(m_lock); m_broken = true; }
        core::warn("paint.broken");
        if (onBroken) onBroken(e.what());
        came();                                            // сцены ждали — покажут «Быстро»
        return Did::Failed;
    } catch (...) { return Did::Left; }
    if (!m_shelf.has(base)) put(base, done);
    core::note("paint.piece", {{"frames", int(done.size())}, {"w", g.w}, {"h", g.h}, {"ms", std::int64_t(nowMs() - t)}});
    if (!o.best) return Did::Done;
    changed();                                             // «Хорошо» уже видно
    { std::lock_guard l(m_lock); m_priorOf = base; }
    m_prior = std::move(done);
    Best net;
    { std::lock_guard l(m_lock); if (!m_bestBroken) net = m_best; }
    if (!net) return Did::Left;
    const double t2 = nowMs();
    try {
        const auto made = net(frames, holes, m_prior, stop);
        if (made.size() != frames.size() || std::any_of(made.begin(), made.end(), [&](const core::Pixels &x) { return x.w != g.w || x.h != g.h || x.data.size() != frames[0].data.size(); })) throw std::runtime_error("ответила не теми кадрами");
        put(o.code, made);
    } catch (const std::exception &e) {
        if (stop.stop_requested()) return Did::Left;
        { std::lock_guard l(m_lock); m_bestBroken = true; ++m_version; }
        core::warn("paint.best.broken");
        if (onBestBroken) onBestBroken(e.what());
        came();
        return Did::Failed;
    } catch (...) { return Did::Left; }
    { std::lock_guard l(m_lock); m_priorOf.clear(); }
    m_prior.clear();
    core::note("paint.best", {{"frames", int(frames.size())}, {"w", g.w}, {"h", g.h}, {"ms", std::int64_t(nowMs() - t2)}});
    return Did::Done;
}

void Paints::run(std::stop_token stop) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    Shooter shooter(m_indexes);
    const auto working = [&](bool on) { { std::lock_guard g(m_lock); if (m_working == on) return; m_working = on; } changed(); };
    bool freed = true;
    while (!stop.stop_requested()) {
        std::optional<Order> now;
        std::stop_token job;
        bool give = false;
        {
            std::unique_lock g(m_lock);
            now = next();
            if (!now) {
                g.unlock();
                working(false);
                if (shooter.open()) { shooter.close(); m_shotOf.reset(); }
                g.lock();
                give = m_hold && !freed;
                if (!give) {
                    const double rest = m_net && m_planned == m_version ? m_since + calm - nowMs() : 0;
                    const auto was = std::tuple(m_since, m_planned, bool(m_net));
                    const auto ready = [&] { now = next(); return now.has_value() || (m_hold && !freed) || was != std::tuple(m_since, m_planned, bool(m_net)); };      // план готов — отсчёт тишины заново
                    if (rest > 0) m_wake.wait_for(g, stop, std::chrono::milliseconds(int(rest) + 1), ready); else m_wake.wait(g, stop, ready);
                }
            }
            if (now) { m_job = {}; job = m_job.get_token(); if (stop.stop_requested()) break; }
        }
        if (give || (!now && !stop.stop_requested() && !freed)) {
            bool held;
            { std::lock_guard g(m_lock); held = m_hold; }
            if (held && !freed) { freed = true; if (onFree) onFree(); }
        }
        if (!now) continue;
        working(true);
        freed = false;
        const Did did = count(*now, shooter, job, 0);
        if (did == Did::Failed) { { std::lock_guard g(m_lock); m_failed.insert(now->code); } came(); }
        changed();
    }
    shooter.close();
}

}  // namespace player
