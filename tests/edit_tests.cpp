// Разовые эффекты: каждый сверяется со счётом в лоб по формулам плана; начать можно с любого места — выйдет то же до бита.
#include "history.h"
#include "sequence.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>

static int failed = 0, total = 0;
#define CHECK(...) do { ++total; if (!(__VA_ARGS__)) { ++failed; std::printf("[НЕТ] %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } } while (0)
using namespace core;
using Wave = std::vector<float>;
constexpr int kRate = 48000;
constexpr std::int64_t kSample = kFlicks / kRate;

static EditChain::Read from(const Wave &w) {
    return [&w](std::int64_t at, float *o, int n) {
        for (std::int64_t i = 0; i < n; ++i) for (int c = 0; c < 2; ++c) { const std::int64_t k = (at + i) * 2 + c; o[i * 2 + c] = k >= 0 && k < std::int64_t(w.size()) ? w[std::size_t(k)] : 0; }
        return true;
    };
}
static std::int64_t size(const Wave &w) { return std::int64_t(w.size() / 2); }
static Wave run(const Wave &w, const Edits &e, std::int64_t a = 0, std::int64_t b = -1, int block = 100000) {
    EditChain c(e, size(w), from(w));
    if (b < 0) b = size(w);
    Wave r(std::size_t(b - a) * 2);
    for (std::int64_t at = a; at < b; at += block) c.read(at, r.data() + (at - a) * 2, int(std::min<std::int64_t>(block, b - at)));
    return r;
}
static double differ(const Wave &a, const Wave &b, std::int64_t from_ = 0, std::int64_t to = INT64_MAX) {
    if (a.size() != b.size()) return 1e9;
    double r = 0;
    for (std::int64_t i = from_; i < std::min(to, size(a)); ++i) for (int c = 0; c < 2; ++c) r = std::max(r, double(std::abs(a[std::size_t(i * 2 + c)] - b[std::size_t(i * 2 + c)])));
    return r;
}
static Wave speech(double seconds, unsigned seed = 1) {         // слова и паузы, щелчки, смещение нуля
    std::mt19937 g(seed);
    std::normal_distribution<float> d(0, .002f);
    Wave w(std::size_t(seconds * kRate) * 2);
    for (std::int64_t i = 0; i < size(w); ++i) {
        const double t = double(i) / kRate, loud = std::pow(std::max(0., std::sin(t * 1.7)), 3) * .8;
        w[std::size_t(i * 2)] = d(g) + float(loud * std::sin(t * 1400)) + .01f;
        w[std::size_t(i * 2 + 1)] = d(g) + float(loud * std::sin(t * 1900) * .7) - .02f;
    }
    for (int k = 0; k < int(seconds * 3); ++k) {
        const std::size_t at = g() % std::uint32_t(size(w) - 100), c = g() % 2, len = 1 + g() % 12;
        for (std::size_t i = 0; i < len; ++i) w[(at + i) * 2 + c] = (g() % 2 ? .9f : -.9f);
    }
    return w;
}
static EditStep step(SoundEdit t, std::initializer_list<double> v = {}, std::int64_t a = -1, std::int64_t b = -1) {
    EditStep e;
    e.type = t;
    const auto &s = editKind(t).settings;
    for (std::size_t i = 0; i < s.size(); ++i) e.v[i] = i < v.size() ? v.begin()[i] : s[i].usual;
    e.whole = a < 0;
    e.from = std::max<std::int64_t>(a, 0);
    e.to = b;
    e.atStart = e.atEnd = e.whole;
    return e;
}
static EditStep ready(const Wave &w, EditStep e) {
    if (e.to < 0) e.to = size(w);
    EditChain c({e}, size(w), from(w));
    EditLevels l;
    levelsBefore(c, e, l);
    measured(e, l);
    return e;
}

