#include "fbank.h"
#include "fourier.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace hear {
namespace {
constexpr int kSpan = 512, kBins = kSpan / 2;
struct Band { int first = 0; std::vector<double> weight; };
const std::vector<Band> &bands() {
    static const auto all = [] {
        const auto mel = [](double hz) { return 1127 * std::log(1 + hz / 700); };
        const double lo = mel(20), step = (mel(8000) - lo) / (kVoiceBands + 1);
        std::vector<Band> r(kVoiceBands);
        for (std::size_t b = 0; b < kVoiceBands; ++b) {
            const double left = lo + double(b) * step, mid = left + step, right = mid + step;
            for (int k = 0; k < kBins; ++k) {
                const double m = mel(16000. * k / kSpan);
                if (m <= left || m >= right) continue;
                if (r[b].weight.empty()) r[b].first = k;
                r[b].weight.push_back(m <= mid ? (m - left) / step : (right - m) / step);
            }
        }
        return r;
    }();
    return all;
}
}  // namespace

std::vector<float> fbankOf(const float *x, std::size_t n) {
    if (n < std::size_t(kVoiceLook)) return {};
    const std::size_t frames = (n - std::size_t(kVoiceLook)) / std::size_t(kVoiceHop) + 1;
    std::vector<float> out(frames * kVoiceBands), part(kSpan);
    std::vector<double> window(kVoiceLook), w(kVoiceLook);
    for (std::size_t i = 0; i < window.size(); ++i) window[i] = .54 - .46 * std::cos(2 * std::numbers::pi * double(i) / (kVoiceLook - 1));
    Fourier fourier(kSpan);
    std::vector<std::complex<double>> spectrum(kBins + 1);
    for (std::size_t f = 0; f < frames; ++f) {
        double mean = 0;
        for (std::size_t i = 0; i < w.size(); ++i) mean += w[i] = double(x[f * std::size_t(kVoiceHop) + i]) * 32768;
        mean /= kVoiceLook;
        for (double &v : w) v -= mean;
        for (std::size_t i = w.size() - 1; i > 0; --i) w[i] -= .97 * w[i - 1];
        w[0] -= .97 * w[0];
        for (std::size_t i = 0; i < w.size(); ++i) part[i] = float(w[i] * window[i]);
        fourier.run(part.data(), spectrum.data());
        for (std::size_t b = 0; b < kVoiceBands; ++b) {
            const Band &one = bands()[b];
            double sum = 0;
            for (std::size_t k = 0; k < one.weight.size(); ++k) sum += one.weight[k] * std::norm(spectrum[std::size_t(one.first) + k]);
            out[f * kVoiceBands + b] = float(std::log(std::max(sum, double(std::numeric_limits<float>::epsilon()))));
        }
    }
    return out;
}

}  // namespace hear
