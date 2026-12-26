#include "mel.h"
#include "fourier.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <numbers>

namespace hear {
namespace {
constexpr int kWindow = 400, kBins = kWindow / 2 + 1;

// Полосы по Слэйни: до 1 кГц ровно, выше — по логарифму
double toMel(double hz) { return hz < 1000 ? hz * 3 / 200 : 15 + std::log(hz / 1000) * 27 / std::log(6.4); }
double toHz(double mel) { return mel < 15 ? mel * 200 / 3 : 1000 * std::exp((mel - 15) * std::log(6.4) / 27); }
struct Band { int first = 0; std::vector<double> weight; };
const std::vector<Band> &bands() {
    static const auto all = [] {
        std::vector<double> edge(kBands + 2);
        const double top = toMel(kRate / 2.);
        for (int i = 0; i < kBands + 2; ++i) edge[std::size_t(i)] = toHz(top * i / (kBands + 1));
        std::vector<Band> r(kBands);
        for (std::size_t b = 0; b < kBands; ++b) {
            const double lo = edge[b], mid = edge[b + 1], hi = edge[b + 2];
            for (int k = 0; k < kBins; ++k) {
                const double f = kRate / 2. * k / (kBins - 1), w = std::min((f - lo) / (mid - lo), (hi - f) / (hi - mid));
                if (w <= 0) continue;
                if (r[b].weight.empty()) r[b].first = k;
                r[b].weight.push_back(w * 2 / (hi - lo));
            }
        }
        return r;
    }();
    return all;
}
}  // namespace

Mel melOf(const float *x, std::size_t n) {
    std::vector<float> longer;
    if (n < 8000) {
        longer.assign(8000, 0.f);
        std::copy_n(x, n, longer.begin());
        x = longer.data();
        n = longer.size();
    }
    Mel m;
    m.frames = int(n / kHop);
    const auto frames = std::size_t(m.frames);
    m.data.resize(kBands * frames);
    std::vector<float> hann(kWindow), part(kWindow);
    for (int i = 0; i < kWindow; ++i) hann[std::size_t(i)] = float(.5 - .5 * std::cos(2 * std::numbers::pi * i / kWindow));
    Fourier fourier(kWindow);
    std::vector<std::complex<double>> spectrum(kBins);
    const auto last = std::ptrdiff_t(n) - 1;
    float top = -1e9f;
    for (std::size_t f = 0; f < frames; ++f) {
        for (int i = 0; i < kWindow; ++i) {
            std::ptrdiff_t at = std::abs(std::ptrdiff_t(f) * kHop + i - kWindow / 2);     // за краями звук отражается
            if (at > last) at = 2 * last - at;
            part[std::size_t(i)] = x[at] * hann[std::size_t(i)];
        }
        fourier.run(part.data(), spectrum.data());
        for (std::size_t b = 0; b < kBands; ++b) {
            const Band &w = bands()[b];
            double sum = 0;
            for (std::size_t k = 0; k < w.weight.size(); ++k) sum += w.weight[k] * std::norm(spectrum[std::size_t(w.first) + k]);
            const float v = float(std::log10(std::max(sum, 1e-10)));
            m.data[b * frames + f] = v;
            top = std::max(top, v);
        }
    }
    for (float &v : m.data) v = (std::max(v, top - 8) + 4) / 4;
    return m;
}

int tokensOf(int frames) {
    int rest = frames % kChunk;
    for (int i = 0; i < 3; ++i) rest = (rest + 1) / 2;
    return frames / kChunk * kChunkTokens + rest;
}

}  // namespace hear