static void gains() {
    const Wave w = speech(20);
    const Wave a = run(w, {ready(w, step(SoundEdit::Amplify, {6}))});
    double worst = 0;
    for (std::size_t i = 0; i < w.size(); ++i) worst = std::max(worst, std::abs(a[i] - w[i] * std::pow(10, .3)));
    CHECK(worst < 1e-6);
    // Отрезок: внутри 5 мс перехода, дальше ровно, снаружи — ни бита
    const std::int64_t p = 300000, q = 500000;
    const Wave b = run(w, {ready(w, step(SoundEdit::Amplify, {-20}, p, q))});
    CHECK(differ(b, w, 0, p + 1) == 0 && differ(b, w, q - 1) == 0);
    bool ramp = true;
    for (std::int64_t i = p; i < q; ++i) {
        const double k = std::min({1., double(i - p) / 240, double(q - 1 - i) / 240}), g = 1 + (.1 - 1) * k;
        ramp = ramp && std::abs(b[std::size_t(i * 2)] - w[std::size_t(i * 2)] * g) < 1e-6;
    }
    CHECK(ramp);
    // Край отрезка на краю клипа: внутри сразу полная сила, а вытянутая часть присоединяется снаружи
    EditStep e = ready(w, step(SoundEdit::Amplify, {-20}, p, q));
    e.atStart = e.atEnd = true;
    const Wave c = run(w, {e});
    CHECK(std::abs(c[std::size_t(p * 2)] - w[std::size_t(p * 2)] * .1f) < 1e-7 && differ(c, w, 0, p - 240) == 0 && differ(c, w, q + 240) == 0);
    CHECK(std::abs(c[std::size_t((p - 120) * 2)] - w[std::size_t((p - 120) * 2)] * .55f) < 1e-6);

    // Нормализация: среднее долой, пик ровно −1 дБ
    const Wave n = run(w, {ready(w, step(SoundEdit::Normalize))});
    double peak = 0, mean[2]{};
    for (std::size_t i = 0; i < n.size(); ++i) { peak = std::max(peak, double(std::abs(n[i]))); mean[i & 1] += n[i]; }
    CHECK(std::abs(decibels(peak) + 1) < 1e-4 && std::abs(mean[0] / double(size(n))) < 1e-6 && std::abs(mean[1] / double(size(n))) < 1e-6);
    const Wave k = run(w, {ready(w, step(SoundEdit::Normalize, {-6, 0}))});
    peak = 0;
    for (const float x : k) peak = std::max(peak, double(std::abs(x)));
    CHECK(std::abs(decibels(peak) + 6) < 1e-4);

    // Плавные появление и затухание
    const Wave in = run(w, {ready(w, step(SoundEdit::FadeIn, {}, p, q))}), out = run(w, {ready(w, step(SoundEdit::FadeOut))});
    CHECK(out[0] == w[0] && out[out.size() - 1] == 0 && std::abs(out[w.size() / 2] - w[w.size() / 2] * .5) < 1e-5);
    CHECK(differ(in, w, 0, p) == 0 && differ(in, w, q) == 0 && std::abs(in[std::size_t((p + q) / 2 * 2)] - w[std::size_t((p + q) / 2 * 2)] * .5) < 1e-5);
    e = ready(w, step(SoundEdit::FadeIn, {}, p, q));
    e.atStart = true;                                          // клип потом вытянули влево: из тишины к прежнему звуку за 5 мс
    const Wave x = run(w, {e});
    CHECK(x[std::size_t(p * 2)] == 0 && std::abs(x[std::size_t((p - 120) * 2)] - w[std::size_t((p - 120) * 2)] * .5f) < 1e-6 && differ(x, w, 0, p - 240) == 0);
    e.back = true;                                             // клип шёл назад: появление — с другого конца
    e.atStart = false;
    CHECK(run(w, {e})[std::size_t((q - 300) * 2)] != w[std::size_t((q - 300) * 2)]);

    EditLevels l;
    l.high[0] = .5;
    CHECK(usualGain(l) == 6);
    l.high[0] = 1e-9;
    CHECK(usualGain(l) == 0);
    l.high[0] = 2e-4;
    CHECK(usualGain(l) == 60);
}

// Счёт в лоб, как написано в плане
static Wave slowClicks(const Wave &w, double threshold, int width) {
    Wave r = w;
    const int n = int(size(w));
    for (int c = 0; c < 2; ++c) for (const int len : {std::max(1, width / 4), std::max(1, width / 2), width}) {
        std::vector<double> x(static_cast<std::size_t>(n)), m(static_cast<std::size_t>(n));
        for (int i = 0; i < n; ++i) x[std::size_t(i)] = r[std::size_t(i * 2 + c)];
        double sum = 0;
        int lo = 0, hi = 0;
        for (int i = 0; i < n; ++i) {
            const int a = std::max(0, i - 2048), b = std::min(n, i + 2048);
            while (hi < b) { sum += x[std::size_t(hi)] * x[std::size_t(hi)]; ++hi; }
            while (lo < a) { sum -= x[std::size_t(lo)] * x[std::size_t(lo)]; ++lo; }
            m[std::size_t(i)] = sum / (b - a);
        }
        const auto loud = [&](int i) { double s = 0; for (int k = 0; k < len; ++k) s += x[std::size_t(i + k)] * x[std::size_t(i + k)]; return s / len > threshold / 10 * m[std::size_t(i + len / 2)]; };
        for (int i = 0; i + len <= n;) {
            if (!loud(i)) { ++i; continue; }
            int j = i;
            while (j + len <= n && loud(j)) ++j;
            if (j - i <= 2 * len) {
                const int b = j - 1 + len;
                const double right = b < n ? x[std::size_t(b)] : x[std::size_t(i - 1)], left = i ? x[std::size_t(i - 1)] : right;
                for (int k = i; k < b; ++k) r[std::size_t(k * 2 + c)] = float(left + (right - left) * (k - i + 1) / (b - i + 1));
            }
            i = j;
        }
    }
    return r;
}

