#include "units.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace sound {
namespace {
constexpr double kPi = 3.14159265358979323846, kFs = 48000, kToDb = 8.685889638065036, kFromDb = .11512925464970228;
double keep(double ms) { return std::exp(-1 / (ms / 1000 * kFs)); }    // доля прежнего за один отсчёт
double loudness(const float *s) { return std::log(std::max({std::abs(double(s[0])), std::abs(double(s[1])), 1e-6})) * kToDb; }

// Фильтр второго порядка, RBJ Audio EQ Cookbook
struct Band {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double z[2][2]{};
    void tune(double B0, double B1, double B2, double A0, double A1, double A2) { b0 = B0 / A0; b1 = B1 / A0; b2 = B2 / A0; a1 = A1 / A0; a2 = A2 / A0; }
    void rest() { std::memset(z, 0, sizeof z); }
    double step(int c, double x) {
        const double y = b0 * x + z[c][0];
        z[c][0] = b1 * x - a1 * y + z[c][1];
        z[c][1] = b2 * x - a2 * y;
        return y;
    }
    void pass(double hz, bool high) {                          // срез, Q = 0,7071
        const double w = 2 * kPi * hz / kFs, c = std::cos(w), a = std::sin(w) / std::sqrt(2.);
        const double k = high ? 1 + c : 1 - c;
        tune(k / 2, high ? -k : k, k / 2, 1 + a, -2 * c, 1 - a);
    }
    void shelf(double hz, double db, bool high) {              // полка, S = 1
        const double A = std::pow(10, db / 40), w = 2 * kPi * hz / kFs, c = high ? -std::cos(w) : std::cos(w), q = 2 * std::sqrt(A) * std::sin(w) / std::sqrt(2.), s = high ? -1 : 1;
        tune(A * ((A + 1) - (A - 1) * c + q), s * 2 * A * ((A - 1) - (A + 1) * c), A * ((A + 1) - (A - 1) * c - q),
             (A + 1) + (A - 1) * c + q, s * -2 * ((A - 1) + (A + 1) * c), (A + 1) + (A - 1) * c - q);
    }
    void bell(double hz, double db, double octaves) {
        const double A = std::pow(10, db / 40), w = 2 * kPi * hz / kFs, a = std::sin(w) * std::sinh(std::log(2.) / 2 * octaves * w / std::sin(w));
        tune(1 + a * A, -2 * std::cos(w), 1 - a * A, 1 + a / A, -2 * std::cos(w), 1 - a / A);
    }
};

template <class T> struct Base : Unit { std::unique_ptr<Unit> clone() const override { return std::make_unique<T>(static_cast<const T &>(*this)); } };

struct Equalizer : Base<Equalizer> {
    Band cut, low, mid1, mid2, high;
    bool cutting = false, use[4]{};
    void set(const core::SoundEffect &e) override {
        const auto &v = e.v;
        using namespace core::fx;
        cutting = v[CutOn] >= .5;
        cut.pass(v[CutHz], true);
        low.shelf(v[LowHz], v[LowDb], false);
        mid1.bell(v[Mid1Hz], v[Mid1Db], v[Mid1Wide]);
        mid2.bell(v[Mid2Hz], v[Mid2Db], v[Mid2Wide]);
        high.shelf(v[HighHz], v[HighDb], true);
        const double db[]{v[LowDb], v[Mid1Db], v[Mid2Db], v[HighDb]};
        Band *all[]{&low, &mid1, &mid2, &high};
        for (int i = 0; i < 4; ++i) if (!(use[i] = db[i] != 0)) all[i]->rest();    // при 0 дБ звук проходит как есть
    }
    void process(float *s, int n) override {
        Band *all[]{&low, &mid1, &mid2, &high};
        for (int i = 0; i < n * 2; ++i) {                      // срез считается и выключенный: включился — уже разогрет
            const double y = cut.step(i & 1, s[i]);
            if (cutting) s[i] = float(y);
        }
        for (int k = 0; k < 4; ++k) if (use[k]) for (int i = 0; i < n * 2; ++i) s[i] = float(all[k]->step(i & 1, s[i]));
    }
};

struct Compressor : Base<Compressor> {
    double t = -18, r = 3, attack = 0, release = 0, lift = 0, w = 3, s = 0, most = 0;
    void set(const core::SoundEffect &e) override {
        using namespace core::fx;
        t = e.v[Threshold]; r = std::max(1., e.v[Ratio]); attack = keep(e.v[Attack]); release = keep(e.v[Release]); lift = e.v[Lift]; w = e.v[Knee];
    }
    void process(float *p, int n) override {
        for (int i = 0; i < n; ++i, p += 2) {
            const double x = loudness(p), over = x - t;
            double c = 0;                                      // сжатие x − y
            if (2 * over < -w) c = 0;
            else if (w > 0 && std::abs(2 * over) <= w) c = (1 - 1 / r) * (over + w / 2) * (over + w / 2) / (2 * w);
            else c = over - over / r;
            const double a = c > s ? attack : release;
            s = a * s + (1 - a) * c;
            most = std::max(most, s);
            const float g = float(std::exp((lift - s) * kFromDb));
            p[0] *= g;
            p[1] *= g;
        }
    }
    double squeeze() override { return std::exchange(most, 0.); }
};

struct Deess : Base<Deess> {
    Band low[2], high[2];
    double threshold = -24, depth = 8, level = -120, attack = keep(1), release = keep(60);
    void set(const core::SoundEffect &e) override {
        using namespace core::fx;
        for (Band &b : low) b.pass(e.v[EssHz], false);         // Линквиц — Райли: два одинаковых подряд
        for (Band &b : high) b.pass(e.v[EssHz], true);
        threshold = e.v[EssThreshold];
        depth = e.v[EssDepth];
    }
    void process(float *p, int n) override {
        for (int i = 0; i < n; ++i, p += 2) {
            float up[2];
            double down[2];
            for (int c = 0; c < 2; ++c) {
                down[c] = low[1].step(c, low[0].step(c, p[c]));
                up[c] = float(high[1].step(c, high[0].step(c, p[c])));
            }
            const double x = loudness(up), a = x > level ? attack : release;
            level = a * level + (1 - a) * x;
            const double g = std::exp(-std::min(depth, std::max(0., .75 * (level - threshold))) * kFromDb);
            for (int c = 0; c < 2; ++c) p[c] = float(down[c] + up[c] * g);
        }
    }
};

struct Gain : Base<Gain> {
    float g = 1;
    void set(const core::SoundEffect &e) override { g = float(std::pow(10., e.v[0] / 20)); }
    void process(float *p, int n) override { for (int i = 0; i < n * 2; ++i) p[i] *= g; }
};

// Смотрит вперёд на 240 отсчётов: усиление — среднее 241 значения, поэтому выше потолка не выходит ничего
struct Limiter : Base<Limiter> {
    static constexpr int kLook = 240, kWindow = kLook + 1;
    double ceiling = 1, a = 0, e = 1, sum = kWindow;
    std::array<float, kLook * 2> late{};
    std::array<double, kWindow> held;
    struct Top { std::int64_t at; float v; };
    std::vector<Top> tops;                                     // убывающие вершины окна, с места head
    std::size_t head = 0;
    std::int64_t at = 0;
    Limiter() { held.fill(1); }
    int delay() const override { return kLook; }
    void set(const core::SoundEffect &f) override { ceiling = std::pow(10., f.v[core::fx::Ceiling] / 20); a = keep(f.v[core::fx::LimitRelease]); }
    void process(float *p, int n) override {
        const float roof = float(ceiling);
        for (int i = 0; i < n; ++i, p += 2, ++at) {
            const float x = std::max(std::abs(p[0]), std::abs(p[1]));
            while (tops.size() > head && tops.back().v <= x) tops.pop_back();
            tops.push_back({at, x});
            if (tops[head].at < at - kLook) ++head;
            if (head > 1024) { tops.erase(tops.begin(), tops.begin() + std::ptrdiff_t(head)); head = 0; }
            const double most = tops[head].v, m = most > ceiling ? ceiling / most : 1;
            e = std::min(m, 1 - (1 - e) * a);
            double &old = held[std::size_t(at % kWindow)];
            sum += e - old;
            old = e;
            if (at % kWindow == 0) { sum = 0; for (const double h : held) sum += h; }      // ошибка сложений не копится
            float *l = late.data() + at % kLook * 2;
            const float g = float(std::min(1., sum / kWindow));
            for (int c = 0; c < 2; ++c) { const float y = l[c]; l[c] = p[c]; p[c] = std::clamp(y * g, -roof, roof); }
        }
    }
};

const std::vector<float> &window() {                           // корень из окна Ханна
    static const std::vector<float> w = [] { std::vector<float> r(kFrame); for (int i = 0; i < kFrame; ++i) r[std::size_t(i)] = float(std::sin(kPi * i / kFrame)); return r; }();
    return w;
}
// Левый канал — действительная часть, правый — мнимая: одно преобразование на оба
void split(const Complex *x, int k, Complex &l, Complex &r) {
    const Complex a = x[k], b = x[(kFrame - k) % kFrame];
    l = {(a.re + b.re) / 2, (a.im - b.im) / 2};
    r = {(a.im + b.im) / 2, (b.re - a.re) / 2};
}
float size(Complex c) { return std::sqrt(c.re * c.re + c.im * c.im); }

struct Denoise : Base<Denoise> {
    std::vector<float> in = std::vector<float>(kFrame * 2), out = std::vector<float>(kFrame * 2);
    std::array<std::vector<float>, 2> last{};
    std::shared_ptr<const core::NoiseProfile> noise;
    double strength = .7, smooth = .3;
    int filled = 0;
    int delay() const override { return kFrame; }
    void set(const core::SoundEffect &e) override { strength = e.v[core::fx::Strength] / 100; smooth = e.v[core::fx::Smooth] / 100; noise = e.noise; }
    void frame() {
        const auto &w = window();
        std::vector<Complex> x(kFrame);
        for (std::size_t i = 0; i < kFrame; ++i) x[i] = {in[i * 2] * w[i], in[i * 2 + 1] * w[i]};
        fourier(x.data(), false);
        std::array<std::vector<float>, 2> g{std::vector<float>(core::kNoiseBands, 1.f), std::vector<float>(core::kNoiseBands, 1.f)};
        if (noise && strength > 0) {
            for (int k = 0; k < core::kNoiseBands; ++k) {
                Complex s[2];
                split(x.data(), k, s[0], s[1]);
                for (std::size_t c = 0; c < 2; ++c) {
                    const float m = size(s[c]);
                    g[c][std::size_t(k)] = m > 0 ? std::max(.03f, 1 - float(2 * strength) * (*noise)[c][std::size_t(k)] / m) : .03f;
                }
            }
            const int reach = int(std::lround(4 * smooth));
            for (std::size_t c = 0; c < 2; ++c) {
                if (reach) {
                    std::vector<double> sum(core::kNoiseBands + 1);
                    for (std::size_t k = 0; k < core::kNoiseBands; ++k) sum[k + 1] = sum[k] + g[c][k];
                    for (int k = 0; k < core::kNoiseBands; ++k) {
                        const int a = std::max(0, k - reach), b = std::min(core::kNoiseBands, k + reach + 1);
                        g[c][std::size_t(k)] = float((sum[std::size_t(b)] - sum[std::size_t(a)]) / (b - a));
                    }
                }
                const float was = float(.9 * smooth);
                if (!last[c].empty()) for (std::size_t k = 0; k < core::kNoiseBands; ++k) g[c][k] = was * last[c][k] + (1 - was) * g[c][k];
            }
        }
        for (int k = 0; k <= kFrame / 2; ++k) {
            Complex l, r;
            split(x.data(), k, l, r);
            const float gl = g[0][std::size_t(k)], gr = g[1][std::size_t(k)];
            l = {l.re * gl, l.im * gl};
            r = {r.re * gr, r.im * gr};
            x[std::size_t(k)] = {l.re - r.im, l.im + r.re};
            if (k && k < kFrame / 2) x[std::size_t(kFrame - k)] = {l.re + r.im, r.re - l.im};
        }
        last = std::move(g);
        fourier(x.data(), true);
        std::memmove(out.data(), out.data() + kHop * 2, std::size_t(kFrame - kHop) * 2 * sizeof(float));
        std::fill(out.end() - kHop * 2, out.end(), 0.f);
        for (std::size_t i = 0; i < kFrame; ++i) {             // сумма квадратов окна при таком шаге — ровно 2
            const float k = w[i] / float(kFrame) / 2;
            out[i * 2] += x[i].re * k;
            out[i * 2 + 1] += x[i].im * k;
        }
    }
    void process(float *p, int n) override {
        while (n > 0) {
            const int k = std::min(n, kHop - filled);
            float *next = in.data() + (kFrame - kHop + filled) * 2;
            const float *ready = out.data() + filled * 2;
            for (int i = 0; i < k * 2; ++i) { next[i] = p[i]; p[i] = ready[i]; }
            p += k * 2;
            n -= k;
            if ((filled += k) == kHop) {
                frame();
                std::memmove(in.data(), in.data() + kHop * 2, std::size_t(kFrame - kHop) * 2 * sizeof(float));
                filled = 0;
            }
        }
    }
};
}  // namespace

