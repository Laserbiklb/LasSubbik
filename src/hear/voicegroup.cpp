#include "voicegroup.h"
#include "files.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <emmintrin.h>
#include <map>
#include <numbers>
#include <queue>
#include <stdexcept>

namespace hear {
namespace {
using Row = std::vector<float>;
[[noreturn]] void broken() { throw std::runtime_error("файл голосов испорчен"); }

// Таблицы из .npz: это .zip без сжатия, внутри .npy
std::map<std::string, std::vector<double>> tables(const std::filesystem::path &file) {
    std::string s;
    if (core::readFile(file, s) != core::Error::None) throw std::runtime_error("файл голосов не читается");
    const auto num = [&](std::size_t at, std::size_t n) -> std::size_t { if (at + n > s.size()) broken(); std::size_t v = 0; for (std::size_t i = n; i-- > 0;) v = v << 8 | std::uint8_t(s[at + i]); return v; };
    const std::size_t end = s.rfind("PK\5\6");
    if (end == std::string::npos) broken();
    std::map<std::string, std::vector<double>> all;
    std::size_t at = num(end + 16, 4);
    for (std::size_t left = num(end + 10, 2); left-- > 0;) {
        if (num(at, 4) != 0x02014b50 || num(at + 10, 2) != 0) broken();
        const std::size_t size = num(at + 24, 4), name = num(at + 28, 2), local = num(at + 42, 4);
        const std::string called = s.substr(std::min(s.size(), at + 46), name);
        at += 46 + name + num(at + 30, 2) + num(at + 32, 2);
        const std::size_t from = local + 30 + num(local + 26, 2) + num(local + 28, 2);
        if (from + size > s.size() || size < 10 || s.compare(from, 6, "\x93NUMPY") != 0 || called.size() < 4) broken();
        const std::size_t head = num(from + 8, 2), data = from + 10 + head;
        if (10 + head > size) broken();
        const std::string says = s.substr(from + 10, head);
        const bool wide = says.find("'<f8'") != std::string::npos;
        if ((!wide && says.find("'<f4'") == std::string::npos) || says.find("'fortran_order': False") == std::string::npos) broken();
        std::vector<double> &t = all[called.substr(0, called.size() - 4)];
        t.resize((size - 10 - head) / (wide ? 8 : 4));
        for (std::size_t i = 0; i < t.size(); ++i) {
            if (wide) std::memcpy(&t[i], s.data() + data + i * 8, 8);
            else { float v; std::memcpy(&v, s.data() + data + i * 4, 4); t[i] = double(v); }
        }
    }
    return all;
}

float away(const float *a, const float *b, std::size_t n) {                // квадрат расстояния
    __m128 sum = _mm_setzero_ps();
    std::size_t i = 0;
    for (; i + 4 <= n; i += 4) { const __m128 d = _mm_sub_ps(_mm_loadu_ps(a + i), _mm_loadu_ps(b + i)); sum = _mm_add_ps(sum, _mm_mul_ps(d, d)); }
    alignas(16) float four[4];
    _mm_store_ps(four, sum);
    float r = four[0] + four[1] + four[2] + four[3];
    for (; i < n; ++i) r += (a[i] - b[i]) * (a[i] - b[i]);
    return r;
}
void unit(std::vector<double> &v) {
    double size = 0;
    for (const double x : v) size += x * x;
    if (size > 0) for (double &x : v) x /= std::sqrt(size);
}
double cosine(const Row &a, const std::vector<double> &b) {
    double ab = 0, aa = 0, bb = 0;
    for (std::size_t i = 0; i < a.size(); ++i) { ab += double(a[i]) * b[i]; aa += double(a[i]) * double(a[i]); bb += b[i] * b[i]; }
    return aa > 0 && bb > 0 ? ab / std::sqrt(aa * bb) : 0;
}
std::size_t clean(const VoiceWindow &w, int voice) { return std::size_t(std::count(w.who.begin(), w.who.end(), std::uint8_t(1 << voice))); }
}  // namespace

int windowsOf(std::int64_t samples) { return samples <= kVoiceWindow ? int(samples > 0) : int((samples - kVoiceWindow + kVoiceStep - 1) / kVoiceStep) + 1; }

std::vector<float> clearFrames(const VoiceWindow &w, int voice) {
    const std::uint8_t bit = std::uint8_t(1 << voice);
    if (std::none_of(w.who.begin(), w.who.end(), [&](std::uint8_t v) { return v & bit; })) return {};
    const bool alone = double(clean(w, voice)) > std::ceil(double(w.who.size()) * 400 / double(kVoiceWindow));       // меньше отпечатку не хватит
    std::vector<float> r(w.who.size());
    for (std::size_t i = 0; i < r.size(); ++i) r[i] = alone ? float(w.who[i] == bit) : float((w.who[i] & bit) != 0);
    return r;
}

Plda readPlda(const std::filesystem::path &transform, const std::filesystem::path &plda) {
    auto a = tables(transform), b = tables(plda);
    Plda p{a["mean1"], a["lda"], a["mean2"], b["mu"], b["tr"], b["psi"]};
    if (!p.in() || !p.out() || p.lda.size() != p.in() * p.out() || p.mean2.size() != p.out() || p.mu.size() != p.out() || p.turn.size() != p.out() * p.out()) broken();
    return p;
}

// Соединяются два ближайших, у пары остаётся середина — и так, пока ближе порога. Дальше порога группы уже не меняются
std::vector<int> nearGroups(const std::vector<Row> &prints, double apart, const std::function<void()> &check) {
    const std::size_t n = prints.size(), wide = n ? prints[0].size() : 0;
    std::vector<float> mid(n * wide);
    for (std::size_t i = 0; i < n; ++i) {
        double size = 0;
        for (const float v : prints[i]) size += double(v) * double(v);
        for (std::size_t k = 0; k < wide; ++k) mid[i * wide + k] = size > 0 ? float(double(prints[i][k]) / std::sqrt(size)) : 0;
    }
    std::vector<int> size(n, 1), turn(n), up(n);           // turn — которая по счёту середина, up — с кем соединён
    for (std::size_t i = 0; i < n; ++i) up[i] = int(i);
    struct Best { float by = 0; int with = -1, turn = 0; };
    std::vector<Best> best(n);
    using Item = std::pair<float, int>;
    std::priority_queue<Item, std::vector<Item>, std::greater<>> line;
    const auto look = [&](std::size_t i) {                 // ближайший из следующих
        Best b;
        for (std::size_t j = i + 1; j < n; ++j) if (size[j]) if (const float d = away(&mid[i * wide], &mid[j * wide], wide); b.with < 0 || d < b.by) b = {d, int(j), turn[j]};
        best[i] = b;
        if (b.with >= 0) line.emplace(b.by, int(i));
    };
    for (std::size_t i = 0; i < n; ++i) { if (check && i % 64 == 0) check(); look(i); }
    const float limit = float(apart * apart);
    for (std::size_t steps = 0; !line.empty() && line.top().first <= limit;) {
        const auto [by, at] = line.top();
        line.pop();
        const std::size_t a = std::size_t(at);
        if (!size[a] || best[a].with < 0 || best[a].by != by) continue;      // уже соединён или нашёлся кто-то ближе
        const std::size_t b = std::size_t(best[a].with);
        if (!size[b] || turn[b] != best[a].turn) { look(a); continue; }
        if (check && ++steps % 64 == 0) check();
        const float sa = float(size[a]), sb = float(size[b]), sum = sa + sb;
        for (std::size_t k = 0; k < wide; ++k) mid[b * wide + k] = (mid[a * wide + k] * sa + mid[b * wide + k] * sb) / sum;
        size[b] += size[a];
        size[a] = 0;
        up[a] = int(b);
        ++turn[b];
        for (std::size_t z = 0; z < b; ++z) if (size[z]) if (const float d = away(&mid[z * wide], &mid[b * wide], wide); d < best[z].by) { best[z] = {d, int(b), turn[b]}; line.emplace(d, int(z)); }
        look(b);
    }
    std::vector<int> r(n);
    std::map<int, int> number;
    for (std::size_t i = 0; i < n; ++i) {
        int to = int(i);
        while (up[std::size_t(to)] != to) to = up[std::size_t(to)];
        r[i] = number.emplace(to, int(number.size())).first->second;
    }
    return r;
}

std::vector<std::vector<double>> steadyGroups(const std::vector<Row> &prints, const std::vector<int> &first, const Plda &p, const VoiceRules &rules, const std::function<void()> &check) {
    const std::size_t n = prints.size(), in = p.in(), out = p.out(), people = std::size_t(*std::max_element(first.begin(), first.end())) + 1;
    // Отпечатки — в пространство, где разброс одного человека единичный, а psi — разброс между людьми
    std::vector<double> rho(n * out), flat(n);
    std::vector<double> x(in), y(out);
    for (std::size_t t = 0; t < n; ++t) {
        for (std::size_t i = 0; i < in; ++i) x[i] = double(prints[t][i]) - p.mean1[i];
        unit(x);
        for (std::size_t k = 0; k < out; ++k) { double s = 0; for (std::size_t i = 0; i < in; ++i) s += p.lda[i * out + k] * x[i]; y[k] = s * std::sqrt(double(in)) - p.mean2[k]; }
        unit(y);
        double sum = 0;
        for (std::size_t k = 0; k < out; ++k) {
            double s = 0;
            for (std::size_t i = 0; i < out; ++i) s += p.turn[k * out + i] * (y[i] * std::sqrt(double(out)) - p.mu[i]);
            sum += s * s;
            rho[t * out + k] = s * std::sqrt(p.psi[k]);
        }
        flat[t] = -.5 * (sum + double(out) * std::log(2 * std::numbers::pi));
    }
    std::vector<std::vector<double>> gamma(n, std::vector<double>(people));
    for (std::size_t t = 0; t < n; ++t) {
        const double all = std::exp(7.) + double(people) - 1;
        for (std::size_t s = 0; s < people; ++s) gamma[t][s] = (int(s) == first[t] ? std::exp(7.) : 1.) / all;
    }
    std::vector<double> pi(people, 1. / double(people)), sure(people), alpha(people * out), narrow(people * out), logs(people);
    const double ratio = rules.fa / rules.fb;
    double before = 0;
    for (int turn = 0; turn < 20; ++turn) {
        if (check) check();
        std::fill(sure.begin(), sure.end(), 0.);
        std::fill(alpha.begin(), alpha.end(), 0.);
        for (std::size_t t = 0; t < n; ++t) for (std::size_t s = 0; s < people; ++s) {
            const double g = gamma[t][s];
            sure[s] += g;
            if (g > 1e-12) for (std::size_t k = 0; k < out; ++k) alpha[s * out + k] += g * rho[t * out + k];       // меньшее на итог не влияет, а считать долго
        }
        double gain = 0;
        std::vector<double> own(people);
        for (std::size_t s = 0; s < people; ++s) for (std::size_t k = 0; k < out; ++k) {
            double &a = alpha[s * out + k], &v = narrow[s * out + k];
            v = 1 / (1 + ratio * sure[s] * p.psi[k]);
            a *= ratio * v;
            own[s] += (v + a * a) * p.psi[k];
            gain += std::log(v) - v - a * a + 1;
        }
        double sum = 0;
        std::vector<double> next(people);
        for (std::size_t t = 0; t < n; ++t) {
            double top = -1e300;
            for (std::size_t s = 0; s < people; ++s) {
                double dot = 0;
                for (std::size_t k = 0; k < out; ++k) dot += rho[t * out + k] * alpha[s * out + k];
                logs[s] = rules.fa * (dot - .5 * own[s] + flat[t]) + std::log(pi[s] + 1e-8);
                top = std::max(top, logs[s]);
            }
            double all = 0;
            for (const double v : logs) all += std::exp(v - top);
            sum += top + std::log(all);
            for (std::size_t s = 0; s < people; ++s) next[s] += gamma[t][s] = std::exp(logs[s] - top) / all;
        }
        double whole = 0;
        for (const double v : next) whole += v;
        for (std::size_t s = 0; s < people; ++s) pi[s] = next[s] / whole;
        const double now = sum + rules.fb * .5 * gain;
        if (turn && now - before < 1e-4) break;
        before = now;
    }
    std::vector<std::size_t> kept;
    for (std::size_t s = 0; s < people; ++s) if (pi[s] > 1e-7) kept.push_back(s);
    for (auto &row : gamma) { std::vector<double> r; for (const std::size_t s : kept) r.push_back(row[s]); row = std::move(r); }
    return gamma;
}

Voices voicesOf(const std::vector<VoiceWindow> &all, const Plda &plda, std::int64_t samples, const std::function<void()> &check, const VoiceRules &rules) {
    Voices r;
    if (all.empty()) return r;
    const std::size_t frames = all[0].who.size();
    // Люди ищутся по отпечаткам тех, кто говорил один хотя бы пятую часть окна
    std::vector<Row> good;
    bool any = false;
    for (const VoiceWindow &w : all) for (int v = 0; v < 3; ++v) {
        const Row &p = w.print[std::size_t(v)];
        if (p.empty()) continue;
        any = true;
        if (p.size() != plda.in()) throw std::runtime_error("отпечаток голоса не той длины");
        if (double(clean(w, v)) >= .2 * double(frames) && std::all_of(p.begin(), p.end(), [](float x) { return std::isfinite(x); })) good.push_back(p);
    }
    if (!any) return r;
    std::vector<std::vector<double>> people;               // середины отпечатков
    if (good.size() >= 2) {
        const auto share = steadyGroups(good, nearGroups(good, rules.apart, check), plda, rules, check);
        people.assign(share[0].size(), std::vector<double>(plda.in()));
        std::vector<double> sum(people.size());
        for (std::size_t t = 0; t < good.size(); ++t) for (std::size_t s = 0; s < people.size(); ++s) { sum[s] += share[t][s]; for (std::size_t i = 0; i < plda.in(); ++i) people[s][i] += share[t][s] * double(good[t][i]); }
        for (std::size_t s = 0; s < people.size(); ++s) for (double &v : people[s]) v /= sum[s];
    } else people.push_back(good.empty() ? std::vector<double>() : std::vector<double>(good[0].begin(), good[0].end()));

    // Голоса окна — людям: каждому свой, вместе самые похожие. Людей меньше — лишний голос не достаётся никому
    const std::size_t count = people.size();
    std::vector<std::array<int, 3>> given(all.size(), {-1, -1, -1});
    for (std::size_t i = 0; i < all.size(); ++i) {
        std::vector<int> talk;
        for (int v = 0; v < 3; ++v) if (!all[i].print[std::size_t(v)].empty()) talk.push_back(v);
        if (good.size() < 2) { for (const int v : talk) given[i][std::size_t(v)] = 0; continue; }
        std::vector<std::vector<double>> like;
        for (const int v : talk) { like.emplace_back(); for (const auto &c : people) { const double x = 1 + cosine(all[i].print[std::size_t(v)], c); like.back().push_back(std::isfinite(x) ? x : 0); } }
        std::array<int, 3> now{-1, -1, -1}, top = now;
        double most = -1;
        const auto go = [&](const auto &self, std::size_t k, double sum) -> void {
            if (k == talk.size()) { if (sum > most) { most = sum; top = now; } return; }
            // Дальше третьего по похожести искать незачем: двоих лучших могут занять остальные
            std::vector<int> order;
            for (int c = 0; c < int(count); ++c) order.push_back(c);
            const std::size_t few = std::min<std::size_t>(3, count);
            std::partial_sort(order.begin(), order.begin() + std::ptrdiff_t(few), order.end(), [&](int a, int b) { return like[k][std::size_t(a)] != like[k][std::size_t(b)] ? like[k][std::size_t(a)] > like[k][std::size_t(b)] : a < b; });
            order.resize(few);
            for (const int c : order) {
                if (std::find(now.begin(), now.begin() + std::ptrdiff_t(k), c) != now.begin() + std::ptrdiff_t(k)) continue;
                now[k] = c;
                self(self, k + 1, sum + like[k][std::size_t(c)]);
                now[k] = -1;
            }
            if (talk.size() > count) self(self, k + 1, sum);
        };
        go(go, 0, 0);
        for (std::size_t k = 0; k < talk.size(); ++k) given[i][std::size_t(talk[k])] = top[k];
    }

    // Окна перекрываются: на каждый кадр — за кого больше окон
    const double middle = kFrameLook / 2;
    const std::size_t length = std::size_t(std::nearbyint((double(kVoiceWindow) + double(all.size() - 1) * double(kVoiceStep)) / kFrameStep)) + 1;
    std::vector<int> talking(length), over(length), votes(length * count);
    for (std::size_t i = 0; i < all.size(); ++i) {
        const std::size_t from = std::size_t(std::nearbyint(double(i) * double(kVoiceStep) / kFrameStep));
        for (std::size_t f = 0; f < frames && from + f < length; ++f) {
            const std::uint8_t w = all[i].who[f];
            ++over[from + f];
            for (std::size_t v = 0; v < 3; ++v) if (w >> v & 1) {
                ++talking[from + f];
                if (given[i][v] < 0) continue;
                // Двое в окне — один и тот же человек: голос один
                bool twice = false;
                for (std::size_t u = 0; u < v; ++u) twice = twice || ((w >> u & 1) && given[i][u] == given[i][v]);
                if (!twice) ++votes[(from + f) * count + std::size_t(given[i][v])];
            }
        }
    }
    int was = -1;
    std::int64_t since = 0;
    const auto close = [&](std::int64_t at) { at = std::clamp<std::int64_t>(at, 0, samples); if (was >= 0 && at > since) r.parts.push_back({since, at, was}); since = at; };
    for (std::size_t f = 0; f < length; ++f) {
        int who = -1;
        if (over[f] && std::nearbyint(double(talking[f]) / over[f]) >= 1) who = int(std::max_element(votes.begin() + std::ptrdiff_t(f * count), votes.begin() + std::ptrdiff_t((f + 1) * count)) - (votes.begin() + std::ptrdiff_t(f * count)));
        if (who == was && f + 1 < length) continue;
        close(std::llround(double(f) * kFrameStep + middle));
        was = who;
    }
    for (const auto &c : people) { r.prints.emplace_back(); for (const double v : c) r.prints.back().push_back(float(v)); }
    return r;
}

}  // namespace hear
