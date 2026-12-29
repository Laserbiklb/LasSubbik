#include "better.h"
#include "base64.h"
#include "project.h"
#include "sequence.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace core {
namespace {
constexpr const char *kStyleNames[kStyles] = {"clean", "announcer", "dub", "podcast", "narrator", "trailer"};
// Обычная речь по полосам kSceneBands, относительно середины 200–3200 Гц
constexpr std::array<double, 8> kSpeech{-2, 4, 5, .5, -3.5, -6.5, -9.5, -18};
Amount amount(double v, double weak, double clear, double strong) { return v >= strong ? Amount::Strong : v >= clear ? Amount::Clear : v >= weak ? Amount::Weak : Amount::None; }
}  // namespace

const char *styleName(Style s) { return kStyleNames[std::clamp(int(s), 0, kStyles - 1)]; }

bool operator==(const BetterFound &a, const BetterFound &b) {
    const auto same = [](const auto &x, const auto &y, const auto &eq) { return x == y || (x && y && eq(*x, *y)); };
    return a.speech == b.speech && a.noise == b.noise && a.hum == b.hum && a.echo == b.echo && a.clipped == b.clipped && a.clicks == b.clicks && a.hiss == b.hiss && a.breath == b.breath && a.lufs == b.lufs && a.pitch == b.pitch &&
           a.tone == b.tone && a.manner == b.manner && same(a.profile, b.profile, [](const NoiseProfile &x, const NoiseProfile &y) { return x == y; }) &&
           same(a.inhales, b.inhales, [](const std::vector<Inhale> &x, const std::vector<Inhale> &y) { return std::equal(x.begin(), x.end(), y.begin(), y.end(), [](const Inhale &p, const Inhale &q) { return p.at == q.at && p.db == q.db; }); });
}

Amount noiseAmount(const BetterFound &f) { return amount(f.noise, -40, -30, -20); }
Amount echoAmount(const BetterFound &f) { return f.echo >= .6 ? Amount::Strong : f.echo >= .4 ? Amount::Weak : Amount::None; }
double loudGoal(Style s, Manner m) { return s != Style::Dub || m == Manner::Usual ? -14 : m == Manner::Whisper ? -20 : -11; }
Amount loudAmount(const BetterFound &f, Style s, Manner m) { return amount(std::abs(f.lufs - loudGoal(s, m)), 2, 5, 10); }
bool breathy(const BetterFound &f) { return f.breath > -20 && f.inhales && !f.inhales->empty(); }
bool hissing(const BetterFound &f) { return f.hiss > 6; }
bool clicking(const BetterFound &f, double seconds) { return f.clicks >= std::max(3., seconds / 10); }

void markShouts(const std::vector<BetterFound *> &track) {
    const auto middle = [](std::vector<double> v) { std::sort(v.begin(), v.end()); return v.size() % 2 ? v[v.size() / 2] : (v[v.size() / 2 - 1] + v[v.size() / 2]) / 2; };
    const auto bright = [](const BetterFound &f) { return (f.tone[5] + f.tone[6]) / 2; };
    std::vector<BetterFound *> all;
    for (BetterFound *f : track) if (f->speech && f->manner != Manner::Whisper) all.push_back(f);
    if (all.size() < 3) return;                                // по одному соседу не понять, кто из двоих говорит обычно
    std::vector<bool> loud;
    for (const BetterFound *f : all) {
        std::vector<double> pitch, top;
        for (const BetterFound *o : all) if (o != f) { pitch.push_back(o->pitch); top.push_back(bright(*o)); }
        loud.push_back(f->pitch > middle(pitch) * 1.35 && bright(*f) > middle(top) + 3);
    }
    for (std::size_t i = 0; i < all.size(); ++i) all[i]->manner = loud[i] ? Manner::Shout : Manner::Usual;
}
BetterFix usualFix(const BetterFound &f, Style s, double seconds) {
    BetterFix x;
    const Amount n = noiseAmount(f), e = echoAmount(f);
    // У «Дубляжа» слабый шум и слабое эхо — часто часть сцены
    x.noise = n != Amount::None && !(s == Style::Dub && n == Amount::Weak);
    x.echo = e != Amount::None && !(s == Style::Dub && e == Amount::Weak);
    x.hum = f.hum > 0;
    x.clipped = f.clipped > 0;
    x.hiss = hissing(f);
    x.clicks = clicking(f, seconds);
    x.loud = loudAmount(f, s, f.manner) != Amount::None;
    x.breath = breathy(f);
    x.how = s == Style::Dub ? Breath::Keep : Breath::Softer;
    return x;
}