void fourier(Complex *x, bool back) {
    static const std::vector<Complex> turn = [] { std::vector<Complex> t(kFrame / 2); for (int i = 0; i < kFrame / 2; ++i) t[std::size_t(i)] = {float(std::cos(2 * kPi * i / kFrame)), float(-std::sin(2 * kPi * i / kFrame))}; return t; }();
    static const std::vector<int> place = [] { std::vector<int> p(kFrame); for (int i = 0; i < kFrame; ++i) { int r = 0; for (int b = 1, v = i; b < kFrame; b <<= 1, v >>= 1) r = r << 1 | (v & 1); p[std::size_t(i)] = r; } return p; }();
    for (int i = 0; i < kFrame; ++i) if (const int j = place[std::size_t(i)]; i < j) std::swap(x[i], x[j]);
    for (int half = 1; half < kFrame; half *= 2) {
        const int step = kFrame / 2 / half;
        for (int i = 0; i < kFrame; i += half * 2)
            for (int k = 0; k < half; ++k) {
                Complex t = turn[std::size_t(k * step)];
                if (back) t.im = -t.im;
                Complex &a = x[i + k], &b = x[i + k + half];
                const Complex m{b.re * t.re - b.im * t.im, b.re * t.im + b.im * t.re};
                b = {a.re - m.re, a.im - m.im};
                a = {a.re + m.re, a.im + m.im};
            }
    }
}

