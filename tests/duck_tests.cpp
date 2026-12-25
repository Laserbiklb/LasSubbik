// «Тише под речь»: где говорят и насколько тише. Вероятности речи — придуманные.
#include "duck.h"
#include "sequence.h"
#include <chrono>
#include <cmath>
#include <cstdio>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace core;
constexpr int kRate = 48000;

static Voice voice(double seconds, std::vector<std::array<double, 3>> say) {       // откуда, до куда, вероятность
    Voice v;
    const int n = int(std::ceil(seconds * kRate / kVoiceStep));
    for (int i = 0; i < n; i += kVoicePart) v.parts.push_back(std::make_shared<std::vector<std::uint16_t>>(std::size_t(kVoicePart)));
    for (const auto &[a, b, p] : say) for (int i = int(std::lround(a * kRate / kVoiceStep)); i < int(std::lround(b * kRate / kVoiceStep)); ++i)
        const_cast<std::vector<std::uint16_t> &>(*v.parts[std::size_t(i / kVoicePart)])[std::size_t(i % kVoicePart)] = std::uint16_t(p * 65535);
    return v;
}
static double sec(std::int64_t s) { return double(s) / kRate; }
static bool like(const Spans &s, std::vector<std::array<double, 2>> want, double e = .033) {
    bool ok = s.size() == want.size();
    for (std::size_t i = 0; ok && i < s.size(); ++i) ok = std::abs(sec(s[i].from) - want[i][0]) <= e && std::abs(sec(s[i].to) - want[i][1]) <= e;
    if (!ok) { std::printf("      вышло:"); for (const Span &x : s) std::printf(" %.3f–%.3f", sec(x.from), sec(x.to)); std::printf("\n"); }
    return ok;
}
static Media media(double seconds) { Media m; m.id = {1, 1}; m.type = 1; m.path = "a.wav"; m.duration = std::int64_t(seconds * kFlicks); return m; }
static Clip clip(int n, double start, double in, double length) { Clip c; c.id = {3, std::uint64_t(n)}; c.track = {2, 1}; c.media = {1, 1}; c.start = std::int64_t(start * kFlicks); c.in = std::int64_t(in * kFlicks); c.length = std::int64_t(length * kFlicks); return c; }

static void hearing() {
    const Clip c = clip(1, 0, 0, 60);
    CHECK(like(spoken(voice(60, {{2, 5, .9}, {40, 41, .55}}), c, 50), {{2, 5}, {40, 41}}));
    CHECK(like(spoken(voice(60, {{2, 5, .9}, {40, 41, .55}}), c, 40), {{2, 5}}));             // порог 0,6
    CHECK(like(spoken(voice(60, {{2, 5, .3}}), c, 80), {{2, 5}}) && spoken(voice(60, {{2, 5, .3}}), c, 50).empty());
    // Между порогами речь продолжается; провал короче 100 мс — тоже
    CHECK(like(spoken(voice(60, {{2, 3, .9}, {3, 4, .4}, {4, 5, .9}}), c, 50), {{2, 5}}));
    CHECK(like(spoken(voice(60, {{2, 3, .9}, {3.064, 5, .9}}), c, 50), {{2, 5}}) && like(spoken(voice(60, {{2, 3, .9}, {3.2, 5, .9}}), c, 50), {{2, 3}, {3.2, 5}}));
    // Только видимая часть; край куска по 30 с ничего не рвёт
    CHECK(like(spoken(voice(60, {{2, 55, .9}}), clip(1, 0, 10, 30), 50), {{10, 40}}));
}

// Для «Что в звуке»: какая часть файла — речь
static void sharing() {
    Media m; m.id = {1, 1}; m.duration = 1000 * kFlicks;
    const Clip whole = opening(m, 2);
    CHECK(whole.length == kListen && whole.stream == 2 && whole.media == m.id && voiceParts(whole, m).to == 10);
    m.duration = 60 * kFlicks;
    CHECK(opening(m, 0).length == m.duration);
    CHECK(std::abs(speechShare(voice(60, {{0, 15, .9}, {30, 45, .9}}), opening(m, 0)) - .5) < .01 && speechShare(voice(60, {}), opening(m, 0)) == 0);
}

