#include "cleanvoice.h"
#include "fourier.h"
#include <algorithm>
#include <cmath>

namespace hear {
namespace {
constexpr std::int64_t kPiece = 48000 * 10, kWarm = 48000 * 2, kJoin = 960;       // кусок, разгон, плавный стык
constexpr int kLate = 1920;                                    // ответ нейросети про звук, который был столько назад
int framesFor(std::int64_t size) { return int((kWarm + size + kJoin + kLate) / kCleanStep) + 3; }
using C = std::complex<double>;

const std::vector<double> &window() {
    static const std::vector<double> w = [] { std::vector<double> r(kCleanWindow); for (int i = 0; i < kCleanWindow; ++i) { const double s = std::sin(3.14159265358979323846 * (i + .5) / kCleanWindow); r[std::size_t(i)] = std::sin(1.57079632679489661923 * s * s); } return r; }();
    return w;
}
struct Piece {
    std::vector<float> s;                                      // стерео с места from, с полуокном запаса впереди
    std::vector<std::vector<C>> x[2];                          // спектры каналов
    bool same = true;                                          // каналы одинаковые
};
}  // namespace

bool cleanVoice(std::int64_t length, const CleanIo &io, int lanes) {
    if (length <= 0) return true;
    const auto &w = window();
    Fourier fourier(kCleanWindow);
    const std::int64_t count = (length + kPiece - 1) / kPiece;
    std::vector<float> tail;                                   // конец прошлого куска, для стыка
    std::vector<float> line(kCleanWindow);
    std::vector<C> got(kCleanBins);
    for (std::int64_t first = 0; first < count; first += lanes) {
        const int now = int(std::min<std::int64_t>(lanes, count - first));
        const int frames = framesFor(std::min(kPiece, length - first * kPiece));       // короткой записи — короткий счёт
        std::vector<Piece> all(static_cast<std::size_t>(now));
        std::vector<float> in(std::size_t(now) * std::size_t(frames) * kCleanBins * 2);
        for (int n = 0; n < now; ++n) {
            Piece &p = all[std::size_t(n)];
            const std::int64_t from = (first + n) * kPiece - kWarm - kCleanStep, size = std::int64_t(frames + 1) * kCleanStep;
            p.s.assign(std::size_t(size) * 2, 0);
            const std::int64_t a = std::max<std::int64_t>(0, from), b = std::min(length, from + size);
            for (std::int64_t at = a; at < b;) { const int k = int(std::min<std::int64_t>(48000, b - at)); if (!io.read(at, p.s.data() + (at - from) * 2, k)) return false; at += k; }
            for (std::size_t i = 0; i < p.s.size() && p.same; i += 2) p.same = std::abs(p.s[i] - p.s[i + 1]) < 1e-6f;
            for (int c = 0; c < (p.same ? 1 : 2); ++c) {
                p.x[c].resize(std::size_t(frames));
                for (int f = 0; f < frames; ++f) {
                    for (int i = 0; i < kCleanWindow; ++i) line[std::size_t(i)] = float(p.s[std::size_t(f * kCleanStep + i) * 2 + std::size_t(c)] * w[std::size_t(i)]);
                    p.x[c][std::size_t(f)].resize(kCleanBins);
                    fourier.run(line.data(), p.x[c][std::size_t(f)].data());
                }
            }
            for (int f = 0; f < frames; ++f) for (int k = 0; k < kCleanBins; ++k) {
                const C v = p.same ? p.x[0][std::size_t(f)][std::size_t(k)] : (p.x[0][std::size_t(f)][std::size_t(k)] + p.x[1][std::size_t(f)][std::size_t(k)]) / 2.;
                float *o = in.data() + ((std::size_t(n) * std::size_t(frames) + std::size_t(f)) * kCleanBins + std::size_t(k)) * 2;
                o[0] = float(v.real());
                o[1] = float(v.imag());
            }
        }
        const std::vector<float> out = io.net(in, now, frames);
        if (out.size() != in.size()) return false;
        for (int n = 0; n < now; ++n) {
            const Piece &p = all[std::size_t(n)];
            constexpr int late = kLate / kCleanStep;
            std::vector<float> y(std::size_t(frames + 1) * kCleanStep * 2);
            for (int f = late; f < frames; ++f) {
                const auto net = [&](int k) { const float *o = out.data() + ((std::size_t(n) * std::size_t(frames) + std::size_t(f)) * kCleanBins + std::size_t(k)) * 2; return C(o[0], o[1]); };
                const auto was = [&](int k) { const float *o = in.data() + ((std::size_t(n) * std::size_t(frames) + std::size_t(f - late)) * kCleanBins + std::size_t(k)) * 2; return C(o[0], o[1]); };
                for (int c = 0; c < (p.same ? 1 : 2); ++c) {
                    for (int k = 0; k < kCleanBins; ++k) {
                        const C v = net(k);
                        // Стерео: каждый канал убавляется так же, как их середина
                        got[std::size_t(k)] = p.same ? v : p.x[c][std::size_t(f - late)][std::size_t(k)] * std::min(1.2, std::abs(v) / (std::abs(was(k)) + 1e-9));
                    }
                    // Обратное преобразование через прямое: сумма косинуса и синуса — сама себе обратная
                    for (int k = 0; k < kCleanWindow; ++k) { const C v = k < kCleanBins ? got[std::size_t(k)] : std::conj(got[std::size_t(kCleanWindow - k)]); line[std::size_t(k)] = float(v.real() - v.imag()); }
                    std::vector<C> back(kCleanBins);
                    fourier.run(line.data(), back.data());
                    for (int i = 0; i < kCleanWindow; ++i) {
                        const C v = i < kCleanBins ? back[std::size_t(i)] : std::conj(back[std::size_t(kCleanWindow - i)]);
                        const float s = float((v.real() - v.imag()) / kCleanWindow * w[std::size_t(i)]);
                        const std::size_t at = std::size_t((f - late) * kCleanStep + i) * 2;
                        y[at + std::size_t(c)] += s;
                        if (p.same) y[at + 1] += s;
                    }
                }
            }
            // y начинается там же, где p.s: за разгоном и полуокном — сам кусок
            const std::int64_t begin = (first + n) * kPiece, size = std::min(kPiece, length - begin);
            float *v = y.data() + (kWarm + kCleanStep) * 2;
            for (std::size_t i = 0; i < tail.size() / 2 && std::int64_t(i) < size; ++i) { const float k = float(i) / float(kJoin); for (std::size_t c = 0; c < 2; ++c) v[i * 2 + c] = tail[i * 2 + c] * (1 - k) + v[i * 2 + c] * k; }
            tail.assign(v + size * 2, v + (size + (begin + size < length ? kJoin : 0)) * 2);
            for (std::int64_t at = 0; at < size;) { const int k = int(std::min<std::int64_t>(48000, size - at)); if (!io.write(v + at * 2, k)) return false; at += k; }
        }
        if (io.progress) io.progress(double(first + now) / double(count));
    }
    return true;
}

}  // namespace hear