static void clicking() {
    Wave w = speech(14, 5);
    w[2] = .9f;                                                // щелчки у самых краёв файла
    w[w.size() - 2] = -.9f;
    const Wave fast = run(w, {ready(w, step(SoundEdit::Clicks))}), slow = slowClicks(w, 200, 20);
    std::printf("  щелчки: разница со счётом в лоб %.2g, исправлено %.3f\n", differ(fast, slow), differ(fast, w));
    CHECK(differ(fast, slow) < 1e-6 && differ(fast, w) > .5);
    CHECK(differ(run(w, {ready(w, step(SoundEdit::Clicks, {40, 40}))}), slowClicks(w, 40, 40)) < 1e-6);
    CHECK(differ(run(w, {ready(w, step(SoundEdit::Clicks, {200, 3}))}), slowClicks(w, 200, 3)) < 1e-6);
    CHECK(differ(run(w, {ready(w, step(SoundEdit::Clicks, {200, 0}))}), w) == 0);
    const Wave part = run(w, {ready(w, step(SoundEdit::Clicks, {200, 20}, 200000, 400000))});
    CHECK(differ(part, w, 0, 200000) == 0 && differ(part, w, 400000) == 0 && differ(part, fast, 200100, 399900) < 1e-6);
}

static void clipping() {
    Wave w(kRate * 12 * 2);
    for (std::int64_t i = 0; i < size(w); ++i) for (int c = 0; c < 2; ++c) w[std::size_t(i * 2 + c)] = float(std::sin(double(i) * (c ? .021 : .034)) * (c ? .9 : 1.2));
    Wave cut = w;
    for (float &x : cut) x = std::clamp(x, -.8f, .8f);
    const Wave r = run(cut, {ready(cut, step(SoundEdit::Clipping))});
    double before = 0, after = 0;
    for (std::int64_t i = 1000; i < size(w) - 1000; ++i) { before = std::max(before, double(std::abs(cut[std::size_t(i * 2)] - w[std::size_t(i * 2)]))); after = std::max(after, double(std::abs(r[std::size_t(i * 2)] - w[std::size_t(i * 2)]))); }
    std::printf("  перегруз: ошибка была %.3f, стала %.3f\n", before, after);
    CHECK(before > .39 && after < .1);
    // Одно место руками: 6 срезанных отсчётов
    Wave s(400);
    const float v[] = {.1f, .3f, .5f, .6f, 1, 1, 1, 1, 1, 1, .7f, .4f, .2f, .1f};
    for (int i = 0; i < 14; ++i) s[std::size_t((60 + i) * 2)] = v[i];
    const Wave t = run(s, {ready(s, step(SoundEdit::Clipping, {95, -6}))});
    const double d = 7, ls = (.6 - .1) / 3, rs = (.1 - .7) / 3, low = std::pow(10, -.3);
    bool same = true;
    for (int i = 0; i < 6; ++i) { const double u = (i + 1) / d; same = same && std::abs(t[std::size_t((64 + i) * 2)] - low * ((2 * u * u * u - 3 * u * u + 1) * .6 + (u * u * u - 2 * u * u + u) * d * ls + (3 * u * u - 2 * u * u * u) * .7 + (u * u * u - u * u) * d * rs)) < 1e-6; }
    CHECK(same && std::abs(t[126] - .6 * low) < 1e-6);
    // Рядом ещё один громкий отсчёт или край отрезка — место не трогается
    s[std::size_t(61 * 2)] = 1;
    CHECK(differ(run(s, {ready(s, step(SoundEdit::Clipping))}), s) == 0);
    s[std::size_t(61 * 2)] = .3f;
    CHECK(differ(run(s, {ready(s, step(SoundEdit::Clipping, {95, 0}, 64, 90))}), s) == 0 && differ(run(s, {ready(s, step(SoundEdit::Clipping, {95, 0}, 50, 90))}), s) > 0);
    // Очень длинный участок выше порога на стыке кусков
    Wave longest(std::size_t(EditChain::kPart) * 3);
    for (std::size_t i = longest.size() / 6; i < longest.size() / 2; ++i) longest[i * 2 % longest.size()] = 0;
    for (std::int64_t i = EditChain::kPart - 30000; i < EditChain::kPart + 30000; ++i) longest[std::size_t(i * 2)] = .9f;
    const Wave z = run(longest, {ready(longest, step(SoundEdit::Clipping))});
    CHECK(differ(z, longest, 0, EditChain::kPart - 30000) == 0 && z[std::size_t(EditChain::kPart * 2)] < .01f);   // соседи — нули, прямая между ними — ноль
}