StyleShape styleShape(Style s) {
    switch (s) {
    // «Сила» сначала 70 %, поэтому отличия крупные: при 1–3 дБ варианты на слух не различались
    case Style::Announcer: return {70, 6, -4, 4, 3, 9};
    case Style::Dub: return {95, -3, -2, 2, 0, 3, true};
    case Style::Podcast: return {80, 1, -5, 7, 3, 10};
    case Style::Narrator: return {50, 6, 2, -4, -6, 5, true, Place::Room, 60};
    case Style::Trailer: return {35, 11, -4, 4, 2, 13, false, Place::Hall, 80};
    default: return {};
    }
}
std::array<double, 8> styleTone(const BetterUse &u) {
    std::array<double, 8> r{};
    if (u.style == Style::Clean) return r;
    const StyleShape s = styleShape(u.style);
    // У высокого голоса «тепло» лежит выше
    const double up = std::clamp(u.found.pitch / 120, .7, 2.2), k = u.strength / 100. * u.tone / 100.;
    const auto hill = [](double hz, double at, double wide) { const double d = std::log2(hz / at) / wide; return std::exp(-.5 * d * d); };
    for (std::size_t i = 0; i < r.size(); ++i) {
        const double hz = kSceneBands[i];
        const double want = s.warm * hill(hz, 150 * up, .8) + s.box * hill(hz, 350 * std::sqrt(up), .6) + s.clear * hill(hz, 3500, .8) + (hz >= 10000 ? s.air : 0);
        const double miss = kSpeech[i] - u.found.tone[i];
        // Характер — целиком, а разница с обычной речью — наполовину: у каждого голоса она своя
        r[i] = std::round(std::clamp((want + .5 * std::clamp(miss, -8., 8.)) * k, -12., 12.) * 2) / 2;
    }
    return r;
}
double styleDensity(const BetterUse &u) { return styleShape(u.style).density * u.strength / 100. * u.density / 100.; }
PlaceUse stylePlace(const BetterUse &u) {
    const StyleShape s = styleShape(u.style);
    PlaceUse p{s.place, std::clamp(int(std::lround(s.room * u.strength / 100.)), 0, 100), 15, 30, nullptr};
    if (!p.strength) p.kind = Place::Plain;
    return p;
}