void NoiseEar::add(const float *s, int count) {
    m_in.insert(m_in.end(), s, s + count * 2);
    std::size_t at = 0;
    const auto &w = window();
    std::vector<Complex> x(kFrame);
    for (; m_in.size() - at >= kFrame * 2; at += kHop * 2, ++m_frames) {
        for (std::size_t i = 0; i < kFrame; ++i) x[i] = {m_in[at + i * 2] * w[i], m_in[at + i * 2 + 1] * w[i]};
        fourier(x.data(), false);
        for (int k = 0; k < core::kNoiseBands; ++k) {
            Complex l, r;
            split(x.data(), k, l, r);
            m_sum[0][std::size_t(k)] += size(l);
            m_sum[1][std::size_t(k)] += size(r);
        }
    }
    m_in.erase(m_in.begin(), m_in.begin() + std::ptrdiff_t(at));
}
std::shared_ptr<const core::NoiseProfile> NoiseEar::profile() const {
    if (!m_frames) return nullptr;
    auto n = std::make_shared<core::NoiseProfile>();
    for (std::size_t c = 0; c < 2; ++c) for (const double v : m_sum[c]) (*n)[c].push_back(float(v / m_frames));
    return n;
}

std::unique_ptr<Unit> makeUnit(core::SoundFx t) {
    switch (t) {
    case core::SoundFx::Equalizer: return std::make_unique<Equalizer>();
    case core::SoundFx::Compressor: return std::make_unique<Compressor>();
    case core::SoundFx::Denoise: return std::make_unique<Denoise>();
    case core::SoundFx::Deess: return std::make_unique<Deess>();
    case core::SoundFx::Limiter: return std::make_unique<Limiter>();
    case core::SoundFx::Gain: break;
    }
    return std::make_unique<Gain>();
}

