#include "mixer.h"
#include "compound.h"
#include "files.h"
#include "frameindex.h"
#include "sound.h"
#include <algorithm>
#include <cmath>
#include <xmmintrin.h>

namespace sound {

struct Mixer::Source {
    std::shared_ptr<const core::Clip> clip;
    std::shared_ptr<const core::Media> media;
    std::filesystem::path where;               // откуда на самом деле: папка проекта могла переехать
    core::Clip took;                           // каким был клип, когда файл открывали: важны дорожка, каналы, разовые эффекты
    std::int64_t first = 0;                    // с какого отсчёта файла понадобится
    std::mutex lock;                           // открывает один поток, читает другой
    ClipFile file;
    std::unique_ptr<Mixer> inner;              // составной клип: вместо файла — сведение того, что внутри
    bool tried = false, good = false;
    ClipSound sound;                           // только для потока сведения
    Chain chain;
    std::int64_t done = -1;                    // до какого отсчёта таймлайна сыграно

    static bool alike(const core::Clip &a, const core::Clip &b) {
        return a.edits == b.edits && a.stream == b.stream && (!a.edits.empty() || (a.channels == core::Channels::Center) == (b.channels == core::Channels::Center));
    }
    // Вытянутому краю после разового эффекта готового звука может не хватить: ищем снова
    bool fits(const core::Clip &c, const core::Media &m) const { return m.path == media->path && core::realPath(m.path) == where && alike(took, c) && (c.edits.empty() || (c.in == took.in && core::pieceEnd(c) == core::pieceEnd(took))); }
    bool sameFile(const Source &o) const { return !inner && !o.inner && media->path == o.media->path && alike(took, o.took); }
};

Mixer::Mixer(bool film, std::shared_ptr<Plugs> plugs, bool nested) : m_film(film), m_nested(nested), m_plugs(plugs ? std::move(plugs) : std::make_shared<Plugs>()), m_opener([this](std::stop_token s) { opener(s); }) {}
Mixer::~Mixer() { m_opener.request_stop(); m_wake.notify_all(); }
int Mixer::opened() const { return m_count; }
void Mixer::lost(std::set<std::string> &names) {
    for (std::string &n : m_plugs->missing()) names.insert(std::move(n));
    for (auto &x : m_open) if (x.second->inner) x.second->inner->lost(names);
}

void Mixer::setProject(core::Project p) {
    m_project = std::move(p);
    m_audible = core::Audible(m_project, m_film || m_nested);
    m_solo = false;
    if (!m_film && !m_nested) m_project.each<core::Track>([&](const core::Track &t) { m_solo = m_solo || (t.solo && t.type == int(core::TrackType::Audio)); });
    m_plugs->want(m_project, m_place * kSample);
    m_plugs->settle();
    // Клипа больше нет или у него другой файл — закрываем
    std::erase_if(m_open, [&](auto &x) {
        const auto c = m_project.get<core::Clip>(x.first);
        const auto m = c ? m_project.get<core::Media>(c->media) : nullptr;
        return !m || (core::isCompound(*m) ? !x.second->inner || !(x.second->media->id == m->id) : x.second->inner || !x.second->fits(*c, *m));
    });
    // Внутри составного могли что-то изменить: запомненный звук — прежний
    for (auto &x : m_open) if (x.second->inner) {
        std::lock_guard g(x.second->lock);
        const auto in = core::contentOf(m_project, x.second->media->id);
        x.second->inner->setProject(in ? *in : core::Project());
        x.second->sound = ClipSound();
    }
    for (auto &x : m_open) if (!x.second->inner && !x.second->took.edits.empty()) {
        std::lock_guard g(x.second->lock);
        if (x.second->tried && x.second->file.refresh()) x.second->sound = ClipSound();    // запомненное — из прежнего звука
    }
    std::erase_if(m_chains, [&](const auto &x) { return core::chainOf(m_project, x.first).empty(); });
    m_lanes.clear();
    m_ducks.clear();
    if (speech) m_project.each<core::Track>([&](const core::Track &t) {
        const auto l = core::leadOf(m_project, t);
        if (!l) return;
        core::DuckLevel d(core::spokenOn(m_project, l->id, t.duck.sense, t.duck.pause, [&](const core::Media &m, const core::Clip &c) { return speech->find(m, c); }), t.duck);
        if (!d.empty()) m_ducks.emplace(t.id, std::move(d));
    });
    std::map<core::Id, std::size_t> places;
    for (const core::Layer &l : core::soundsIn(m_project, INT64_MIN, INT64_MAX, !m_film)) {
        const auto [i, first] = places.try_emplace(l.clip->track, m_lanes.size());
        if (first) m_lanes.push_back({m_project.get<core::Track>(l.clip->track), {}});
        m_lanes[i->second].pieces.push_back({l.clip, l.media, core::scaled(l.clip->start, 1, kSample), core::scaled(l.clip->start + l.clip->length, 1, kSample)});
    }
    // Составной на видеодорожке звучит сам; глаз дорожки его звук не выключает
    m_direct.clear();
    m_project.each<core::Clip>([&](const core::Clip &c) {
        const auto t = m_project.get<core::Track>(c.track);
        const auto m = m_project.get<core::Media>(c.media);
        if (!t || !m || c.off || t->type != int(core::TrackType::Video) || !core::isCompound(*m) || !core::soundInside(m_project, m->id)) return;
        m_direct.push_back({m_project.get<core::Clip>(c.id), m, core::scaled(c.start, 1, kSample), core::scaled(c.start + c.length, 1, kSample)});
    });
    std::stable_sort(m_direct.begin(), m_direct.end(), [](const Piece &a, const Piece &b) { return a.start < b.start; });
    for (Lane &l : m_lanes) std::stable_sort(l.pieces.begin(), l.pieces.end(), [](const Piece &a, const Piece &b) { return a.start < b.start; });
    m_count = int(m_open.size());
}

std::shared_ptr<Mixer::Source> Mixer::source(const core::Layer &l) {
    auto &s = m_open[l.clip->id];
    if (!s) {
        s = std::make_shared<Source>();
        s->media = l.media;
        s->took = *l.clip;
        if (core::isCompound(*l.media)) {
            s->inner = std::make_unique<Mixer>(m_film, std::make_shared<Plugs>(m_plugs->offline()), true);
            s->inner->edits = edits;
            s->inner->speech = speech;
            s->inner->onBad = onBad;
            s->inner->plugs().onEvent = [outer = std::weak_ptr<Plugs>(m_plugs)](const PlugEvent &e) { if (const auto p = outer.lock(); p && p->onEvent) p->onEvent(e); };
            const auto in = core::contentOf(m_project, l.media->id);
            s->inner->setProject(in ? *in : core::Project());
        } else s->where = core::realPath(l.media->path);
        s->chain.seats = [this, owner = l.clip->id](int id) { return m_plugs->seat(owner, id); };
        s->first = l.at / kSample - (l.clip->reversed ? kRate : 0);
        m_count = int(m_open.size());
    }
    s->clip = l.clip;
    return s;
}

void Mixer::open(Source &s) {
    if (s.inner) {                                         // открывать нечего, но его файлы пусть готовятся
        s.inner->prepare(s.first, s.first + kRate);
        s.good = s.tried = true;
        return;
    }
    s.good = s.file.open(*s.media, s.took, edits, m_film || m_plugs->offline());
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

void Mixer::forget() {
    m_plugs->forget();
    for (auto &x : m_open) if (x.second->inner) { std::lock_guard g(x.second->lock); x.second->inner->forget(); }
    for (auto &x : m_open) x.second->chain.forget();
    for (auto &x : m_chains) x.second.forget();
}

Chain &Mixer::chain(const core::Id &owner) {
    Chain &c = m_chains[owner];
    if (!c.seats) c.seats = [this, owner](int id) { return m_plugs->seat(owner, id); };
    return c;
}

void Mixer::prepare(std::int64_t from, std::int64_t to) {
    m_place = from;
    m_plugs->want(m_project, from * kSample);
    std::vector<core::Id> need;
    const auto near_ = [&](const core::Layer &l) {
        need.push_back(l.clip->id);
        if (const auto i = m_open.find(l.clip->id); i != m_open.end()) {
            if (!i->second->inner) return;
            // Внутри — свои файлы: тот же отрезок, но его временем
            const core::Clip &c = *l.clip;
            const std::int64_t a = core::insideFile(c, std::max(from * kSample, c.start)) / kSample, b = core::insideFile(c, std::min(to * kSample, c.start + c.length)) / kSample;
            std::lock_guard g(i->second->lock);
            i->second->inner->prepare(std::max<std::int64_t>(0, std::min(a, b)), std::max(a, b) + 1);
            return;
        }
        auto s = source(l);
        { std::lock_guard g(m_lock); m_wait.push_back(std::move(s)); }
        m_wake.notify_all();
    };
    for (const core::Layer &l : core::soundsIn(m_project, from * kSample, to * kSample, !m_film)) {
        near_(l);
    }
    for (const Piece &p : m_direct) if (p.start < to && p.end > from) near_({p.clip, p.media, core::insideFile(*p.clip, std::max(from * kSample, p.clip->start)), p.clip->start, p.clip->start + p.clip->length});
    // Далёкие закрываются: открытых файлов немного и в длинном проекте
    if (m_open.size() > need.size() + 8)
        std::erase_if(m_open, [&](const auto &x) { return std::find(need.begin(), need.end(), x.first) == need.end(); });
    m_count = int(m_open.size());
}

Mixer::Source *Mixer::ready(const Piece &p, std::int64_t from) {
    const std::int64_t at = std::max(from * kSample, p.clip->start);
    const auto s = source({p.clip, p.media, core::insideFile(*p.clip, at), p.clip->start, p.clip->start + p.clip->length});
    std::lock_guard g(s->lock);
    if (!s->tried) open(*s);
    return s->good ? s.get() : nullptr;
}

void Mixer::raw(const Piece &p, Source &s, std::int64_t at, float *out, int count) {
    std::fill_n(out, count * 2, 0.f);
    const core::Clip &c = *p.clip;
    const std::int64_t begin = std::max<std::int64_t>(at, 0), end = std::min(at + count, p.end - p.start);
    if (begin >= end) return;
    const int n = int(end - begin);
    float *o = out + (begin - at) * 2;
    std::lock_guard g(s.lock);
    // Правая половина разреза продолжает левую
    if (!begin && s.done != p.start)
        for (auto &x : m_open) if (x.second.get() != &s && x.second->done == p.start && s.sameFile(*x.second) && s.sound.follow(x.second->sound, c)) break;
    if (s.inner) s.sound.play([&](std::int64_t place, float *to, int k) {
        // До начала и после конца содержимого тихо; хвосты эффектов внутри на его конце обрываются
        std::fill_n(to, k * 2, 0.f);
        const std::int64_t last = core::scaled(s.media->duration, 1, kSample), x = std::max<std::int64_t>(place, 0), y = std::min(place + k, last);
        for (std::int64_t at_ = x; at_ < y;) { const int part = int(std::min<std::int64_t>(kBlock, y - at_)); s.inner->sum(at_, to + (at_ - place) * 2, part); at_ += part; }
    }, c, begin, o, n);
    else s.sound.play([&](std::int64_t place, float *to, int k) { s.file.read(place, to, k); }, c, begin, o, n);
    s.done = p.start + end;
    if (!s.inner) core::takeChannels(c.channels, o, n);
}

void Mixer::whole(const Piece &p, Source &s, std::int64_t at, float *out, int count) {
    if (p.clip->sounds.empty()) return raw(p, s, at, out, count);
    s.chain.pull(p.clip->sounds, [&](std::int64_t a, float *o, int n) { raw(p, s, a, o, n); }, at, out, count, 0, !m_film);
}

void Mixer::lane(const Lane &l, std::int64_t from, float *out, int count) {
    std::fill_n(out, count * 2, 0.f);
    for (const Piece &p : l.pieces) {
        if (p.start >= from + count) break;
        const std::int64_t begin = std::max(from, p.start), end = std::min(from + count, p.end);
        if (begin >= end) continue;
        Source *s = ready(p, begin);
        if (!s) continue;
        const int n = int(end - begin);
        m_part.resize(std::size_t(n) * 2);
        whole(p, *s, begin - p.start, m_part.data(), n);
        core::ClipLevel(*p.clip).apply(begin - p.start, m_part.data(), n);
        float *to = out + (begin - from) * 2;
        for (int i = 0; i < n * 2; ++i) to[i] += m_part[std::size_t(i)];
    }
}

void Mixer::treated(const Lane &l, std::int64_t from, float *out, int count) {
    if (l.track->sounds.empty()) return lane(l, from, out, count);
    chain(l.track->id).pull(l.track->sounds, [&](std::int64_t a, float *o, int n) { lane(l, a, o, n); }, from, out, count, INT64_MIN / 2, !m_film);
}

void Mixer::sum(std::int64_t from, float *out, int count) {
    std::fill_n(out, count * 2, 0.f);
    const bool shown = m_peaks && from + count > m_from;
    for (const Lane &l : m_lanes) {
        const core::Track &t = *l.track;
        const bool heard = m_audible(t);
        if (!heard && !m_peaks) continue;
        // Хвосты эффектов дорожки звучат и там, где клипов уже нет
        if (t.sounds.empty() && std::none_of(l.pieces.begin(), l.pieces.end(), [&](const Piece &p) { return p.start < from + count && p.end > from; })) continue;
        m_lane.resize(std::size_t(count) * 2);
        treated(l, from, m_lane.data(), count);
        if (const auto d = m_ducks.find(t.id); d != m_ducks.end()) d->second.apply(from, m_lane.data(), count);
        float left, right;
        core::balanceGains(t.balance, left, right);
        left *= float(std::max(0., t.volume));
        right *= float(std::max(0., t.volume));
        TrackPeak peak{t.id};
        for (int i = 0; i < count; ++i) {
            const float a = m_lane[std::size_t(i) * 2] * left, b = m_lane[std::size_t(i) * 2 + 1] * right;
            peak.left = std::max(peak.left, std::abs(a));
            peak.right = std::max(peak.right, std::abs(b));
            if (heard) { out[i * 2] += a; out[i * 2 + 1] += b; }
        }
        if (!shown) continue;
        const auto i = std::find_if(m_peaks->begin(), m_peaks->end(), [&](const TrackPeak &x) { return x.track == t.id; });
        if (i == m_peaks->end()) m_peaks->push_back(peak);
        else { i->left = std::max(i->left, peak.left); i->right = std::max(i->right, peak.right); }
    }
    straight(from, out, count);
}

void Mixer::straight(std::int64_t from, float *out, int count) {
    if (m_solo) return;                                    // слушают одну дорожку, а он не на ней; в готовый ролик идёт
    for (const Piece &p : m_direct) {
        if (p.start >= from + count) break;
        const std::int64_t begin = std::max(from, p.start), end = std::min(from + count, p.end);
        if (begin >= end) continue;
        Source *s = ready(p, begin);
        if (!s) continue;
        const int n = int(end - begin);
        m_part.resize(std::size_t(n) * 2);
        raw(p, *s, begin - p.start, m_part.data(), n);
        for (int i = 0; i < n * 2; ++i) out[(begin - from) * 2 + i] += m_part[std::size_t(i)];
    }
}

void Mixer::total(std::int64_t from, float *out, int count) {
    const auto s = m_project.settings();
    if (s->sounds.empty()) return sum(from, out, count);
    chain(s->id).pull(s->sounds, [&](std::int64_t a, float *o, int n) { sum(a, o, n); }, from, out, count, INT64_MIN / 2, !m_film);
}

void Mixer::mix(std::int64_t from, float *out, int count, std::vector<TrackPeak> *peaks) {
    m_peaks = peaks;
    m_from = from;
    total(from, out, count);
    m_peaks = nullptr;
    const float all = float(std::max(0., m_project.settings()->volume));
    if (all != 1) for (int i = 0; i < count * 2; ++i) out[i] *= all;
}

void Mixer::tap(const core::Id &owner, std::int64_t from, float *out, int count) {
    if (owner == core::ProjectSettings::kId) return total(from, out, count);
    for (const Lane &l : m_lanes) {
        if (l.track->id == owner) return treated(l, from, out, count);
        for (const Piece &p : l.pieces)
            if (p.clip->id == owner) if (Source *s = ready(p, from)) return whole(p, *s, from - p.start, out, count);
    }
    std::fill_n(out, count * 2, 0.f);
}

std::vector<Squeeze> Mixer::squeezes() {
    std::vector<Squeeze> r;
    const auto ask = [&](const core::Id &owner, const core::SoundChain &fx, Chain &c) {
        for (std::size_t i = 0; i < fx.size(); ++i) if (fx[i].type == core::SoundFx::Compressor) if (const double db = c.squeeze(i); db > 0) r.push_back({owner, fx[i].id, db});
    };
    for (auto &x : m_open) if (x.second->clip) ask(x.first, x.second->clip->sounds, x.second->chain);
    for (auto &x : m_chains) ask(x.first, core::chainOf(m_project, x.first), x.second);
    return r;
}

NoDust::NoDust() : m_was(_mm_getcsr()) { _mm_setcsr(m_was | 0x8040); }
NoDust::~NoDust() { _mm_setcsr(m_was); }

}  // namespace sound
