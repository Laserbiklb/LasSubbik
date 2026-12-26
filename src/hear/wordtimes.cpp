#include "wordtimes.h"
#include "fourier.h"
#include "mel.h"
#include <hb.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace hear {

std::string bare(const std::string &word) {
    std::string r;
    for (std::size_t i = 0; i < word.size();) {
        const auto c = static_cast<unsigned char>(word[i]);
        const std::size_t size = c < 0x80 ? 1 : c >> 5 == 6 ? 2 : c >> 4 == 14 ? 3 : 4;
        if (i + size > word.size()) break;
        char32_t v = size == 1 ? c : c & (0x7F >> size);
        for (std::size_t k = 1; k < size; ++k) v = v << 6 | (static_cast<unsigned char>(word[i + k]) & 0x3F);
        const auto kind = hb_unicode_general_category(hb_unicode_funcs_get_default(), v);
        const bool letter = kind == HB_UNICODE_GENERAL_CATEGORY_UPPERCASE_LETTER || kind == HB_UNICODE_GENERAL_CATEGORY_LOWERCASE_LETTER || kind == HB_UNICODE_GENERAL_CATEGORY_TITLECASE_LETTER
            || kind == HB_UNICODE_GENERAL_CATEGORY_MODIFIER_LETTER || kind == HB_UNICODE_GENERAL_CATEGORY_OTHER_LETTER;
        const bool digit = kind == HB_UNICODE_GENERAL_CATEGORY_DECIMAL_NUMBER || kind == HB_UNICODE_GENERAL_CATEGORY_LETTER_NUMBER || kind == HB_UNICODE_GENERAL_CATEGORY_OTHER_NUMBER;
        if (v == 0x2019) r += '\'';                // «don’t» — с обычным апострофом
        else if (letter || digit || v == '\'') r.append(word, i, size);
        i += size;
    }
    return std::any_of(r.begin(), r.end(), [](char c) { return c != '\''; }) ? r : std::string();
}

std::vector<int> inOrder(const std::vector<int> &ms) {
    const std::size_t n = ms.size();
    if (!n) return {};
    // Самая длинная неубывающая цепочка — верные отметки
    std::vector<int> length(n, 1), back(n, -1);
    std::size_t best = 0;
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t k = 0; k < i; ++k) if (ms[k] <= ms[i] && length[k] + 1 > length[i]) { length[i] = length[k] + 1; back[i] = int(k); }
        if (length[i] > length[best]) best = i;
    }
    std::vector<char> good(n, 0);
    for (int i = int(best); i >= 0; i = back[std::size_t(i)]) good[std::size_t(i)] = 1;
    std::vector<int> r = ms;
    for (std::size_t i = 0; i < n;) {
        if (good[i]) { ++i; continue; }
        std::size_t end = i;
        while (end < n && !good[end]) ++end;
        const bool left = i > 0, right = end < n;
        const double a = left ? r[i - 1] : r[end], b = right ? r[end] : a;
        const std::size_t count = end - i;
        for (std::size_t p = i; p < end; ++p) {
            const std::size_t at = p - i + 1;
            r[p] = !left ? int(b) : !right ? int(a) : count <= 2 ? int(at <= end - p ? a : b) : int(a + (b - a) / double(count + 1) * double(at));
        }
        i = end;
    }
    return r;
}

namespace {
constexpr int kLong = 400, kFft = 512, kBins = kFft / 2 + 1, kMels = 80;
constexpr float kLeast = 1e-6f;
struct Band { int first = 0; std::vector<float> weight; };
const std::vector<Band> &bands() {
    static const auto all = [] {
        std::array<int, kMels + 2> at{};
        const double top = 2595 * std::log10(1 + kRate / 2. / 700);
        for (int i = 0; i < kMels + 2; ++i) at[std::size_t(i)] = int(std::floor((kFft + 1) * (700 * (std::pow(10., top * i / (kMels + 1) / 2595) - 1)) / kRate));
        std::vector<Band> r(kMels);
        for (std::size_t b = 0; b < kMels; ++b) {
            const int left = at[b], mid = std::max(at[b + 1], left + 1), right = std::min(std::max(at[b + 2], mid + 1), kBins - 1);
            if (mid >= kBins) continue;
            std::vector<double> w;
            for (int k = left; k < mid; ++k) w.push_back(double(k - left) / (mid - left));
            for (int k = mid; k < right; ++k) w.push_back(1 - double(k - mid) / (right - mid));
            double sum = 0;
            for (double v : w) sum += v;
            r[b].first = left;
            for (double v : w) r[b].weight.push_back(float(sum > 0 ? v / sum : v));
        }
        return r;
    }();
    return all;
}
}  // namespace

