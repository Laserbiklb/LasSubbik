#include "fit.h"
#include "files.h"
#include "frameindex.h"
#include "meter.h"
#include <algorithm>
#include <cmath>
#include <set>

namespace sound {
namespace {
constexpr int kPart = kRate / 10;

// Весь отрезок кусками по 0,1 с. Ложь — остановлено
template <class Take, class Use> bool walk(Mixer &m, std::int64_t a, std::int64_t b, std::stop_token stop, Take take, Use use, const Progress &progress, const std::function<void(Doing)> &doing = {}, std::set<std::string> *lost = nullptr) {
    const NoDust clean;
    std::stop_callback leave(stop, [&] { m.cancelPlugs(); });
    std::vector<float> s(std::size_t(kPart) * 2);
    for (std::int64_t at = a; at < b;) {
        if (stop.stop_requested()) return false;
        const int n = int(std::min<std::int64_t>(b - at, kPart));
        if ((at - a) % (kRate * 5) == 0) {
            m.prepare(at, at + kRate * 10);
            bool slow = false;
            if (!m.waitPlugs(stop, [&] { slow = true; if (doing) doing(Doing::Plugin); })) return false;
            if (slow && doing) doing(Doing::Mix);
            m.settlePlugs();
        }
        m.plugs().at(at * kSample);
        take(at, s.data(), n);
        if (m.failure()) return false;
        use(at, s.data(), n);
        at += n;
        // Дальше ненужные плагины закрываются: кого не было, записать пора сейчас
        if (lost && ((at - a) % (kRate * 5) == 0 || at >= b)) m.lost(*lost);
        if (progress) progress(double(at - a) / double(b - a));
    }
    return true;
}
}  // namespace

Mixed mixdown(const core::Project &p, std::int64_t a, std::int64_t b, const std::function<void(const float *, int)> &use, std::stop_token stop, const Progress &progress, const Stores &have) {
    using How = Mixed::How;
    if (have.speech)
        if (const auto w = have.speech->finish(p, stop, [&, told = false](double v) mutable { if (have.doing && !told && v < 1) { told = true; have.doing(Doing::Speech); } }); w != SpeechStore::Waited::Done) return {w == SpeechStore::Waited::Stopped ? How::Stopped : How::NoSpeech};
    if (have.doing) have.doing(Doing::Mix);
    Mixer m(true, std::make_shared<Plugs>(true));
    m.edits = have.edits;
    m.speech = have.speech;
    m.startAt(std::max<std::int64_t>(0, a - kRate * 10));
    m.setProject(p);
    const auto broken = [&] { const auto f = m.failure(); return Mixed{f ? How::Plugin : How::Stopped, {}, f}; };
    if (a >= b) return {};
    std::set<std::string> lost;
    const auto take = [&](std::int64_t at, float *s, int n) { m.mix(at, s, n); };
    // Запас 10 с до начала: компрессор и хвосты звучат как в целом ролике
    if (const std::int64_t early = std::max<std::int64_t>(0, a - kRate * 10); early < a)
        if (!walk(m, early, a, stop, take, [](std::int64_t, const float *, int) {}, {}, have.doing)) return broken();
    if (!walk(m, a, b, stop, take, [&](std::int64_t, const float *s, int n) { use(s, n); }, progress, have.doing, &lost)) return broken();
    return {How::Done, {lost.begin(), lost.end()}, {}};
}

Measured measure(const core::Project &p, std::int64_t from, std::int64_t to, std::stop_token stop, const Progress &progress, const Stores &have) {
    Loudness loud(true);
    const std::int64_t a = core::scaled(from, 1, kSample), b = core::scaled(to, 1, kSample);
    const Mixed m = mixdown(p, a, b, [&](const float *s, int n) { loud.add(s, n); }, stop, progress, have);
    if (m.how != Mixed::How::Done) return {{}, 0, m.how == Mixed::How::Stopped, {}, m.broken, m.how == Mixed::How::NoSpeech};
    if (a >= b) return {};
    return {loud.whole(), loud.truePeak(), false, m.without, {}, false};
}

Fitted fitClip(const core::Project &p, const core::Id &id, std::stop_token stop, const Progress &progress, const Stores &have) {
    using R = Fitted::Result;
    Fitted f;
    const auto was = p.get<core::Clip>(id);
    if (!was) { f.result = R::Silent; return f; }
    core::Clip c = *was;
    f.clip = c;
    std::erase_if(c.sounds, [](const core::SoundEffect &e) { return e.fitted; });
    const std::int64_t a = core::scaled(c.start, 1, kSample), b = core::scaled(c.start + c.length, 1, kSample);
    int pass = 0;
    const auto plugs = std::make_shared<Plugs>(true);                  // одни на все проходы: загружаются не быстро
    const auto listen = [&](const core::Clip &now, Loudness &loud) {   // ход: первый проход — половина, дальше всё меньшие доли
        core::Project q = p;
        core::Clip k = now;
        k.off = false;
        q.put(k);
        core::Track t = *q.get<core::Track>(k.track);
        t.muted = false;
        q.put(t);
        Mixer m(true, plugs);
        m.edits = have.edits;
        m.startAt(a);
        m.setProject(q);
        m.forget();
        const double done = 1 - std::pow(.5, pass), part = std::pow(.5, ++pass);
        const bool whole = walk(m, a, b, stop, [&](std::int64_t at, float *s, int n) { m.tap(id, at, s, n); }, [&](std::int64_t, const float *s, int n) { loud.add(s, n); },
                    progress ? Progress([&](double v) { progress(done + part * v); }) : Progress());
        f.broken = m.failure();
        f.without = plugs->missing();
        return whole;
    };
    Loudness first(true);
    if (!listen(c, first)) { f.result = f.broken ? R::Broken : R::Stopped; return f; }
    const auto quiet = first.whole();
    if (!quiet) { f.result = R::Silent; return f; }
    const double need = kGoal - *quiet, tenth = std::round(need * 10) / 10;
    if (need <= core::kLoudest && core::decibels(first.truePeak()) + need <= -1) {
        c.volume = core::gainOf(tenth);
        f.clip = c;
        f.lufs = *quiet + tenth;
        if (progress) progress(1);
        return f;
    }
    c.volume = 1;
    const int gain = core::addSound(c.sounds, core::SoundFx::Gain), limit = core::addSound(c.sounds, core::SoundFx::Limiter);
    const auto &range = core::soundFxKind(core::SoundFx::Gain).settings[0];
    double g = std::clamp(need, range.min, range.max), best = 1e9, wasGain = 0, wasLoud = 0, k = 1;
    for (int i = 0; i < 8; ++i) {
        core::setSound(*core::soundOf(c.sounds, gain), 0, g);
        for (const int e : {gain, limit}) core::soundOf(c.sounds, e)->fitted = true;
        Loudness loud;
        if (!listen(c, loud)) { f.result = f.broken ? R::Broken : R::Stopped; f.clip = *was; f.effects = false; return f; }
        const double now = loud.whole().value_or(-70), short_ = kGoal - now;
        if (std::abs(short_) < best) { best = std::abs(short_); f.clip = c; f.lufs = now; f.effects = true; }
        if (std::abs(short_) <= .1 || (g >= range.max && short_ > 0) || (g <= range.min && short_ < 0)) break;
        if (i && g != wasGain) k = std::clamp((now - wasLoud) / (g - wasGain), .25, 1.);
        wasGain = g;
        wasLoud = now;
        g = std::clamp(g + short_ / k, range.min, range.max);
    }
    if (progress) progress(1);
    return f;
}

Fitted fitFile(const core::Media &m, std::stop_token stop) {
    core::Project p;
    core::Track t;
    t.id = {1, 1};
    t.type = int(core::TrackType::Audio);
    p.put(t);
    p.put(m);
    core::Clip c;
    c.id = {1, 2};
    c.track = t.id;
    c.media = m.id;
    c.length = m.duration;
    p.put(c);
    return fitClip(p, c.id, stop);
}

Fitted FitStore::of(const core::Media &m, std::stop_token stop) {
    std::shared_ptr<Slot> s;
    { std::lock_guard g(m_lock); auto &x = m_slots[m.path + '|' + std::to_string(m.duration)]; if (!x) x = std::make_shared<Slot>(); s = x; }
    std::unique_lock g(s->lock, std::defer_lock);
    while (!g.try_lock_for(std::chrono::milliseconds(20))) if (stop.stop_requested()) { Fitted f; f.result = Fitted::Result::Stopped; return f; }
    std::error_code ec;
    const auto file = core::realPath(m.path);
    const auto size = std::filesystem::file_size(file, ec);
    const auto time = std::filesystem::last_write_time(file, ec);
    if (s->got && s->size == size && s->time == time) return *s->got;
    Fitted f = fitFile(m, stop);
    ++m_count;
    if (f.result != Fitted::Result::Stopped) { s->got = f; s->size = size; s->time = time; }
    return f;
}

std::shared_ptr<const core::NoiseProfile> learnNoise(const core::Project &p, const core::Id &owner, int effect, std::int64_t from, std::int64_t to, std::stop_token stop, const Stores &have) {
    const std::int64_t a = core::scaled(from, 1, kSample), b = core::scaled(to, 1, kSample);
    if (b - a < kPart) return nullptr;
    core::SoundChain c = core::chainOf(p, owner);
    const auto i = std::find_if(c.begin(), c.end(), [&](const core::SoundEffect &e) { return e.id == effect; });
    if (i == c.end()) return nullptr;
    c.erase(i, c.end());
    Mixer m(false, std::make_shared<Plugs>(true));                     // как слышит человек: и «только эта» действует
    m.edits = have.edits;
    m.speech = have.speech;
    m.setProject(core::withChain(p, owner, std::move(c)));
    NoiseEar ear;
    if (!walk(m, a, b, stop, [&](std::int64_t at, float *s, int n) { m.tap(owner, at, s, n); }, [&](std::int64_t, const float *s, int n) { ear.add(s, n); }, {})) return nullptr;
    return ear.profile();
}

}  // namespace sound
