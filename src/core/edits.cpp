#include "edits.h"
#include "files.h"
#include "history.h"
#include "sequence.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>

namespace core {
namespace {
constexpr int kRate = 48000, kEdge = 240;          // переход у краёв — 5 мс
constexpr std::int64_t kSample = kFlicks / kRate;
std::int64_t ms(double v) { return std::llround(v * kRate / 1000); }
}  // namespace

const SoundFxKind &editKind(SoundEdit t) {
    static const std::array<SoundFxKind, kEdits + 2> all{{
        {"amplify", {{"gain", 0, -60, 60}}},
        {"normalize", {{"peak", -1, -60, 0}, {"center", 1, 0, 1}}},
        {"fadeIn", {}},
        {"fadeOut", {}},
        {"clicks", {{"threshold", 200, 0, 900}, {"width", 20, 0, 40}}},
        {"clipping", {{"threshold", 95, 1, 100}, {"gain", 0, -30, 0}}},
        {"gate", {{"threshold", -40, -96, -6}, {"reduction", -24, -100, 0}, {"attack", 10, 1, 1000}, {"hold", 50, 0, 2000}, {"release", 100, 10, 4000}}},
        {"split", {}},
        {"clean", {{"amount", 80, 0, 100}}},
    }};
    return all[std::size_t(t)];
}

Json editsJson(const Edits &all) {
    Json::Array a;
    for (const EditStep &e : all) {
        const SoundFxKind &k = editKind(e.type);
        Json j{Json::Object()};
        j.set("type", std::string(k.name));
        for (std::size_t i = 0; i < k.settings.size(); ++i) j.set(k.settings[i].name, e.v[i]);
        if (e.gain != 1) j.set("by", e.gain);
        for (int c = 0; c < 2; ++c) {
            if (e.center[c]) j.set(c ? "zeroRight" : "zeroLeft", e.center[c]);
            if (e.top[c]) j.set(c ? "topRight" : "topLeft", e.top[c]);
        }
        j.set("whole", e.whole);
        j.set("from", e.from);
        j.set("to", e.to);
        j.set("atStart", e.atStart);
        j.set("atEnd", e.atEnd);
        if (e.back) j.set("back", true);
        if (e.channels != Channels::Both) j.set("channels", int(e.channels));
        if (e.stream) j.set("stream", e.stream);
        if (e.type == SoundEdit::Clean) j.set("file", e.file);
        if (e.type == SoundEdit::Split) { j.set("file", e.file); j.set("voice", e.voice); j.set("pair", e.pair); }
        if (e.better) j.set("better", true);
        a.push_back(std::move(j));
    }
    return a;
}

Edits parseEdits(const Json &j) {
    Edits r;
    for (const Json &x : j.array()) {
        const std::string name = x["type"].toString();
        int t = 0;
        while (t <= kEdits + 1 && name != editKind(SoundEdit(t)).name) ++t;
        if (t > kEdits + 1) continue;
        EditStep e;
        e.type = SoundEdit(t);
        const auto &s = editKind(e.type).settings;
        for (std::size_t i = 0; i < s.size(); ++i) e.v[i] = std::clamp(x[s[i].name].toDouble(s[i].usual), s[i].min, s[i].max);
        e.gain = x["by"].toDouble(1);
        e.center[0] = x["zeroLeft"].toDouble(0);
        e.center[1] = x["zeroRight"].toDouble(0);
        e.top[0] = x["topLeft"].toDouble(0);
        e.top[1] = x["topRight"].toDouble(0);
        e.whole = x["whole"].toBool(true);
        e.from = x["from"].toInt(0);
        e.to = std::max(e.from, x["to"].toInt(0));
        e.atStart = x["atStart"].toBool(true);
        e.atEnd = x["atEnd"].toBool(true);
        e.back = x["back"].toBool(false);
        e.channels = Channels(std::clamp<std::int64_t>(x["channels"].toInt(0), 0, int(Channels::Mono)));
        e.stream = int(std::clamp<std::int64_t>(x["stream"].toInt(0), 0, 1000));
        if (e.type == SoundEdit::Clean) e.file = x["file"].toString();
        if (e.type == SoundEdit::Split) { e.file = x["file"].toString(); e.voice = x["voice"].toBool(false); e.pair = x["pair"].toString(); }
        e.better = x["better"].toBool(false);
        r.push_back(std::move(e));
    }
    return r;
}

std::string editsKey(const Media &m, const Edits &e) {
    Edits k = e;
    for (EditStep &x : k) { x.pair.clear(); x.better = false; }          // у копии номер другой, а звук тот же
    return quickHash((m.print.empty() ? m.path : m.print) + '\n' + std::to_string(m.duration) + '\n' + editsJson(k).dump());
}

std::set<std::string> editsIn(const State &s) {
    std::map<Id, std::vector<std::shared_ptr<const Media>>> files;
    std::vector<std::shared_ptr<const Clip>> clips;
    const auto see = [&](const ObjectPtr &o) {
        if (!o) return;
        if (o->kind() == Kind::Media) files[o->id].push_back(std::static_pointer_cast<const Media>(o));
        if (o->kind() == Kind::Clip) if (auto c = std::static_pointer_cast<const Clip>(o); !c->edits.empty()) clips.push_back(std::move(c));
    };
    s.project.table(Kind::Media).each(see);
    s.project.table(Kind::Clip).each(see);
    // Разбирать всю длинную историю незачем: в большинстве шагов ни файлов, ни разовых эффектов
    for (const StepPtr &x : s.steps) {
        const std::string &raw = x->stored();
        if (!raw.empty() && raw.find("\"edits\"") == std::string::npos && raw.find("\"k\":\"media\"") == std::string::npos) continue;
        for (const Change &c : x->changes()) { see(c.before); see(c.after); }
    }
    std::set<std::string> r;
    for (const auto &c : clips) for (const auto &m : files[c->media]) r.insert(editsKey(*m, c->edits));
    return r;
}

Span heardOf(const Clip &c) {
    const std::int64_t end = pieceEnd(c);
    return {c.in / kSample, (end + kSample - 1) / kSample};
}

EditStep newEdit(const Clip &c, SoundEdit t, std::optional<Span> part) {
    const Span all = heardOf(c);
    EditStep e;
    e.type = t;
    const auto &s = editKind(t).settings;
    for (std::size_t i = 0; i < s.size(); ++i) e.v[i] = s[i].usual;
    e.whole = !part;
    e.from = part ? std::clamp(part->from, all.from, all.to) : all.from;
    e.to = part ? std::clamp(part->to, e.from, all.to) : all.to;
    e.atStart = e.from == all.from;
    e.atEnd = e.to == all.to;
    e.back = c.reversed;
    e.channels = c.channels;
    e.stream = c.stream;
    return e;
}

std::optional<Clip> withEdit(const Clip &now, const Clip &was, const EditStep &step) {
    if (now.media != was.media || now.edits != was.edits || now.in != was.in || pieceEnd(now) != pieceEnd(was) || now.length != was.length
        || now.reversed != was.reversed || now.channels != was.channels || now.stream != was.stream) return {};
    Clip c = now;
    c.edits.push_back(step);
    c.channels = Channels::Both;
    c.stream = 0;
    return c;
}

Project alone(const Project &p, const Clip &c) {
    Project r = p;
    p.each<Clip>([&](const Clip &x) { if (x.id != c.id) r.erase<Clip>(x.id); });
    Clip k = c;
    k.off = false;
    r.put(k);
    if (const auto t = p.get<Track>(c.track)) {
        Track n = *t;
        n.muted = false;
        n.solo = true;
        r.put(n);
    }
    return r;
}

void takeChannels(Channels c, float *o, int n) {
    switch (c) {
    case Channels::Left: for (int i = 0; i < n; ++i) o[i * 2 + 1] = o[i * 2]; break;
    case Channels::Right: for (int i = 0; i < n; ++i) o[i * 2] = o[i * 2 + 1]; break;
    case Channels::Mono: for (int i = 0; i < n; ++i) o[i * 2] = o[i * 2 + 1] = (o[i * 2] + o[i * 2 + 1]) / 2; break;
    case Channels::Both: case Channels::Center: break;
    }
}

// ---------------------------------------------------------------- расчёт

EditChain::EditChain(Edits steps, std::int64_t length, Read source, Files files)
    : m_steps(std::move(steps)), m_length(length > 0 ? length : INT64_MAX / 4), m_source(std::move(source)), m_files(std::move(files)), m_parts(m_steps.size() + 1) {}

bool EditChain::read(std::int64_t from, float *out, int count) { return get(m_steps.size(), from, out, count); }
bool EditChain::before(std::int64_t from, float *out, int count) { return m_steps.empty() ? read(from, out, count) : input(m_steps.size() - 1, from, out, count); }

bool EditChain::get(std::size_t level, std::int64_t from, float *out, int count) {
    auto &parts = m_parts[level];
    for (const std::int64_t to = from + count; from < to;) {
        const std::int64_t at = (from >= 0 ? from / kPart : -((-from + kPart - 1) / kPart)) * kPart;
        auto p = std::find_if(parts.begin(), parts.end(), [&](const Part &x) { return x.at == at; });
        if (p == parts.end()) {
            Part fresh{at, 0, std::vector<float>(std::size_t(kPart) * 2)};
            if (!(level ? make(level - 1, at, fresh.s.data()) : m_source(at, fresh.s.data(), kPart))) return false;
            if (parts.size() >= 6) parts.erase(std::min_element(parts.begin(), parts.end(), [](const Part &a, const Part &b) { return a.used < b.used; }));
            parts.push_back(std::move(fresh));
            p = parts.end() - 1;
        }
        p->used = ++m_turn;
        const int n = int(std::min(to, at + kPart) - from);
        std::memcpy(out, p->s.data() + (from - at) * 2, std::size_t(n) * 2 * sizeof(float));
        out += n * 2;
        from += n;
    }
    return true;
}

bool EditChain::input(std::size_t step, std::int64_t from, float *out, int count) {
    if (!get(step, from, out, count)) return false;
    takeChannels(m_steps[step].channels, out, count);
    return true;
}

bool EditChain::make(std::size_t step, std::int64_t at, float *out) {
    const EditStep &e = m_steps[step];
    if (e.type == SoundEdit::Split && e.voice) std::fill_n(out, kPart * 2, 0.f);       // дальше разделённого голоса нет
    else if (!input(step, at, out, kPart)) return false;
    if (e.type == SoundEdit::Split || e.type == SoundEdit::Clean) return split(e, at, out);
    // Вокруг области звук прежний: считать там нечего
    const bool fade = e.type == SoundEdit::FadeIn || e.type == SoundEdit::FadeOut, bounded = !e.whole || fade;
    if (bounded && (at + kPart <= e.from - kEdge || at >= e.to + kEdge)) return true;
    const std::vector<float> was(out, out + std::size_t(kPart) * 2);
    switch (e.type) {
    case SoundEdit::Clicks: return clicks(step, at, out);
    case SoundEdit::Clipping: if (!clipping(step, at, out)) return false; break;
    case SoundEdit::Gate: if (!gate(step, at, out)) return false; break;
    default: amplify(e, at, out);
    }
    if (!bounded) return true;
    const std::int64_t inside = std::max<std::int64_t>(1, std::min<std::int64_t>(kEdge, (e.to - e.from) / 2));
    // Доля нового звука по расстоянию внутрь области: снаружи оно отрицательное
    const auto part = [&](std::int64_t d, bool edge) { return edge ? d >= 0 ? 1 : std::max(0., 1 + double(d) / kEdge) : std::clamp(double(d) / double(inside), 0., 1.); };
    for (int i = 0; i < kPart; ++i) {
        const float w = float(std::min(part(at + i - e.from, e.atStart), part(e.to - 1 - at - i, e.atEnd)));
        if (w < 1) for (int c = 0; c < 2; ++c) { const std::size_t k = std::size_t(i) * 2 + std::size_t(c); out[k] = w > 0 ? was[k] + (out[k] - was[k]) * w : was[k]; }
    }
    return true;
}

bool EditChain::split(const EditStep &e, std::int64_t at, float *out) const {
    const std::int64_t a = std::max(at, e.from), b = std::min(at + kPart, e.to);
    if (a >= b) return true;
    if (!m_files) return false;
    std::vector<float> s(std::size_t(b - a) * 2);
    if (!m_files(e.file, a - e.from, s.data(), int(b - a))) return false;
    // Стык с прежним звуком — 10 мс; где разделено до края файла, стыковать не с чем
    const auto part = [](std::int64_t d, bool edge) { return edge ? 1.f : std::min(1.f, float(d) / float(kEdge * 2)); };
    const float much = e.type == SoundEdit::Clean ? float(std::clamp(e.v[0], 0., 100.) / 100) : 1;
    for (std::int64_t i = a; i < b; ++i) {
        const float w = much * std::min(part(i - e.from, e.from <= 0), part(e.to - 1 - i, e.to >= m_length));
        for (std::size_t c = 0; c < 2; ++c) { float &v = out[std::size_t(i - at) * 2 + c]; const float n = s[std::size_t(i - a) * 2 + c]; v = w >= 1 ? n : v + (n - v) * w; }
    }
    return true;
}

void EditChain::amplify(const EditStep &e, std::int64_t at, float *out) const {
    if (e.type == SoundEdit::Amplify) { const float g = float(std::pow(10, e.v[0] / 20)); for (int i = 0; i < kPart * 2; ++i) out[i] *= g; return; }
    if (e.type == SoundEdit::Normalize) {
        for (int i = 0; i < kPart; ++i) for (int c = 0; c < 2; ++c) out[i * 2 + c] = float((out[i * 2 + c] - e.center[c]) * e.gain);
        return;
    }
    const bool rise = (e.type == SoundEdit::FadeIn) != e.back;
    const double n = double(std::max<std::int64_t>(1, e.to - e.from - 1));
    for (int i = 0; i < kPart; ++i) {
        const double t = std::clamp(double(at + i - e.from) / n, 0., 1.);
        const float g = float(rise ? t : 1 - t);
        out[i * 2] *= g;
        out[i * 2 + 1] *= g;
    }
}

// Короткий кусок намного громче своего окружения заменяется прямой между соседями
bool EditChain::clicks(std::size_t step, std::int64_t at, float *out) {
    const EditStep &e = m_steps[step];
    const int width = int(std::lround(e.v[ed::Width]));
    if (!width) return true;
    const double limit = e.v[ed::Threshold] / 10;
    constexpr int half = 2048;
    const int reach = 3 * (half + 4 * width + 8), n = kPart + reach * 2;
    const std::int64_t start = at - reach;
    std::vector<float> s(std::size_t(n) * 2);
    if (!input(step, start, s.data(), n)) return false;
    // Только то, что есть в файле: за его краями не звук, а пустота
    const int first = int(std::clamp<std::int64_t>(-start, 0, n)), last = int(std::clamp<std::int64_t>(m_length - start, 0, n));
    std::vector<double> sum(std::size_t(n) + 1);
    std::vector<float> x(std::size_t(n), 0.f);
    for (int c = 0; c < 2; ++c) {
        for (int i = 0; i < n; ++i) x[std::size_t(i)] = s[std::size_t(i) * 2 + std::size_t(c)];
        for (const int len : {std::max(1, width / 4), std::max(1, width / 2), width}) {
            for (int i = 0; i < n; ++i) sum[std::size_t(i) + 1] = sum[std::size_t(i)] + double(x[std::size_t(i)]) * x[std::size_t(i)];
            const auto loud = [&](int i) {
                const int m = i + len / 2, a = std::max(first, m - half), b = std::min(last, m + half);
                const double around = (sum[std::size_t(b)] - sum[std::size_t(a)]) / (b - a);
                return (sum[std::size_t(i + len)] - sum[std::size_t(i)]) / len > limit * around;
            };
            for (int i = first; i + len <= last;) {
                if (!loud(i)) { ++i; continue; }
                int j = i + 1;
                while (j + len <= last && loud(j)) ++j;
                const int a = i, b = j - 1 + len;          // заменяются отсчёты a…b−1
                const bool mine = e.whole || (start + a >= e.from && start + b <= e.to);
                if (j - i <= 2 * len && mine && (a > first || b < last)) {
                    const float right = b < last ? x[std::size_t(b)] : x[std::size_t(a) - 1], left = a > first ? x[std::size_t(a) - 1] : right;
                    for (int k = a; k < b; ++k) x[std::size_t(k)] = left + (right - left) * float(k - a + 1) / float(b - a + 1);
                }
                i = j;
            }
        }
        for (int i = 0; i < kPart; ++i) out[i * 2 + c] = x[std::size_t(i + reach)];
    }
    return true;
}

// Срезанные верхушки достраиваются плавной кривой по соседям
bool EditChain::clipping(std::size_t step, std::int64_t at, float *out) {
    const EditStep &e = m_steps[step];
    const float lower = float(std::pow(10, e.v[ed::Lower] / 20));
    std::vector<float> s;
    int reach = 1024;
    // Участок выше порога нужен целиком: не поместился — читаем шире
    for (;; reach *= 4) {
        s.resize(std::size_t(kPart + reach * 2) * 2);
        if (!input(step, at - reach, s.data(), kPart + reach * 2)) return false;
        bool enough = true;
        for (int c = 0; c < 2; ++c) {
            const auto low = [&](int i) { return std::abs(double(s[std::size_t(i) * 2 + std::size_t(c)])) <= e.top[c]; };
            int a = reach - 1, b = reach + kPart;
            while (a >= 4 && !low(a)) --a;
            while (b < kPart + reach * 2 - 4 && !low(b)) ++b;
            enough = enough && (a >= 4 || at - reach <= -8) && (b < kPart + reach * 2 - 4 || at + kPart + reach >= m_length + 8);
        }
        if (enough || reach > (1 << 27)) break;
    }
    const std::int64_t start = at - reach;
    const int n = kPart + reach * 2;
    for (int c = 0; c < 2; ++c) {
        const auto x = [&](int i) { return double(s[std::size_t(i) * 2 + std::size_t(c)]); };
        const auto high = [&](int i) { return std::abs(x(i)) > e.top[c]; };
        for (int i = std::max(0, reach - 1); i < reach + kPart;) {
            if (!high(i)) { ++i; continue; }
            int a = i, b = i;
            while (a > 0 && high(a - 1)) --a;
            while (b < n && high(b)) ++b;
            i = b;
            bool can = a >= 4 && b + 4 <= n && start + a >= 4 && start + b + 4 <= m_length && (e.whole || (start + a > e.from && start + b < e.to));
            for (int k = 1; can && k <= 4; ++k) can = !high(a - k) && !high(b + k - 1);
            if (!can) continue;
            const double d = b - a + 1, left = x(a - 1), right = x(b), ls = (left - x(a - 4)) / 3, rs = (x(b + 3) - right) / 3;
            for (int k = std::max(a, reach); k < std::min(b, reach + kPart); ++k) {
                const double u = (k - a + 1) / d, u2 = u * u, u3 = u2 * u;
                out[(k - reach) * 2 + c] = float((2 * u3 - 3 * u2 + 1) * left + (u3 - 2 * u2 + u) * d * ls + (3 * u2 - 2 * u3) * right + (u3 - u2) * d * rs);
            }
        }
    }
    if (lower != 1) for (int i = 0; i < kPart * 2; ++i) out[i] *= lower;
    return true;
}

bool EditChain::gate(std::size_t step, std::int64_t at, float *out) {
    const EditStep &e = m_steps[step];
    const std::int64_t attack = std::max<std::int64_t>(1, ms(e.v[ed::Attack])), hold = ms(e.v[ed::Hold]), release = std::max<std::int64_t>(1, ms(e.v[ed::Release]));
    // Насколько тише на расстоянии d после громкого отсчёта и до следующего; идущий назад клип слышит время наоборот
    const double deep = e.v[ed::Reduction];
    const auto after = [&](std::int64_t d) { return e.back ? deep * std::min(1., double(d) / double(attack)) : deep * std::clamp(double(d - hold) / double(release), 0., 1.); };
    const auto until = [&](std::int64_t d) { return e.back ? deep * std::clamp(double(d - hold) / double(release), 0., 1.) : deep * std::min(1., double(d) / double(attack)); };
    const int past = int(e.back ? attack : hold + release) + 1, ahead = int(e.back ? hold + release : attack) + 1, n = past + kPart + ahead;
    std::vector<float> s(std::size_t(n) * 2);
    if (!input(step, at - past, s.data(), n)) return false;
    const double limit = std::pow(10, e.v[ed::Level] / 20);
    std::vector<double> db(std::size_t(kPart), deep);
    std::int64_t last = INT64_MIN / 2;
    const auto loud = [&](int i) { return std::max(std::abs(s[std::size_t(i) * 2]), std::abs(s[std::size_t(i) * 2 + 1])) > limit; };
    for (int i = 0; i < past + kPart; ++i) {
        if (loud(i)) last = i;
        if (i >= past) db[std::size_t(i - past)] = after(i - last);
    }
    last = INT64_MAX / 2;
    for (int i = n; i-- > past;) {
        if (loud(i)) last = i;
        if (i < past + kPart) db[std::size_t(i - past)] = std::max(db[std::size_t(i - past)], until(last - i));
    }
    const float shut = float(std::pow(10, deep / 20));
    for (int i = 0; i < kPart; ++i) {
        const double v = db[std::size_t(i)];
        const float g = v == 0 ? 1 : v == deep ? shut : float(std::pow(10, v / 20));
        out[i * 2] *= g;
        out[i * 2 + 1] *= g;
    }
    return true;
}

// ---------------------------------------------------------------- измерение

double EditLevels::top(int c) const { return std::max(std::abs(low[c]), std::abs(high[c])); }
double EditLevels::peak() const { return std::max(top(0), top(1)); }
double EditLevels::centered() const { double r = 0; for (int c = 0; c < 2; ++c) r = std::max({r, high[c] - mean[c], mean[c] - low[c]}); return r; }

bool levelsBefore(EditChain &chain, const EditStep &e, EditLevels &l, const std::function<bool(double)> &progress) {
    l = {};
    std::vector<float> s(std::size_t(kRate) * 2);
    double sum[2]{};
    for (std::int64_t at = e.from; at < e.to;) {
        const int n = int(std::min<std::int64_t>(kRate, e.to - at));
        if (!chain.before(at, s.data(), n)) return false;
        for (int c = 0; c < 2; ++c) {
            if (at == e.from) l.low[c] = l.high[c] = s[std::size_t(c)];
            for (int i = 0; i < n; ++i) {
                const double v = s[std::size_t(i) * 2 + std::size_t(c)];
                l.low[c] = std::min(l.low[c], v);
                l.high[c] = std::max(l.high[c], v);
                sum[c] += v;
            }
        }
        at += n;
        if (progress && !progress(double(at - e.from) / double(e.to - e.from))) return false;
    }
    for (int c = 0; c < 2; ++c) l.mean[c] = e.to > e.from ? sum[c] / double(e.to - e.from) : 0;
    return true;
}

void measured(EditStep &e, const EditLevels &l) {
    if (e.type == SoundEdit::Normalize) {
        const bool center = e.v[ed::Center] != 0;
        for (int c = 0; c < 2; ++c) e.center[c] = center ? l.mean[c] : 0;
        const double peak = center ? l.centered() : l.peak();
        e.gain = peak > 0 ? std::pow(10, e.v[ed::Peak] / 20) / peak : 1;
    }
    if (e.type == SoundEdit::Clipping) for (int c = 0; c < 2; ++c) e.top[c] = l.top(c) * e.v[ed::Part] / 100;
}

double usualGain(const EditLevels &l) {
    const double db = decibels(l.peak());
    return std::isfinite(db) ? std::min(60., std::floor(-db * 10 + 1e-9) / 10) : 0;
}

}  // namespace core