static void gates() {
    const Wave w = speech(16, 9);
    for (const bool back : {false, true}) {
        EditStep e = ready(w, step(SoundEdit::Gate, {-30, -24, 40, 200, 700}));
        e.back = back;
        const Wave r = run(w, {e});
        const std::int64_t n = size(w), a = back ? 700 * 48 : 40 * 48, h = 200 * 48, rel = back ? 40 * 48 : 700 * 48;
        // В лоб: у каждого громкого отсчёта своя горка, берётся самая высокая
        std::vector<double> g(static_cast<std::size_t>(n), -24);
        std::vector<std::int64_t> loud;
        for (std::int64_t i = 0; i < n; ++i) if (std::max(std::abs(w[std::size_t(i * 2)]), std::abs(w[std::size_t(i * 2 + 1)])) > std::pow(10, -1.5)) loud.push_back(i);
        for (std::int64_t i = 0; i < n; ++i) {
            const auto next = std::lower_bound(loud.begin(), loud.end(), i);
            for (const auto *p : {next != loud.end() ? &*next : nullptr, next != loud.begin() ? &*(next - 1) : nullptr, next != loud.end() && *next == i ? &*next : nullptr}) if (p) {
                const std::int64_t before = *p - i, after = i - *p, b = before - (back ? h : 0), f = after - (back ? 0 : h);
                g[std::size_t(i)] = std::max(g[std::size_t(i)], before > 0 ? -24 * std::clamp(double(b) / double(a), 0., 1.) : -24 * std::clamp(double(f) / double(rel), 0., 1.));
            }
        }
        double worst = 0;
        for (std::int64_t i = 0; i < n; ++i) worst = std::max(worst, std::abs(r[std::size_t(i * 2)] - w[std::size_t(i * 2)] * std::pow(10, g[std::size_t(i)] / 20)));
        std::printf("  затвор%s: разница %.2g, громких отсчётов %d из %d\n", back ? " назад" : "", worst, int(loud.size()), int(n));
        CHECK(worst < 1e-6 && loud.size() > 1000);
    }
}

static void anywhere() {
    const Wave w = speech(40, 3);
    const Edits all{step(SoundEdit::Clicks), step(SoundEdit::Gate), step(SoundEdit::Normalize, {-3}, 200000, 900000), step(SoundEdit::Clipping, {60, -2}), step(SoundEdit::FadeIn, {}, 100000, 300000)};
    Edits e;
    for (EditStep s : all) {                                   // посчитанное — от звука после прошлых шагов
        if (s.to < 0) s.to = size(w);
        if (s.type == SoundEdit::Clipping) s.channels = Channels::Left;
        e.push_back(s);
        EditChain c(e, size(w), from(w));
        EditLevels l;
        CHECK(levelsBefore(c, e.back(), l));
        measured(e.back(), l);
    }
    const Wave whole = run(w, e);
    CHECK(differ(whole, w) > .1);
    std::mt19937 g(4);
    bool same = true;
    for (int i = 0; i < 12; ++i) {
        const std::int64_t a = std::int64_t(g() % std::uint32_t(size(w) - 60000)), b = a + 1 + std::int64_t(g() % 50000);
        const Wave part = run(w, e, a, b, 1 + int(g() % 30000));
        same = same && std::equal(part.begin(), part.end(), whole.begin() + a * 2);
    }
    CHECK(same);
    const Wave out = run(w, e, -5000, 0);                      // до начала файла — тишина и без падений
    CHECK(std::all_of(out.begin(), out.end(), [](float x) { return std::abs(x) < .1f; }));
    // Остановка посреди счёта
    int left = 3;
    EditChain c(e, size(w), [&](std::int64_t at, float *o, int n) { return left-- > 0 && from(w)(at, o, n); });
    Wave r(200);
    CHECK(!c.read(1000000, r.data(), 100));
    const auto t0 = std::chrono::steady_clock::now();
    run(w, e);
    const double t = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  пять эффектов подряд: минута звука за %.0f мс\n", t * 1.5);
    CHECK(t < 8000);
}

