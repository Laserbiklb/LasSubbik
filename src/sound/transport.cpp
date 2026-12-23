#include "transport.h"
#include "files.h"
#include "sound.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <windows.h>

namespace sound {
using core::kFlicks;

struct Mixer::Source {
    std::shared_ptr<const core::Clip> clip;
    std::shared_ptr<const core::Media> media;
    std::int64_t first = 0;                    // с какого отсчёта файла понадобится
    std::mutex lock;                           // открывает один поток, читает другой
    media::Sound file;
    bool tried = false, good = false;
    ClipSound sound;                           // только для потока сведения
    std::int64_t done = -1;                    // до какого отсчёта таймлайна сыграно
};

Mixer::Mixer() : m_opener([this](std::stop_token s) { opener(s); }) {}
Mixer::~Mixer() { m_opener.request_stop(); m_wake.notify_all(); }
int Mixer::opened() const { return m_count; }

void Mixer::setProject(core::Project p) {
    m_project = std::move(p);
    // Клипа больше нет или у него другой файл — закрываем
    std::erase_if(m_open, [&](auto &x) {
        const auto c = m_project.get<core::Clip>(x.first);
        const auto m = c ? m_project.get<core::Media>(c->media) : nullptr;
        return !m || m->path != x.second->media->path;
    });
    m_count = int(m_open.size());
}

std::shared_ptr<Mixer::Source> Mixer::source(const core::Layer &l) {
    auto &s = m_open[l.clip->id];
    if (!s) {
        s = std::make_shared<Source>();
        s->media = l.media;
        s->first = l.at / kSample - (l.clip->reversed ? kRate : 0);
        m_count = int(m_open.size());
    }
    s->clip = l.clip;
    return s;
}

static void openNow(media::Sound &f, const core::Media &m, std::int64_t first, bool &good) {
    good = f.open(core::fromUtf8(m.path)) == media::Fail::None;
    float warm[2 * kBlock];
    if (good) f.read(first, warm, kBlock);     // место найдено заранее
}

void Mixer::opener(std::stop_token stop) {
    for (;;) {
        std::shared_ptr<Source> s;
        {
            std::unique_lock g(m_lock);
            if (!m_wake.wait(g, stop, [&] { return !m_wait.empty(); })) return;
            s = std::move(m_wait.front());
            m_wait.pop_front();
        }
        std::lock_guard g(s->lock);
        if (s->tried) continue;
        openNow(s->file, *s->media, s->first, s->good);
        s->tried = true;
        if (!s->good && onBad) onBad(s->media->id);
    }
}

void Mixer::prepare(std::int64_t from, std::int64_t to) {
    std::vector<core::Id> need;
    for (const core::Layer &l : core::soundsIn(m_project, from * kSample, to * kSample)) {
        need.push_back(l.clip->id);
        if (m_open.count(l.clip->id)) continue;
        auto s = source(l);
        { std::lock_guard g(m_lock); m_wait.push_back(std::move(s)); }
        m_wake.notify_all();
    }
    // Далёкие закрываются: открытых файлов немного и в длинном проекте
    if (m_open.size() > need.size() + 8)
        std::erase_if(m_open, [&](const auto &x) { return std::find(need.begin(), need.end(), x.first) == need.end(); });
    m_count = int(m_open.size());
}

void Mixer::mix(std::int64_t from, float *out, int count) {
    std::fill_n(out, count * 2, 0.f);
    m_part.resize(std::size_t(count) * 2);
    auto layers = core::soundsIn(m_project, from * kSample, (from + count) * kSample);
    // По времени: правая половина разреза продолжает левую
    std::stable_sort(layers.begin(), layers.end(), [](const core::Layer &a, const core::Layer &b) { return a.clip->start < b.clip->start; });
    for (const core::Layer &l : layers) {
        const core::Clip &c = *l.clip;
        const auto track = m_project.get<core::Track>(c.track);
        const auto s = source(l);
        std::lock_guard g(s->lock);
        if (!s->tried) {
            openNow(s->file, *s->media, s->first, s->good);
            s->tried = true;
            if (!s->good && onBad) onBad(s->media->id);
        }
        if (!s->good) continue;
        // Края клипа — с точностью до отсчёта
        const std::int64_t begin = std::max(from, core::scaled(c.start, 1, kSample)), end = std::min(from + count, core::scaled(c.start + c.length, 1, kSample));
        if (begin >= end) continue;
        const std::int64_t start = core::scaled(c.start, 1, kSample);
        if (begin == start && s->done != begin)
            for (auto &x : m_open) if (x.second != s && x.second->done == begin && x.second->media->path == s->media->path && s->sound.follow(x.second->sound, c)) break;
        s->sound.play([&](std::int64_t at, float *o, int n) { s->file.read(at, o, n); }, c, begin - start, m_part.data(), int(end - begin));
        s->done = end;
        const float v = float(c.volume * (track ? track->volume : 1));
        float *to = out + (begin - from) * 2;
        for (std::int64_t i = 0; i < (end - begin) * 2; ++i) to[i] += m_part[std::size_t(i)] * v;
    }
}

// ---------------------------------------------------------------- Transport

namespace {
constexpr std::size_t kAhead = 20;             // запас — 200 мс
constexpr std::size_t kKeep = 5;               // правка на ходу слышна через 50 мс
constexpr int kFade = 240;                     // 5 мс
constexpr int kScrub = 7;                      // отрывок — 70 мс
}  // namespace

Transport::Transport(std::unique_ptr<Output> output) : m_output(std::move(output)), m_thread([this](std::stop_token s) { run(s); }) {}

Transport::~Transport() {
    m_thread.request_stop();
    m_wake.notify_all();
    m_thread.join();
    m_output->stop();
}

void Transport::setProject(core::Project p) {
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
        Part *last = m_heard.empty() ? nullptr : &m_heard.back();
        if (last && last->rate == b.rate && std::abs(last->from + last->count * b.rate - at) < .01 && last->at + last->count == m_sent + done) last->count += n;
        else m_heard.push_back({m_sent + done, at, n, b.rate});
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

Transport::BlockPtr Transport::make(std::int64_t from, double rate) {
    auto b = std::make_unique<Block>();
    b->from = from;
    b->rate = rate;
    if (rate == 1) {
        m_follow = -1;
        m_mixer.mix(from, b->s, kBlock);
        return b;
    }
    if (!m_stretch) m_stretch = std::make_unique<Stretch>();
    const auto read = [&](std::int64_t at, int n) { m_input.resize(std::size_t(n) * 2); m_mixer.mix(at, m_input.data(), n); };
    if (from != m_follow || rate != m_followRate) {
        const int n = m_stretch->seekLength(rate);
        read(from, n);
        m_stretch->seek(m_input.data(), n);
        m_fed = from + n;
        m_followRate = rate;
    }
    const int n = int(span(rate));
    read(m_fed, n);
    m_stretch->process(m_input.data(), n, b->s, kBlock);
    m_fed += n;
    m_follow = from + n;
    return b;
}

void Transport::run(std::stop_token stop) {
    int seen = 0;
    for (;;) {
        core::Project project;
        bool edited = false, changed = false;      // пересчитать звук; правка в проекте
        int turn;
        Mode mode;
        std::int64_t start, next;
        double rate;
        {
            std::unique_lock g(m_lock);
            m_wake.wait(g, stop, [&] {
                return m_edited || m_rated || m_turn != seen || (m_mode == Mode::Play && m_queue.size() < kAhead) || (m_mode == Mode::Scrub && m_queue.empty() && m_running);
            });
            if (stop.stop_requested()) return;
            m_old.clear();
            if (m_edited) { project = m_project; edited = changed = true; m_edited = false; m_follow = -1; }
            if (m_rated) { edited = true; m_rated = false; }
            turn = m_turn;
            mode = m_mode;
            start = m_start;
            next = m_next;
            rate = mode == Mode::Scrub ? 1 : m_rate;
        }
        if (changed) m_mixer.setProject(std::move(project));
        if (turn != seen) {                        // пуск, стоп, переход или отрывок
            seen = turn;
            if (mode == Mode::Idle) {
                m_output->stop();
                std::lock_guard g(m_lock);
                m_running = false;
                m_queue.clear();
                m_used = 0;
                continue;
            }
            const std::int64_t from = core::scaled(start, 1, kSample);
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
            std::int64_t from = 0;
            {
                std::lock_guard g(m_lock);
                if (m_queue.size() <= kKeep + 3) from = -1;
                else from = m_queue[kKeep]->from;
            }
            if (from >= 0) {
                std::vector<BlockPtr> fresh;
                for (int i = 0; i < 3; ++i) fresh.push_back(make(from + i * span(rate), rate));
                std::lock_guard g(m_lock);
                if (m_turn != turn) continue;
                std::size_t k = 0;
                while (k < m_queue.size() && m_queue[k]->from != from) ++k;
                if (k < m_queue.size() && k > 0) { // без щелчка: старое плавно уходит в новое
                    for (int i = 0; i < kFade; ++i)
                        for (int c = 0; c < 2; ++c) {
                            const float v = float(i) / float(kFade);
                            float &x = fresh[0]->s[i * 2 + c];
                            x = x * v + m_queue[k]->s[i * 2 + c] * (1 - v);
                        }
                    while (m_queue.size() > k) { m_old.push_back(std::move(m_queue.back())); m_queue.pop_back(); }
                    for (auto &b : fresh) m_queue.push_back(std::move(b));
                    m_next = from + 3 * span(rate);
                }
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