Json betterJson(const BetterUse &u) {
    const auto on = [](bool v) { return Json(v); };
    const BetterFix &x = u.fix;
    const BetterFound &f = u.found;
    Json::Array tone, breaths;
    for (const double t : f.tone) tone.push_back(t);
    if (f.inhales) for (const Inhale &i : *f.inhales) breaths.push_back(Json::Array{i.at.from, i.at.to, i.db});
    Json found{Json::Object{{"noise", f.noise}, {"hum", f.hum}, {"echo", f.echo}, {"clipped", f.clipped}, {"clicks", f.clicks}, {"hiss", f.hiss}, {"breath", f.breath}, {"lufs", f.lufs}, {"pitch", f.pitch}, {"tone", std::move(tone)}, {"manner", int(f.manner)}, {"inhales", std::move(breaths)}}};
    if (f.profile) {
        std::string raw;
        for (const auto &side : *f.profile) raw.append(reinterpret_cast<const char *>(side.data()), side.size() * sizeof(float));
        found.set("profile", toText64(raw));
    }
    Json j{Json::Object{{"style", std::string(styleName(u.style))}, {"strength", u.strength}, {"clean", u.clean}, {"tone", u.tone}, {"density", u.density}, {"ess", u.ess}, {"loudness", u.loudness}, {"cleaner", int(u.cleaner)}, {"cleaned", u.cleaned}, {"manner", int(u.manner)}, {"byHand", u.byHand}, {"gain", u.gain},
        {"fix", Json::Object{{"noise", on(x.noise)}, {"echo", on(x.echo)}, {"hum", on(x.hum)}, {"clipped", on(x.clipped)}, {"hiss", on(x.hiss)}, {"clicks", on(x.clicks)}, {"loud", on(x.loud)}, {"breath", on(x.breath)}, {"how", int(x.how)}}}, {"found", std::move(found)}}};
    if (!u.own.empty()) j.set("own", u.own);
    if (u.volume > 0) { j.set("volume", u.volume); j.set("lift", chainJson(u.lift)); }
    return j;
}
BetterPtr parseBetter(const Json &j) {
    if (!j.isObject()) return nullptr;
    auto u = std::make_shared<BetterUse>();
    const std::string style = j["style"].toString();
    int k = 0;
    while (k < kStyles && style != kStyleNames[k]) ++k;
    if (k == kStyles) return nullptr;                          // вариант из будущей версии
    u->style = Style(k);
    u->own = j["own"].toString();
    const auto whole = [](const Json &x, int low, int high, int usual) { return int(std::clamp<std::int64_t>(x.toInt(usual), low, high)); };
    const auto number = [](const Json &x, double low, double high, double usual) { const double d = x.toDouble(usual); return std::isfinite(d) ? std::clamp(d, low, high) : usual; };
    u->strength = whole(j["strength"], 0, 150, 70);
    u->clean = whole(j["clean"], 0, 100, 80);
    u->tone = whole(j["tone"], 0, 100, 100);
    u->density = whole(j["density"], 0, 100, 100);
    u->ess = whole(j["ess"], 0, 100, 100);
    u->loudness = whole(j["loudness"], 0, 100, 100);
    u->manner = Manner(whole(j["manner"], 0, 2, 0));
    u->byHand = j["byHand"].toBool();
    u->cleaner = Cleaner(whole(j["cleaner"], 0, 2, 0));
    u->cleaned = j["cleaned"].toBool();
    u->gain = number(j["gain"], -40, 40, 0);
    u->volume = number(j["volume"], 0, 100, 0);
    if (u->volume > 0) u->lift = parseChain(j["lift"]);
    const Json &x = j["fix"], &f = j["found"];
    u->fix = {x["noise"].toBool(), x["echo"].toBool(), x["hum"].toBool(), x["clipped"].toBool(), x["hiss"].toBool(), x["clicks"].toBool(), x["loud"].toBool(), x["breath"].toBool(), Breath(whole(x["how"], 0, 2, 0))};
    BetterFound &z = u->found;
    z.speech = true;
    z.noise = number(f["noise"], -120, 20, -90);
    z.hum = number(f["hum"], 0, 60, 0);
    z.echo = number(f["echo"], 0, 10, 0);
    z.clipped = whole(f["clipped"], 0, 1000000, 0);
    z.clicks = whole(f["clicks"], 0, 1000000, 0);
    z.hiss = number(f["hiss"], -60, 60, 0);
    z.breath = number(f["breath"], -120, 20, -90);
    z.lufs = number(f["lufs"], -70, 10, -23);
    z.pitch = number(f["pitch"], 50, 600, 120);
    z.manner = Manner(whole(f["manner"], 0, 2, 0));
    const auto &tone = f["tone"].array();
    for (std::size_t i = 0; i < z.tone.size() && i < tone.size(); ++i) z.tone[i] = number(tone[i], -80, 40, 0);
    if (const auto &all = f["inhales"].array(); !all.empty()) {
        auto v = std::make_shared<std::vector<Inhale>>();
        for (const Json &i : all) { const auto &a = i.array(); if (a.size() == 3 && a[0].toInt() < a[1].toInt()) v->push_back({{a[0].toInt(), a[1].toInt()}, number(a[2], 0, 80, 0)}); }
        z.inhales = std::move(v);
    }
    const std::string raw = fromText64(f["profile"].toString()).value_or(std::string());
    constexpr std::size_t side = kNoiseBands * sizeof(float);
    if (raw.size() == side * 2) {
        auto n = std::make_shared<NoiseProfile>();
        bool good = true;
        for (std::size_t c = 0; c < 2; ++c) { (*n)[c].resize(kNoiseBands); std::memcpy((*n)[c].data(), raw.data() + side * c, side); for (const float v : (*n)[c]) good = good && std::isfinite(v) && v >= 0; }
        if (good) z.profile = std::move(n);
    }
    return u;
}