static void placing() {
    const auto v = std::make_shared<const Voice>(voice(60, {{2, 5, .9}, {5.3, 6, .9}, {10, 10.2, .9}, {20, 22, .9}}));
    const VoiceOf of = [&](const Media &, const Clip &) { return v; };
    Project p;
    p.put(media(60));
    Track t; t.id = {2, 1}; t.type = 1; p.put(t);
    p.put(clip(1, 100, 0, 60));
    // Короче 250 мс — не речь; паузы короче заданных склеены; запас 30 мс
    CHECK(like(spokenOn(p, t.id, 50, 400, of), {{101.97, 106.03}, {119.97, 122.03}}));
    CHECK(like(spokenOn(p, t.id, 50, 0, of), {{101.97, 105.03}, {105.27, 106.03}, {119.97, 122.03}}));
    // Скорость и ход назад
    Clip c = clip(1, 100, 0, 30);
    c.speedNum = 2; c.out = 60 * kFlicks;
    p.put(c);
    CHECK(like(spokenOn(p, t.id, 50, 150, of), {{100.97, 103.03}, {109.97, 111.03}}));
    c.reversed = true; p.put(c);
    CHECK(like(spokenOn(p, t.id, 50, 150, of), {{118.97, 120.03}, {126.97, 129.03}}));
    // Разрез посреди слова: слово целое, хотя каждая половина короче 250 мс
    p.put(clip(1, 0, 20.8, .2)); p.put(clip(2, .2, 21, .2));
    CHECK(like(spokenOn(p, t.id, 50, 0, of), {{0, .43}}));
    p.erase<Clip>({3, 2});
    CHECK(spokenOn(p, t.id, 50, 0, of).empty());
    // Выключенный клип, выключенная дорожка, громкость −∞
    p.put(clip(1, 0, 0, 60));
    c = clip(1, 0, 0, 60);
    const auto none = [&](const Clip &x) { Project q = p; q.put(x); return spokenOn(q, t.id, 50, 0, of).empty(); };
    c.off = true; CHECK(none(c)); c.off = false;
    c.volume = 0; CHECK(none(c)); c.volume = 1;
    t.muted = true; { Project q = p; q.put(t); CHECK(spokenOn(q, t.id, 50, 0, of).empty()); }
    const double off = -std::numeric_limits<double>::infinity();
    c.levels = {{3 * kRate, 0}, {4 * kRate, off}, {21 * kRate, off}, {25 * kRate, 0}};
    Project q = p; q.put(c);
    CHECK(like(spokenOn(q, t.id, 50, 0, of), {{1.97, 4.03}, {20.97, 22.03}}));
    CHECK(spokenOn(p, t.id, 50, 0, [](const Media &, const Clip &) { return nullptr; }).empty());        // ещё не нашли
    // Час речи с сотней правок — мгновенно
    std::vector<std::array<double, 3>> say;
    for (int i = 0; i < 3600; i += 4) say.push_back({double(i), i + 2.5, .9});
    const auto lots = std::make_shared<const Voice>(voice(3600, say));
    Project big; big.put(media(3600)); t.muted = false; big.put(t);
    for (int i = 0; i < 360; ++i) big.put(clip(i + 1, i * 10, i * 10, 10));
    const auto t0 = std::chrono::steady_clock::now();
    const Spans s = spokenOn(big, t.id, 50, 400, [&](const Media &, const Clip &) { return lots; });
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  час речи, 360 клипов: %.1f мс, отрезков %d\n", ms, int(s.size()));
    CHECK(s.size() == 900 && ms < 100);
}