static Json json(std::string_view s) { Json j; Json::parse(s, j); return j; }
static void storing() {
    Media m;
    m.id = {1, 1};
    m.type = 1;
    m.path = "a.wav";
    m.duration = 100 * kFlicks;
    Track t;
    t.id = {1, 2};
    t.type = 1;
    t.muted = true;
    Clip c;
    c.id = {1, 3};
    c.track = t.id;
    c.media = m.id;
    c.in = 10 * kFlicks + 1;
    c.length = 20 * kFlicks;
    c.channels = Channels::Left;
    c.stream = 2;
    c.off = true;
    const Span h = heardOf(c);
    CHECK(h.from == 480000 && h.to == 1440001);
    EditStep e = newEdit(c, SoundEdit::Gate, Span{480000, 600000});
    CHECK(!e.whole && e.atStart && !e.atEnd && e.channels == Channels::Left && e.stream == 2 && e.v[ed::Release] == 100);
    CHECK(newEdit(c, SoundEdit::Normalize).whole && newEdit(c, SoundEdit::Normalize).to == h.to);
    Clip now = c;
    now.volume = .5;
    now.start = 7 * kFlicks;
    auto k = withEdit(now, c, e);
    CHECK(k && k->edits.size() == 1 && k->channels == Channels::Both && k->stream == 0 && k->volume == .5 && k->start == 7 * kFlicks);
    now.in += kFlicks;
    CHECK(!withEdit(now, c, e));
    now = c;
    now.channels = Channels::Mono;
    CHECK(!withEdit(now, c, e));
    // Запись и чтение; незнакомый шаг из новой программы пропускается
    e.center[1] = -.0123456789012345;
    e.top[0] = .1 + .2;
    e.gain = 1 / 3.;
    e.back = true;
    k->edits = {e, newEdit(c, SoundEdit::FadeOut)};
    const auto o = std::static_pointer_cast<const Clip>(readObject(Kind::Clip, json(k->json().dump())));
    CHECK(o && o->edits == k->edits);
    CHECK(parseEdits(json(R"([{"type":"magic"},{"type":"gate","hold":99999}])")).size() == 1 && parseEdits(json(R"([{"type":"gate","hold":99999}])"))[0].v[ed::Hold] == 2000);
    CHECK(editsKey(m, k->edits) != editsKey(m, {e}) && editsKey(m, {e}) == editsKey(m, {e}));
    Media other = m;
    other.path = "b.wav";
    CHECK(editsKey(other, {e}) != editsKey(m, {e}));
    // Что нужно проекту и истории: и то, что отменили, и у стёртого файла
    Document doc;
    Project q;
    q.put(m); q.put(t); q.put(c);
    doc.commit(q, "a", 1);
    for (const auto &all : {Edits{e}, Edits{e, e}, Edits{}}) { Clip x = c; x.edits = all; q.put(x); doc.commit(q, "b", 2); }
    q.erase<Clip>(c.id); q.erase<Media>(m.id);
    doc.commit(q, "c", 3);
    CHECK(editsIn(doc.state()) == std::set<std::string>{editsKey(m, {e}), editsKey(m, {e, e})});
    CHECK(editsIn(State()).empty());

    // «Послушать»: один клип, слышен, что бы ни было выключено
    Project p;
    p.put(m); p.put(t); p.put(c);
    Clip second = c;
    second.id = {1, 4};
    p.put(second);
    const Project one = alone(p, *k);
    CHECK(one.table(Kind::Clip).size() == 1 && !one.get<Clip>(c.id)->off && !one.get<Track>(t.id)->muted && one.get<Clip>(c.id)->edits.size() == 2);
}

int main() {
    gains(); clicking(); clipping(); gates(); anywhere(); storing();
    std::printf("Разовые эффекты: проверок %d, не прошло %d\n", total, failed);
    return failed ? 1 : 0;
}
