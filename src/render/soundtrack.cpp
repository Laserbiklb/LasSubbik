#include "soundtrack.h"
#include "meter.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>

namespace render {
namespace fs = std::filesystem;
namespace {
constexpr int kPart = 4800;
constexpr double kCeiling = -1, kMost = 20;                // дБ

struct Closer { void operator()(std::FILE *f) const { std::fclose(f); } };
using File = std::unique_ptr<std::FILE, Closer>;
File openFile(const fs::path &p, const wchar_t *how) {
    std::FILE *f = nullptr;
    return _wfopen_s(&f, p.c_str(), how) ? File() : File(f);
}
SoundFail wrong() { return errno == ENOSPC ? SoundFail::Full : SoundFail::Disk; }

// Ограничитель как в эффектах, но смотрит и между отсчётами
class Roof {
public:
    static constexpr int kLook = 240, kWindow = kLook + 1, kDelay = kLook + sound::Between::kDelay;
    explicit Roof(double ceiling) : m_ceiling(ceiling), m_held(kWindow, 1.), m_late(std::size_t(kDelay) * 2) {}
    bool worked() const { return m_worked; }
    void process(float *p, int n) {
        for (int i = 0; i < n; ++i, p += 2, ++m_at) {
            const float x = m_between.next(p);
            while (!m_tops.empty() && m_tops.back().second <= x) m_tops.pop_back();
            m_tops.emplace_back(m_at, x);
            if (m_tops.front().first < m_at - kLook) m_tops.pop_front();
            const double most = m_tops.front().second, m = most > m_ceiling ? m_ceiling / most : 1;
            m_worked = m_worked || m < 1;
            m_e = std::min(m, 1 - (1 - m_e) * kKeep);
            double &old = m_held[std::size_t(m_at % kWindow)];
            m_sum += m_e - old;
            old = m_e;
            if (m_at % kWindow == 0) { m_sum = 0; for (const double h : m_held) m_sum += h; }
            float *l = m_late.data() + m_at % kDelay * 2;
            const float g = float(std::min(1., m_sum / kWindow));
            for (int c = 0; c < 2; ++c) { const float y = l[c]; l[c] = p[c]; p[c] = y * g; }
        }
    }

private:
    static inline const double kKeep = std::exp(-1 / (.05 * sound::kRate));          // отпускание 50 мс
    const double m_ceiling;
    double m_e = 1, m_sum = kWindow;
    std::vector<double> m_held;
    std::vector<float> m_late;
    std::deque<std::pair<std::int64_t, float>> m_tops;
    std::int64_t m_at = 0;
    bool m_worked = false;
    sound::Between m_between;
};

struct Pass { double gain = 0, ceiling = kCeiling; std::optional<double> lufs; double peak = 0; bool limited = false; };

// Один проход по исходному звуку: усиление, ограничитель, измерение. to — записать то, что вышло
SoundFail run(const fs::path &from, const fs::path *to, std::int64_t samples, bool limit, double quieter, Pass &p, const std::stop_token &stop) {
    const File in = openFile(from, L"rb");
    if (!in) return SoundFail::Disk;
    File out;
    if (to && !(out = openFile(*to, L"wb"))) return wrong();
    Roof roof(std::pow(10., p.ceiling / 20));
    sound::Loudness loud(true);
    const float g = float(std::pow(10., p.gain / 20)), last = float(std::pow(10., -quieter / 20));
    std::vector<float> s(std::size_t(kPart) * 2);
    std::int64_t skip = limit ? Roof::kDelay : 0;          // задержка ограничителя возмещается
    for (std::int64_t at = 0, all = samples + skip; at < all;) {
        if (stop.stop_requested()) return SoundFail::Stopped;
        const int n = int(std::min<std::int64_t>(kPart, all - at)), have = int(std::clamp<std::int64_t>(samples - at, 0, n));
        if (std::fread(s.data(), 8, std::size_t(have), in.get()) != std::size_t(have)) return SoundFail::Disk;
        std::fill(s.begin() + have * 2, s.end(), 0.f);
        for (int i = 0; i < have * 2; ++i) s[std::size_t(i)] *= g;
        if (limit) roof.process(s.data(), n);
        for (int i = 0; i < n * 2; ++i) s[std::size_t(i)] *= last;
        const int drop = int(std::min<std::int64_t>(skip, n));
        skip -= drop;
        loud.add(s.data() + drop * 2, n - drop);
        if (out && std::fwrite(s.data() + drop * 2, 8, std::size_t(n - drop), out.get()) != std::size_t(n - drop)) return wrong();
        at += n;
    }
    if (out && std::fflush(out.get())) return wrong();
    p.lufs = loud.whole();
    p.peak = 20 * std::log10(std::max(loud.truePeak(), 1e-9));
    p.limited = roof.worked();
    return SoundFail::None;
}

SoundFail level(const SoundJob &job, const fs::path &raw, SoundResult &r, const std::stop_token &stop) {
    const double goal = core::renderLoudness(job.norm);
    const double peak = 20 * std::log10(std::max(r.peak, 1e-9));
    Pass p;
    p.gain = std::min(kMost, goal - *r.lufs);
    double quieter = 0;
    bool limit = peak + p.gain > kCeiling;
    if (!limit) {                                          // хватает громкости: считать нечего
        p.lufs = *r.lufs + p.gain;
        p.peak = peak + p.gain;
    } else {
        std::optional<Pass> best, last;
        double k = 1;
        const auto far = [&](const Pass &x) { return std::abs(goal - x.lufs.value_or(-70)); };
        for (int i = 0; i < 8; ++i) {
            if (const SoundFail f = run(raw, nullptr, job.samples, true, 0, p, stop); f != SoundFail::None) return f;
            if (job.progress) job.progress(.6 + .35 * (1 - std::pow(.6, i + 1)));
            const double lack = goal - p.lufs.value_or(-70), over = p.peak - kCeiling;
            const bool high = over > .01;
            // Без лишнего пика — всегда лучше, чем с ним
            const auto worse = [&](const Pass &x) { return std::pair(x.peak - kCeiling > .01, far(x)); };
            if (!best || worse(p) < worse(*best)) best = p;
            if (!high && (std::abs(lack) <= .1 || (p.gain >= kMost && lack > 0))) break;
            Pass next = p;
            if (high) { next.ceiling = p.ceiling - over; k = 1; }
            else if (last && last->ceiling == p.ceiling && last->gain != p.gain) k = std::clamp((*p.lufs - last->lufs.value_or(-70)) / (p.gain - last->gain), .25, 1.);
            if (std::abs(lack) > .1) next.gain = std::min(kMost, p.gain + lack / k);
            last = p;
            p = next;
        }
        p = *best;
        quieter = std::max(0., p.peak - kCeiling);
        if (quieter <= .01) quieter = 0;
    }
    const std::optional<double> want = p.lufs;
    if (const SoundFail f = run(raw, &job.to, job.samples, limit, quieter, p, stop); f != SoundFail::None) return f;
    r.gain = p.gain;
    r.limited = p.limited;
    r.lufs = p.lufs ? p.lufs : want;
    r.peak = std::pow(10., p.peak / 20);
    r.reached = r.lufs && std::abs(goal - *r.lufs) <= .15;
    return SoundFail::None;
}
}  // namespace

std::int64_t samplesOf(const core::RenderClock &c) { return std::max<std::int64_t>(1, core::scaled(c.frames, c.den * sound::kRate, c.num)); }

SoundResult makeSound(const SoundJob &job, std::stop_token stop) {
    SoundResult r;
    fs::path raw = job.to;
    if (job.norm != core::RenderNorm::Keep) raw += L".raw";
    const auto done = [&](SoundFail f) {
        std::error_code ec;
        if (raw != job.to) fs::remove(raw, ec);
        if (f != SoundFail::None) fs::remove(job.to, ec);
        r.fail = f;
        if (f == SoundFail::None && job.progress) job.progress(1);
        return r;
    };
    {
        File out = openFile(raw, L"wb");
        if (!out) return done(wrong());
        sound::Loudness loud(true);
        SoundFail write = SoundFail::None;
        std::stop_source halt;                             // диск кончился — дальше сводить незачем
        const std::stop_callback passOn(stop, [&] { halt.request_stop(); });
        const std::int64_t a = core::scaled(job.from, 1, sound::kSample);
        const auto m = sound::mixdown(job.project, a, a + job.samples, [&](const float *s, int n) {
            if (write != SoundFail::None) return;
            loud.add(s, n);
            if (std::fwrite(s, 8, std::size_t(n), out.get()) != std::size_t(n)) { write = wrong(); halt.request_stop(); }
        }, halt.get_token(), job.progress ? sound::Progress([&](double v) { job.progress(v * (raw == job.to ? 1 : .6)); }) : sound::Progress(), job.have);
        r.without = m.without;
        r.broken = m.broken;
        if (write == SoundFail::None && std::fflush(out.get())) write = wrong();
        if (stop.stop_requested()) write = SoundFail::Stopped;
        if (write == SoundFail::None && m.how != sound::Mixed::How::Done) write = m.how == sound::Mixed::How::Stopped ? SoundFail::Stopped : m.how == sound::Mixed::How::Plugin ? SoundFail::Plugin : SoundFail::Speech;
        r.lufs = loud.whole();
        r.peak = loud.truePeak();
        if (write != SoundFail::None) { out.reset(); return done(write); }
    }
    if (raw == job.to) return done(SoundFail::None);
    if (r.lufs) return done(level(job, raw, r, stop));
    std::error_code ec;                                    // тишину громче не сделать
    fs::rename(raw, job.to, ec);
    r.reached = false;
    return done(ec ? SoundFail::Disk : SoundFail::None);
}

}  // namespace render
