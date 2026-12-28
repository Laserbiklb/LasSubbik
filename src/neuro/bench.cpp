#include "bench.h"
#include "helper.h"
#include "log.h"
#include <algorithm>
#include <set>
#include <bit>
#include <atomic>

namespace neuro {
namespace fs = std::filesystem;
namespace {
constexpr std::uint64_t kPatience = 900;           // столько после остановки ждём помощника добром, мс

std::mutex g_lock;
std::mutex g_heavy;                                // тяжёлая нейросеть считает одна: вдвоём им не хватает 4 ГБ
std::atomic<const void *> g_heavyBy = nullptr;     // кто
fs::path g_cuda;
std::set<Bench *> g_benches;
fs::path g_helper;
fs::path helperPath() {
    std::lock_guard g(g_lock);
    if (!g_helper.empty()) return g_helper;
    wchar_t s[32768];
    GetModuleFileNameW(nullptr, s, DWORD(std::size(s)));
    return fs::path(s).parent_path() / L"LasSubbik2Neuro.exe";
}
std::string utf8(const fs::path &p) { const auto s = p.u8string(); return {s.begin(), s.end()}; }
}  // namespace

std::uint16_t toHalf(float x) {
    const std::uint32_t b = std::bit_cast<std::uint32_t>(x), sign = b >> 16 & 0x8000;
    const std::uint32_t mag = b & 0x7fffffff;
    if (mag > 0x7f800000) return std::uint16_t(sign | 0x7e00);
    if (mag >= 0x477ff000) return std::uint16_t(sign | 0x7c00);         // больше 65504 после округления
    if (mag < 0x33000001) return std::uint16_t(sign);
    if (mag < 0x38800000) {                                            // очень малое: без старшей единицы
        const std::uint32_t shift = 126 - (mag >> 23), m = (mag & 0x7fffff) | 0x800000;
        const std::uint32_t r = m >> shift, rest = m & ((1u << shift) - 1), half = 1u << (shift - 1);
        return std::uint16_t(sign | (r + (rest > half || (rest == half && r & 1))));
    }
    const std::uint32_t r = (mag - 0x38000000) >> 13, rest = mag & 0x1fff;
    return std::uint16_t(sign | (r + (rest > 0x1000 || (rest == 0x1000 && r & 1))));
}
float fromHalf(std::uint16_t x) {
    const std::uint32_t sign = std::uint32_t(x & 0x8000) << 16, e = x >> 10 & 31, m = x & 0x3ff;
    if (e == 31) return std::bit_cast<float>(sign | 0x7f800000 | m << 13);
    if (e) return std::bit_cast<float>(sign | (e + 112) << 23 | m << 13);
    const float v = float(m) / 16777216.f;
    return sign ? -v : v;
}

Level levelOf(const Card &c) {
    const std::uint64_t mb = c.own >> 20;
    return mb < 3600 ? Level::Weak : mb < 7600 ? Level::Middle : Level::Strong;
}
const Card *bestCard(const std::vector<Card> &all) {
    const auto i = std::max_element(all.begin(), all.end(), [](const Card &a, const Card &b) { return a.own < b.own; });
    return i == all.end() ? nullptr : &*i;
}

// Разговор с одним помощником
class Link {
public:
    Link(const fs::path &exe) {
        sound::Handle hisIn, hisOut;
        m_stop = sound::Handle(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        if (!m_stop.h || !CreatePipe(&hisIn.h, &m_to.h, nullptr, 1 << 20) || !CreatePipe(&m_from.h, &hisOut.h, nullptr, 1 << 20)) throw Trouble(Trouble::NoHelper, "нет труб");
        m_process = sound::launch(exe.wstring(), L"--net " + sound::hex(hisIn.h) + L" " + sound::hex(hisOut.h) + L" " + sound::hex(m_stop.h), {hisIn.h, hisOut.h, m_stop.h}, nullptr, BELOW_NORMAL_PRIORITY_CLASS);
        if (!m_process.h) throw Trouble(Trouble::NoHelper, "помощник не запустился");
    }
    ~Link() { kill(); }
    void kill() { m_dead = true; if (m_process.h) TerminateProcess(m_process.h, 0); }
    void finish() { kill(); if (m_process.h) WaitForSingleObject(m_process.h, 2000); }       // память свободна, только когда процесса нет
    bool dead() const { return m_dead; }
    void setStop(std::stop_token s) { std::lock_guard g(m_talk); m_token = std::move(s); }
    const std::stop_token &token() const { return m_token; }
    void drop(std::uint64_t id) { std::lock_guard g(m_spare); m_drop.push_back(id); }

    std::vector<char> ask(Order order, const Writer &body) {
        std::lock_guard g(m_talk);
        if (m_token.stop_requested()) throw Stopped{};
        std::vector<std::uint64_t> drop;
        { std::lock_guard d(m_spare); drop.swap(m_drop); }
        if (!drop.empty()) {
            Writer w;
            w.num(std::uint32_t(drop.size()));
            w.raw(drop.data(), drop.size() * 8);
            exchange(Order::Drop, w);
        }
        return exchange(order, body);
    }

private:
    [[noreturn]] void crashed() {
        kill();
        if (m_token.stop_requested()) throw Stopped{};
        throw Trouble(Trouble::Crashed, "помощник закрылся посреди работы");
    }
    std::vector<char> exchange(Order order, const Writer &body) {
        if (m_dead) throw Trouble(Trouble::Crashed, "помощник уже закрыт");
        ResetEvent(m_stop.h);
        const struct { Order order; std::uint32_t none; std::uint64_t size; } head{order, 0, body.data.size()};
        send(&head, sizeof head);
        send(body.data.data(), body.data.size());
        struct { Answer a; std::uint32_t none; std::uint64_t size; } back;
        take(&back, sizeof back);
        if (back.size > (8ull << 30)) crashed();
        std::vector<char> r(std::size_t(back.size));
        take(r.data(), r.size());
        if (back.a == Answer::Ok) return r;
        if (back.a == Answer::Stopped || m_token.stop_requested()) throw Stopped{};
        throw Trouble(back.a == Answer::Memory ? Trouble::Memory : back.a == Answer::Lost ? Trouble::Lost : Trouble::Failed, std::string(r.begin(), r.end()));
    }
    void send(const void *data, std::size_t size) {
        for (const char *p = static_cast<const char *>(data); size;) {
            DWORD n = 0;
            if (!WriteFile(m_to.h, p, DWORD(std::min<std::size_t>(size, 1 << 20)), &n, nullptr) || !n) crashed();
            p += n;
            size -= n;
        }
    }
    void take(void *data, std::size_t size) {
        std::uint64_t until = 0;
        int spins = 0;
        for (char *p = static_cast<char *>(data); size;) {
            DWORD there = 0, n = 0;
            if (!PeekNamedPipe(m_from.h, nullptr, 0, nullptr, &there, nullptr)) crashed();
            if (!there) {
                if (m_token.stop_requested()) {
                    if (!until) { until = GetTickCount64() + kPatience; SetEvent(m_stop.h); }
                    else if (GetTickCount64() > until) crashed();
                }
                // Слова считаются по одному, по десятку миллисекунд: первое время ждём без сна
                if (++spins < 200) SwitchToThread(); else Sleep(1);
                continue;
            }
            spins = 0;
            if (!ReadFile(m_from.h, p, DWORD(std::min<std::size_t>(size, there)), &n, nullptr) || !n) crashed();
            p += n;
            size -= n;
        }
    }

    sound::Handle m_to, m_from, m_stop, m_process;
    std::mutex m_talk, m_spare;
    std::stop_token m_token;
    std::vector<std::uint64_t> m_drop;
    std::atomic<bool> m_dead = false;
};

Kept::Kept(std::shared_ptr<Link> l, std::uint64_t id, Type t, std::vector<std::int64_t> d) : type(t), dims(std::move(d)), m_link(std::move(l)), m_id(id) {}
Kept::~Kept() { m_link->drop(m_id); }

Tensor Model::steps(const Tensor &in, const std::string &name, const std::string &state, const std::string &out, const std::string &next) {
    Writer w;
    w.data.reserve(in.data.size() + 256);
    w.num(m_id);
    for (const std::string &s : {name, state, out, next}) w.text(s);
    w.dims(in.dims);
    w.raw(in.data.data(), in.data.size());
    const auto back = m_link->ask(Order::Steps, w);
    Reader r(back.data(), back.size());
    auto dims = r.dims();
    const char *p = r.raw(bytesOf(Type::Float, dims));
    return Tensor(Type::Float, std::move(dims), p);
}
std::vector<Got> Model::run(const std::vector<Input> &in, const std::vector<Want> &out) {
    Writer w;
    std::size_t size = 256;
    for (const Input &i : in) size += 64 + (i.value ? i.value->data.size() : 0);
    w.data.reserve(size);
    w.num(m_id);
    w.num(std::uint32_t(in.size()));
    for (const Input &i : in) {
        w.text(i.name);
        w.num(i.kept ? i.kept->id() : std::uint64_t(0));
        if (i.kept) continue;
        w.num(i.value->type);
        w.dims(i.value->dims);
        w.raw(i.value->data.data(), i.value->data.size());
    }
    w.num(std::uint32_t(out.size()));
    for (const Want &o : out) { w.text(o.name); w.num(std::uint8_t(o.keep)); }
    const auto back = m_link->ask(Order::Run, w);
    Reader r(back.data(), back.size());
    std::vector<Got> got;
    for (std::size_t i = 0; i < out.size(); ++i) {
        Got g;
        const auto id = r.num<std::uint64_t>();
        const Type t = r.num<Type>();
        auto dims = r.dims();
        if (id) g.kept = std::make_shared<const Kept>(m_link, id, t, std::move(dims));
        else { const char *p = r.raw(bytesOf(t, dims)); g.value = Tensor(t, std::move(dims), p); }
        got.push_back(std::move(g));
    }
    return got;
}

std::string Talk::answer(const std::string &question, const std::vector<float> &sound, int most, const std::function<void(double, int)> &progress) {
    const auto ask = [&](Order o, const Writer &w) { return m_link->ask(o, w); };
    Writer w;
    w.data.reserve(sound.size() * 4 + question.size() + 64);
    w.num(m_id);
    w.text(question);
    w.num(std::uint32_t(sound.size()));
    w.raw(sound.data(), sound.size() * 4);
    w.num(std::uint32_t(most));
    const auto one = [](const std::vector<char> &b) { return Reader(b.data(), b.size()).num<std::uint32_t>(); };
    Writer me;
    me.num(m_id);
    const auto all = one(ask(Order::Ask, w));
    for (std::uint32_t left = all; left;) {
        left = one(ask(Order::Read, me));
        if (progress) progress(1 - double(left) / all, 0);
    }
    constexpr std::uint32_t kPiece = 8;            // столько меток пишет за раз: чаще — лишние разговоры, реже — ход дёргается
    me.num(kPiece);
    std::string text;
    for (int said = int(kPiece);; said += int(kPiece)) {
        const auto b = ask(Order::Write, me);
        Reader r(b.data(), b.size());
        const bool more = r.num<std::uint8_t>() != 0;
        text += r.text();
        if (!more) return text;
        if (progress) progress(1, said);
    }
}

Room::Room(fs::path helper, std::stop_token stop, fs::path cuda) : m_helper(std::move(helper)), m_link(std::make_shared<Link>(m_helper)), m_cudaAt(std::move(cuda)) {
    m_link->setStop(std::move(stop));
    const auto back = m_link->ask(Order::Cards, {});
    Reader r(back.data(), back.size());
    for (auto n = r.num<std::uint32_t>(); n; --n) {
        Card c;
        c.name = r.text();
        c.vendor = r.num<std::uint32_t>();
        c.own = r.num<std::uint64_t>();
        c.index = r.num<std::int32_t>();
        m_cards.push_back(std::move(c));
    }
}
Room::~Room() { m_link->kill(); }
void Room::check() const { if (m_link->token().stop_requested()) throw Stopped{}; }

std::shared_ptr<Model> Room::load(const fs::path &file, bool cpu, const Sizes &sizes, bool apart, int threads, bool viaCuda) {
    const int card = cpu ? -1 : m_card;
    if (viaCuda) m_cudaUsed = true;
    auto &m = m_models[{file, {viaCuda ? card + 1000 : card, sizes}}];
    if (m) return m;
    Writer w;
    w.text(utf8(file));
    w.num(std::int32_t(card));
    // Половина потоков остаётся просмотру
    w.num(std::int32_t(threads ? threads : std::max(1u, std::thread::hardware_concurrency() / 2)));
    w.num(std::uint32_t(sizes.size()));
    for (const auto &[name, n] : sizes) { w.text(name); w.num(n); }
    w.num(std::uint8_t(apart));
    w.num(std::uint8_t(viaCuda));
    const auto back = m_link->ask(Order::Load, w);
    Reader r(back.data(), back.size());
    auto x = std::make_shared<Model>(m_link, r.num<std::uint32_t>());
    for (auto *to : {&x->ins, &x->outs})
        for (auto n = r.num<std::uint32_t>(); n; --n) { Model::Slot s; s.name = r.text(); s.type = r.num<Type>(); s.dims = r.dims(); to->push_back(std::move(s)); }
    return m = x;
}
bool Room::cuda() {
    if (m_cudaOff || m_card < 0 || m_cudaAt.empty()) return false;
    if (std::none_of(m_cards.begin(), m_cards.end(), [&](const Card &c) { return c.index == m_card && c.vendor == 0x10de; })) return false;
    if (m_cuda < 0) {
        Writer w;
        w.text(utf8(m_cudaAt));
        m_cudaUsed = true;                         // помощник упал при подключении — виновата она
        const auto back = m_link->ask(Order::Cuda, w);
        Reader r(back.data(), back.size());
        m_cuda = r.num<std::uint8_t>() ? 1 : 0;
        if (!m_cuda) core::warn("neuro.cuda.no");
    }
    if (m_cuda != 1) return false;
    m_cudaUsed = true;
    m_cudaEver = true;
    if (m_enter) m_enter();
    return true;
}
void Room::unload(const fs::path &file) {
    for (auto i = m_models.begin(); i != m_models.end();) {
        if (i->first.first != file) { ++i; continue; }
        if (i->second) { Writer w; w.num(i->second->m_id); m_link->ask(Order::Unload, w); }
        i = m_models.erase(i);
    }
    for (auto i = m_talks.begin(); i != m_talks.end();) {
        if (i->first.first != file) { ++i; continue; }
        if (i->second) { Writer w; w.num(i->second->m_id); m_link->ask(Order::Unload, w); }
        i = m_talks.erase(i);
    }
}
std::shared_ptr<Talk> Room::talk(const fs::path &text, const fs::path &sound, int room) {
    auto &t = m_talks[{text, m_card}];
    if (t) return t;
    Writer w;
    w.text(utf8(text));
    w.text(utf8(sound));
    w.num(std::int32_t(m_card));
    w.num(std::int32_t(std::max(1u, std::thread::hardware_concurrency() / 2)));
    w.num(std::int32_t(room));
    const auto back = m_link->ask(Order::Talk, w);
    return t = std::make_shared<Talk>(m_link, Reader(back.data(), back.size()).num<std::uint32_t>());
}
bool Room::has(const fs::path &file) const {
    const auto m = m_models.find({file, {m_card, {}}});
    const auto t = m_talks.find({file, m_card});
    return (m != m_models.end() && m->second) || (t != m_talks.end() && t->second);
}
void Room::clear() {
    if (m_models.empty() && m_talks.empty()) return;
    check();
    const auto stop = m_link->token();
    m_link->finish();
    m_models.clear();
    m_talks.clear();
    m_link = std::make_shared<Link>(m_helper);
    m_link->setStop(stop);
    m_cuda = -1;
    m_cudaEver = m_brief = false;
}

void Bench::setHelper(fs::path exe) { std::lock_guard g(g_lock); g_helper = std::move(exe); }
// CUDA держит видеопамять, пока жив помощник, а большая модель занимает её почти всю: ждут недолго
std::chrono::milliseconds Bench::idle() const { return m_room && (m_room->m_cudaEver || m_room->m_brief) ? std::min<std::chrono::milliseconds>(m_idle, std::chrono::seconds(30)) : m_idle; }
void Bench::clearOthers(bool all) {
    std::vector<std::unique_ptr<Room>> gone;
    {
        std::lock_guard g(g_lock);
        for (Bench *b : g_benches) {
            if (b == this) continue;
            { std::lock_guard l(b->m_lock); if (!b->m_busy && b->m_room && (all || b->m_room->m_cudaEver)) gone.push_back(std::move(b->m_room)); }
            b->m_wake.notify_all();
        }
    }
    for (auto &r : gone) r->m_link->finish();      // память свободна, только когда процесса уже нет
}
void Bench::setCuda(fs::path folder) {
    std::lock_guard g(g_lock);
    if (g_cuda == folder) return;
    g_cuda = std::move(folder);
    for (Bench *b : g_benches) { { std::lock_guard l(b->m_lock); b->m_cudaBad = false; } b->release(); }
}
Bench::Bench(std::chrono::milliseconds idle) : m_idle(idle), m_watch([this](std::stop_token stop) {
    std::unique_lock l(m_lock);
    while (!stop.stop_requested()) {
        const bool lies = m_room && !m_busy;
        if (lies && std::chrono::steady_clock::now() >= m_used + this->idle()) { m_room.reset(); continue; }
        if (lies) m_wake.wait_until(l, stop, m_used + this->idle(), [&] { return m_busy || !m_room; });
        else m_wake.wait(l, stop, [&] { return m_room && !m_busy; });
    }
}) { std::lock_guard g(g_lock); g_benches.insert(this); }
Bench::~Bench() { { std::lock_guard g(g_lock); g_benches.erase(this); } m_watch.request_stop(); m_wake.notify_all(); }
void Bench::setCpuOnly(bool on) { std::lock_guard g(m_lock); m_cpuOnly = on; }
bool Bench::loaded() const { std::lock_guard g(m_lock); return m_room && !m_room->m_link->dead(); }
void Bench::release() { { std::lock_guard g(m_lock); if (!m_busy) m_room.reset(); } m_wake.notify_all(); }

void Bench::open(std::stop_token stop, bool gpu) {
    std::unique_ptr<Room> room;
    bool cpuOnly;
    { std::lock_guard g(m_lock); if (m_room && m_room->m_link->dead()) m_room.reset(); cpuOnly = m_cpuOnly; }
    fs::path cuda;
    { std::lock_guard g(g_lock); cuda = g_cuda; }
    if (std::lock_guard g(m_lock); m_room && m_room->m_cudaAt != cuda) m_room.reset();
    if (!m_room) { room = std::make_unique<Room>(helperPath(), stop, cuda); std::lock_guard g(m_lock); m_room = std::move(room); }
    m_room->m_link->setStop(std::move(stop));
    const Card *c = bestCard(m_room->m_cards);
    m_room->m_card = gpu && !cpuOnly && c ? c->index : -1;
    m_room->m_cudaUsed = false;
}

Bench::Done Bench::work(std::stop_token stop, const std::function<void(Room &)> &job, Use use, bool big) {
    {
        std::unique_lock l(m_lock);
        if (!m_wake.wait(l, stop, [&] { return !m_busy; })) throw Stopped{};
        m_busy = true;
    }
    struct Free { Bench &b; ~Free() { { if (b.m_room) b.m_room->m_enter = {}; } { std::lock_guard g(b.m_lock); b.m_busy = false; b.m_used = std::chrono::steady_clock::now(); } b.m_wake.notify_all(); } } free{*this};
    Done done;
    bool gpu = true, cuda = !m_cudaBad;
    struct Heavy {
        const Bench *me;
        bool mine = false;
        void take(const std::stop_token &stop) {
            while (!mine && !(mine = g_heavy.try_lock())) { if (stop.stop_requested()) throw Stopped{}; std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
            g_heavyBy = me;
        }
        ~Heavy() { if (mine) { g_heavyBy = nullptr; g_heavy.unlock(); } }
    } heavy{this};
    for (;;) {
        try {
            open(stop, gpu);
            m_room->m_cudaOff = !cuda;
            if (m_room->m_brief && !big) m_room->clear();
            const Card *c = m_room->card() >= 0 ? bestCard(m_room->m_cards) : nullptr;
            const bool roomy = c && levelOf(*c) == Level::Strong;          // от 8 ГБ хватает всем сразу
            if (c && !roomy) {
                const void *by = g_heavyBy;
                if (use == Use::Heavy) { heavy.take(stop); clearOthers(true); }
                else if (use == Use::Light && by && by != this) m_room->m_card = -1;
                else if (!by) clearOthers(false);
            }
            done.gpu = m_room->card() >= 0;
            m_room->m_enter = roomy ? std::function<void()>() : [&] { heavy.take(stop); clearOthers(true); };
            job(*m_room);
            m_room->m_enter = {};
            return done;
        } catch (const Stopped &) {
            if (m_room) m_room->m_enter = {};
            throw;
        } catch (const Trouble &t) {
            // После сбоя видеокарты внутри помощника ничему верить нельзя: начинаем с нового
            const bool byCuda = m_room && m_room->m_cudaUsed;
            { std::lock_guard g(m_lock); m_room.reset(); }
            if (stop.stop_requested()) throw Stopped{};
            if (byCuda && cuda && t.kind != Trouble::NoHelper) {   // без CUDA видеокарта может и справиться
                core::warn("neuro.cuda.off", {{"kind", int(t.kind)}});
                cuda = false;
                if (t.kind != Trouble::Memory) { std::lock_guard g(m_lock); m_cudaBad = true; }
                continue;
            }
            if (!done.gpu || t.kind == Trouble::NoHelper) throw;
            core::warn("neuro.fallback", {{"kind", int(t.kind)}});
            done = {false, true, t.what()};
            gpu = false;
        }
    }
}

std::vector<Card> Bench::cards(std::stop_token stop) {
    std::vector<Card> r;
    work(stop, [&](Room &room) { r = room.cards(); });
    return r;
}

}  // namespace neuro