std::vector<float> lookAround(const float *x, std::size_t n, const std::vector<int> &ms) {
    std::vector<float> r(ms.size() * kLookFrames * kLookParts), hann(kLong), part(kFft);
    for (int i = 0; i < kLong; ++i) hann[std::size_t(i)] = float(.5 - .5 * std::cos(2 * std::numbers::pi * i / (kLong - 1)));
    Fourier fourier(kFft);
    std::vector<std::complex<double>> spectrum(kBins);
    std::vector<float> loud(std::size_t(kLookFrames) * kBins), even(loud.size());
    static constexpr int edge[] = {1, 65, 129, 193, 257};
    for (std::size_t m = 0; m < ms.size(); ++m) {
        float *out = r.data() + m * kLookFrames * kLookParts;
        for (int f = 0; f < kLookFrames; ++f) {
            float *row = out + f * kLookParts, *a = loud.data() + f * kBins, *e = even.data() + f * kBins;
            const std::ptrdiff_t from = std::ptrdiff_t(ms[m]) * kRate / 1000 + (f - kLookFrames / 2) * kHop - kLong / 2;
            double power = 0;
            for (int i = 0; i < kLong; ++i) {
                const std::ptrdiff_t at = from + i;
                const float v = at >= 0 && at < std::ptrdiff_t(n) ? x[at] * hann[std::size_t(i)] : 0.f;
                part[std::size_t(i)] = v;
                power += double(v) * v;
            }
            fourier.run(part.data(), spectrum.data());
            double middle = 0;
            for (int k = 0; k < kBins; ++k) { a[k] = float(std::abs(spectrum[std::size_t(k)])); e[k] = std::log(std::max(a[k], kLeast)); middle += e[k]; }
            for (int k = 0; k < kBins; ++k) e[k] -= float(middle / kBins);
            for (std::size_t b = 0; b < kMels; ++b) {
                const Band &w = bands()[b];
                double sum = 0;
                for (std::size_t k = 0; k < w.weight.size(); ++k) { const double v = a[std::size_t(w.first) + k]; sum += w.weight[k] * v * v; }
                row[b] = float(std::log(std::max(sum, double(kLeast))));
            }
            row[80] = float(.5 * std::log(power / kLong + kLeast));
            const float *was = f ? a - kBins : nullptr;
            row[81] = f ? row[80] - row[80 - kLookParts] : 0.f;
            double grew = 0, sum = 0;
            if (was) for (int k = 0; k < kBins; ++k) { grew += std::max(a[k] - was[k], 0.f); sum += was[k]; }
            row[82] = was ? float(grew / (sum + kLeast)) : 0.f;
        }
        // Чем спектр отличается от соседних мгновений, в четырёх полосах
        for (int f = 0; f < kLookFrames; ++f)
            for (int side = 0; side < 2; ++side) {
                const int other = std::clamp(f + (side ? 1 : -1), 0, kLookFrames - 1);
                for (int b = 0; b < 4; ++b) {
                    double sum = 0;
                    for (int k = edge[b]; k < edge[b + 1]; ++k) sum += std::abs(even[std::size_t(f * kBins + k)] - even[std::size_t(other * kBins + k)]);
                    out[f * kLookParts + 83 + side * 4 + b] = float(sum / (edge[b + 1] - edge[b]));
                }
            }
    }
    return r;
}

double shiftOf(const float *s) {
    const double top = *std::max_element(s, s + kShifts);
    double sum = 0, at = 0;
    for (int i = 0; i < kShifts; ++i) { const double p = std::exp((s[i] - top) / 1.5); sum += p; at += p * (i * 10 - 60); }
    return at / sum;
}

std::vector<Times> settle(const std::vector<int> &ms, const std::vector<double> &shift, double duration) {
    constexpr double least = 10;                   // короче слово не бывает
    std::vector<Times> r(ms.size() / 2);
    for (std::size_t i = 0; i < r.size(); ++i) {
        double a = ms[i * 2] + shift[i * 2], b = ms[i * 2 + 1] + shift[i * 2 + 1];
        if (!std::isfinite(a) || !std::isfinite(b)) { a = ms[i * 2]; b = ms[i * 2 + 1]; }
        if (b - a < least) { const double mid = std::max((a + b) / 2, least / 2); a = mid - least / 2; b = a + least; }
        else if (a < 0) { b -= a; a = 0; }
        r[i] = {a, b};
    }
    for (std::size_t i = 0; i + 1 < r.size(); ++i) {               // соседи не накладываются
        if (r[i].to <= r[i + 1].from) continue;
        const double cut = std::max(r[i + 1].from, r[i].from + least);
        if (cut > r[i + 1].from) { r[i + 1].from = cut; r[i + 1].to = std::max(r[i + 1].to, cut + least); }
        r[i].to = cut;
    }
    double at = 0;                                 // и не выходят за звук
    const double step = r.empty() ? 0 : std::min(least, duration / double(r.size()));
    const bool fine = std::all_of(r.begin(), r.end(), [&](const Times &t) { return t.from >= 0 && t.from < t.to && t.to <= duration; });
    if (!fine) for (std::size_t i = 0; i < r.size(); ++i) {
        const double rest = double(r.size() - i - 1);
        r[i].from = std::min(std::max(r[i].from, at), duration - step * (rest + 1));
        r[i].to = std::min(std::max(r[i].to, r[i].from + step), duration - step * rest);
        at = r[i].to;
    }
    return r;
}

}  // namespace hear
