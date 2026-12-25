#include "duck.h"
#include "compound.h"
#include "files.h"
#include "frameindex.h"
#include "sequence.h"
#include <algorithm>
#include <cmath>

namespace core {
namespace {
constexpr int kRate = 48000;
constexpr std::int64_t kSample = kFlicks / kRate;

// Где клип молчит из-за громкости: в отсчётах файла
Spans silentParts(const Clip &c) {
    if (c.volume <= 0 || !std::isfinite(decibels(c.volume))) return {{INT64_MIN / 4, INT64_MAX / 4}};
    Spans r;
    const auto &v = c.levels;
    const auto off = [&](std::size_t i) { return !std::isfinite(v[i].db) || !std::isfinite(decibels(c.volume * gainOf(v[i].db))); };
    for (std::size_t i = 0; i < v.size(); ++i) {
        if (!off(i)) continue;
        const std::int64_t a = i ? v[i].at : INT64_MIN / 4;
        const std::int64_t b = i + 1 == v.size() ? INT64_MAX / 4 : off(i + 1) || v[i].ease == Ease::Hold ? v[i + 1].at : v[i].at;
        if (!r.empty() && r.back().to >= a) r.back().to = b;
        else if (a < b) r.push_back({a, b});
    }
    return r;
}
}  // namespace

std::string voiceKey(const Media &m, const Clip &c) { return quickHash(editsKey(m, c.edits) + ' ' + std::to_string(int(c.channels)) + ' ' + std::to_string(c.stream)); }

Span voiceParts(const Clip &c, const Media &m) {
    Span h = heardOf(c);
    const std::int64_t end = m.duration > 0 ? (m.duration + kSample - 1) / kSample : INT64_MAX / 4, size = std::int64_t(kVoiceStep) * kVoicePart;
    h = {std::clamp<std::int64_t>(h.from, 0, end), std::clamp<std::int64_t>(h.to, 0, end)};
    return h.from < h.to ? Span{h.from / size, (h.to + size - 1) / size} : Span{};
}

Clip opening(const Media &m, int stream) {
    Clip c;
    c.media = m.id;
    c.stream = stream;
    c.length = std::min(m.duration, kListen);
    return c;
}

double speechShare(const Voice &v, const Clip &c) {
    const Span h = heardOf(c);
    std::int64_t said = 0;
    for (const Span &s : spoken(v, c, 50)) said += s.to - s.from;
    return h.from < h.to ? double(said) / double(h.to - h.from) : 0;
}

Spans spoken(const Voice &v, const Clip &c, int sense) {
    const Span h = heardOf(c);
    const double start = 1 - std::clamp(sense, 0, 100) / 100., stop = std::max(.01, start - .15);
    constexpr std::int64_t kQuiet = kRate / 10;
    Spans r;
    bool on = false;
    std::int64_t begin = 0, quiet = -1;
    const std::int64_t from = std::max<std::int64_t>(0, h.from) / kVoiceStep, to = std::min<std::int64_t>((h.to + kVoiceStep - 1) / kVoiceStep, std::int64_t(v.parts.size()) * kVoicePart);
    const auto put = [&](std::int64_t a, std::int64_t b) { a = std::max(a, h.from); b = std::min(b, h.to); if (a < b) r.push_back({a, b}); };
    for (std::int64_t i = from; i < to; ++i) {
        const double x = v.at(i);
        const std::int64_t at = i * kVoiceStep;
        if (x >= start) { quiet = -1; if (!on) { on = true; begin = at; } }
        else if (on) {
            if (x < stop && quiet < 0) quiet = at;
            if (quiet >= 0 && at + kVoiceStep - quiet >= kQuiet) { put(begin, quiet); on = false; quiet = -1; }
        }
    }
    if (on) put(begin, quiet >= 0 ? quiet : h.to);
    return r;
}

Spans spokenOn(const Project &p, const Id &track, int sense, int pause, const VoiceOf &voice) {
    Spans all;
    const auto t = p.get<Track>(track);
    if (!t || t->muted) return all;
    p.each<Clip>([&](const Clip &c) {
        if (c.track != track || c.off || c.length <= 0) return;
        const auto m = p.get<Media>(c.media);
        Spans mine;
        if (const auto in = m ? contentOf(p, m->id) : nullptr) {      // составной: речь любой его дорожки
            in->each<Track>([&](const Track &x) { if (x.type == int(TrackType::Audio)) for (const Span &s : spokenOn(*in, x.id, sense, pause, voice)) mine.push_back(s); });
            std::sort(mine.begin(), mine.end(), [](const Span &a, const Span &b) { return a.from < b.from; });
        } else {
            const auto v = m ? voice(*m, c) : nullptr;
            if (!v) return;
            mine = spoken(*v, c, sense);
        }
        const Spans quiet = silentParts(c);
        for (const Span &q : quiet) {
            Spans left;
            for (const Span &s : mine) {
                if (s.from < std::min(s.to, q.from)) left.push_back({s.from, std::min(s.to, q.from)});
                if (std::max(s.from, q.to) < s.to) left.push_back({std::max(s.from, q.to), s.to});
            }
            mine = std::move(left);
        }
        // Место файла → место на таймлайне, со скоростью и направлением
        const std::int64_t in = scaled(c.in, 1, kSample), end = scaled(pieceEnd(c), 1, kSample), start = scaled(c.start, 1, kSample), stop = scaled(c.start + c.length, 1, kSample);
        for (const Span &s : mine) {
            const std::int64_t a = c.reversed ? end - s.to : s.from - in, b = c.reversed ? end - s.from : s.to - in;
            const Span x{std::clamp(start + scaled(a, c.speedDen, c.speedNum), start, stop), std::clamp(start + scaled(b, c.speedDen, c.speedNum), start, stop)};
            if (x.from < x.to) all.push_back(x);
        }
    });
    std::sort(all.begin(), all.end(), [](const Span &a, const Span &b) { return a.from < b.from; });
    // Стыки клипов → короткое долой → запас по краям → паузы
    const auto join = [](Spans v, std::int64_t gap) {
        Spans r;
        for (const Span &s : v) if (!r.empty() && s.from - r.back().to <= gap) r.back().to = std::max(r.back().to, s.to); else r.push_back(s);
        return r;
    };
    all = join(std::move(all), 1);
    std::erase_if(all, [](const Span &s) { return s.to - s.from < kRate / 4; });
    for (Span &s : all) { s.from = std::max<std::int64_t>(0, s.from - kRate * 3 / 100); s.to += kRate * 3 / 100; }
    return join(std::move(all), std::max<std::int64_t>(0, std::int64_t(pause) * kRate / 1000 - 1));
}

DuckLevel::DuckLevel(Spans speech, const Ducking &d)
    : m_speech(std::move(speech)), m_deep(std::clamp(d.by, -40., 0.)), m_fall(std::max<std::int64_t>(48, d.fall * std::int64_t(kRate) / 1000)), m_rise(std::max<std::int64_t>(48, d.rise * std::int64_t(kRate) / 1000)) {}

double DuckLevel::from(const Span *before, const Span *after, std::int64_t at) const {
    double r = 0;
    if (before) r = std::min(r, at < before->to ? m_deep : m_deep * (1 - std::min(1., double(at - before->to) / double(m_rise))));
    if (after) r = std::min(r, m_deep * (1 - std::min(1., double(after->from - at) / double(m_fall))));
    return r;
}

double DuckLevel::db(std::int64_t at) const {
    const auto next = std::upper_bound(m_speech.begin(), m_speech.end(), at, [](std::int64_t t, const Span &s) { return t < s.from; });
    return from(next == m_speech.begin() ? nullptr : &*(next - 1), next == m_speech.end() ? nullptr : &*next, at);
}

void DuckLevel::apply(std::int64_t start, float *o, int count) const {
    if (empty()) return;
    std::size_t i = std::size_t(std::upper_bound(m_speech.begin(), m_speech.end(), start, [](std::int64_t t, const Span &s) { return t < s.from; }) - m_speech.begin());
    double was = 0;
    float g = 1;
    for (int k = 0; k < count; ++k) {
        const std::int64_t at = start + k;
        while (i < m_speech.size() && m_speech[i].from <= at) ++i;
        const double v = from(i ? &m_speech[i - 1] : nullptr, i < m_speech.size() ? &m_speech[i] : nullptr, at);
        if (v != was) { was = v; g = float(std::pow(10, v / 20)); }
        o[k * 2] *= g;
        o[k * 2 + 1] *= g;
    }
}

std::shared_ptr<const Track> leadOf(const Project &p, const Track &t) {
    if (!t.duck.under || t.duck.under == t.id) return nullptr;
    const auto l = p.get<Track>(t.duck.under);
    return l && l->type == int(TrackType::Audio) && !l->duck.under && !leads(p, t.id) ? l : nullptr;
}
bool leads(const Project &p, const Id &track) {
    bool r = false;
    p.each<Track>([&](const Track &t) { r = r || (t.duck.under == track && t.id != track); });
    return r;
}
std::vector<Id> leadsFor(const Project &p, const Id &track) {
    std::vector<std::shared_ptr<const Track>> v;
    if (!leads(p, track)) p.table(Kind::Track).each([&](const ObjectPtr &o) { auto t = std::static_pointer_cast<const Track>(o); if (t->type == int(TrackType::Audio) && t->id != track && !t->duck.under) v.push_back(std::move(t)); });
    std::sort(v.begin(), v.end(), [](const auto &a, const auto &b) { return a->order < b->order; });
    std::vector<Id> r;
    for (const auto &t : v) r.push_back(t->id);
    return r;
}
void forgetLead(Project &p, const Id &track) {
    const Project was = p;
    was.each<Track>([&](const Track &t) { if (t.duck.under == track) { Track n = t; n.duck.under = {}; p.put(n); } });
}

}  // namespace core
