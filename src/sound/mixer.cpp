#include "mixer.h"
#include "cross.h"
#include "fadefx.h"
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
    std::int64_t last = 0;                     // и до какого — у составного клипа
    std::mutex lock;                           // открывает один поток, читает другой
    ClipFile file;
    std::unique_ptr<Mixer> inner;              // составной клип: вместо файла — сведение того, что внутри
    bool tried = false, good = false;
    ClipSound sound;                           // только для потока сведения
    Voicer voice;
    Chain better;                              // «Улучшить голос» — раньше всего остального
    Chain chain;
    FadeFx fading;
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
bool Mixer::waitPlugs(const std::stop_token &stop, const std::function<void()> &slow) {
    if (!m_plugs->wait(stop, slow)) return false;
    for (auto &x : m_open) if (Source &s = *x.second; s.inner) {
        std::lock_guard g(s.lock);
        if (!s.tried) open(s);                             // до него ещё не дошла очередь, а плагины внутри нужны сейчас
        if (!s.inner->waitPlugs(stop, slow)) return false;
    }
    return true;
}
void Mixer::settlePlugs() {
    m_plugs->settle();
    for (auto &x : m_open) if (x.second->inner) { std::lock_guard g(x.second->lock); x.second->inner->settlePlugs(); }
}
std::optional<PlugFailure> Mixer::failure() {
    if (auto f = m_plugs->failure()) return f;
    for (auto &x : m_open) if (x.second->inner) { std::lock_guard g(x.second->lock); if (auto f = x.second->inner->failure()) return f; }
    return {};
}
void Mixer::setPatience(double ms, bool strict) {
    m_plugs->setPatience(ms, strict);
    for (auto &x : m_open) if (x.second->inner) if (std::unique_lock g(x.second->lock, std::try_to_lock); g) x.second->inner->setPatience(ms, strict);
}
void Mixer::cancelPlugs() {
    m_plugs->cancel();
    std::lock_guard g(m_kin->lock);
    m_kin->cancelled = true;
    for (const auto &w : m_kin->all) if (const auto p = w.lock()) p->cancel();
}
void Mixer::lost(std::set<std::string> &names) {
    for (std::string &n : m_plugs->missing()) names.insert(std::move(n));
    for (auto &x : m_open) if (x.second->inner) { std::lock_guard g(x.second->lock); x.second->inner->lost(names); }
}

