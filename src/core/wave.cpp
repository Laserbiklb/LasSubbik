#include "wave.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace core {
namespace {
constexpr char kMark[8] = {'L', 'A', 'S', 'V', 'O', 'L', 'N', '1'};
std::int16_t whole(float v) { return std::int16_t(std::lround(std::clamp(v, -1.f, 1.f) * 32767)); }
}  // namespace

Wave::Wave(std::int64_t samples, int first) : m_samples(std::max<std::int64_t>(0, samples)), m_first(first) { lay(); }

void Wave::lay() {
    m_offset.clear();
    std::size_t all = 0;
    for (std::int64_t step = m_first;; step *= kUp) {
        const std::size_t n = std::size_t((m_samples + step - 1) / step);
        m_offset.push_back(all);
        all += n;
        if (n <= 1) break;
    }
    m_peaks.assign(all, {});
}

std::int64_t Wave::step(int level) const {
    std::int64_t s = m_first;
    while (level-- > 0) s *= kUp;
    return s;
}

void Wave::put(std::int64_t from, const float *stereo, int count) {
    count = int(std::min<std::int64_t>(count, m_samples - from));
    if (count <= 0 || from < 0) return;
    const std::int64_t begin = from / m_first, end = (from + count + m_first - 1) / m_first;
    for (std::int64_t i = begin; i < end; ++i) {
        float lo = 1, hi = -1;
        const std::int64_t a = i * m_first - from, b = std::min<std::int64_t>(a + m_first, count);
        for (std::int64_t k = a * 2; k < b * 2; ++k) { lo = std::min(lo, stereo[k]); hi = std::max(hi, stereo[k]); }
        m_peaks[std::size_t(i)] = {whole(lo), whole(hi)};
    }
    std::int64_t a = begin, b = end;
    for (int l = 1; l < levels(); ++l) {
        const Peak *under = m_peaks.data() + offset(l - 1);
        const std::int64_t n = std::int64_t(this->count(l - 1));
        a /= kUp;
        b = (b + kUp - 1) / kUp;
        for (std::int64_t i = a; i < b; ++i) {
            Peak p = under[i * kUp];
            for (std::int64_t k = i * kUp + 1; k < std::min(n, (i + 1) * kUp); ++k) { p.lo = std::min(p.lo, under[k].lo); p.hi = std::max(p.hi, under[k].hi); }
            m_peaks[offset(l) + std::size_t(i)] = p;
        }
    }
}

int Wave::levelFor(double samplesPerDot) const {
    int l = 0;
    while (l + 1 < levels() && double(step(l + 1)) <= samplesPerDot) ++l;
    return l;
}

Peak Wave::over(std::int64_t from, std::int64_t to, int level) const {
    const std::int64_t s = step(level), n = std::int64_t(count(level));
    const std::int64_t a = std::max<std::int64_t>(0, from / s), b = std::min(n - 1, (std::max(to, from + 1) - 1) / s);
    if (to <= 0 || a > b) return {};
    Peak p = m_peaks[offset(level) + std::size_t(a)];
    for (std::int64_t i = a + 1; i <= b; ++i) { const Peak &x = m_peaks[offset(level) + std::size_t(i)]; p.lo = std::min(p.lo, x.lo); p.hi = std::max(p.hi, x.hi); }
    return p;
}

// На диске — только подробный уровень: остальные считаются из него за миг
std::string Wave::save() const {
    const std::size_t n = levels() ? count(0) : 0;
    std::string s(sizeof kMark + 24 + n * sizeof(Peak), '\0');
    const std::int64_t head[3] = {m_samples, m_first, m_ready};
    std::memcpy(s.data(), kMark, sizeof kMark);
    std::memcpy(s.data() + sizeof kMark, head, sizeof head);
    if (n) std::memcpy(s.data() + sizeof kMark + sizeof head, m_peaks.data(), n * sizeof(Peak));
    return s;
}

bool Wave::load(std::string_view s, Wave &out) {
    std::int64_t head[3];
    if (s.size() < sizeof kMark + sizeof head || std::memcmp(s.data(), kMark, sizeof kMark)) return false;
    std::memcpy(head, s.data() + sizeof kMark, sizeof head);
    s.remove_prefix(sizeof kMark + sizeof head);
    if (head[0] < 0 || head[0] > std::int64_t(48000) * 3600 * 1000 || head[1] < 1 || head[1] > 65536 || head[2] < 0 || head[2] > head[0]) return false;
    if (s.size() != std::size_t((head[0] + head[1] - 1) / head[1]) * sizeof(Peak)) return false;
    Wave w(head[0], int(head[1]));
    if (!s.empty()) std::memcpy(w.m_peaks.data(), s.data(), s.size());
    for (int l = 1; l < w.levels(); ++l) {
        const std::size_t n = w.count(l - 1);
        for (std::size_t i = 0; i < w.count(l); ++i) {
            Peak p = w.m_peaks[w.offset(l - 1) + i * kUp];
            for (std::size_t k = i * kUp + 1; k < std::min(n, (i + 1) * kUp); ++k) { const Peak &x = w.m_peaks[w.offset(l - 1) + k]; p.lo = std::min(p.lo, x.lo); p.hi = std::max(p.hi, x.hi); }
            w.m_peaks[w.offset(l) + i] = p;
        }
    }
    w.m_ready = head[2];
    out = std::move(w);
    return true;
}

}  // namespace core
