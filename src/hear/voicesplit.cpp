#include "voicesplit.h"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace hear {
namespace {
// Место за краем — отражённое, край не повторяется
std::int64_t turned(std::int64_t i, std::int64_t n) {
    if (n <= 1) return 0;
    const std::int64_t round = 2 * n - 2;
    i = (i % round + round) % round;
    return i < n ? i : round - i;
}
}  // namespace

SplitSpectrum::SplitSpectrum() : m_fourier(kSplitWindow), m_window(kSplitWindow), m_line(kSplitBins) {
    double sum = 0;
    for (int i = 0; i < kSplitWindow; ++i) {
        const double w = .5 - .5 * std::cos(2 * std::numbers::pi * i / kSplitWindow);
        m_window[std::size_t(i)] = float(w);
        sum += w * w;
    }
    m_scale = 1 / std::sqrt(sum);
}

std::vector<float> SplitSpectrum::of(const std::vector<float> &s) {
    std::vector<float> r(std::size_t(kSplitFrames) * kSplitBins * 2), part(kSplitWindow);
    const std::int64_t n = std::int64_t(s.size());
    for (int f = 0; f < kSplitFrames; ++f) {
        const std::int64_t from = std::int64_t(f) * kSplitStep - kSplitWindow / 2;
        for (int i = 0; i < kSplitWindow; ++i) part[std::size_t(i)] = s[std::size_t(turned(from + i, n))] * m_window[std::size_t(i)];
        m_fourier.run(part.data(), m_line.data());
        float *to = r.data() + std::size_t(f) * kSplitBins * 2;
        for (std::size_t k = 0; k < kSplitBins; ++k) { to[k * 2] = float(m_line[k].real() * m_scale); to[k * 2 + 1] = float(m_line[k].imag() * m_scale); }
    }
    return r;
}

// Обратное — тем же прямым: через преобразование Хартли, у него прямое и обратное совпадают
std::vector<float> SplitSpectrum::back(const std::vector<float> &x) {
    if (x.size() != std::size_t(kSplitFrames) * kSplitBins * 2) throw std::runtime_error("нейросеть ответила не той таблицей");
    constexpr int half = kSplitWindow / 2;
    std::vector<double> sum(std::size_t(kSplitChunk) + kSplitWindow), weight(sum.size());
    std::vector<float> h(kSplitWindow);
    for (int f = 0; f < kSplitFrames; ++f) {
        const float *a = x.data() + std::size_t(f) * kSplitBins * 2;
        for (int k = 0; k <= half; ++k) {
            const float re = a[k * 2], im = k && k < half ? a[k * 2 + 1] : 0.f;        // у крайних частот мнимой части нет
            h[std::size_t(k)] = re - im;
            if (k && k < half) h[std::size_t(kSplitWindow - k)] = re + im;
        }
        m_fourier.run(h.data(), m_line.data());
        const std::size_t at = std::size_t(f) * kSplitStep;
        for (int i = 0; i < kSplitWindow; ++i) {
            const auto &v = m_line[std::size_t(i <= half ? i : kSplitWindow - i)];
            const double y = (i <= half ? v.real() - v.imag() : v.real() + v.imag()) / kSplitWindow / m_scale, w = m_window[std::size_t(i)];
            sum[at + std::size_t(i)] += y * w;
            weight[at + std::size_t(i)] += w * w;
        }
    }
    std::vector<float> r(static_cast<std::size_t>(kSplitChunk));
    for (std::size_t i = 0; i < r.size(); ++i) r[i] = float(sum[i + half] / weight[i + half]);
    return r;
}

bool splitVoice(std::int64_t length, const SplitIo &io) {
    if (length <= 0) return true;
    static const std::vector<float> window = [] {
        std::vector<float> w(static_cast<std::size_t>(kSplitChunk));
        for (int i = 0; i < kSplitChunk; ++i) w[std::size_t(i)] = float(.5 - .5 * std::cos(2 * std::numbers::pi * i / kSplitChunk));
        return w;
    }();
    SplitSpectrum spectrum;
    std::vector<float> stereo, tail(std::size_t(kSplitHop) * 2), ready(std::size_t(kSplitHop) * 2), one(static_cast<std::size_t>(kSplitChunk));
    const std::int64_t chunks = (length + kSplitHop - 1) / kSplitHop + 1;
    for (std::int64_t k = 0; k < chunks; ++k) {
        const std::int64_t start = (k - 1) * kSplitHop;
        // Всё, что нужно куску с отражениями, лежит в одном отрезке звука
        std::int64_t a = std::clamp<std::int64_t>(start, 0, length), b = std::clamp<std::int64_t>(start + kSplitChunk, 0, length);
        if (start < 0) b = std::min(length, std::max<std::int64_t>(b, -start + 1));
        if (start + kSplitChunk > length) a = std::max<std::int64_t>(0, std::min(a, 2 * length - 1 - (start + kSplitChunk)));
        if (length < kSplitChunk) { a = 0; b = length; }                // коротко — отражается не раз
        stereo.resize(std::size_t(b - a) * 2);
        if (!io.read(a, stereo.data(), int(b - a))) return false;
        bool silent = std::all_of(stereo.begin(), stereo.end(), [](float v) { return v == 0; }), same = true;
        for (std::size_t i = 0; same && i < stereo.size(); i += 2) same = stereo[i] == stereo[i + 1];
        std::fill(ready.begin(), ready.end(), 0.f);
        std::swap(ready, tail);                                         // ready — вторая половина прежнего куска
        std::vector<float> voice;
        for (std::size_t c = 0; c < 2 && !silent; ++c) {
            if (c == 0 || !same) {
                for (int i = 0; i < kSplitChunk; ++i) one[std::size_t(i)] = stereo[std::size_t(turned(start + i, length) - a) * 2 + c];
                voice = spectrum.back(io.net(spectrum.of(one)));
            }
            for (std::size_t i = 0; i < std::size_t(kSplitHop); ++i) {
                ready[i * 2 + c] += voice[i] * window[i];
                tail[i * 2 + c] = voice[i + kSplitHop] * window[i + kSplitHop];
            }
        }
        if (io.progress) io.progress(double(k + 1) / double(chunks));
        if (!k) continue;                                               // первая половина — до начала звука
        if (!io.write(ready.data(), int(std::min<std::int64_t>(kSplitHop, length - start)))) return false;
    }
    return true;
}

}  // namespace hear
