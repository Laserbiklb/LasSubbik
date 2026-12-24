#include "mixer.h"
#include "files.h"
#include "frameindex.h"
#include "meter.h"
#include "sound.h"
#include <algorithm>
#include <cmath>

namespace sound {

struct Mixer::Source {
    std::shared_ptr<const core::Clip> clip;
    std::shared_ptr<const core::Media> media;
    int stream = 0;
    bool center = false;
    std::int64_t first = 0;                    // с какого отсчёта файла понадобится
    std::mutex lock;                           // открывает один поток, читает другой
    media::Sound file;
    bool tried = false, good = false;
    ClipSound sound;                           // только для потока сведения
    std::int64_t done = -1;                    // до какого отсчёта таймлайна сыграно

    void take(const core::Clip &c) { stream = c.stream; center = c.channels == core::Channels::Center; }
    bool fits(const core::Clip &c, const core::Media &m) const { return m.path == media->path && stream == c.stream && center == (c.channels == core::Channels::Center); }
    bool sameFile(const Source &o) const { return media->path == o.media->path && stream == o.stream && center == o.center; }
};

Mixer::Mixer(bool film) : m_film(film), m_opener([this](std::stop_token s) { opener(s); }) {}
Mixer::~Mixer() { m_opener.request_stop(); m_wake.notify_all(); }
int Mixer::opened() const { return m_count; }

void Mixer::setProject(core::Project p) {
    m_project = std::move(p);
    m_audible = core::Audible(m_project, m_film);
    // Клипа больше нет или у него другой файл — закрываем
    std::erase_if(m_open, [&](auto &x) {
        const auto c = m_project.get<core::Clip>(x.first);
        const auto m = c ? m_project.get<core::Media>(c->media) : nullptr;
        return !m || !x.second->fits(*c, *m);
    });
    m_count = int(m_open.size());
}

std::shared_ptr<Mixer::Source> Mixer::source(const core::Layer &l) {
    auto &s = m_open[l.clip->id];
    if (!s) {
        s = std::make_shared<Source>();
        s->media = l.media;
        s->take(*l.clip);
        s->first = l.at / kSample - (l.clip->reversed ? kRate : 0);
        m_count = int(m_open.size());
    }
    s->clip = l.clip;
    return s;
}

void Mixer::open(Source &s) {
    s.good = s.file.open(core::fromUtf8(s.media->path), s.stream, s.center) == media::Fail::None;
    float warm[2 * kBlock];
    if (s.good) s.file.read(s.first, warm, kBlock);    // место найдено заранее
    s.tried = true;
    if (!s.good && onBad) onBad(s.media->id);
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
        if (!s->tried) open(*s);
    }
}

void Mixer::prepare(std::int64_t from, std::int64_t to) {
    std::vector<core::Id> need;
    for (const core::Layer &l : core::soundsIn(m_project, from * kSample, to * kSample, !m_film)) {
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

void Mixer::mix(std::int64_t from, float *out, int count, std::vector<TrackPeak> *peaks) {
    std::fill_n(out, count * 2, 0.f);
    m_part.resize(std::size_t(count) * 2);
    auto layers = core::soundsIn(m_project, from * kSample, (from + count) * kSample, peaks != nullptr);
    // По времени: правая половина разреза продолжает левую
    std::stable_sort(layers.begin(), layers.end(), [](const core::Layer &a, const core::Layer &b) { return a.clip->start < b.clip->start; });
    std::size_t lanes = 0;
    for (const core::Layer &l : layers) {
        const core::Clip &c = *l.clip;
        const auto track = m_project.get<core::Track>(c.track);
        if (!peaks && !m_audible(*track)) continue;
        const auto s = source(l);
        std::lock_guard g(s->lock);
        if (!s->tried) open(*s);
        if (!s->good) continue;
        // Края клипа — с точностью до отсчёта
        const std::int64_t start = core::scaled(c.start, 1, kSample), begin = std::max(from, start), end = std::min(from + count, core::scaled(c.start + c.length, 1, kSample));
        if (begin >= end) continue;
        const int n = int(end - begin);
        if (begin == start && s->done != begin)
            for (auto &x : m_open) if (x.second != s && x.second->done == begin && s->sameFile(*x.second) && s->sound.follow(x.second->sound, c)) break;
        s->sound.play([&](std::int64_t at, float *o, int k) { s->file.read(at, o, k); }, c, begin - start, m_part.data(), n);
        s->done = end;
        float *p = m_part.data();
        switch (c.channels) {
        case core::Channels::Left: for (int i = 0; i < n; ++i) p[i * 2 + 1] = p[i * 2]; break;
        case core::Channels::Right: for (int i = 0; i < n; ++i) p[i * 2] = p[i * 2 + 1]; break;
        case core::Channels::Mono: for (int i = 0; i < n; ++i) p[i * 2] = p[i * 2 + 1] = (p[i * 2] + p[i * 2 + 1]) / 2; break;
        case core::Channels::Both: case core::Channels::Center: break;     // центр уже выбран при чтении файла
        }
        core::ClipLevel(c).apply(begin - start, p, n);
        std::size_t lane = 0;
        while (lane < lanes && m_lanes[lane].track->id != track->id) ++lane;
        if (lane == lanes) {
            if (m_lanes.size() == lanes) m_lanes.emplace_back();
            m_lanes[lane].track = track;
            m_lanes[lane].sum.assign(std::size_t(count) * 2, 0.f);
            ++lanes;
        }
        float *to = m_lanes[lane].sum.data() + (begin - from) * 2;
        for (int i = 0; i < n * 2; ++i) to[i] += p[i];
    }
    const float all = float(std::max(0., m_project.settings()->volume));
    for (std::size_t k = 0; k < lanes; ++k) {
        const core::Track &t = *m_lanes[k].track;
        float left, right;
        core::balanceGains(t.balance, left, right);
        left *= float(std::max(0., t.volume));
        right *= float(std::max(0., t.volume));
        const bool heard = m_audible(t);
        TrackPeak peak{t.id};
        const float *s = m_lanes[k].sum.data();
        for (int i = 0; i < count; ++i) {
            const float l = s[i * 2] * left, r = s[i * 2 + 1] * right;
            peak.left = std::max(peak.left, std::abs(l));
            peak.right = std::max(peak.right, std::abs(r));
            if (heard) { out[i * 2] += l * all; out[i * 2 + 1] += r * all; }
        }
        if (peaks) peaks->push_back(peak);
    }
}

Measured measure(const core::Project &p, std::int64_t from, std::int64_t to, std::stop_token stop, const std::function<void(double)> &progress) {
    Mixer m(true);
    m.setProject(p);
    Loudness loud(true);
    std::vector<float> s(std::size_t(kRate) / 10 * 2);
    const std::int64_t a = core::scaled(from, 1, kSample), b = core::scaled(to, 1, kSample);
    for (std::int64_t at = a; at < b;) {
        if (stop.stop_requested()) return {{}, 0, true};
        const int n = int(std::min<std::int64_t>(b - at, kRate / 10));
        if ((at - a) % (kRate * 5) == 0) m.prepare(at, at + kRate * 10);
        m.mix(at, s.data(), n);
        loud.add(s.data(), n);
        at += n;
        if (progress) progress(double(at - a) / double(b - a));
    }
    return {loud.whole(), loud.truePeak(), false};
}

}  // namespace sound