BetterPtr betterOnClip(const Clip &c) {
    if (!c.better || !c.better->found.inhales || !c.better->fix.breath || c.better->fix.how == Breath::Keep) return c.better;
    auto u = std::make_shared<BetterUse>(*c.better);
    auto v = std::make_shared<std::vector<Inhale>>();
    const Span seen = heardOf(c);
    const double slow = double(c.speedDen) / double(c.speedNum);
    const auto place = [&](std::int64_t at) { return std::int64_t(std::llround(double(c.reversed ? seen.to - at : at - seen.from) * slow)); };
    for (const Inhale &i : *c.better->found.inhales) {
        if (i.at.to <= seen.from || i.at.from >= seen.to) continue;
        std::int64_t a = place(i.at.from), b = place(i.at.to);
        if (a > b) std::swap(a, b);
        v->push_back({{a, b}, i.db});
    }
    std::sort(v->begin(), v->end(), [](const Inhale &a, const Inhale &b) { return a.at.from < b.at.from; });
    u->found.inhales = std::move(v);
    return u;
}
EditStep cleanStep(const Clip &c, const std::string &file, Span at, int amount) {
    EditStep e;
    e.type = SoundEdit::Clean;
    e.v[0] = amount;
    e.file = file;
    e.whole = false;
    e.from = at.from;
    e.to = at.to;
    e.channels = c.channels;
    e.stream = c.stream;
    e.better = true;
    return e;
}
void putBetter(Clip &c, BetterUse u) {
    u.volume = 0;
    u.lift.clear();
    if (u.fix.loud) {
        c.fit = {};
        const bool ours = c.fitted > 0 && c.volume == c.fitted, any = std::any_of(c.sounds.begin(), c.sounds.end(), [](const SoundEffect &e) { return e.fitted; });
        if (ours || any) {
            u.volume = c.volume;
            for (const SoundEffect &e : c.sounds) if (e.fitted) u.lift.push_back(e);
            std::erase_if(c.sounds, [](const SoundEffect &e) { return e.fitted; });
            if (ours) c.volume = 1;
        }
    }
    c.better = std::make_shared<const BetterUse>(std::move(u));
}
void dropBetter(Clip &c) {
    // Прежняя громкость возвращается, если её с тех пор не трогали
    if (c.better && c.better->volume > 0) {
        if (c.volume == 1) c.volume = c.better->volume;
        int id = 0;
        for (const SoundEffect &e : c.sounds) id = std::max(id, e.id);
        for (SoundEffect e : c.better->lift) { e.id = ++id; c.sounds.push_back(std::move(e)); }
    }
    c.better = nullptr;
    // Первый шаг улучшения помнит, какие каналы были выбраны до него; если после него правили сами — их выбор и остаётся
    const auto first = std::find_if(c.edits.begin(), c.edits.end(), [](const EditStep &e) { return e.better; });
    if (first == c.edits.end()) return;
    if (std::all_of(first, c.edits.end(), [](const EditStep &e) { return e.better; }) && c.channels == Channels::Both && !c.stream) { c.channels = first->channels; c.stream = first->stream; }
    std::erase_if(c.edits, [](const EditStep &e) { return e.better; });
}
Clip withoutBetter(const Clip &c) { Clip r = c; dropBetter(r); return r; }

}  // namespace core
