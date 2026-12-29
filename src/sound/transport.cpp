#include "transport.h"
#include "frameindex.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <windows.h>

namespace sound {

namespace {
constexpr std::size_t kAhead = 20;             // запас — 200 мс
constexpr std::size_t kKeep = 5;               // правка на ходу слышна через 50 мс
constexpr int kFade = 240;                     // 5 мс
constexpr int kPatch = 3;                      // правка пересчитывает столько кусков
constexpr int kScrub = 7;                      // отрывок — 70 мс
}  // namespace

Transport::Transport(std::unique_ptr<Output> output) : m_output(std::move(output)), m_thread([this](std::stop_token s) { run(s); }) {}

Transport::~Transport() {
    // Кто-то ещё рассказывает о плагине — пусть закончит
    for (const std::weak_ptr<int> w = std::exchange(m_life, nullptr); !w.expired();) Sleep(1);
    m_thread.request_stop();
    m_wake.notify_all();
    m_thread.join();
    m_output->stop();
}

void Transport::reread(std::set<std::string> files) { std::lock_guard g(m_lock); m_renewed.merge(files); }

void Transport::setProject(core::Project p) {
    if (!m_mixer.plugs().onEvent) {                // загрузился или сломался — цепочка собирается заново
        m_mixer.plugs().onEvent = [this, own = std::weak_ptr<int>(m_life)](const PlugEvent &e) {
            const auto alive = own.lock();
            if (!alive) return;
            if (e.what.kind == Plug::Kind::State) { { std::lock_guard g(m_lock); m_edited = true; } m_wake.notify_all(); }
            if (onPlug) onPlug(e);
        };
    }
    { std::lock_guard g(m_lock); m_project = std::move(p); m_edited = true; }
    m_wake.notify_all();
}

void Transport::play(std::int64_t from) {
    {
        std::lock_guard g(m_lock);
        m_mode = Mode::Play;
        m_start = std::max<std::int64_t>(0, from);
        ++m_turn;
        m_heard.clear();
        m_stale = m_running;                       // доигрывает прежнее: курсору оно не указ
        if (!m_playing) m_fresh = true;
        m_playing = true;
    }
    m_wake.notify_all();
}

void Transport::setRate(double r) {
    { std::lock_guard g(m_lock); if (r == m_rate) return; m_rate = r; m_rated = true; }
    m_wake.notify_all();
}

void Transport::stop() {
    const std::int64_t at = now();
    follow(at);
    {
        std::lock_guard g(m_lock);
        if (m_mode == Mode::Idle) return;
        m_mode = Mode::Idle;
        m_start = at;
        ++m_turn;
        m_heard.clear();
        m_playing = false;
    }
    m_wake.notify_all();
}

void Transport::scrub(std::int64_t at) {
    {
        std::lock_guard g(m_lock);
        if (m_mode == Mode::Play) return;
        m_mode = Mode::Scrub;
        m_start = std::max<std::int64_t>(0, at);
        ++m_turn;
        m_heard.clear();
    }
    m_wake.notify_all();
}

std::int64_t Transport::now() const {
    const double p = m_output->position();
    std::lock_guard g(m_lock);
    if (m_mode != Mode::Play || m_heard.empty() || p < m_heard.front().at) return m_start;
    for (auto i = m_heard.rbegin(); i != m_heard.rend(); ++i)
        if (p >= i->at) return std::int64_t((i->from + std::min(p - i->at, double(i->count)) * i->rate) * double(kSample));
    return m_start;
}

std::optional<double> Transport::heardAt(double seconds) const {
    const double p = m_output->positionAt(seconds);
    std::lock_guard g(m_lock);
    if (m_mode != Mode::Play || m_heard.empty() || p < m_heard.front().at) return {};
    for (auto i = m_heard.rbegin(); i != m_heard.rend(); ++i) if (p >= i->at) return i->from + (p - i->at) * i->rate;
    return {};
}

// Поток звука: только переложить готовое
void Transport::fill(float *out, int frames) {
    std::lock_guard g(m_lock);
    const float to = m_volume, from = m_last;
    int done = 0;
    while (done < frames && !m_queue.empty()) {
        Block &b = *m_queue.front();
        const int n = std::min(frames - done, kBlock - m_used);
        std::memcpy(out + done * 2, b.s + m_used * 2, std::size_t(n) * 8);
        const double at = double(b.from) + m_used * b.rate;
        if (!m_stale) {
        Part *last = m_heard.empty() ? nullptr : &m_heard.back();
        if (last && last->rate == b.rate && std::abs(last->from + last->count * b.rate - at) < .01 && last->at + last->count == m_sent + done) last->count += n;
        else m_heard.push_back({m_sent + done, at, n, b.rate});
        }
        done += n;
        m_used += n;
        if (m_used == kBlock) { m_old.push_back(std::move(m_queue.front())); m_queue.pop_front(); m_used = 0; }
    }
    if (m_heard.size() > 64) m_heard.pop_front();
    if (done < frames && m_mode == Mode::Play) ++m_gaps;
    std::fill(out + done * 2, out + frames * 2, 0.f);
    for (int i = 0; i < done; ++i) {               // громкость меняется плавно, иначе щёлкает
        const float v = from + (to - from) * float(i + 1) / float(done);
        out[i * 2] *= v;
        out[i * 2 + 1] *= v;
    }
    m_last = to;
    m_sent += frames;
    m_wake.notify_all();
}

// Записывается то, что идёт на выход, до обрезки: пик выше 0 дБ должен быть виден
void Transport::read(std::int64_t at, float *out, int count) {
    if (m_recording) {                             // после правки место считается заново: прежняя запись дальше него не нужна
        std::lock_guard g(m_meterLock);
        while (!m_records.empty() && m_records.back().from >= at) m_records.pop_back();
        if (!m_records.empty()) m_records.back().count = int(std::min<std::int64_t>(m_records.back().count, at - m_records.back().from));
    }
    for (int done = 0; done < count;) {
        const int n = std::min(kBlock, count - done);
        float *s = out + done * 2;
        if (m_recording) {
            Record r{at + done, n, {}, {}, {}};
            m_mixer.mix(at + done, s, n, &r.tracks);
            r.squeezes = m_mixer.squeezes();
            r.s.assign(s, s + n * 2);
            std::lock_guard g(m_meterLock);
            m_records.push_back(std::move(r));
        } else m_mixer.mix(at + done, s, n);
        for (int i = 0; i < n * 2; ++i) s[i] = std::clamp(s[i], -1.f, 1.f);    // громче 0 дБ обрезается, как в готовом видео
        done += n;
    }
}

void Transport::follow(std::int64_t at) {
    const std::int64_t place = core::scaled(at, 1, kSample);
    std::lock_guard g(m_meterLock);
    while (!m_records.empty() && m_records.front().from + m_records.front().count <= place) {
        const Record &r = m_records.front();
        m_loud.add(r.s.data(), r.count);
        for (int i = 0; i < r.count; ++i) {
            m_heardNow.left = std::max(m_heardNow.left, std::abs(r.s[std::size_t(i) * 2]));
            m_heardNow.right = std::max(m_heardNow.right, std::abs(r.s[std::size_t(i) * 2 + 1]));
        }
        for (const TrackPeak &t : r.tracks) {
            const auto i = std::find_if(m_heardNow.tracks.begin(), m_heardNow.tracks.end(), [&](const TrackPeak &x) { return x.track == t.track; });
            if (i == m_heardNow.tracks.end()) m_heardNow.tracks.push_back(t);
            else { i->left = std::max(i->left, t.left); i->right = std::max(i->right, t.right); }
        }
        for (const Squeeze &q : r.squeezes) {
            const auto i = std::find_if(m_heardNow.squeezes.begin(), m_heardNow.squeezes.end(), [&](const Squeeze &x) { return x.owner == q.owner && x.id == q.id; });
            if (i == m_heardNow.squeezes.end()) m_heardNow.squeezes.push_back(q);
            else i->db = std::max(i->db, q.db);
        }
        m_records.pop_front();
    }
}

Heard Transport::levels() {
    if (m_playing) follow(now());
    std::lock_guard g(m_meterLock);
    Heard h = std::exchange(m_heardNow, {});
    h.now = m_loud.now();
    h.whole = m_loud.whole();
    h.peak = m_loud.peak();
    return h;
}

Transport::BlockPtr Transport::make(std::int64_t from, double rate) {
    auto b = std::make_unique<Block>();
    b->from = from;
    b->rate = rate;
    if (rate == 1) {
        m_follow = -1;
        read(from, b->s, kBlock);
        return b;
    }
    if (!m_stretch) m_stretch = std::make_unique<Stretch>();
    const auto take = [&](std::int64_t at, int n) { m_input.resize(std::size_t(n) * 2); read(at, m_input.data(), n); };
    if (from != m_follow || rate != m_followRate) {
        const int n = m_stretch->seekLength(rate);
        take(from, n);
        m_stretch->seek(m_input.data(), n);
        m_fed = from + n;
        m_followRate = rate;
    }
    const int n = int(span(rate));
    take(m_fed, n);
    m_stretch->process(m_input.data(), n, b->s, kBlock);
    m_fed += n;
    m_follow = from + n;
    return b;
}

void Transport::run(std::stop_token stop) {
    const NoDust clean;
    int seen = 0;
    double used = 1;                               // скорость последних кусков
    for (;;) {
        std::set<std::string> renewed;
        core::Project project;
        bool edited = false, changed = false;      // пересчитать звук; правка в проекте
        int turn;
        Mode mode;
        std::int64_t start, next;
        double rate;
        std::size_t ready = 0;                     // запас, кусков
        {
            std::unique_lock g(m_lock);
            m_wake.wait(g, stop, [&] {
                return m_edited || m_rated || m_turn != seen || (m_mode == Mode::Play && m_queue.size() < kAhead) || (m_mode == Mode::Scrub && m_queue.empty() && m_running);
            });
            if (stop.stop_requested()) return;
            m_old.clear();
            if (m_edited) { project = m_project; edited = changed = true; m_edited = false; renewed = std::exchange(m_renewed, {}); }
            if (m_rated) { edited = true; m_rated = false; }
            turn = m_turn;
            mode = m_mode;
            start = m_start;
            next = m_next;
            ready = m_queue.size();
            rate = mode == Mode::Scrub ? 1 : m_rate;
        }
        if (mode == Mode::Play && turn == seen) follow(now());
        // Плагин может задуматься, пока есть запас готового звука
        m_mixer.setPatience(double(ready) * 10 - 60, mode == Mode::Play && !edited && turn == seen);
        // Чем продолжился бы звук без правки: если переделывать уже готовое поздно, новое плавно сменит это
        BlockPtr tail;
        if (edited && mode == Mode::Play && turn == seen) tail = make(next, used);
        if (!renewed.empty()) m_mixer.reread(std::exchange(renewed, {}));
        if (changed) { m_mixer.setProject(std::move(project)); m_follow = -1; }
        used = rate;
        if (turn != seen) {                        // пуск, стоп, переход или отрывок
            seen = turn;
            if (mode == Mode::Idle) {
                m_output->stop();
                std::lock_guard g(m_lock);
                m_running = m_stale = false;
                m_queue.clear();
                m_used = 0;
                continue;
            }
            m_recording = mode == Mode::Play;
            {
                std::lock_guard g(m_meterLock);
                m_records.clear();
                if (m_recording && m_fresh.exchange(false)) { m_loud = Loudness(); m_heardNow = {}; }
            }
            const std::int64_t from = core::scaled(start, 1, kSample);
            m_mixer.forget();
            m_mixer.setPatience(1000, false);
            m_mixer.prepare(from, from + kRate * 5);
            std::deque<BlockPtr> fresh;
            const std::size_t count = mode == Mode::Scrub ? kScrub : 6;
            for (std::size_t i = 0; i < count; ++i) fresh.push_back(make(from + std::int64_t(i) * span(rate), rate));
            if (mode == Mode::Scrub) {             // мягкие края
                for (int i = 0; i < kFade; ++i) {
                    const float v = float(i) / float(kFade);
                    float *a = fresh.front()->s + i * 2, *b = fresh.back()->s + (kBlock - 1 - i) * 2;
                    for (int c = 0; c < 2; ++c) { a[c] *= v; b[c] *= v; }
                }
            }
            bool run;
            {
                std::lock_guard g(m_lock);
                if (m_turn != turn) continue;      // пока считали, пришла новая команда
                // Без щелчка: недоигранное плавно уходит в новое
                if (m_running && !m_queue.empty()) {
                    const Block &old = *m_queue.front();
                    for (int i = 0; i < std::min(kFade, kBlock - m_used); ++i)
                        for (int c = 0; c < 2; ++c) {
                            const float v = float(i) / float(std::min(kFade, kBlock - m_used));
                            float &x = fresh.front()->s[i * 2 + c];
                            x = x * v + old.s[(m_used + i) * 2 + c] * (1 - v);
                        }
                }
                m_queue.swap(fresh);
                m_used = 0;
                m_next = from + std::int64_t(count) * span(rate);
                m_heard.clear();
                m_stale = false;
                run = m_running;
                m_running = true;
                if (!run) m_sent = 0;
            }
            if (!run) m_output->start([this](float *o, int n) { fill(o, n); });
            continue;
        }
        if (mode == Mode::Scrub && edited) continue;   // правка отрывок не обрывает
        if (mode == Mode::Scrub) {                 // отрывок доиграл
            Sleep(60);                             // последнее ещё в устройстве
            std::unique_lock g(m_lock);
            if (m_turn != turn) continue;
            m_mode = Mode::Idle;
            m_running = false;
            g.unlock();
            m_output->stop();
            continue;
        }
        if (mode != Mode::Play) continue;
        if (edited) {                              // звук после ближайших 50 мс пересчитывается
            for (bool back = true;; back = false) {
                std::int64_t from = next;
                {
                    std::lock_guard g(m_lock);
                    if (back && m_queue.size() > kKeep) from = m_queue[kKeep]->from;
                    else back = false;
                }
                std::vector<BlockPtr> fresh;
                for (int i = 0; i < kPatch; ++i) fresh.push_back(make(from + i * span(rate), rate));
                std::lock_guard g(m_lock);
                if (m_turn != turn) break;
                std::size_t k = 0;
                while (k < m_queue.size() && m_queue[k]->from != from) ++k;
                if (back && (k == 0 || k == m_queue.size())) continue;     // пока считали, это место уже заиграло
                const Block &old = back ? *m_queue[k] : *tail;
                for (int i = 0; i < kBlock * 2; ++i) {     // смена усиления — ровно за 10 мс
                    const float v = float(i / 2 + 1) / float(kBlock);
                    fresh[0]->s[i] = fresh[0]->s[i] * v + old.s[i] * (1 - v);
                }
                if (back) while (m_queue.size() > k) { m_old.push_back(std::move(m_queue.back())); m_queue.pop_back(); }
                for (auto &b : fresh) m_queue.push_back(std::move(b));
                m_next = from + kPatch * span(rate);
                break;
            }
            continue;
        }
        if (next % kRate < span(rate)) m_mixer.prepare(next, next + kRate * 5);
        BlockPtr b = make(next, rate);
        std::lock_guard g(m_lock);
        if (m_turn != turn || m_next != next) continue;
        m_queue.push_back(std::move(b));
        m_next = next + span(rate);
    }
}

}  // namespace sound