void Mixer::reread(const std::set<std::string> &files) {
    std::erase_if(m_open, [&](auto &x) {
        std::lock_guard g(x.second->lock);
        if (x.second->inner) { x.second->inner->reread(files); x.second->sound = ClipSound(); return false; }
        return files.contains(core::toUtf8(x.second->where));
    });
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
    // Не открылся: вдруг файл вернулся на место
    std::erase_if(m_open, [&](auto &x) { std::lock_guard g(x.second->lock); return !x.second->inner && x.second->tried && !x.second->good; });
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
    const std::vector<Lane> was = std::move(m_lanes);
    m_lanes.clear();
    m_ducks.clear();
    if (speech) m_project.each<core::Track>([&](const core::Track &t) {
        const auto l = core::leadOf(m_project, t);
        if (!l) return;
        core::DuckLevel d(core::spokenOn(m_project, l->id, t.duck.sense, t.duck.pause, [&](const core::Media &m, const core::Clip &c) { return speech->find(m, c); }), t.duck);
        if (!d.empty()) m_ducks.emplace(t.id, std::move(d));
    });
    std::map<core::Id, std::size_t> places;
    const auto wider = core::heardWider(m_project);        // перекрёстное затухание: куски заходят друг на друга
    for (core::Layer l : core::soundsIn(m_project, INT64_MIN, INT64_MAX, !m_film)) {
        if (const auto w = wider.find(l.clip->id); w != wider.end()) l.clip = w->second;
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
    for (Lane &l : m_lanes) settle(l);
    std::erase_if(m_flows, [&](const auto &x) { return std::none_of(m_lanes.begin(), m_lanes.end(), [&](const Lane &l) { return l.track->id == x.first && !l.homes.empty(); }); });
    for (auto &[id, f] : m_flows) {
        const auto of = [&, &id = id](const std::vector<Lane> &all) { return std::find_if(all.begin(), all.end(), [&](const Lane &l) { return l.track->id == id; }); };
        const auto a = of(was), b = of(m_lanes);
        // Правили не эту дорожку — её звук продолжается как есть
        if (a != was.end() && a->track == b->track && std::equal(a->pieces.begin(), a->pieces.end(), b->pieces.begin(), b->pieces.end(), [](const Piece &x, const Piece &y) { return x.clip == y.clip && x.media == y.media && x.clip->edits.empty() && !core::isCompound(*x.media); })) continue;
        f.changed = true;
        std::erase_if(f.places, [&](const auto &x) { return std::none_of(b->homes.begin(), b->homes.end(), [&](const Home &h) { return h.key == x.first; }); });
        for (auto &x : f.places) x.second.changed();
    }
    m_count = int(m_open.size());
}

void Mixer::settle(Lane &l) const {
    bool any = false;
    std::vector<core::PlaceUse> places;
    for (Piece &p : l.pieces) {
        p.voice = lookOf(core::voiceOf(*p.clip, *l.track));
        if (p.clip->better) p.better = {betterEffect(core::betterOnClip(*p.clip))};
        places.push_back(core::placeOf(*p.clip, *l.track));
        any = any || places.back().kind != core::Place::Plain;
    }
    if (!any) return;
    std::map<core::Id, std::int64_t> joints;
    for (const core::PlaceJoint &j : core::placeJoints(m_project, l.track->id)) joints[j.left] = j.length / kSample;
    for (std::size_t i = 0; i < l.pieces.size(); ++i) {
        const Piece &p = l.pieces[i];
        const bool over = i && l.pieces[i - 1].end > p.start, touch = over || (i && l.pieces[i - 1].end == p.start);
        if (touch && !over) {
            const core::Clip &a = *l.pieces[i - 1].clip, &b = *p.clip;
            const std::int64_t gap = a.reversed ? a.in - core::pieceEnd(b) : core::pieceEnd(a) - b.in;
            if (a.media == b.media && a.stream == b.stream && a.reversed == b.reversed && a.speedNum == b.speedNum && a.speedDen == b.speedDen && std::abs(gap) <= kSample) l.pieces[i - 1].runsOut = l.pieces[i].runsIn = true;
        }
        if (touch && places[i] == places[i - 1]) { l.homes.back().stay.end = p.end; continue; }
        Home h{p.clip->id, {places[i], p.start, p.end}};
        if (over) h.stay.start = l.homes.back().stay.end = (p.start + l.pieces[i - 1].end) / 2;       // место меняется посередине затухания
        if (touch) if (const auto j = joints.find(l.pieces[i - 1].clip->id); j != joints.end()) h.stay.in = l.homes.back().stay.out = j->second / 2 * 2;
        l.homes.push_back(h);
    }
}

std::shared_ptr<Mixer::Source> Mixer::source(const core::Layer &l) {
    auto &s = m_open[l.clip->id];
    if (!s) {
        s = std::make_shared<Source>();
        s->media = l.media;
        s->took = *l.clip;
        if (core::isCompound(*l.media)) {
            s->inner = std::make_unique<Mixer>(m_film, std::make_shared<Plugs>(m_plugs->offline()), true);
            s->inner->m_kin = m_kin;
            {
                std::lock_guard g(m_kin->lock);
                std::erase_if(m_kin->all, [](const auto &w) { return w.expired(); });
                m_kin->all.push_back(s->inner->m_plugs);
                if (m_kin->cancelled) s->inner->m_plugs->cancel();
            }
            s->inner->edits = edits;
            s->inner->speech = speech;
            s->inner->onBad = onBad;
            s->inner->plugs().onEvent = [outer = std::weak_ptr<Plugs>(m_plugs)](const PlugEvent &e) { if (const auto p = outer.lock(); p && p->onEvent) p->onEvent(e); };
            const auto in = core::contentOf(m_project, l.media->id);
            s->inner->startAt(std::max<std::int64_t>(0, l.at / kSample));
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
        s.inner->prepare(std::max<std::int64_t>(0, s.first), std::max(s.last, s.first + kRate));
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
    for (auto &x : m_open) { x.second->chain.forget(); x.second->voice.forget(); }
    m_flows.clear();
    for (auto &x : m_chains) x.second.forget();
}

Chain &Mixer::chain(const core::Id &owner) {
    Chain &c = m_chains[owner];
    if (!c.seats) c.seats = [this, owner](int id) { return m_plugs->seat(owner, id); };
    return c;
}

void Mixer::prepare(std::int64_t from, std::int64_t to) {
    m_place = from;
    m_plugs->want(m_project, from * kSample, to * kSample);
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
        if (s->inner) {                                    // назад и быстро: внутри нужен весь отрезок, а не секунда от начала
            const core::Clip &c = *l.clip;
            const std::int64_t a = core::insideFile(c, std::max(from * kSample, c.start)) / kSample, b = core::insideFile(c, std::min(to * kSample, c.start + c.length)) / kSample;
            s->first = std::min(a, b);
            s->last = std::max(a, b) + 1;
        }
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
    if (!FadeFx::needed(*p.clip)) return effected(p, s, at, out, count);
    s.fading.pull(*p.clip, [&](std::int64_t a, float *o, int n) { for (int k = 0; k < n; k += kBlock) effected(p, s, a + k, o + std::size_t(k) * 2, std::min(kBlock, n - k)); }, at, out, count);
}
void Mixer::effected(const Piece &p, Source &s, std::int64_t at, float *out, int count) {
    const Chain::Read bettered = [&](std::int64_t a, float *o, int n) {
        if (p.better.empty()) raw(p, s, a, o, n);
        else s.better.pull(p.better, [&](std::int64_t t, float *to, int k) { raw(p, s, t, to, k); }, a, o, n, 0, !m_film || !(p.voice == VoiceLook()));       // «Чей голос» читает и назад: без памяти каждый шаг начинал бы разгон заново
    };
    const Chain::Read voiced = [&](std::int64_t a, float *o, int n) { if (p.voice == VoiceLook()) bettered(a, o, n); else s.voice.play(bettered, p.voice, a, o, n); };
    if (p.clip->sounds.empty()) return voiced(at, out, count);
    s.chain.pull(p.clip->sounds, voiced, at, out, count, 0, !m_film);
}

void Mixer::dry(const Lane &l, std::int64_t from, float *out, float *gain, int count) {
    std::fill_n(out, count * 2, 0.f);
    std::fill_n(gain, count, 0.f);
    float level[kBlock * 2];
    std::int64_t full = from;                      // до сих пор уже звучит прежний кусок
    for (const Piece &p : l.pieces) {
        if (p.start >= from + count) break;
        const std::int64_t begin = std::max(from, p.start), end = std::min(from + count, p.end);
        if (begin >= end) continue;
        Source *s = ready(p, begin);
        if (!s) continue;
        const int n = int(end - begin), at = int(begin - from);
        m_part.resize(std::size_t(n) * 2);
        whole(p, *s, begin - p.start, m_part.data(), n);
        std::fill_n(level, n * 2, 1.f);
        // Уголок в 10 мс у разреза — от щелчка; щёлкать нечему, если запись идёт дальше, а провал в голосе был бы слышен
        core::Clip c = *p.clip;
        constexpr std::int64_t corner = core::kFlicks / 100;
        if (p.runsIn && c.fadeIn <= corner) c.fadeIn = 0;
        if (p.runsOut && c.fadeOut <= corner) c.fadeOut = 0;
        core::ClipLevel(c).apply(begin - p.start, level, n);
        // Где куски заходят друг на друга, они складываются уже со своей громкостью
        const int both = int(std::clamp<std::int64_t>(full - begin, 0, n));
        for (int i = 0; i < both; ++i) {
            for (int side = 0; side < 2; ++side) { float &o = out[(at + i) * 2 + side]; o = o * gain[at + i] + m_part[std::size_t(i * 2 + side)] * level[i * 2]; }
            gain[at + i] = 1;
        }
        std::copy_n(m_part.data() + both * 2, std::size_t(n - both) * 2, out + (at + both) * 2);
        for (int i = both; i < n; ++i) gain[at + i] = level[i * 2];
        full = std::max(full, end);
    }
}

void Mixer::flow(const Lane &l, Flow &f, std::int64_t at, float *out, float *gain, int count) {
    constexpr std::int64_t kKeep = 8 * kRate;                          // самому длинному хвосту на разгон
    std::int64_t end = f.at + std::int64_t(f.gain.size());
    if (f.gain.empty() || at < f.at || at > end + kKeep) { f.s.clear(); f.gain.clear(); f.at = end = at; }
    while (end < at + count) {
        const std::size_t was = f.gain.size();
        f.gain.resize(was + kBlock);
        f.s.resize((was + kBlock) * 2);
        dry(l, end, f.s.data() + was * 2, f.gain.data() + was, kBlock);
        end += kBlock;
    }
    const auto i = std::size_t(at - f.at);
    std::copy_n(f.s.data() + i * 2, std::size_t(count) * 2, out);
    std::copy_n(f.gain.data() + i, std::size_t(count), gain);
}

void Mixer::lane(const Lane &l, std::int64_t from, float *out, int count) {
    std::fill_n(out, count * 2, 0.f);
    if (!l.homes.empty()) {
        Flow &f = m_flows[l.track->id];
        if (f.changed) {                                               // сыгранное остаётся, дальше — по-новому
            const auto keep = std::size_t(std::clamp<std::int64_t>(from - f.at, 0, std::int64_t(f.gain.size())));
            f.gain.resize(keep);
            f.s.resize(keep * 2);
            f.changed = false;
        }
        const PlaceSound::Read read = [&](std::int64_t at, float *o, float *g, int n) { flow(l, f, at, o, g, n); };
        for (const Home &h : l.homes) {
            if (h.stay.from() >= from + count || h.stay.to() + echoLength(h.stay.place) <= from) continue;
            if (h.stay.place.kind != core::Place::Plain) { f.places[h.key].add(h.stay, read, from, out, count); continue; }
            const std::int64_t a = std::max(from, h.stay.from()), b = std::min(from + count, h.stay.to());
            if (a >= b) continue;
            std::vector<float> s(std::size_t(b - a) * 2), g(std::size_t(b - a));
            read(a, s.data(), g.data(), int(b - a));
            for (std::int64_t t = a; t < b; ++t) {
                const float k = g[std::size_t(t - a)] * float(h.stay.share(t));
                for (int c = 0; c < 2; ++c) out[(t - from) * 2 + c] += s[std::size_t(t - a) * 2 + std::size_t(c)] * k;
            }
        }
        if (const std::int64_t old = from - f.at - 9 * kRate; old > kRate) {
            f.s.erase(f.s.begin(), f.s.begin() + std::ptrdiff_t(old) * 2);
            f.gain.erase(f.gain.begin(), f.gain.begin() + std::ptrdiff_t(old));
            f.at += old;
        }
        return;
    }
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
        if (t.sounds.empty() && std::none_of(l.pieces.begin(), l.pieces.end(), [&](const Piece &p) { return p.start < from + count && p.end > from; }) &&
            std::none_of(l.homes.begin(), l.homes.end(), [&](const Home &h) { return h.stay.from() < from + count && h.stay.to() + echoLength(h.stay.place) > from; })) continue;
        m_lane.resize(std::size_t(count) * 2);
        treated(l, from, m_lane.data(), count);
        if (const auto d = m_ducks.find(t.id); d != m_ducks.end()) d->second.apply(from, m_lane.data(), count);
        const float loud = float(std::max(0., t.volume));
        TrackPeak peak{t.id};
        for (int i = 0; i < count; ++i) {
            const float a = m_lane[std::size_t(i) * 2] * loud, b = m_lane[std::size_t(i) * 2 + 1] * loud;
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