double equalizerDb(const core::SoundEffect &e, double hz) {
    Equalizer q;
    q.set(e);
    const double w = 2 * kPi * hz / kFs, c1 = std::cos(w), s1 = std::sin(w), c2 = std::cos(2 * w), s2 = std::sin(2 * w);
    const auto db = [&](const Band &b) {
        const double tr = b.b0 + b.b1 * c1 + b.b2 * c2, ti = b.b1 * s1 + b.b2 * s2, br = 1 + b.a1 * c1 + b.a2 * c2, bi = b.a1 * s1 + b.a2 * s2;
        return 10 * std::log10(std::max((tr * tr + ti * ti) / (br * br + bi * bi), 1e-12));
    };
    double r = q.cutting ? db(q.cut) : 0;
    const Band *all[]{&q.low, &q.mid1, &q.mid2, &q.high};
    for (int i = 0; i < 4; ++i) if (q.use[i]) r += db(*all[i]);
    return r;
}

double compressedDb(const core::SoundEffect &e, double x) {
    using namespace core::fx;
    const double t = e.v[Threshold], r = std::max(1., e.v[Ratio]), w = e.v[Knee], over = x - t;
    if (2 * over < -w) return x;
    if (w > 0 && std::abs(2 * over) <= w) return x - (1 - 1 / r) * (over + w / 2) * (over + w / 2) / (2 * w);
    return t + over / r;
}

}  // namespace sound
