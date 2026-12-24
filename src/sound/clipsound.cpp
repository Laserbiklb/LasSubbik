#include "clipsound.h"
#include "frameindex.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace sound {
namespace {
constexpr std::int64_t kSample = core::kFlicks / 48000;
constexpr int kSpan = 16, kFine = 512;             // полуволн фильтра в каждую сторону; точек таблицы на полуволну

// Срез фильтра: sinc в окне Кайзера
const std::vector<float> &wave() {
    static const std::vector<float> t = [] {
        const auto bessel = [](double x) { double s = 1, k = 1; for (int i = 1; i < 40; ++i) { k *= x / 2 / i; s += k * k; } return s; };
        std::vector<float> r(std::size_t(kSpan) * kFine + 2);
        for (std::size_t i = 0; i < r.size(); ++i) {
            const double x = double(i) / kFine, y = 3.14159265358979 * x * .95, w = x / kSpan;
            r[i] = w >= 1 ? 0 : float((i ? std::sin(y) / y : 1) * .95 * bessel(9 * std::sqrt(1 - w * w)) / bessel(9));
        }
        return r;
    }();
    return t;
}
}  // namespace

ClipSound::Way ClipSound::way(const core::Clip &c) {
    return {core::scaled(c.in, 1, kSample), core::scaled(core::pieceEnd(c), 1, kSample), c.speedNum, c.speedDen, c.reversed, c.keepPitch};
}

void ClipSound::fetch(const Read &read, std::int64_t u, float *out, int n) {
    if (!m_way.reversed) return read(m_way.in + u, out, n);
    // Назад файл читается кусками вперёд: искать место для каждых 10 мс слишком дорого
    const std::int64_t to = m_way.end - u, from = to - n;
    if (from < m_backAt || to > m_backAt + std::int64_t(m_back.size() / 2)) {
        constexpr int margin = 4096;               // соседние запросы перекрываются
        const int size = std::max(48000, n + margin);
        m_back.resize(std::size_t(size) * 2);
        m_backAt = to + margin / 2 - size;
        read(m_backAt, m_back.data(), size);
    }
    const float *last = m_back.data() + (to - 1 - m_backAt) * 2;
    for (int i = 0; i < n; ++i, last -= 2) { out[i * 2] = last[0]; out[i * 2 + 1] = last[1]; }
}

// Как у плёнки: быстрее — выше. При ускорении лишние высокие частоты срезаются, иначе они превращаются в свист
void ClipSound::tape(const Read &read, std::int64_t begin, float *out, int count) {
    const double rate = double(m_way.num) / double(m_way.den), scale = std::max(1., rate);
    const std::int64_t base = begin / m_way.den * m_way.num;
    const double at = double(begin % m_way.den) * rate;
    const int reach = int(std::ceil(kSpan * scale));
    const std::int64_t from = base + std::int64_t(at) - reach;
    const int n = int(std::int64_t(at + count * rate) - std::int64_t(at)) + reach * 2 + 2;
    m_input.resize(std::size_t(n) * 2);
    fetch(read, from, m_input.data(), n);
    const std::vector<float> &w = wave();
    const double fine = kFine / scale;
    for (int i = 0; i < count; ++i) {
        const double p = at - double(std::int64_t(at)) + reach + i * rate;     // место внутри m_input
        const int a = std::max(0, int(std::ceil(p - reach))), b = std::min(n - 1, int(std::floor(p + reach)));
        float l = 0, r = 0;
        for (int k = a; k <= b; ++k) {
            const double x = std::abs(k - p) * fine;
            const std::size_t j = std::min(std::size_t(x), w.size() - 2);
            const float f = float(x - double(j)), v = w[j] + (w[j + 1] - w[j]) * f;
            l += m_input[std::size_t(k) * 2] * v;
            r += m_input[std::size_t(k) * 2 + 1] * v;
        }
        out[i * 2] = l / float(scale);
        out[i * 2 + 1] = r / float(scale);
    }
}

void ClipSound::play(const Read &read, const core::Clip &c, std::int64_t begin, float *out, int count) {
    const Way now = way(c);
    if (now != m_way) {
        if (now.reversed != m_way.reversed) m_back.clear();
        m_way = now;
        m_next = -1;
        m_kept.clear();
    }
    std::int64_t end = m_keptAt + std::int64_t(m_kept.size() / 2);
    if (m_kept.empty() || begin < m_keptAt || begin > end) { m_kept.clear(); m_keptAt = end = begin; }
    if (const std::int64_t more = begin + count - end; more > 0) {
        m_kept.resize(m_kept.size() + std::size_t(more) * 2);
        make(read, end, m_kept.data() + (end - m_keptAt) * 2, int(more));
    }
    std::memcpy(out, m_kept.data() + (begin - m_keptAt) * 2, std::size_t(count) * 2 * sizeof(float));
    if (m_kept.size() > 48000 * 2 * 2) {
        const std::size_t old = m_kept.size() - 48000 * 2;
        m_kept.erase(m_kept.begin(), m_kept.begin() + std::ptrdiff_t(old));
        m_keptAt += std::int64_t(old / 2);
    }
}

void ClipSound::make(const Read &read, std::int64_t begin, float *out, int count) {
    const Way &now = m_way;
    if (now.num == now.den) fetch(read, begin, out, count);    // высота и так прежняя: отсчёт в отсчёт
    else if (!now.keepPitch) tape(read, begin, out, count);
    else {
        const double rate = double(now.num) / double(now.den);
        if (!m_stretch) m_stretch = std::make_unique<Stretch>();
        const int lead = m_stretch->seekLength(rate);          // задержка растяжения возмещается: ему отдаётся звук наперёд
        const auto feed = [&](std::int64_t u, int n) { m_input.resize(std::size_t(n) * 2 + 2); fetch(read, u, m_input.data(), n); };
        if (begin != m_next) {
            const std::int64_t u = core::scaled(begin, now.num, now.den);
            feed(u, lead);
            m_stretch->seek(m_input.data(), lead);
            m_fed = u + lead;
        }
        const int n = int(std::max<std::int64_t>(0, core::scaled(begin + count, now.num, now.den) + lead - m_fed));
        feed(m_fed, n);
        m_stretch->process(m_input.data(), n, out, count);
        m_fed += n;
    }
    m_next = begin + count;
}

bool ClipSound::follow(ClipSound &left, const core::Clip &c) {
    const Way now = way(c);
    if (!left.m_stretch || left.m_next < 0 || !now.keepPitch || !left.m_way.keepPitch || now.num == now.den) return false;
    if (now.num != left.m_way.num || now.den != left.m_way.den || now.reversed != left.m_way.reversed) return false;
    const std::int64_t u = core::scaled(left.m_next, now.num, now.den);
    if (std::abs(left.place(u) - (now.reversed ? now.end : now.in)) > 1) return false;
    m_way = now;
    m_stretch = std::move(left.m_stretch);
    m_back = std::move(left.m_back);
    m_backAt = left.m_backAt;
    m_fed = left.m_fed - u;
    m_next = 0;
    m_kept.clear();
    left.m_next = -1;
    left.m_back.clear();
    return true;
}

}  // namespace sound