static void level() {
    Ducking d;
    d.by = -12; d.fall = 250; d.rise = 800;
    const DuckLevel x({{2 * kRate, 3 * kRate}, {std::int64_t(3.5 * kRate), 5 * kRate}}, d);
    const auto at = [&](double s) { return x.db(std::int64_t(std::llround(s * kRate))); };
    const auto is = [](double a, double b) { return std::abs(a - b) < 1e-3; };
    CHECK(at(0) == 0 && at(1.75) == 0 && is(at(1.875), -6) && is(at(2), -12) && is(at(2.999), -12));   // к началу слова уже тихо
    CHECK(is(at(3.2), -9) && is(at(3.4), -12 * .6) && is(at(3.5), -12) && is(at(5.4), -6) && at(5.8) == 0 && at(100) == 0);    // берётся более тихое
    std::vector<float> s(std::size_t(kRate) * 14, 1);
    x.apply(0, s.data(), kRate * 7);
    double worst = 0;
    for (int i = 0; i < kRate * 7; ++i) worst = std::max(worst, std::abs(s[std::size_t(i) * 2 + 1] - std::pow(10, x.db(i) / 20)));
    std::vector<float> k(200, 1);
    x.apply(std::int64_t(3.4 * kRate), k.data(), 100);
    CHECK(worst < 1e-6 && k[50] == s[std::size_t(3.4 * kRate) * 2 + 50]);
    d.fall = d.rise = 0;
    const DuckLevel y({{2 * kRate, 3 * kRate}}, d);
    CHECK(y.db(2 * kRate - 48) == 0 && is(y.db(2 * kRate), -12) && y.db(3 * kRate + 48) == 0);   // ноль — это 1 мс
    d.by = 0;
    CHECK(DuckLevel({{1, 2}}, d).empty() && DuckLevel().empty());
}

static void choosing() {
    Project p;
    for (int i = 1; i <= 4; ++i) { Track t; t.id = {2, std::uint64_t(i)}; t.type = i == 4 ? 0 : 1; t.order = -i; p.put(t); }
    const auto id = [](int i) { return Id{2, std::uint64_t(i)}; };
    const auto put = [&](int i, Id under) { Track t = *p.get<Track>(id(i)); t.duck.under = under; p.put(t); };
    CHECK(leadsFor(p, id(1)) == std::vector<Id>{id(3), id(2)});
    put(1, id(2));
    CHECK(leadOf(p, *p.get<Track>(id(1)))->id == id(2) && leads(p, id(2)) && leadsFor(p, id(2)).empty() && leadsFor(p, id(3)) == std::vector<Id>{id(2)});
    put(2, id(3));                                             // цепочка из чужого файла: не тихнет никто
    CHECK(!leadOf(p, *p.get<Track>(id(1))) && !leadOf(p, *p.get<Track>(id(2))));
    put(2, {}); put(3, id(4));
    CHECK(!leadOf(p, *p.get<Track>(id(3))));
    forgetLead(p, id(2));
    CHECK(!p.get<Track>(id(1))->duck.under && p.get<Track>(id(3))->duck.under == id(4));
    Track t = *p.get<Track>(id(1));
    t.duck = {id(2), -20.5, 100, 1500, 70, 250};
    Json j;
    Json::parse(t.json().dump(), j);
    CHECK(std::static_pointer_cast<const Track>(readObject(Kind::Track, j))->duck == t.duck);
    Json::parse(R"({"id":"00000000000000020000000000000001","duckBy":-900,"duckSense":5000})", j);
    const auto r = std::static_pointer_cast<const Track>(readObject(Kind::Track, j));
    CHECK(r->duck.by == -40 && r->duck.sense == 90);
    Media m = media(100);
    Clip c = clip(1, 0, 35, 40);
    CHECK(voiceParts(c, m).from == 1 && voiceParts(c, m).to == 3);
    const std::string key = voiceKey(m, c);
    c.in += kFlicks; c.volume = .3; c.speedNum = 2;
    CHECK(voiceKey(m, c) == key);
    c.channels = Channels::Left;
    CHECK(voiceKey(m, c) != key);
}

int main() {
    hearing(); sharing(); placing(); level(); choosing();
    std::printf("Тише под речь: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
